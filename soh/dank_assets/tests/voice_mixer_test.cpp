// Host test for VoiceMixer.h (no game code), from soh/:
//   g++ -std=c++17 -I soh/Enhancements/MaskSalesman dank_assets/tests/voice_mixer_test.cpp -o /tmp/vmt && /tmp/vmt
#include "VoiceMixer.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
#include <vector>

static int sFailed = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            sFailed++;                                              \
        }                                                           \
    } while (0)

static std::vector<uint8_t> MakeWav(const std::vector<int16_t>& pcm, uint32_t rate) {
    std::vector<uint8_t> w(44 + pcm.size() * 2);
    auto u32 = [&](size_t o, uint32_t v) { std::memcpy(&w[o], &v, 4); };
    auto u16 = [&](size_t o, uint16_t v) { std::memcpy(&w[o], &v, 2); };
    std::memcpy(&w[0], "RIFF", 4);
    u32(4, (uint32_t)w.size() - 8);
    std::memcpy(&w[8], "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 1);
    u32(24, rate);
    u32(28, rate * 2);
    u16(32, 2);
    u16(34, 16);
    std::memcpy(&w[36], "data", 4);
    u32(40, (uint32_t)pcm.size() * 2);
    std::memcpy(&w[44], pcm.data(), pcm.size() * 2);
    return w;
}

static void TestParseWav() {
    auto w = MakeWav({ 100, -200, 300 }, 16000);
    VoiceClip c;
    CHECK(ParseWav(w.data(), w.size(), c));
    CHECK(c.rate == 16000);
    CHECK(c.pcm.size() == 3 && c.pcm[1] == -200);
    CHECK(!ParseWav(w.data(), 20, c)); // truncated
}

static void TestMixAddsToBothChannelsAndEnds() {
    VoiceClip c;
    c.rate = 44100;
    c.pcm = { 1000, 1000, 1000, 1000 };
    VoiceMixer m;
    m.Start(&c, 1.0f);
    std::vector<int16_t> buf(2 * 6, 10); // 6 stereo frames, already holding game audio
    m.Mix(buf.data(), 6, 44100);
    CHECK(buf[0] == 1010 && buf[1] == 1010); // added to the game's audio, both channels
    CHECK(buf[6] == 1010 && buf[7] == 1010);
    CHECK(buf[8] == 10 && buf[11] == 10); // clip over: untouched
    CHECK(!m.Playing());
}

static void TestResampleLength() {
    VoiceClip c;
    c.rate = 16000;
    c.pcm.assign(16000, 500); // one second
    VoiceMixer m;
    m.Start(&c, 1.0f);
    std::vector<int16_t> buf(2 * 44100, 0);
    m.Mix(buf.data(), 44000, 44100);
    CHECK(m.Playing()); // 44000 of 44100 frames: not done yet
    m.Mix(buf.data(), 200, 44100);
    CHECK(!m.Playing());
}

static void TestClampsAndVolume() {
    VoiceClip c;
    c.rate = 44100;
    c.pcm = { 30000, -30000, 1000 };
    VoiceMixer m;
    m.Start(&c, 0.5f);
    std::vector<int16_t> buf = { 30000, 30000, -30000, -30000, 0, 0 };
    m.Mix(buf.data(), 3, 44100);
    CHECK(buf[0] == 32767);  // clamped
    CHECK(buf[2] == -32768); // clamped
    CHECK(buf[4] == 500);    // half volume
}

// The committed clips (dank_assets/mm/out/audio) parse: 16 kHz mono, longer than 0.2 s.
static void TestRealClipsParse() {
    for (int i = 0; i <= 6; i++) {
        char path[128];
        std::snprintf(path, sizeof(path), "dank_assets/mm/out/audio/salesman_omvo0%d.wav", i);
        std::ifstream f(path, std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        VoiceClip c;
        CHECK(ParseWav(d.data(), d.size(), c));
        CHECK(c.rate == 16000 && c.pcm.size() > 3200);
    }
}

static void TestNoClipIsSilent() {
    VoiceMixer m;
    std::vector<int16_t> buf(4, 7);
    m.Mix(buf.data(), 2, 44100);
    CHECK(buf[0] == 7 && buf[3] == 7);
}

int main() {
    TestParseWav();
    TestMixAddsToBothChannelsAndEnds();
    TestResampleLength();
    TestClampsAndVolume();
    TestNoClipIsSilent();
    TestRealClipsParse();
    std::printf(sFailed ? "%d FAILED\n" : "all passed\n", sFailed);
    return sFailed ? 1 : 0;
}
