#pragma once
#include <Arduino.h>

/**
 * Input Manager — event queue + the board's controls
 *
 * PCB v3: rotary encoder + Next/Prev buttons, see buttons_encoder.h.
 * ESP32-CAM: CST816S touch → gestures, described below.
 *
 * The ESP32-CAM has no GPIOs left for buttons or an encoder, so the round
 * display's capacitive touch panel is the only physical control. poll()
 * turns gestures into the events of the knob and buttons:
 *
 *   tap anywhere     = push the knob
 *   drag up / down   = turn it right / left, one click per
 *                      TOUCH_VOL_STEP_PX
 *   long press       = hold the knob
 *   swipe left/right = Next / Prev
 *
 * Both boards therefore send the same six events, and the UI
 * (ui/ring_nav.cpp) does not know which one it runs on.
 */

enum class InputEvent : uint8_t {
    NONE = 0,
    ENC_PUSH,           // do it        — touch: tap
    ENC_HOLD,           // back         — touch: long press
    ENC_CW,             // turn right   — touch: drag up
    ENC_CCW,            // turn left    — touch: drag down
    BTN_NEXT,           // next track   — touch: swipe left
    BTN_PREV,           // previous     — touch: swipe right
};

namespace Input {
    /// Start the board's controls. On the ESP32-CAM this takes GPIO 1/3
    /// away from the serial port — call it after the boot logs you want.
    /// No-op in the esp32cam-debug build (no touch, no buttons).
    void init();

    /// Poll the controls and queue events
    /// (call from the input task every INPUT_POLL_MS)
    void poll();

    /// Take the next event and the millis() it was queued at. False if none.
    /// Call from one task only (the UI task).
    bool getEvent(InputEvent &evt, uint32_t &atMs);

    /// Throw away everything queued. Same task as getEvent().
    void discard();

    /// millis() when a control or the serial console was last used
    uint32_t lastActivity();
    void noteActivity();

    /// Queue an event (used by the button/encoder driver and the debug
    /// serial console). Call from the input task only.
    void inject(InputEvent evt);
}
