#pragma once
#include <Arduino.h>
#include "../ui/ring_nav.h"

/**
 * UI Manager — connects the Ring UI to the player
 *
 *   input queue ─► RingNav (ui/ring_nav.h): what each control does, timer
 *                     │ calls back into AudioMgr / BtMgr / Library / Settings
 *                     ▼
 *                  RingView (ui/ring_view.h) ─► Scene ─► LVGL
 *
 * Everything here runs on the UI task, inputs included: other tasks only put
 * events into Input's queue or use console() below. That leaves the navigation
 * and the timer with a single owner and nothing to lock.
 *
 * There is one LVGL object for the life of the program, so changing screens
 * allocates nothing and draws no blank frame in between. (The old UI deleted
 * each screen before building the next because widgets used internal RAM,
 * which Bluetooth needs. LVGL's heap is PSRAM now.)
 */
namespace UI {
    /// Build the view. After Display::init(), before the tasks start.
    void init();

    /// Library and settings are loaded: call once, before the tasks start
    void ready();

    /// One UI tick: inputs, timer, then whatever changed on screen
    void update();

    /// For power/power_manager.cpp. restoreTimer() comes after ready().
    typedef RingNav::Saved TimerState;
    bool timerRunning();
    TimerState saveTimer();
    void restoreTimer(const TimerState &t);

    /// Test commands from the serial console, run on the next update().
    /// False if the previous one has not been taken yet.
    bool console(const char *word, const char *arg);
}
