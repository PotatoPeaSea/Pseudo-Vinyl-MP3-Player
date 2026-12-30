#include "app_settings.h"
#include <Preferences.h>

static AppSettings cfg;
static AppSettings stored;      // what NVS holds
static Preferences prefs;
static bool dirty = false;
static uint32_t dirtySince = 0;

static uint8_t within(uint8_t v, uint8_t lo, uint8_t hi, uint8_t fallback) {
    return v >= lo && v <= hi ? v : fallback;
}

void Settings::load() {
    prefs.begin("ringui", false);
    const AppSettings d;
    cfg.focusMin = within(prefs.getUChar("focus", d.focusMin), 5, 60, d.focusMin);
    cfg.shortMin = within(prefs.getUChar("short", d.shortMin), 1, 15, d.shortMin);
    cfg.longMin = within(prefs.getUChar("long", d.longMin), 5, 45, d.longMin);
    cfg.longEvery = within(prefs.getUChar("every", d.longEvery), 2, 6, d.longEvery);
    cfg.pauseInBreaks = prefs.getBool("brkpause", d.pauseInBreaks);
    cfg.chime = prefs.getBool("chime", d.chime);
    cfg.playMode = within(prefs.getUChar("playmode", d.playMode), 0, 3, d.playMode);
    cfg.battCal = prefs.getUShort("battcal", d.battCal);
    if (cfg.battCal < BATT_CAL_MIN || cfg.battCal > BATT_CAL_MAX) cfg.battCal = d.battCal;
    // getString() logs an error for a key that was never stored
    cfg.focusPlaylist = prefs.isKey("focuspl") ? prefs.getString("focuspl", "") : String();
    stored = cfg;
}

AppSettings &Settings::get() {
    return cfg;
}

void Settings::changed(uint32_t now) {
    dirty = true;
    dirtySince = now;
}

void Settings::service(uint32_t now) {
    if (now - dirtySince >= SAVE_DELAY_MS) flush();
}

void Settings::flush() {
    if (!dirty) return;
    dirty = false;
    if (cfg.focusMin != stored.focusMin) prefs.putUChar("focus", cfg.focusMin);
    if (cfg.shortMin != stored.shortMin) prefs.putUChar("short", cfg.shortMin);
    if (cfg.longMin != stored.longMin) prefs.putUChar("long", cfg.longMin);
    if (cfg.longEvery != stored.longEvery) prefs.putUChar("every", cfg.longEvery);
    if (cfg.pauseInBreaks != stored.pauseInBreaks) prefs.putBool("brkpause", cfg.pauseInBreaks);
    if (cfg.chime != stored.chime) prefs.putBool("chime", cfg.chime);
    if (cfg.playMode != stored.playMode) prefs.putUChar("playmode", cfg.playMode);
    if (cfg.battCal != stored.battCal) prefs.putUShort("battcal", cfg.battCal);
    if (cfg.focusPlaylist != stored.focusPlaylist) prefs.putString("focuspl", cfg.focusPlaylist);
    stored = cfg;
}
