#pragma once
#include <stdint.h>

/**
 * Battery level from the divider on PIN_BATT_ADC (PCB v3). How the percentage
 * and "charging" are worked out: battery_gauge.h. Boards without the divider
 * report available() == false. UI task only.
 */
namespace Battery {
    /// Take a reading if one is due. Call from the UI task's loop, also while
    /// the screen is off.
    void update(uint32_t now);

    bool available();       // the board can measure it, and has
    bool charging();
    int percent();          // -1 while charging
    int millivolts();

    /// Correct the ADC against a multimeter across the cell, in mV. Kept in
    /// NVS. 0 removes the correction. False if it is too far off to be right.
    bool calibrate(int actualMv);

    /// Serial console
    void print();
}
