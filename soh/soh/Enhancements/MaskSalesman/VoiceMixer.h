#ifndef VOICE_MIXER_H
#define VOICE_MIXER_H

// A one-voice mixer for the Happy Mask Salesman's Majora's Mask voice clips: added on top of the game's own audio
// output (so the music keeps playing), resampled to the output rate. Header-only so a host test can use it
// (soh/dank_assets/tests/voice_mixer_test.cpp).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct VoiceClip {
    uint32_t rate = 0;
    std::vector<int16_t> pcm; // mono
};

// 16-bit mono PCM .wav -> clip. False for anything else.
inline bool ParseWav(const uint8_t* d, size_t n, VoiceClip& out) {
    auto u32 = [&](size_t o) {
        uint32_t v;
        std::memcpy(&v, d + o, 4);
        return v;
    };
    auto u16 = [&](size_t o) {
        uint16_t v;
        std::memcpy(&v, d + o, 2);
        return v;
    };
    if (n < 12 || std::memcmp(d, "RIFF", 4) != 0 || std::memcmp(d + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool fmtOk = false;
    for (size_t o = 12; o + 8 <= n;) {
        uint32_t size = u32(o + 4);
        if (o + 8 + size > n) {
            return false;
        }
        if (std::memcmp(d + o, "fmt ", 4) == 0 && size >= 16) {
            fmtOk = u16(o + 8) == 1 && u16(o + 10) == 1 && u16(o + 22) == 16;
            out.rate = u32(o + 12);
        } else if (std::memcmp(d + o, "data", 4) == 0) {
            if (!fmtOk || out.rate == 0) {
                return false;
            }
            out.pcm.resize(size / 2);
            std::memcpy(out.pcm.data(), d + o + 8, out.pcm.size() * 2);
            return true;
        }
        o += 8 + size + (size & 1);
    }
    return false;
}

class VoiceMixer {
  public:
    void Start(const VoiceClip* clip, float volume) {
        mClip = clip;
        mPos = 0.0;
        mVolume = volume;
    }
    void Stop() {
        mClip = nullptr;
    }
    bool Playing() const {
        return mClip != nullptr;
    }
    // Adds the clip into `frames` interleaved stereo frames at `outRate`.
    void Mix(int16_t* buf, uint32_t frames, uint32_t outRate) {
        if (mClip == nullptr || outRate == 0) {
            return;
        }
        const double step = (double)mClip->rate / outRate;
        const size_t len = mClip->pcm.size();
        for (uint32_t i = 0; i < frames; i++) {
            size_t i0 = (size_t)mPos;
            if (i0 >= len) {
                mClip = nullptr;
                return;
            }
            double t = mPos - i0;
            int s1 = (i0 + 1 < len) ? mClip->pcm[i0 + 1] : mClip->pcm[i0];
            int s = (int)((mClip->pcm[i0] + (s1 - mClip->pcm[i0]) * t) * mVolume);
            for (int ch = 0; ch < 2; ch++) {
                int v = buf[i * 2 + ch] + s;
                buf[i * 2 + ch] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            }
            mPos += step;
        }
        if ((size_t)mPos >= len) {
            mClip = nullptr;
        }
    }

  private:
    const VoiceClip* mClip = nullptr;
    double mPos = 0.0;
    float mVolume = 1.0f;
};

#endif
