#pragma once
#include <stdint.h>

/**
 * Pomodoro timer: focus / short break / long break.
 *
 * No Arduino, LVGL or audio in here: the caller passes millis() in, so the
 * logic runs and is tested on a PC (firmware/test/host). It knows nothing of
 * screens either; leaving the timer screen does not touch it.
 *
 * Time is kept by subtracting the milliseconds since the previous call, in
 * unsigned arithmetic. That is right across millis() wrapping at 49.7 days and
 * across any stall of the caller (up to 24 days); time past the end of a phase
 * counts towards the next one.
 *
 *   focus ends  -> the break starts by itself (long after `every` sessions)
 *   break ends  -> waits for startFocus(), so nothing is counted unattended
 *
 * Not thread-safe: call from one task.
 */
class Pomodoro {
public:
    enum class Phase : uint8_t { Focus, ShortBreak, LongBreak };
    enum class Event : uint8_t { None, FocusDone, BreakDone };

    struct Config {
        uint8_t focusMin = 25;
        uint8_t shortMin = 5;
        uint8_t longMin = 15;
        uint8_t every = 4;      // long break after this many focus sessions
    };

    /// Lengths apply from the next phase on; a focus still waiting for its
    /// start takes the new length at once.
    void setConfig(const Config &c);
    const Config &config() const { return cfg; }

    /// New run, beginning with focus session 1
    void start(uint32_t now);
    /// Begin the next focus session of this run (after a break)
    void startFocus(uint32_t now);
    void togglePause(uint32_t now);
    /// Focus: counts it as done, goes to the break. Break: starts focus.
    /// Reports no event: the user is looking.
    void skip(uint32_t now);
    void end();

    /// Across a restart. A clock that was running comes back paused.
    struct Saved {
        Phase phase;
        bool active, waiting;
        uint8_t done;
        uint32_t rem, total;
    };
    Saved save() const { return {ph, isActive, isWaiting, done, rem, total}; }
    void restore(const Saved &s);

    /// Call often. Returns at most one event per call.
    Event tick(uint32_t now);

    bool active() const { return isActive; }    // a run exists
    bool running() const { return isRunning; }  // the clock is going down
    bool waiting() const { return isWaiting; }  // break over, focus not started
    Phase phase() const { return ph; }
    uint8_t sessionsDone() const { return done; }
    uint32_t remainingMs() const { return rem; }
    uint32_t totalMs() const { return total; }
    /// Whole seconds for display, rounded up: 0 only when the phase is over
    uint32_t remainingSec() const { return (rem + 999) / 1000; }

    // Testing on hardware
    void setSpeed(uint16_t s) { speed = s ? s : 1; }
    void finishPhase() { if (isActive && isRunning) rem = 0; }

private:
    uint32_t lengthMs(Phase p) const;
    uint64_t elapsed(uint32_t now);
    void enter(Phase p);
    void toBreak();

    Config cfg;
    Phase ph = Phase::Focus;
    bool isActive = false, isRunning = false, isWaiting = false;
    uint8_t done = 0;
    uint16_t speed = 1;
    uint32_t last = 0;
    uint32_t rem = 25 * 60000UL, total = 25 * 60000UL;
};
