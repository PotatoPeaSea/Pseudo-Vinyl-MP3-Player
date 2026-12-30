#pragma once
#include <Arduino.h>

/**
 * Power Manager — saves power while nothing is playing and no timer runs
 *
 *   BLANK_AFTER_MS      screen off, UI stopped, audio task slowed. Bluetooth
 *                       stays up. Any control wakes it; that input is used up.
 *   DEEP_SLEEP_AFTER_MS ESP32 deep sleep, PCB v3 only. Pushing the knob
 *                       (PIN_WAKE) starts the player again, which is a reboot;
 *                       song, position and timer come back from RTC memory.
 *
 * The CPU clock is left alone on purpose: on the ESP32, going from 240 to 80
 * or 160 MHz reprograms the PLL the radio also runs from, so it can't be done
 * while Bluetooth is up.
 *
 * The backlight of the v3 display is wired to 3V3 and stays lit in both.
 */
namespace Power {
    /// First thing in setup(): release what deep sleep held
    void begin();

    /// This boot is a wake-up from deep sleep
    bool wokeUp();

    /// After UI::ready(), before the tasks start: bring back song and timer
    void restore();

    /// Once per UI task loop. False while the screen is off: skip the UI.
    /// Does not return if it is time for deep sleep.
    bool update();

    /// True while the screen is off
    bool isBlank();

    /// Go there now, from the serial console. Safe from any task.
    void requestBlank();
    void requestOff();
}
