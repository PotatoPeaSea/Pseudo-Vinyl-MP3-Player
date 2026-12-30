#pragma once
#include <stdint.h>

/**
 * Charge level from the cell voltage. Pure logic, tested on a PC
 * (firmware/test/host); reading the ADC is in battery.cpp.
 *
 * PCB v3 has no gauge chip, and the charger's status pins and VBUS don't reach
 * the ESP32. So "charging" is worked out from the voltage: plugging in USB
 * takes the player's load off the cell and pushes current into it, which lifts
 * the voltage; unplugging drops it. A turn of TURN_MV from the lowest (or, on
 * USB, the highest) value seen counts as a change over.
 *
 * Known limits: plugged in before power-on, it takes TURN_MV of charging
 * until that shows. While charging there is no percentage, because the voltage
 * then says more about the charge current than about the cell.
 */
class BatteryGauge {
public:
    static const int TURN_MV = 40;
    static const int ONLY_USB_MV = 4250;    // no cell reads this high by itself
    static const int LOAD_SAG_MV = 25;      // ~100 mA through cell, FET and wires (estimate)

    /// One averaged reading of the cell, every PERIOD_MS
    static const uint32_t PERIOD_MS = 2000;
    void add(int mv) {
        if (!known) {
            known = true;
            filtered = mv * 16;
            turn = mv;
            usb = mv >= ONLY_USB_MV;
            shown = 100;
        }
        filtered += (mv * 16 - filtered) / 8;       // settles in about 16 s
        const int v = millivolts();

        if (usb) {
            if (v > turn) turn = v;
            if (v <= turn - TURN_MV && v < ONLY_USB_MV) {
                usb = false;
                turn = v;
                shown = 100;
            }
        } else {
            if (v < turn) turn = v;
            if (v >= turn + TURN_MV || v >= ONLY_USB_MV) {
                usb = true;
                turn = v;
            }
        }
        // On battery it only goes down: the voltage recovers a little whenever
        // the load drops, but the charge doesn't
        if (!usb) {
            const int p = percentAt(v + LOAD_SAG_MV);
            if (p < shown) shown = p;
        }
    }

    /// Start over, for example after a new calibration
    void reset() { known = false; }

    bool valid() const { return known; }
    bool charging() const { return known && usb; }
    /// 0..100, or -1 while charging or before the first reading
    int percent() const { return known && !usb ? shown : -1; }
    int millivolts() const { return (filtered + 8) / 16; }

    /// Charge for a resting voltage: typical LiPo (4.20 V) curve
    static int percentAt(int mv) {
        static const struct { int16_t mv; int8_t pct; } CURVE[] = {
            {3270, 0},  {3610, 5},  {3690, 10}, {3710, 15}, {3730, 20}, {3750, 25}, {3770, 30},
            {3790, 35}, {3800, 40}, {3820, 45}, {3840, 50}, {3850, 55}, {3870, 60}, {3910, 65},
            {3950, 70}, {3980, 75}, {4020, 80}, {4080, 85}, {4110, 90}, {4150, 95}, {4200, 100},
        };
        const int n = sizeof(CURVE) / sizeof(CURVE[0]);
        if (mv <= CURVE[0].mv) return 0;
        for (int i = 1; i < n; i++) {
            if (mv >= CURVE[i].mv) continue;
            const int span = CURVE[i].mv - CURVE[i - 1].mv;
            return CURVE[i - 1].pct + (mv - CURVE[i - 1].mv) * (CURVE[i].pct - CURVE[i - 1].pct) / span;
        }
        return 100;
    }

private:
    bool known = false;
    bool usb = false;
    int filtered = 0;       // mV * 16
    int turn = 0;           // lowest since on battery, highest since on USB
    int shown = 100;
};
