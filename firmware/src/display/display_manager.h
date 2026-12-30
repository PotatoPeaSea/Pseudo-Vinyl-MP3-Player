#pragma once
#include <Arduino.h>

/**
 * Display Manager — TFT_eSPI + LVGL integration for GC9A01
 */
namespace Display {
    /// Initialize TFT_eSPI, LVGL, and display buffers
    void init();

    /// Call from the UI task loop to drive LVGL timers
    void update();

    /// Ask the UI task to print LVGL frame timing (lv_timer_handler
    /// duration: frames, average and worst, since the last report) on its
    /// next Display::update(). Safe to call from any task.
    void requestFrameStats();

    /// Panel off and into its sleep mode; don't call update() until wake().
    /// The backlight stays lit on both boards (no control pin).
    void sleep();
    void wake();        // takes 120 ms

    /// Before deep sleep: sleep(), then park the display's pins low. Only
    /// init() brings it back.
    void powerDown();

    /// Set backlight brightness (0-255)
    void setBacklight(uint8_t brightness);
}
