#include "chime.h"
#include <math.h>

static const int32_t DUCKED = (1 << 24) / 5;                        // music under the chime: 20%
static const int32_t DOWN_STEP = (1 << 24) / (Chime::RATE * 12 / 100);   // full ramp in 120 ms
static const int32_t UP_STEP = (1 << 24) / (Chime::RATE * 6 / 10);       // 600 ms
static const uint32_t ATTACK = Chime::RATE * 4 / 1000;               // 4 ms, no click at the start
static const uint32_t TAIL = Chime::RATE * 60 / 1000;                // last 60 ms go to zero

Chime::Chime() {
    for (int i = 0; i < 257; i++) table[i] = (int16_t)lroundf(32767 * sinf(i * 6.2831853f / 256));
}

int32_t Chime::sine(uint32_t phase) const {
    const uint32_t i = phase >> 24;
    const int32_t f = (phase >> 9) & 0x7FFF;
    return table[i] + (((table[i + 1] - table[i]) * f) >> 15);
}

void Chime::start(Kind kind, int level) {
    static const float DOWN[] = {783.99f, 659.26f, 523.25f};             // G5 E5 C5
    static const float UP[] = {523.25f, 659.26f, 783.99f, 1046.50f};     // C5 E5 G5 C6
    const float *freq = kind == FOCUS_DONE ? DOWN : UP;
    noteCount = kind == FOCUS_DONE ? 3 : 4;
    const uint32_t gap = kind == FOCUS_DONE ? RATE * 32 / 100 : RATE * 22 / 100;
    for (int i = 0; i < noteCount; i++) {
        Note &n = notes[i];
        // The first note waits for the music to get out of the way
        n.at = RATE * 12 / 100 + i * gap;
        n.step = (uint32_t)(freq[i] * (4294967296.0f / RATE));
        n.phase = 0;
        n.env = level << 16 >> 1;       // Q15 of a 16-bit level
        n.env2 = n.env / 3;
        n.age = 0;
    }
    length = notes[noteCount - 1].at + RATE * 13 / 10;
    pos = 0;
    playing = true;
}

void Chime::stop() {
    playing = false;
    fadeOut = false;
    duck = FULL;
}

void Chime::mix(int16_t *lr, size_t frames) {
    for (size_t i = 0; i < frames; i++, lr += 2) {
        // Music level
        int32_t target;
        if (fadeOut) target = 0;
        else if (playing && pos + RATE / 2 < length) target = DUCKED;
        else target = FULL;
        if (duck > target) duck = duck - DOWN_STEP < target ? target : duck - DOWN_STEP;
        else if (duck < target) duck = duck + UP_STEP > target ? target : duck + UP_STEP;

        int32_t sum = 0;
        if (playing) {
            for (int k = 0; k < noteCount; k++) {
                Note &n = notes[k];
                if (pos < n.at) continue;
                int32_t a = n.env >> 15, b = n.env2 >> 15;
                if (n.age < ATTACK) {
                    a = a * (int32_t)n.age / (int32_t)ATTACK;
                    b = b * (int32_t)n.age / (int32_t)ATTACK;
                }
                sum += (a * sine(n.phase) + b * sine(n.phase * 2)) >> 15;
                n.phase += n.step;
                n.env -= n.env >> 14;       // time constant 0.37 s
                n.env2 -= n.env2 >> 13;     // the overtone dies twice as fast
                n.age++;
            }
            const uint32_t left = length - pos;
            if (left < TAIL) sum = sum * (int32_t)(left >> 2) / (int32_t)(TAIL >> 2);
            if (++pos >= length) playing = false;
        }

        const int32_t g = duck >> 9;        // Q15
        for (int c = 0; c < 2; c++) {
            int32_t v = ((lr[c] * g) >> 15) + sum;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            lr[c] = (int16_t)v;
        }
    }
}
