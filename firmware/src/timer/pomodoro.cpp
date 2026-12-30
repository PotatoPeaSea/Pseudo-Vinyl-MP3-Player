#include "pomodoro.h"

uint32_t Pomodoro::lengthMs(Phase p) const {
    const uint8_t m = p == Phase::Focus ? cfg.focusMin
                    : p == Phase::ShortBreak ? cfg.shortMin : cfg.longMin;
    return m * 60000UL;
}

// Milliseconds since the last call, times the test speed. A `now` slightly
// before the last one counts as no time, not as 49 days.
uint64_t Pomodoro::elapsed(uint32_t now) {
    const int32_t dt = (int32_t)(now - last);
    if (dt <= 0) return 0;
    last = now;
    return (uint64_t)dt * speed;
}

void Pomodoro::enter(Phase p) {
    ph = p;
    rem = total = lengthMs(p);
}

void Pomodoro::setConfig(const Config &c) {
    cfg = c;
    if (cfg.every == 0) cfg.every = 1;
    if (!isActive || isWaiting) enter(Phase::Focus);
}

void Pomodoro::start(uint32_t now) {
    isActive = true;
    done = 0;
    startFocus(now);
}

void Pomodoro::startFocus(uint32_t now) {
    if (!isActive) return;
    enter(Phase::Focus);
    isRunning = true;
    isWaiting = false;
    last = now;
}

void Pomodoro::togglePause(uint32_t now) {
    if (!isActive || isWaiting) return;
    if (isRunning) {
        // Count the time up to the push. If that reaches the end of the
        // phase, leave the last moment for tick() to report after resuming.
        const uint64_t dt = elapsed(now);
        rem = dt >= rem ? 1 : rem - (uint32_t)dt;
    }
    isRunning = !isRunning;
    last = now;
}

void Pomodoro::toBreak() {
    if (done < 255) done++;
    enter(done >= cfg.every ? Phase::LongBreak : Phase::ShortBreak);
    isRunning = true;
    isWaiting = false;
}

void Pomodoro::skip(uint32_t now) {
    if (!isActive) return;
    if (ph == Phase::Focus) {
        toBreak();
        last = now;
    } else {
        if (ph == Phase::LongBreak) done = 0;
        startFocus(now);
    }
}

void Pomodoro::restore(const Saved &s) {
    if (!s.active) return;
    ph = s.phase;
    isActive = true;
    isRunning = false;
    isWaiting = s.waiting;
    done = s.done;
    rem = s.rem;
    total = s.total;
}

void Pomodoro::end() {
    isActive = isRunning = isWaiting = false;
    done = 0;
    enter(Phase::Focus);
}

Pomodoro::Event Pomodoro::tick(uint32_t now) {
    if (!isActive || !isRunning) return Event::None;
    const uint64_t dt = elapsed(now);
    if (dt < rem) {
        rem -= (uint32_t)dt;
        return Event::None;
    }
    const uint64_t over = dt - rem;

    if (ph == Phase::Focus) {
        toBreak();
        rem = over >= rem ? 0 : rem - (uint32_t)over;
        return Event::FocusDone;
    }
    if (ph == Phase::LongBreak) done = 0;
    enter(Phase::Focus);
    isRunning = false;
    isWaiting = true;
    return Event::BreakDone;
}
