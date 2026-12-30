#pragma once
#include <Arduino.h>
#include "../storage/sd_manager.h"

/**
 * Audio Manager — MP3 decode + Bluetooth A2DP output
 *
 * Decode: helix MP3 (arduino-audio-tools) — runs from internal SRAM,
 *         no PSRAM needed (ESP32-audioI2S 3.x required PSRAM).
 * Output: Bluetooth A2DP only, via the BtMgr ring buffer. (Wired I2S was
 *         removed — no heap headroom for it next to the BT stack.)
 */

enum class PlayMode : uint8_t {
    NORMAL = 0,
    SHUFFLE,
    REPEAT_ALL,
    REPEAT_ONE,
};

namespace AudioMgr {
    /// Initialize pipeline + restore output mode from NVS
    void init();

    /// Must be called frequently from the audio task to feed the decoder
    void loop();

    /// Point playback at the song library, at boot, before the tasks run. NOT
    /// copied — the vector must outlive playback (see storage/library.h).
    void setPlaylist(const SongList *songs);

    /// Playback controls
    void play(int index);       // Play song at index
    void pause();
    void resume();
    void stop();
    void next();                // Always moves on, also in Repeat One
    void prev();

    /// Play song `index` of `songs` and continue through that list. The same
    /// ownership rule as setPlaylist, and the list must never change while it
    /// may be playing (the Library's lists are fixed after boot). The audio
    /// task switches list and song in one step.
    void playFrom(const SongList *songs, int index);

    /// Play the timer chime (a Chime::Kind) over the turned-down music, or
    /// over silence if the music is paused. thenPause: fade the music out and
    /// leave it paused after the chime. Returns false if no speaker is taking
    /// audio; then nothing sounds and nothing is paused.
    bool chime(int kind, bool thenPause);

    /// Volume (0-21). setVolume does not write flash; call saveVolume once
    /// the knob has settled.
    void setVolume(int vol);
    void saveVolume();
    int  getVolume();

    /// Playback mode
    void setPlayMode(PlayMode mode);
    PlayMode getPlayMode();
    void cyclePlayMode();       // Normal -> Shuffle -> Repeat All -> Repeat One

    /// Diagnostic: toggle a generated 440Hz sine streamed straight to the
    /// BT ring buffer — bypasses SD + MP3 decode. Isolates whether stutter
    /// comes from the radio/sink (tone stutters too) or the SD/decode path
    /// (tone is clean). Stops any current playback when enabled.
    void toggleToneTest();

    /// Where the current song is, to carry on there after deep sleep. False
    /// if no song is open.
    struct Position {
        uint32_t fileByte;
        uint64_t pcmBytes;      // decoded so far, at rate and channels
        int rate, channels;
    };
    bool getPosition(Position &p);

    /// At boot instead of setPlaylist: open the song there, paused
    void restore(const SongList *songs, int index, const Position &p);

    /// Status queries
    bool isPlaying();
    bool isSounding();          // playing, chime or tone, and a speaker takes it
    bool isFileOpen();
    int  currentIndex();
    const SongInfo* currentSong();
    const SongList* currentList();      // the list currentIndex() belongs to
    uint32_t positionSec();     // Current position in seconds
    uint32_t durationSec();     // Estimated duration (exact for CBR)
}
