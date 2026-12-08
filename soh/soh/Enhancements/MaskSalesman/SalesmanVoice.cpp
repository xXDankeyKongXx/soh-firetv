#include "SalesmanVoice.h"
#include "VoiceMixer.h"

#include <libultraship/libultraship.h>
#include <mutex>
#include "soh/cvar_prefixes.h"

namespace {

// Which MM clip each line uses (dank_assets/mm/README.md: how they were told apart).
const char* kClipPaths[] = {
    "audio/dank_mod/salesman_omvo01.wav", // SALESMAN_VOICE_GREET
    "audio/dank_mod/salesman_omvo02.wav", // SALESMAN_VOICE_GOODBYE
};
constexpr int kClipCount = sizeof(kClipPaths) / sizeof(kClipPaths[0]);

std::mutex sMutex;
VoiceClip sClips[kClipCount];
bool sLoaded[kClipCount] = {};
VoiceMixer sMixer;

bool Load(int clip) {
    if (sLoaded[clip]) {
        return !sClips[clip].pcm.empty();
    }
    sLoaded[clip] = true;
    auto file = Ship::Context::GetInstance()->GetResourceManager()->GetArchiveManager()->LoadFile(kClipPaths[clip]);
    if (file == nullptr || file->Buffer == nullptr ||
        !ParseWav((const uint8_t*)file->Buffer->data(), file->Buffer->size(), sClips[clip])) {
        SPDLOG_ERROR("Salesman voice: can't read {}", kClipPaths[clip]);
        sClips[clip].pcm.clear();
        return false;
    }
    return true;
}

} // namespace

extern "C" void SalesmanVoice_Play(Actor* actor, SalesmanVoiceClip clip) {
    if (clip < 0 || clip >= kClipCount) {
        return;
    }
    float volume = CVarGetInteger(CVAR_SETTING("Volume.Master"), 100) / 100.0f *
                   CVarGetInteger(CVAR_SETTING("Volume.SFX"), 100) / 100.0f;
    std::lock_guard<std::mutex> lock(sMutex);
    if (Load(clip)) {
        sMixer.Start(&sClips[clip], volume);
    }
}

extern "C" void SalesmanVoice_Mix(s16* buf, u32 frames) {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sMixer.Playing()) {
        sMixer.Mix(buf, frames, (uint32_t)Ship::Context::GetInstance()->GetAudio()->GetAudioPlayer()->GetSampleRate());
    }
}
