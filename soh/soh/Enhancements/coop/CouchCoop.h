#ifndef COUCH_COOP_H
#define COUCH_COOP_H

// Couch co-op: up to three extra Links on the same TV, each on its own controller.
//
// Extra players are real Player actors running the normal player code with their own controller
// input, the way Dark Link works (z_en_torch2.c). They live in the NPC actor category, so the
// player code treats them as "not the main player": no camera, HUD, dialogue, item buttons or
// shared hearts. Player 1 keeps all of that. Each extra Link has its own health, is pulled back to
// Player 1 when it falls behind, and comes back a few seconds after being knocked out.
//
// Settings (written by the Fire TV launcher):
//   gCoop.Enabled        0/1
//   gCoop.Players        2..4
//   gCoop.P<n>.Name      up to 8 characters, shown over that player's head (n = 1..4)
//   gCoop.P<n>.Tunic     0xRRGGBB tunic color (Player 1: Kokiri tunic only)
//   gCoop.P<n>.Hair      0xRRGGBB hair color

#include <z64.h>

#ifdef __cplusplus
extern "C" {
#endif

// Slot being spawned by Actor_Spawn(ACTOR_PLAYER), or -1. Checked in Actor_Spawn.
extern s32 gCouchCoopSpawningSlot;

// Called from Actor_Spawn for an ACTOR_PLAYER spawned by co-op, before its init runs.
void CouchCoop_PrepareSpawnedActor(PlayState* play, Actor* actor);

// True while co-op is on with at least two players.
u8 CouchCoop_IsActive(void);

// Controller input for the original game's debug features on ports 2-4. Returns an empty input
// while co-op is active, so extra players' buttons can't trigger frame advance, language switching
// or camera debug modes.
Input* CouchCoop_FilterDebugInput(Input* input);

// Per-player colors for Player_DrawImpl. `actor` is the draw data pointer (may be anything).
u8 CouchCoop_GetTunicColor(void* actor, s32 tunic, Color_RGB8* out);
u8 CouchCoop_GetHairColor(void* actor, Color_RGB8* out);

#ifdef __cplusplus
}

void CouchCoop_RegisterHooks();
#endif

#endif // COUCH_COOP_H
