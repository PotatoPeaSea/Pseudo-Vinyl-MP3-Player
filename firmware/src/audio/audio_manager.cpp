#include "audio_manager.h"
#include "../config.h"
#include "../bluetooth/bt_manager.h"
#include "chime.h"
#include <Preferences.h>
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"

// ── Output plumbing ─────────────────────────────────────────
//
//   SD File → StreamCopy → EncodedAudioStream(helix) → meter →
//     VolumeStream → BtMgr ring buffer (A2DP)

// Timer chime. Touched by the audio task only, see AudioMgr::chime().
static Chime chimeMix;

// Last step before the ring buffer. Normally hands the PCM straight on; while
// the chime sounds it goes through a small buffer to be mixed.
static size_t sendPcm(const uint8_t *data, size_t len) {
    if (!chimeMix.engaged()) return BtMgr::writeAudio(data, len);
    static int16_t block[256];
    size_t sent = 0;
    while (sent < len) {
        size_t n = len - sent < sizeof(block) ? len - sent : sizeof(block);
        memcpy(block, data + sent, n);
        chimeMix.mix(block, n / 4);
        // Dropped on timeout: report it as writeAudio() does, don't wait again
        if (BtMgr::writeAudio((const uint8_t *)block, n) == 0) break;
        sent += n;
    }
    return sent;
}

// Forwards PCM into the Bluetooth ring buffer, converted to what A2DP is
// fixed at here: 44.1kHz stereo. Unconverted, a 48kHz song played 8% slow.
class BtPrint : public Print {
public:
    size_t write(uint8_t c) override { return write(&c, 1); }
    size_t write(const uint8_t *data, size_t len) override {
        const int16_t *pcm = (const int16_t *)data;
        for (size_t i = 0; i < len / 2; i += 8) {   // sparse: cheap enough
            int a = abs((int)pcm[i]);
            if (a > peak) peak = a;
        }
        if (inRate == OUT_RATE && inCh == 2) return sendPcm(data, len);

        // Linear interpolation; pos is the Q16 position between the previous
        // input frame and this one, carried across calls.
        const uint32_t step = ((uint64_t)inRate << 16) / OUT_RATE;
        size_t frames = len / (2 * inCh);
        for (size_t i = 0; i < frames; i++) {
            int32_t l = pcm[i * inCh];
            int32_t r = (inCh == 2) ? pcm[i * inCh + 1] : l;
            while (pos < 65536) {
                int32_t f = pos >> 2;   // Q14 keeps the product inside 32 bits
                buf[n++] = prevL + (((l - prevL) * f) >> 14);
                buf[n++] = prevR + (((r - prevR) * f) >> 14);
                if (n == BUF_SAMPLES) flushBuf();
                pos += step;
            }
            pos -= 65536;
            prevL = l;
            prevR = r;
        }
        flushBuf();
        return len;
    }
    void setFormat(uint32_t rate, int channels) {
        inRate = rate;
        inCh = (channels == 1) ? 1 : 2;
        pos = 0;
        prevL = prevR = 0;
    }
    int peak = 0;   // loudest sample sent since the last level log (0-32767)

private:
    static constexpr uint32_t OUT_RATE = 44100;
    static constexpr size_t BUF_SAMPLES = 512;
    int16_t buf[BUF_SAMPLES];
    size_t n = 0;
    uint32_t inRate = OUT_RATE;
    int inCh = 2;
    uint32_t pos = 0;
    int32_t prevL = 0, prevR = 0;

    void flushBuf() {
        if (n) sendPcm((const uint8_t *)buf, n * 2);
        n = 0;
    }
};

// Counts decoded PCM bytes for the position/duration estimate
class MeterPrint : public Print {
public:
    Print *out = nullptr;
    volatile uint64_t bytes = 0;
    size_t write(uint8_t c) override { return write(&c, 1); }
    size_t write(const uint8_t *data, size_t len) override {
        if (!out) return len;
        size_t written = out->write(data, len);
        bytes += written;
        return written;
    }
};

