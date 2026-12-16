#pragma once
#include <Arduino.h>

/**
 * Input Manager — event queue + the board's controls
 *
 * PCB v3: rotary encoder + Next/Prev buttons, see buttons_encoder.h.
 * ESP32-CAM: CST816S touch → gestures, described below.
 *
 * The ESP32-CAM has no GPIOs left for buttons or an encoder, so the round
 * display's capacitive touch panel is the only physical control. Touches
 * reach the app two ways:
 *
 *   1. LVGL pointer — UI::init() registers an LVGL pointer indev that reads
 *      the latest raw sample via touchSample(), so list items are tapped
 *      and lists are drag-scrolled natively by LVGL.
 *   2. Gestures — poll() recognises swipes, long presses, vertical drags
 *      and taps in software and pushes InputEvents, which main.cpp maps to
 *      player actions per screen (see the table in main.cpp's header).
 *
 * A gesture that means something by itself (horizontal swipe, long press)
 * "claims" its touch: the LVGL pointer is told to ignore it until the
 * finger lifts, so a swipe across a list item never also clicks it.
 *
 * Events keep the old button/encoder names where the meaning is identical
 * (swipe left == NEXT, long press == ENC_PRESS) so the debug console and
 * main.cpp's action table work unchanged.
 */

enum class InputEvent : uint8_t {
    NONE = 0,
    BTN_PLAY,           // Play/Pause (menus: select focused item) — v3: encoder push
    BTN_NEXT,           // Next track / next menu screen     — touch: swipe left
    BTN_PREV,           // Previous track / previous screen  — touch: swipe right
    BTN_NEXT_HOLD,      // Cycle play mode (menus: next screen) — v3: hold Next
    ENC_CW,             // Volume up / focus next
    ENC_CCW,            // Volume down / focus prev
    ENC_PRESS,          // Back to song list / to Now Playing — touch: long press,
                        //                                      v3: hold encoder push
    MODE_CYCLE,         // Cycle play mode                    — debug console
    TONE_TEST,          // Toggle diagnostic sine tone        — debug console
    TOUCH_TAP,          // Short tap below the top bar
    TOUCH_TAP_TOP,      // Short tap in the top bar (y < TOUCH_TOP_ZONE_PX)
    DRAG_UP,            // Vertical drag, one per TOUCH_VOL_STEP_PX upward
    DRAG_DOWN,          // ... and downward
};

namespace Input {
    /// Start the board's controls. On the ESP32-CAM this takes GPIO 1/3
    /// away from the serial port — call it after the boot logs you want.
    /// No-op in the esp32cam-debug build (no touch, no buttons).
    void init();

    /// Poll the controls and queue events
    /// (call from the input task every INPUT_POLL_MS)
    void poll();

    /// Get the next pending input event (returns NONE if empty)
    InputEvent getEvent();

    /// Check if there are pending events
    bool hasEvent();

    /// Queue an event (used by the button/encoder driver and the debug
    /// serial console)
    void inject(InputEvent evt);

    /// Latest touch sample for the LVGL pointer, packed so it can be read
    /// atomically from the UI task: bit 31 = pressed, bits 30..16 = touch
    /// sequence number (new per finger-down, never 0 once touched),
    /// bits 15..8 = x, bits 7..0 = y. While released, x/y hold the last
    /// pressed position (LVGL releases at the last point).
    uint32_t touchSample();

    /// Sequence number of the most recent touch claimed by a gesture
    /// (0 = none). The LVGL read callback ignores a touch whose sequence
    /// matches this.
    uint16_t claimedSeq();
}
