#pragma once
/* A pretend player: fake clock, card, speaker and screen around the real
 * UI, timer, library, settings and audio manager code. */
#include <Arduino.h>
#include <lvgl.h>
#include "input/input_manager.h"

namespace Host {
    /// Boot like setup() does. Also starts LVGL on a memory framebuffer.
    void boot();

    /// Advance the clock, running the audio and UI work of every 16 ms
    void run(uint32_t ms);

    /// Use a control, then let one UI tick pass
    void press(InputEvent e);
    void console(const char *word, const char *arg = "");

    void setClock(uint32_t ms);         // before boot()

    // Speaker
    extern bool linked, streaming;
    extern std::string target;
    extern std::vector<std::string> nearby;
    extern bool scanChanged;
    extern int setTargetCalls;

    // Battery
    extern bool hasBattery, charging;
    extern int batteryPercent, batteryMv;

    // Everything written to the speaker since cleared, 44.1 kHz stereo
    extern std::vector<int16_t> pcm;

    // Card
    extern std::vector<std::string> card;       // paths of the MP3s
    extern std::string artFile;                 // raw RGB565 cover for every song, "" = none
    extern int scans, artLoads;
    extern size_t songBytes;

    // Screen
    extern lv_color_t fb[240 * 240];
    extern uint32_t pixelsDrawn;                // since cleared
    void savePpm(const char *path);
    /// Redraw everything and compare: true if the partial updates had left
    /// the screen exactly right
    bool screenIsConsistent();
}
