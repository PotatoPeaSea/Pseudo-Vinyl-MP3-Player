#include "input_manager.h"
#include "../config.h"
#if TOUCH_ENABLED
#include "touch_cst816s.h"
#endif
#if BUTTONS_ENABLED
#include "buttons_encoder.h"
#endif

// ── Event Queue ─────────────────────────────────────────────
// One writer (input task), one reader (UI task). 64 slots: the UI task can be
// away for ~100ms while it loads a cover, and a fast spin of the knob or a
// repeated console command must not lose clicks.
#define EVENT_QUEUE_SIZE 64
static volatile InputEvent eventQueue[EVENT_QUEUE_SIZE];
static volatile uint32_t eventTime[EVENT_QUEUE_SIZE];
static volatile uint8_t qHead = 0;
static volatile uint8_t qTail = 0;

static volatile uint32_t activityAt = 0;

static void pushEvent(InputEvent evt) {
    activityAt = millis();
    uint8_t next = (qHead + 1) % EVENT_QUEUE_SIZE;
    if (next != qTail) {    // Don't overflow
        eventQueue[qHead] = evt;
        eventTime[qHead] = millis();
        qHead = next;
    }
}

#if TOUCH_ENABLED

// ── Gesture recogniser ──────────────────────────────────────
//
//   PENDING  finger down, hasn't moved TOUCH_AXIS_LOCK_PX yet
//     → moves mostly sideways  → HORIZ (swipe decided on lift)
//     → moves mostly up/down   → VERT  (ENC_CW/CCW steps while moving)
//     → held TOUCH_LONG_MS     → LONG  (ENC_HOLD fired at once)
//     → lifted                 → ENC_PUSH
//
// Swipe direction follows "page turning": finger moves left = NEXT.
enum class TState : uint8_t { IDLE, PENDING, HORIZ, VERT, LONG };
static TState   ts = TState::IDLE;
static int16_t  startX = 0, startY = 0;
static int16_t  lastX = 0, lastY = 0;
static int16_t  stepY = 0;            // y at the last emitted drag step
static uint32_t startMs = 0;
static uint8_t  missed = 0;           // consecutive failed reads mid-touch

static void onRelease() {
    switch (ts) {
        case TState::PENDING:
            pushEvent(InputEvent::ENC_PUSH);
            break;
        case TState::HORIZ: {
            int dx = lastX - startX;
            if (dx <= -TOUCH_SWIPE_PX)      pushEvent(InputEvent::BTN_NEXT);
            else if (dx >= TOUCH_SWIPE_PX)  pushEvent(InputEvent::BTN_PREV);
            // shorter: cancelled
            break;
        }
        default:
            break;   // VERT already emitted its steps, LONG fired on hold
    }
    ts = TState::IDLE;
}

static void track(const Touch::Point &p, uint32_t now) {
    if (ts == TState::IDLE) {
        ts = TState::PENDING;
        startX = lastX = p.x;
        startY = lastY = p.y;
        startMs = now;
    }
    lastX = p.x;
    lastY = p.y;

    int dx = lastX - startX;
    int dy = lastY - startY;

    if (ts == TState::PENDING) {
        if (abs(dx) >= TOUCH_AXIS_LOCK_PX || abs(dy) >= TOUCH_AXIS_LOCK_PX) {
            if (abs(dx) > abs(dy)) {
                ts = TState::HORIZ;
            } else {
                ts = TState::VERT;
                stepY = startY;
            }
        } else if (now - startMs >= TOUCH_LONG_MS) {
            ts = TState::LONG;
            pushEvent(InputEvent::ENC_HOLD);
        }
    }

    if (ts == TState::VERT) {
        while (lastY <= stepY - TOUCH_VOL_STEP_PX) {   // finger moved up
            pushEvent(InputEvent::ENC_CW);
            stepY -= TOUCH_VOL_STEP_PX;
        }
        while (lastY >= stepY + TOUCH_VOL_STEP_PX) {   // finger moved down
            pushEvent(InputEvent::ENC_CCW);
            stepY += TOUCH_VOL_STEP_PX;
        }
    }
}

#endif // TOUCH_ENABLED

// ── Public API ──────────────────────────────────────────────

void Input::init() {
#if TOUCH_ENABLED
    // Last words on the serial port: GPIO 1/3 become the I2C bus below.
    Serial.printf("[Input] Handing GPIO %d/%d to touch I2C — serial goes "
                  "quiet now (build esp32cam-debug for a console)\n",
                  PIN_TOUCH_SDA, PIN_TOUCH_SCL);
    Serial.flush();
    Serial.end();

    Touch::begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, TOUCH_I2C_HZ);
    // Nothing to log to anymore; a missing/asleep controller is retried on
    // every poll, and the touchtest build shows the chip ID on screen.
#elif BUTTONS_ENABLED
    Controls::begin();
#else
    Serial.println("[Input] Touch disabled (debug build) — use the serial console");
#endif
}

void Input::poll() {
#if TOUCH_ENABLED
    uint32_t now = millis();
    Touch::Point p;
    bool ok = Touch::read(p);

    if (!ok) {
        // A NACK mid-touch is usually a glitch, not a lift — hold the
        // current state for a few polls before calling it a release.
        if (ts != TState::IDLE && ++missed >= 5) {
            missed = 0;
            onRelease();
        }
        return;
    }
    missed = 0;

    if (p.pressed) {
        track(p, now);
    } else if (ts != TState::IDLE) {
        onRelease();
    }
#elif BUTTONS_ENABLED
    Controls::poll();
#endif
}

bool Input::getEvent(InputEvent &evt, uint32_t &atMs) {
    if (qTail == qHead) return false;
    evt = eventQueue[qTail];
    atMs = eventTime[qTail];
    qTail = (qTail + 1) % EVENT_QUEUE_SIZE;
    return true;
}

void Input::discard() {
    qTail = qHead;
}

uint32_t Input::lastActivity() {
    return activityAt;
}

void Input::noteActivity() {
    activityAt = millis();
}

void Input::inject(InputEvent evt) {
    pushEvent(evt);
}
