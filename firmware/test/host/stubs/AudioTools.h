#pragma once
/* Stand-ins for arduino-audio-tools with the same names and the same order of
 * calls, so the real audio_manager.cpp runs on a PC. The "decoder" produces a
 * steady test signal instead of reading MP3: 1152 frames for every 418 bytes
 * taken from the file, as a 128 kbit/s MP3 would. */
#include <Arduino.h>
#include <FS.h>

/* What the pretend MP3s contain, set by the tests */
struct FakeSignal {
    int rate = 44100;
    int channels = 2;
    int level = 12000;      /* constant sample value: level changes are easy to see */
};
extern FakeSignal fakeSignal;

namespace audio_tools {

struct AudioInfo {
    AudioInfo() {}
    AudioInfo(int r, int c, int b) : sample_rate(r), channels(c), bits_per_sample(b) {}
    int sample_rate = 0, channels = 0, bits_per_sample = 16;
    bool operator!=(const AudioInfo &o) const {
        return sample_rate != o.sample_rate || channels != o.channels || bits_per_sample != o.bits_per_sample;
    }
};

struct VolumeConfig {
    void copyFrom(const AudioInfo &) {}
};

class VolumeStream : public Print {
public:
    VolumeConfig defaultConfig() { return VolumeConfig(); }
    void begin(VolumeConfig) {}
    void setVolume(float v) { vol = v; }
    void setOutput(Print &p) { out = &p; }
    void setAudioInfo(AudioInfo) {}
    size_t write(uint8_t) override { return 1; }
    size_t write(const uint8_t *d, size_t n) override {
        std::vector<int16_t> b((const int16_t *)d, (const int16_t *)(d + n));
        for (auto &x : b) x = (int16_t)(x * vol);
        return out->write((const uint8_t *)b.data(), n);
    }

private:
    Print *out = nullptr;
    float vol = 1;
};

class MP3DecoderHelix {
public:
    AudioInfo audioInfo() { return AudioInfo(fakeSignal.rate, fakeSignal.channels, 16); }
};

class EncodedAudioStream {
public:
    EncodedAudioStream(Print *o, MP3DecoderHelix *) : out(o) {}
    bool begin() { return true; }
    Print *out;
};

class StreamCopy {
public:
    void begin(EncodedAudioStream &d, File &f) { dec = &d; file = &f; }
    size_t copy() {
        uint8_t skip[418];
        size_t n = file->read(skip, sizeof(skip));
        if (n == 0) return 0;
        std::vector<int16_t> pcm(1152 * fakeSignal.channels, (int16_t)fakeSignal.level);
        dec->out->write((const uint8_t *)pcm.data(), pcm.size() * 2);
        return n;
    }

private:
    EncodedAudioStream *dec = nullptr;
    File *file = nullptr;
};

}  // namespace audio_tools
