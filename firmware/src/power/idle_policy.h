#pragma once
#include <stdint.h>

/**
 * When to save power. Pure logic, tested on a PC (firmware/test/host); what
 * each stage does to the hardware is in power_manager.cpp.
 *
 *   Awake ──idle for blankMs──► Blank ──idle for offMs──► Off
 *     ▲──────any control, or busy──┘
 *
 * "Busy" is sound going out or a timer running. Times are millis() values and
 * may wrap.
 */
class IdlePolicy {
public:
    enum class Stage : uint8_t { Awake, Blank, Off };

    /// offMs 0 = never Off
    IdlePolicy(uint32_t blankMs, uint32_t offMs) : blankMs(blankMs), offMs(offMs) {}

    /// activityAt: when a control was last used
    Stage update(uint32_t now, uint32_t activityAt, bool busy) {
        if (activityAt != seen) {
            seen = activityAt;
            since = activityAt;
        }
        if (busy) since = now;
        const int32_t idle = (int32_t)(now - since);    // < 0: used after `now` was read
        if (idle < 0) return Stage::Awake;
        if (offMs && (uint32_t)idle >= offMs) return Stage::Off;
        return (uint32_t)idle >= blankMs ? Stage::Blank : Stage::Awake;
    }

    /// Behave as if idle for long enough for this stage (serial console)
    void force(Stage s, uint32_t now, uint32_t activityAt) {
        seen = activityAt;
        since = now - (s == Stage::Off ? offMs : s == Stage::Blank ? blankMs : 0);
    }

private:
    const uint32_t blankMs, offMs;
    uint32_t seen = 0;
    uint32_t since = 0;
};
