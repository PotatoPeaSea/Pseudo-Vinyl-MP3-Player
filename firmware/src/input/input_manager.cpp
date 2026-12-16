#include "input_manager.h"
#include "../config.h"
#if TOUCH_ENABLED
#include "touch_cst816s.h"
#endif
#if BUTTONS_ENABLED
#include "buttons_encoder.h"
#endif

// ── Event Queue ─────────────────────────────────────────────
#define EVENT_QUEUE_SIZE 16
static volatile InputEvent eventQueue[EVENT_QUEUE_SIZE];
static volatile uint8_t qHead = 0;
static volatile uint8_t qTail = 0;

static void pushEvent(InputEvent evt) {
    uint8_t next = (qHead + 1) % EVENT_QUEUE_SIZE;
    if (next != qTail) {    // Don't overflow
        eventQueue[qHead] = evt;
        qHead = next;
    }
}

// ── Shared touch state (written by input task, read by UI task) ─
// One 32-bit word so the UI task never sees a torn x/y/pressed triple.
static volatile uint32_t s_sample = 0;
static volatile uint16_t s_claimedSeq = 0;

#if TOUCH_ENABLED

static uint16_t s_seq = 0;   // current/last touch sequence number

static void publish(bool pressed, uint16_t x, uint16_t y) {
    s_sample = ((pressed ? 1u : 0u) << 31) |
               ((uint32_t)(s_seq & 0x7FFF) << 16) |
               ((uint32_t)(x & 0xFF) << 8) |
               (uint32_t)(y & 0xFF);
}

static void claim() {
    s_claimedSeq = s_seq;
}

// ── Gesture recogniser ──────────────────────────────────────
//
//   PENDING  finger down, hasn't moved TOUCH_AXIS_LOCK_PX yet
//     → moves mostly sideways  → HORIZ (claimed; swipe decided on lift)
//     → moves mostly up/down   → VERT  (DRAG_UP/DOWN steps while moving,
//                                       NOT claimed: LVGL scrolls lists)
//     → held TOUCH_LONG_MS     → LONG  (claimed; ENC_PRESS fired at once)
//     → lifted                 → TOUCH_TAP / TOUCH_TAP_TOP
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
            pushEvent(startY < TOUCH_TOP_ZONE_PX ? InputEvent::TOUCH_TAP_TOP
                                                 : InputEvent::TOUCH_TAP);
            break;
        case TState::HORIZ: {
            int dx = lastX - startX;
            if (dx <= -TOUCH_SWIPE_PX)      pushEvent(InputEvent::BTN_NEXT);
            else if (dx >= TOUCH_SWIPE_PX)  pushEvent(InputEvent::BTN_PREV);
            // shorter: cancelled — the claim still kept LVGL from clicking
            break;
        }
        default:
            break;   // VERT already emitted its steps, LONG fired on hold
    }
    ts = TState::IDLE;
    publish(false, lastX, lastY);
}

static void track(const Touch::Point &p, uint32_t now) {
    if (ts == TState::IDLE) {
        if (++s_seq > 0x7FFF || s_seq == 0) s_seq = 1;
        ts = TState::PENDING;
        startX = lastX = p.x;
        startY = lastY = p.y;
        startMs = now;
    }
    lastX = p.x;
    lastY = p.y;
    publish(true, p.x, p.y);

    int dx = lastX - startX;
    int dy = lastY - startY;

    if (ts == TState::PENDING) {
        if (abs(dx) >= TOUCH_AXIS_LOCK_PX || abs(dy) >= TOUCH_AXIS_LOCK_PX) {
            if (abs(dx) > abs(dy)) {
                ts = TState::HORIZ;
                claim();
            } else {
                ts = TState::VERT;
                stepY = startY;
            }
        } else if (now - startMs >= TOUCH_LONG_MS) {
            ts = TState::LONG;
            claim();
            pushEvent(InputEvent::ENC_PRESS);
        }
    }

    if (ts == TState::VERT) {
        while (lastY <= stepY - TOUCH_VOL_STEP_PX) {   // finger moved up
            pushEvent(InputEvent::DRAG_UP);
            stepY -= TOUCH_VOL_STEP_PX;
        }
        while (lastY >= stepY + TOUCH_VOL_STEP_PX) {   // finger moved down
            pushEvent(InputEvent::DRAG_DOWN);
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

InputEvent Input::getEvent() {
    if (qTail == qHead) return InputEvent::NONE;
    InputEvent evt = eventQueue[qTail];
    qTail = (qTail + 1) % EVENT_QUEUE_SIZE;
    return evt;
}

bool Input::hasEvent() {
    return qTail != qHead;
}

void Input::inject(InputEvent evt) {
    pushEvent(evt);
}

uint32_t Input::touchSample() {
    return s_sample;
}

uint16_t Input::claimedSeq() {
    return s_claimedSeq;
}
