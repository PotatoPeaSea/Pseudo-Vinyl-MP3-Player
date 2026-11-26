#pragma once
#include <Arduino.h>

/**
 * Minimal CST816S capacitive touch driver (I2C, polled).
 *
 * Polled rather than interrupt-driven: the ESP32-CAM has no spare GPIO
 * for TP_INT (see config.h). Only raw single-finger position is used —
 * gestures are recognised in software by input_manager.cpp, so behaviour
 * doesn't depend on which CST816 firmware variant the panel shipped with.
 *
 * Not thread-safe: call everything from one task (the input task).
 */
namespace Touch {
    struct Point {
        bool     pressed;
        uint16_t x;
        uint16_t y;
    };

    /// Start the I2C bus and probe the controller. Returns true if the
    /// CST816S answered. A false return is not fatal — the chip may be
    /// asleep; read() keeps trying and re-sends the no-sleep setting.
    bool begin(int sda, int scl, uint32_t hz);

    /// Chip ID read at begin() (0xB4 = CST816S, 0xB5 = CST816T,
    /// 0xB6 = CST816D), or 0 if it never answered.
    uint8_t chipId();

    /// Read the current touch state. Returns false if the controller didn't
    /// answer this time (treat as "not pressed"); `out` is still filled.
    /// Coordinates are already orientation-corrected and clamped to the
    /// display (TOUCH_SWAP_XY / TOUCH_INVERT_* in config.h).
    bool read(Point &out);
}
