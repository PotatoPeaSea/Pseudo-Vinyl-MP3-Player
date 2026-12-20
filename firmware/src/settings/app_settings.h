#pragma once
#include <Arduino.h>

/**
 * User settings kept in NVS (namespace "ringui"). The paired speaker and the
 * volume have their own places in BtMgr and AudioMgr.
 *
 * changed() may be called on every detent; save() then writes once the values
 * have been left alone for SAVE_DELAY_MS, and only the ones that differ.
 * UI task only.
 */
struct AppSettings {
    uint8_t focusMin = 25;          // 5..60
    uint8_t shortMin = 5;           // 1..15
    uint8_t longMin = 15;           // 5..45
    uint8_t longEvery = 4;          // 2..6 focus sessions
    bool pauseInBreaks = false;     // false: music keeps playing
    bool chime = true;
    uint8_t playMode = 0;           // PlayMode
    String focusPlaylist;           // folder name, "" = none
};

namespace Settings {
    static const uint32_t SAVE_DELAY_MS = 3000;

    void load();
    AppSettings &get();

    /// Note a change; it is written later by service()
    void changed(uint32_t now);
    void service(uint32_t now);
}