// ── Static state ────────────────────────────────────────────
static BtPrint btOut;
static audio_tools::VolumeStream volumeOut;
static MeterPrint meter;
static audio_tools::MP3DecoderHelix helix;
static audio_tools::EncodedAudioStream decoder(&meter, &helix);
static audio_tools::StreamCopy copier;
static File curFile;
static size_t curFileSize = 0;
// Size of an ID3v2 tag at the front of curFile, 0 if none. Needed to correct
// the duration estimate in durationSec() — see the comment there.
static size_t id3TagSize = 0;

static Preferences audioPrefs;

// Not owned — points at one of the Library's lists, which never change after
// boot (no RAM copy). Set at boot, then only by the audio task.
static const SongList *playlist = nullptr;
// What the audio task last opened, for other tasks: one pointer, so they can
// never pair a list with an index from another one.
static const SongInfo *volatile nowSong = nullptr;
static volatile uint32_t trackSerial = 0;       // +1 per opened track
static volatile bool fileOpen = false;          // curFile belongs to the audio
static volatile size_t filePos = 0;             // task; these mirror it
static volatile int currentIdx = -1;
static volatile bool playing = false;

// Deferred commands: play()/stop() may be called from the input or UI task,
// but opening the file and (re)initializing the helix decoder is ~25KB of
// allocations with a deep call stack — too heavy for the 3KB input task and
// it must not race the decode loop. Public calls only record the request;
// AudioMgr::loop() (audio task) executes it.
static volatile int pendingPlayIdx = -1;
static volatile bool pendingStop = false;
static const SongList *volatile pendingList = nullptr;  // goes with pendingPlayIdx
static volatile int pendingSkip = 0;                    // next/prev presses, signed
static volatile bool pendingShuffle = false;            // shuffle order must be rebuilt
static volatile int pendingChime = -1;                  // Chime::Kind
static volatile bool chimePauses = false;               // pause once the chime is over
static portMUX_TYPE cmdMux = portMUX_INITIALIZER_UNLOCKED;  // guards the pending* set
static volatile bool toneTest = false;   // diagnostic sine replaces playback
static volatile PlayMode playMode = PlayMode::NORMAL;
static int volume = DEFAULT_VOLUME;

static audio_tools::AudioInfo lastInfo(44100, 2, 16);

static size_t playlistSize() {
    return playlist ? playlist->size() : 0;
}

// Shuffle order. uint16_t so MAX_SONGS can go past 255 (LVGL and the song
// list live in PSRAM). Song indexes everywhere else are int/size_t.
static_assert(MAX_SONGS <= 65535, "shuffleOrder is uint16_t");
static std::vector<uint16_t, PsramAllocator<uint16_t>> shuffleOrder;
static int shufflePos = 0;

static void buildShuffleOrder() {
    shuffleOrder.resize(playlistSize());
    for (size_t i = 0; i < shuffleOrder.size(); i++) shuffleOrder[i] = i;
    // Fisher-Yates shuffle
    for (int i = shuffleOrder.size() - 1; i > 0; i--) {
        int j = random(0, i + 1);
        std::swap(shuffleOrder[i], shuffleOrder[j]);
    }
    shufflePos = 0;
}

static int getNextIndex() {
    if (playlistSize() == 0) return -1;

    switch (playMode) {
        case PlayMode::REPEAT_ONE:
            return currentIdx;
        case PlayMode::SHUFFLE:
            shufflePos++;
            if (shufflePos >= (int)shuffleOrder.size() || shuffleOrder.size() != playlistSize()) {
                buildShuffleOrder();
            }
            return shuffleOrder[shufflePos];
        case PlayMode::REPEAT_ALL:
            return (currentIdx + 1) % playlistSize();
        case PlayMode::NORMAL:
        default:
            if (currentIdx + 1 < (int)playlistSize()) {
                return currentIdx + 1;
            }
            return -1;  // End of playlist
    }
}

