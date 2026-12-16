#include "../config.h"
#if BUTTONS_ENABLED
#include <Arduino.h>
#include "buttons_encoder.h"
#include "input_manager.h"

// ── Buttons ─────────────────────────────────────────────────

struct Button {
    uint8_t    pin;
    uint8_t    mode;        // pinMode
    InputEvent tap;
    InputEvent hold;        // NONE = no long press; the tap then fires at once
    bool       raw;         // last reading, true = pressed
    bool       pressed;     // debounced
    bool       spent;       // this press already fired its event
    uint32_t   rawSince;
    uint32_t   pressedAt;
};

static Button buttons[] = {
    { PIN_ENC_SW,   INPUT_PULLUP, InputEvent::BTN_PLAY, InputEvent::ENC_PRESS },
    // Input-only pins: no internal pull-up exists, the board has 10k ones
    { PIN_BTN_NEXT, INPUT,        InputEvent::BTN_NEXT, InputEvent::BTN_NEXT_HOLD },
    { PIN_BTN_PREV, INPUT,        InputEvent::BTN_PREV, InputEvent::NONE },
};

static void pollButton(Button &b, uint32_t now) {
    bool reading = (digitalRead(b.pin) == LOW);
    if (reading != b.raw) {
        b.raw = reading;
        b.rawSince = now;
    }

    if (b.raw != b.pressed && now - b.rawSince >= DEBOUNCE_MS) {
        b.pressed = b.raw;
        if (b.pressed) {
            b.pressedAt = now;
            b.spent = false;
            if (b.hold == InputEvent::NONE) {
                b.spent = true;
                Input::inject(b.tap);
            }
        } else if (!b.spent) {
            Input::inject(b.tap);
        }
    }

    if (b.pressed && !b.spent && now - b.pressedAt >= LONG_PRESS_MS) {
        b.spent = true;
        Input::inject(b.hold);
    }
}

// ── Rotary encoder ──────────────────────────────────────────
// Counts quadrature steps in the ISR and only reports a click when the
// encoder reaches a rest position (both contacts open; half-step parts also
// rest with both closed). Contact bounce cancels itself out, and a missed
// step can't leave a permanent offset because the count restarts at each rest.

static_assert(ENC_COUNTS_PER_DETENT == 2 || ENC_COUNTS_PER_DETENT == 4,
              "ENC_COUNTS_PER_DETENT must be 2 or 4");

static portMUX_TYPE encMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int encClicks = 0;
static uint8_t encState = 0;
static int8_t encSteps = 0;

// Index = (previous AB << 2) | current AB
static const DRAM_ATTR int8_t ENC_TABLE[16] = {
    0, -1,  1,  0,
    1,  0,  0, -1,
   -1,  0,  0,  1,
    0,  1, -1,  0
};

static void IRAM_ATTR encISR() {
    portENTER_CRITICAL_ISR(&encMux);
    uint8_t state = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
    encSteps += ENC_TABLE[(encState << 2) | state];
    encState = state;

    bool atRest = (state == 0b11) || (ENC_COUNTS_PER_DETENT == 2 && state == 0b00);
    if (atRest) {
        if (encSteps >= ENC_COUNTS_PER_DETENT / 2) encClicks = encClicks + 1;
        else if (encSteps <= -ENC_COUNTS_PER_DETENT / 2) encClicks = encClicks - 1;
        encSteps = 0;
    }
    portEXIT_CRITICAL_ISR(&encMux);
}

// ── Public API ──────────────────────────────────────────────

void Controls::begin() {
    uint32_t now = millis();
    for (Button &b : buttons) {
        pinMode(b.pin, b.mode);
        delayMicroseconds(50);   // let the pull-up charge the line
        // A button already held at boot (or a shorted line) counts as spent,
        // so it does nothing until it's released and pressed again
        b.raw = b.pressed = b.spent = (digitalRead(b.pin) == LOW);
        b.rawSince = b.pressedAt = now;
    }

    pinMode(PIN_ENC_A, INPUT_PULLUP);
    pinMode(PIN_ENC_B, INPUT_PULLUP);
    delayMicroseconds(50);
    encState = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);

    Serial.println("[Input] Encoder + Next/Prev ready");
}

void Controls::poll() {
    uint32_t now = millis();
    for (Button &b : buttons) pollButton(b, now);

    portENTER_CRITICAL(&encMux);
    int clicks = encClicks;
    encClicks = 0;
    portEXIT_CRITICAL(&encMux);

    if (ENC_REVERSED) clicks = -clicks;
    for (; clicks > 0; clicks--) Input::inject(InputEvent::ENC_CW);
    for (; clicks < 0; clicks++) Input::inject(InputEvent::ENC_CCW);
}

#endif // BUTTONS_ENABLED
