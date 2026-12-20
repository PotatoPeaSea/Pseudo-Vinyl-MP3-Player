#pragma once
#include <stdint.h>
#include <stddef.h>

/**
 * Timer chime, mixed into the PCM stream while the music is turned down.
 *
 * A few decaying sine notes computed with integer arithmetic from one small
 * table. mix() allocates nothing and never blocks. The music's level moves in
 * ramps and the sum is clamped, so neither can click or wrap.
 *
 * No Arduino in here: tested on a PC (firmware/test/host).
 * Audio task only. Other tasks go through AudioMgr::chime().
 */
class Chime {
public:
    enum Kind : uint8_t {
        FOCUS_DONE,     // three falling notes
        BREAK_DONE,     // four rising notes
    };
    static const uint32_t RATE = 44100;

    Chime();

    /// level: loudness of one note, 0..32767
    void start(Kind kind, int level);

    /// true from start() until the last sample has been mixed
    bool active() const { return playing; }

    /// true: the music fades out completely and stays silent until stop(),
    /// for a pause that follows the chime. May be changed while it plays.
    void setFadeOut(bool on) { fadeOut = on; }

    /// true once the chime is over but the music is still held silent
    bool holding() const { return !playing && fadeOut && duck == 0; }

    /// Anything left for mix() to do?
    bool engaged() const { return playing || duck != FULL; }

    /// Back to the plain music level at once (call when no music is going out)
    void stop();

    /// Mix into interleaved 16-bit stereo at 44.1 kHz
    void mix(int16_t *lr, size_t frames);

private:
    static const int32_t FULL = 1 << 24;                  // duck: Q24
    static const int MAX_NOTES = 4;
    struct Note {
        uint32_t at;            // first frame
        uint32_t step, phase;   // fundamental; the overtone runs at twice this
        int32_t env, env2;      // Q16 levels, decaying
        uint32_t age;
    };
    int32_t sine(uint32_t phase) const;

    int16_t table[257];         // one sine cycle plus the wrap sample
    Note notes[MAX_NOTES];
    int noteCount = 0;
    uint32_t pos = 0, length = 0;
    int32_t duck = FULL;
    bool playing = false;
    bool fadeOut = false;
};