static int getPrevIndex() {
    if (playlistSize() == 0) return -1;
    if (playMode == PlayMode::SHUFFLE && shuffleOrder.size() == playlistSize() &&
        shufflePos > 0 && shufflePos < (int)shuffleOrder.size()) {
        return shuffleOrder[--shufflePos];   // back along the order just heard
    }
    if (currentIdx <= 0) return playlistSize() - 1;
    return currentIdx - 1;
}

// The Next button always moves on, also where auto-advance would repeat the
// song (Repeat One) or stop (last song, Normal).
static int getManualNextIndex() {
    if (playlistSize() == 0) return -1;
    if (playMode == PlayMode::SHUFFLE) return getNextIndex();
    return (currentIdx + 1) % playlistSize();
}

// After a song was picked by hand: continue the shuffle from that song
static void alignShuffle(int index) {
    for (size_t i = 0; i < shuffleOrder.size(); i++) {
        if (shuffleOrder[i] == index) {
            std::swap(shuffleOrder[i], shuffleOrder[0]);
            break;
        }
    }
    shufflePos = 0;
}

// ── Pipeline helpers ────────────────────────────────────────

static void applyVolume() {
    // VolumeStream already applies an audio-taper curve; squaring the knob
    // position on top of it made the middle of the range almost inaudible
    volumeOut.setVolume((float)volume / MAX_VOLUME);
}

static void applyOutputRouting() {
    meter.out = &volumeOut;     // decoder → meter → volume; without this the
                                // meter swallows all PCM and playback is silent
    volumeOut.setOutput(btOut);
    BtMgr::start();
    Serial.println("[Audio] Output: Bluetooth A2DP");
}

// Decoder format (sample rate etc.) to everything after it. A2DP is fixed at
// 44.1kHz stereo; btOut converts anything else.
static void applyFormat(const audio_tools::AudioInfo &info) {
    lastInfo = info;
    volumeOut.setAudioInfo(info);
    btOut.setFormat(info.sample_rate, info.channels);
    Serial.printf("[Audio] Format: %d Hz, %d ch\n", (int)info.sample_rate, (int)info.channels);
}

static void closePipeline() {
    playing = false;
    fileOpen = false;
    if (curFile) curFile.close();
}

// ── Public API ──────────────────────────────────────────────

