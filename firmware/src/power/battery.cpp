#include "battery.h"
#include "battery_gauge.h"
#include "../config.h"
#include "../settings/app_settings.h"
#include <Arduino.h>

#ifdef PIN_BATT_ADC

static BatteryGauge gauge;
static uint32_t lastRead = 0;

// At the cell, before the calibration
static int readMv() {
    const int N = 32;
    uint32_t sum = 0;
    for (int i = 0; i < N; i++) sum += analogReadMilliVolts(PIN_BATT_ADC);
    return (int)(sum * BATT_DIVIDER / N + 0.5f);
}

static int corrected(int mv) {
    return (int)((int32_t)mv * Settings::get().battCal / 10000);
}

void Battery::update(uint32_t now) {
    if (gauge.valid() && now - lastRead < BatteryGauge::PERIOD_MS) return;
    // The pin sees 1.31 V at 4.2 V: the 6 dB range covers it, with finer steps
    if (!gauge.valid()) analogSetPinAttenuation(PIN_BATT_ADC, ADC_6db);
    lastRead = now;
    gauge.add(corrected(readMv()));
}

bool Battery::available() { return gauge.valid(); }
bool Battery::charging() { return gauge.charging(); }
int Battery::percent() { return gauge.percent(); }
int Battery::millivolts() { return gauge.millivolts(); }

bool Battery::calibrate(int actualMv) {
    int cal = 10000;
    if (actualMv) {
        uint32_t sum = 0;
        for (int i = 0; i < 8; i++) sum += readMv();
        const int raw = sum / 8;
        if (raw <= 0) return false;
        cal = (int)((int64_t)actualMv * 10000 / raw);
        if (cal < BATT_CAL_MIN || cal > BATT_CAL_MAX) return false;
    }
    Settings::get().battCal = (uint16_t)cal;
    Settings::changed(millis());
    gauge.reset();
    update(millis());
    return true;
}

void Battery::print() {
    const int raw = readMv();
    Serial.printf("[Batt] %d mV (now %d, uncorrected %d, correction x%.4f) ", millivolts(),
                  corrected(raw), raw, Settings::get().battCal / 10000.0f);
    if (charging()) Serial.println("charging");
    else Serial.printf("%d%%\n", percent());
}

#else

void Battery::update(uint32_t) {}
bool Battery::available() { return false; }
bool Battery::charging() { return false; }
int Battery::percent() { return -1; }
int Battery::millivolts() { return 0; }
bool Battery::calibrate(int) { return false; }
void Battery::print() { Serial.println("[Batt] This board can't measure its battery"); }

#endif
