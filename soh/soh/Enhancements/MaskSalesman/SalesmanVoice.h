#ifndef SALESMAN_VOICE_H
#define SALESMAN_VOICE_H

// The Happy Mask Salesman's voice from Majora's Mask (NA_SE_VO_OMVO00-06, dank.o2r audio/dank_mod/*.wav).
//
// Playback route: the clip is mixed straight into the game's audio output (OTRGlobals.cpp's audio thread, right
// after AudioMgr_CreateNextAudioBuffer) by VoiceMixer, so it plays over the field music without stopping it and
// needs no sequence or sound-font changes. It follows the SFX volume setting.

#include <z64.h>

typedef enum SalesmanVoiceClip {
    SALESMAN_VOICE_GREET,   // OMVO01: his quick laugh
    SALESMAN_VOICE_GOODBYE, // OMVO02: his slow parting laugh
} SalesmanVoiceClip;

#ifdef __cplusplus
extern "C" {
#endif

void SalesmanVoice_Play(Actor* actor, SalesmanVoiceClip clip);
// Audio thread: adds the playing clip into `frames` stereo frames of output.
void SalesmanVoice_Mix(s16* buf, u32 frames);

#ifdef __cplusplus
}
#endif

#endif