void AudioMgr::init() {
    audioPrefs.begin("audiocfg", false);
    volume = audioPrefs.getUChar("volume", DEFAULT_VOLUME);

    auto vcfg = volumeOut.defaultConfig();
    vcfg.copyFrom(lastInfo);
    volumeOut.begin(vcfg);
    applyVolume();

    applyOutputRouting();

    // Allocate the helix decoder (~25KB) ONCE, at boot, while the heap is
    // guaranteed large — and keep it forever. The ram-squeeze pass freed it
    // while idle, but hardware showed the re-allocation at play start racing
    // the Now Playing screen build and failing ("libhelix - allocation
    // failed"), which left a half-initialized decoder spinning the audio
    // task into the watchdog. Playing music is the core function; its RAM
    // is a permanent budget line, not a reclaimable one.
    decoder.begin();
    Serial.printf("[Audio] Pipeline initialized, helix resident (free=%u largest=%u)\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// Actually start a track — runs on the audio task only (see doPlay note on
// the pending* variables above)
static void doPlay(int index) {
    if (index < 0 || index >= (int)playlistSize()) return;

    closePipeline();
    currentIdx = index;
    const SongInfo &song = (*playlist)[currentIdx];
    nowSong = &song;
    filePos = 0;
    trackSerial = trackSerial + 1;

    curFile = Storage::fs().open(song.filepath, FILE_READ);
    if (!curFile) {
        Serial.printf("[Audio] FAILED to open: %s\n", song.filepath);
        return;
    }
    curFileSize = curFile.size();
    meter.bytes = 0;

    // Detect an ID3v2 tag at the front of the file so durationSec() can
    // exclude it from the bytes-consumed-vs-filesize ratio. Tags carrying
    // embedded album art (common on MP3s that haven't been stripped, even
    // though this project's own prescale_art tool writes a separate .art
    // file rather than touching the source MP3) can run tens to hundreds of
    // KB — big enough to systematically skew the ratio no matter how the
    // sampling/smoothing around it is tuned, which is why duration was
    // still wrong after fixing the update-cadence bug (docs/HANDOFF.md
    // item 3). ID3v2 header: "ID3" + 2 version bytes + 1 flags byte + 4
    // syncsafe size bytes (7 bits each, MSB always 0) = 10 bytes, covering
    // everything after the header up to (but not including) the audio
    // frames. A footer flag (flags bit 0x10) adds another 10-byte footer.
    id3TagSize = 0;
    uint8_t hdr[10];
    if (curFile.read(hdr, 10) == 10 && hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3') {
        uint32_t tagBody = ((uint32_t)(hdr[6] & 0x7f) << 21) | ((uint32_t)(hdr[7] & 0x7f) << 14) |
                            ((uint32_t)(hdr[8] & 0x7f) << 7)  |  (uint32_t)(hdr[9] & 0x7f);
        id3TagSize = 10 + tagBody + ((hdr[5] & 0x10) ? 10 : 0);
    }
    curFile.seek(0);   // rewind — the decode pipeline must see the tag too (it skips it internally)

    // Per-track begin() resets the helix parser. NOTE: on an active decoder
    // this is a free+realloc of the ~25KB buffers (CommonHelix::begin calls
    // end() first) — if the realloc loses the race for heap, abort cleanly.
    // Feeding a half-initialized decoder spins the audio task into the task
    // watchdog (seen on hardware).
    if (!decoder.begin()) {
        Serial.printf("[Audio] Decoder begin FAILED (free=%u largest=%u) — not playing\n",
                      ESP.getFreeHeap(), ESP.getMaxAllocHeap());
        closePipeline();
        return;
    }
    copier.begin(decoder, curFile);
    fileOpen = true;
    playing = true;
    Serial.printf("[Audio] Playing [%d]: %s (free=%u largest=%u)\n",
                  (int)currentIdx, Storage::songTitle(song).c_str(),
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// Diagnostic tone: 440Hz sine, 44.1kHz stereo int16, written directly to
// the BT ring buffer. No SD, no decoder, no LVGL involvement — if THIS
// stutters at the speaker, the fault is radio/sink-side. The blocking
// ring-buffer send paces generation to the consumer's real drain rate.
static void toneTick() {
    static float phase = 0.0f;
    static int16_t block[512 * 2];   // 512 frames, ~11.6ms of audio

    const float step = 2.0f * PI * 440.0f / 44100.0f;
    for (int i = 0; i < 512; i++) {
        int16_t s = (int16_t)(sinf(phase) * 8000.0f);
        block[i * 2]     = s;
        block[i * 2 + 1] = s;
        phase += step;
        if (phase > 2.0f * PI) phase -= 2.0f * PI;
    }
    BtMgr::writeAudio((const uint8_t *)block, sizeof(block));
}

// Timer chime, once per loop. With no speaker there is nothing to mix into, so
// it is dropped rather than played late when one connects.
static void chimeTick() {
    int kind = pendingChime;
    if (kind >= 0) {
        pendingChime = -1;
        // Follows the volume knob, but never below audible
        float v = (float)volume / MAX_VOLUME;
        if (BtMgr::isStreaming()) {
            chimeMix.start((Chime::Kind)kind, (int)(32767 * (0.03f + 0.27f * v * v)));
        } else {                        // the speaker went away since chime() said yes
            if (chimePauses) playing = false;
            chimePauses = false;
        }
    }
    if (!chimeMix.engaged()) return;

    chimeMix.setFadeOut(chimePauses);
    bool cut = !BtMgr::isStreaming();
    if (cut || (!chimeMix.active() && (chimeMix.holding() || !playing))) {
        if (chimePauses) playing = false;
        chimePauses = false;
        chimeMix.stop();
        return;
    }
    if (!playing) {
        // Music paused: the chime goes out over silence. The ring buffer paces
        // this loop the same way it paces decoding.
        static int16_t silence[2 * 256];
        memset(silence, 0, sizeof(silence));
        sendPcm((const uint8_t *)silence, sizeof(silence));
    }
}

// Next/Prev presses since the last loop
static void applySkip(int skip) {
    int idx = -1;
    if (skip < 0 && AudioMgr::positionSec() > 3 && currentIdx >= 0) {
        idx = currentIdx;       // well into the song: Prev restarts it first
        skip++;
    }
    for (; skip > 0; skip--) { idx = getManualNextIndex(); currentIdx = idx; }
    for (; skip < 0; skip++) { idx = getPrevIndex(); currentIdx = idx; }
    if (idx >= 0) doPlay(idx);
}

void AudioMgr::loop() {
    // Execute deferred commands from other tasks
    if (pendingStop) {
        pendingStop = false;
        pendingPlayIdx = -1;
        closePipeline();
        currentIdx = -1;
        nowSong = nullptr;
        Serial.println("[Audio] Stopped");
    }
    if (pendingShuffle) {
        pendingShuffle = false;
        if (playMode == PlayMode::SHUFFLE) {
            buildShuffleOrder();
            alignShuffle(currentIdx);
        }
    }

    // Diagnostic tone overrides normal playback (after stop handling, so
    // toggling the tone on properly closes any current file first)
    if (toneTest) {
        if (BtMgr::isStreaming()) toneTick();
        else vTaskDelay(pdMS_TO_TICKS(50));
        return;
    }
    portENTER_CRITICAL(&cmdMux);
    int req = pendingPlayIdx;
    const SongList *list = pendingList;
    int skip = pendingSkip;
    pendingPlayIdx = -1;
    pendingList = nullptr;
    pendingSkip = 0;
    portEXIT_CRITICAL(&cmdMux);
    if (req >= 0) {
        if (list && list != playlist) {
            closePipeline();
            playlist = list;
            if (playMode == PlayMode::SHUFFLE) buildShuffleOrder();
        }
        if (playMode == PlayMode::SHUFFLE) alignShuffle(req);
        doPlay(req);
    }
    if (skip) applySkip(skip);

    chimeTick();
    static uint32_t heldSince = 0;   // see the hold below; 0 = not held
    if (!playing) {
        heldSince = 0;
        return;
    }

    // Hold playback until the BT media stream is running, not just connected.
    // The library starts media on a 10s heartbeat after connecting; writing
    // before that fills the ring buffer, and the ~4s stall watchdog in
    // BtMgr::writeAudio() then drops the speaker before audio ever starts.
    // If the speaker suspends the stream but stays connected, the library
    // never restarts it, and that watchdog can't fire while nothing is
    // written, so reconnect after a hold longer than any normal media start.
    if (!BtMgr::isStreaming()) {
        if (!BtMgr::isConnected()) heldSince = 0;
        else if (heldSince == 0) heldSince = millis() | 1;
        else if (millis() - heldSince > STREAM_HOLD_MAX_MS) {
            heldSince = 0;
            BtMgr::restartLink();
        }
        vTaskDelay(pdMS_TO_TICKS(50));
        return;
    }
    heldSince = 0;

    audio_tools::AudioInfo info = helix.audioInfo();
    if (info.sample_rate != 0 && info != lastInfo) applyFormat(info);

    size_t copied = copier.copy();
    filePos = curFile.position();

    static uint32_t lastLevelLog = 0;
    if (millis() - lastLevelLog > 5000) {
        lastLevelLog = millis();
        Serial.printf("[Audio] level: peak %d/32767, volume %d/%d, %us\n",
                      btOut.peak, volume, MAX_VOLUME, (unsigned)positionSec());
        btOut.peak = 0;
    }
    if (copied == 0 && curFile && curFile.available() == 0) {
        // Track finished — auto-advance (already on the audio task,
        // so start the next track directly)
        int nextIdx = getNextIndex();
        if (nextIdx >= 0) {
            doPlay(nextIdx);
        } else {
            closePipeline();
            currentIdx = -1;
            nowSong = nullptr;
            Serial.println("[Audio] Playlist finished");
        }
    }
}

void AudioMgr::setPlaylist(const SongList *songs) {
    playlist = songs;
    currentIdx = -1;
    playing = false;
    if (playMode == PlayMode::SHUFFLE) {
        buildShuffleOrder();
    }
    Serial.printf("[Audio] Playlist loaded (%d songs)\n", (int)playlistSize());
}

// play/next/prev only record the request; the audio task executes it in loop()
void AudioMgr::play(int index) {
    playFrom(nullptr, index);
}

void AudioMgr::playFrom(const SongList *list, int index) {
    if (index < 0) return;
    chimePauses = false;
    portENTER_CRITICAL(&cmdMux);
    if (list) pendingList = list;
    pendingPlayIdx = index;
    pendingSkip = 0;
    portEXIT_CRITICAL(&cmdMux);
}

static void requestSkip(int dir) {
    chimePauses = false;
    portENTER_CRITICAL(&cmdMux);
    pendingSkip = pendingSkip + dir;
    portEXIT_CRITICAL(&cmdMux);
}

bool AudioMgr::chime(int kind, bool thenPause) {
    if (!BtMgr::isStreaming() || toneTest) return false;
    chimePauses = thenPause && playing;
    pendingChime = kind;
    return true;
}

void AudioMgr::pause() {
    chimePauses = false;
    playing = false;
    Serial.println("[Audio] Paused");
}

void AudioMgr::resume() {
    chimePauses = false;
    if (fileOpen) {
        playing = true;
        Serial.println("[Audio] Resumed");
    } else if (currentIdx >= 0) {
        play(currentIdx);       // it never opened, or was closed: try again
    }
}

void AudioMgr::stop() {
    pendingStop = true;   // executed by the audio task in loop()
}

void AudioMgr::toggleToneTest() {
    if (!toneTest) {
        pendingStop = true;   // silence normal playback first
        toneTest = true;
        Serial.println("[Audio] TONE TEST ON — 440Hz sine, SD+decoder bypassed");
    } else {
        toneTest = false;
        Serial.println("[Audio] Tone test off");
    }
}

void AudioMgr::next() {
    requestSkip(1);
}

void AudioMgr::prev() {
    requestSkip(-1);
}

void AudioMgr::setVolume(int vol) {
    volume = constrain(vol, 0, MAX_VOLUME);
    applyVolume();
}

void AudioMgr::saveVolume() {
    if (audioPrefs.getUChar("volume", DEFAULT_VOLUME) != volume) audioPrefs.putUChar("volume", volume);
}

int AudioMgr::getVolume() {
    return volume;
}

void AudioMgr::setPlayMode(PlayMode mode) {
    playMode = mode;
    pendingShuffle = true;      // the order belongs to the audio task
    Serial.printf("[Audio] Play mode: %d\n", (int)mode);
}

PlayMode AudioMgr::getPlayMode() {
    return playMode;
}

void AudioMgr::cyclePlayMode() {
    int m = ((int)playMode + 1) % 4;
    setPlayMode((PlayMode)m);
}

bool AudioMgr::getPosition(Position &p) {
    if (!fileOpen) return false;
    p.fileByte = filePos;
    p.pcmBytes = meter.bytes;
    p.rate = lastInfo.sample_rate;
    p.channels = lastInfo.channels;
    return true;
}

void AudioMgr::restore(const SongList *songs, int index, const Position &p) {
    setPlaylist(songs);
    doPlay(index);
    if (!fileOpen) return;
    playing = false;
    // Lands inside an MP3 frame; the decoder looks for the next one
    if (p.fileByte >= curFileSize || !curFile.seek(p.fileByte)) return;
    filePos = p.fileByte;
    meter.bytes = p.pcmBytes;
    if (p.rate > 0 && p.channels > 0) applyFormat(audio_tools::AudioInfo(p.rate, p.channels, 16));
}

bool AudioMgr::isSounding() {
    return (playing || toneTest || chimeMix.engaged()) && BtMgr::isStreaming();
}

bool AudioMgr::isFileOpen() {
    return fileOpen;
}

bool AudioMgr::isPlaying() {
    return playing;
}

int AudioMgr::currentIndex() {
    return currentIdx;
}

const SongInfo* AudioMgr::currentSong() {
    return nowSong;
}

const SongList* AudioMgr::currentList() {
    return playlist;
}

uint32_t AudioMgr::positionSec() {
    uint32_t byteRate = lastInfo.sample_rate * lastInfo.channels * 2;
    if (byteRate == 0) return 0;
    return meter.bytes / byteRate;
}

// How often durationSec() takes a fresh sample, vs. every UI frame (60Hz).
// The ID3-corrected ratio below is accurate per-sample now, so this isn't
// about hiding noise — it's just that nothing benefits from recomputing
// faster than the file actually accumulates new data worth averaging over,
// and re-sampling too often is what caused the visible flicker in earlier
// attempts (docs/HANDOFF.md item 3).
#define DURATION_RESAMPLE_MS 5000

// Duration estimate: (decoded seconds so far) * audioBytesTotal / (compressed
// audio bytes consumed so far) — no ID3 TLEN / Xing frame-count parsing, so
// this can't be exact from a single read; it's an extrapolation that keeps
// re-sampling at DURATION_RESAMPLE_MS, refining slightly as more of the file
// is read (matters most for genuinely variable-bitrate files). Only called
// from the UI task (main.cpp's uiTask), so the static state needs no
// cross-task protection.
//
// "Audio bytes" deliberately excludes the ID3v2 tag (id3TagSize, measured
// in doPlay()): curFile.position() counts every byte physically read from
// the file, including the tag, but positionSec() only counts decoded audio
// — helix silently skips the tag via its frame sync without reporting how
// much it skipped. A tag with embedded album art can be tens to hundreds of
// KB, which inflates "bytes consumed" relative to actual decoded audio and
// systematically skews the ratio toward too-short — this was the actual
// cause of a wrong (not just unstable) duration, found after fixing the
// update-cadence bug still left the number wrong (docs/HANDOFF.md item 3).
uint32_t AudioMgr::durationSec() {
    static uint32_t lastSerial = 0;
    static uint32_t lastEstimate = 0;
    static uint32_t lastSampleMs = 0;

    if (!fileOpen || curFileSize == 0) {
        lastSerial = 0;   // force a fresh reset whenever a track next starts
        return 0;
    }
    if (trackSerial != lastSerial) {
        lastSerial = trackSerial;
        lastEstimate = 0;
        lastSampleMs = 0;   // new track — resample immediately
    }

    uint32_t now = millis();
    if (lastEstimate > 0 && now - lastSampleMs < DURATION_RESAMPLE_MS) {
        return lastEstimate;   // too soon — hold the last sample
    }

    size_t consumed = filePos;
    uint32_t posSec = positionSec();
    if (consumed <= id3TagSize) return lastEstimate;   // still inside the tag — no real audio consumed yet
    size_t audioConsumed = consumed - id3TagSize;
    size_t audioTotal = (curFileSize > id3TagSize) ? (curFileSize - id3TagSize) : curFileSize;

    // Wait for a reasonably large sample of actual AUDIO bytes before the
    // first estimate — early samples off a tiny fraction of the file are
    // the least reliable.
    if (audioConsumed < 65536 || posSec < 2) {
        return lastEstimate;   // not ready yet — UI shows "0:00 / 0:00" briefly at track start
    }

    lastSampleMs = now;
    lastEstimate = (uint32_t)((float)posSec * audioTotal / audioConsumed);
    return lastEstimate;
}
