#ifndef COUCH_COOP_H
#define COUCH_COOP_H

// Couch co-op: a second Link on the same TV, on its own controller.
//
// Player 2 is a real Player actor running the normal player code with their own controller
// input, the way Dark Link works (z_en_torch2.c). It lives in the NPC actor category, so the
// player code treats it as "not the main player": no camera, HUD, dialogue or shared hearts.
// Player 1 keeps all of that. Player 2's Link has its own health and its own C/D-pad items (set
// from its own item menu on Start), is pulled back to Player 1 when it falls behind, and comes
// back a few seconds after being knocked out. Ammo and the item bag are shared.
//
// Settings (written by the Fire TV launcher):
//   gCoop.Enabled        0/1
//   gCoop.P<n>.Name      up to 8 characters, shown over that player's head (n = 1..2)
//   gCoop.P<n>.Tunic     0xRRGGBB tunic color (Player 1: Kokiri tunic only)
//   gCoop.P<n>.Hair      0xRRGGBB hair color
//   gCoop.P2.Items       Player 2's C-left,C-down,C-right,D-up,D-down,D-left,D-right items

#include <z64.h>

#ifdef __cplusplus
extern "C" {
#endif

// Slot being spawned by Actor_Spawn(ACTOR_PLAYER), or -1. Checked in Actor_Spawn.
extern s32 gCouchCoopSpawningSlot;

// Called from Actor_Spawn for an ACTOR_PLAYER spawned by co-op, before its init runs.
void CouchCoop_PrepareSpawnedActor(PlayState* play, Actor* actor);

// True while co-op is on.
u8 CouchCoop_IsActive(void);

// Controller input for the original game's debug features on the other controller ports. Returns an empty input
// while co-op is active, so extra players' buttons can't trigger frame advance, language switching
// or camera debug modes.
Input* CouchCoop_FilterDebugInput(Input* input);

// Per-player colors for Player_DrawImpl. `actor` is the draw data pointer (may be anything).
u8 CouchCoop_GetTunicColor(void* actor, s32 tunic, Color_RGB8* out);
u8 CouchCoop_GetHairColor(void* actor, Color_RGB8* out);

// ---- Split screen (2 players): Player 1 on the left half, Player 2 on the right -----------------

// Which view the world is being drawn for this frame: 0 = the normal single view,
// 1 = Player 2's half (drawn first), 2 = Player 1's half (drawn after Player 2's).
extern u8 gCouchCoopViewPass;

// Called at the start of Play_Draw. Decides whether this frame is split and sets play->view's
// viewport to the left half (or back to full screen). Returns 1 if split.
u8 CouchCoop_BeginFrame(PlayState* play);

// Turns `view` (a copy of Player 1's view) into Player 2's: updates Player 2's camera and sets the
// eye/look-at and the right-half viewport.
void CouchCoop_SetupSecondView(PlayState* play, View* view);

// World-space extras drawn in Player 2's half (name tags).
void CouchCoop_DrawSecondViewExtras(void);

// Around Interface_Draw: hide the stock per-player HUD while split, then draw each half's HUD.
void CouchCoop_BeginStockHud(PlayState* play);
void CouchCoop_EndStockHud(PlayState* play);

// Camera_GetInputDirYaw override: while Player 2 updates in split screen, their stick is relative
// to their own camera. Returns 1 and sets *yaw when overriding.
u8 CouchCoop_GetInputYawOverride(s16* yaw);

// ---- Carrying each other --------------------------------------------------------------------
// Called at the start of Player 1's Player_Update. Returns 1 while Player 1 is being carried by
// another player or is flying after being thrown; the rest of the update is skipped.
u8 CouchCoop_UpdateCarried(PlayState* play, Player* player);

// ---- Downed and reviving ---------------------------------------------------------------------
// At Player 1's death check (health 0): returns 1 when another player is still standing, so
// Player 1 goes down (revivable) instead of dying. While down, CouchCoop_UpdateCarried returns 1.
u8 CouchCoop_Player1Falls(PlayState* play, Player* player);
// Player 1's controller input before the player code: A is kept for reviving when in range.
void CouchCoop_FilterPlayer1Input(PlayState* play, Input* input);

// ---- Character skins ------------------------------------------------------------------------
// Young Link as Saria, Mido or Malon. In Player_Draw, for a Link with a skin: BeginSkin, Link's own
// draw (SkelAnime_DrawFlexLimbLod calls CouchCoop_SkinLimb for each limb, which records the joint
// and hides Link's body pieces but not his hands or sheath), then EndSkin draws the character's
// pieces on those joints.
u8 CouchCoop_HasSkin(PlayState* play, Player* player);
void CouchCoop_BeginSkin(PlayState* play, Player* player);
void CouchCoop_SkinLimb(s32 limbIndex, Gfx** dList);
void CouchCoop_EndSkin(PlayState* play, Player* player);
// Play-as models (MM Link, Donald Duck): while one is drawn, Link's own display list (a path or a loaded one) ->
// the model's piece, unchanged otherwise; and the model's eyes and mouth in segments 8 and 9.
Gfx* CouchCoop_SkinDL(Gfx* dList);
void CouchCoop_SkinFace(PlayState* play, s32 eyeIndex, s32 mouthIndex);
// Called with each limb's joint position before it's drawn: a play-as model's own skeleton.
void CouchCoop_SkinJoint(s32 limbIndex, Vec3f* pos);

// ---- Per-player items ------------------------------------------------------------------------
// While an extra Link updates, its own C-button and D-pad items are swapped into
// gSaveContext.equips so the normal item code runs for it.

// True while an extra Link's items are swapped in: the player code handles its item buttons and
// treats the D-pad as item buttons.
u8 CouchCoop_ItemsSwappedIn(void);

// Things an extra Link spawns (arrows, bombs, hookshot, boomerang...) are "owned" by it: while
// they init, update and draw, GET_PLAYER returns that Link, so they fly from, return to and pull
// the right player. Begin returns the value to hand to End (NULL when the actor isn't owned).
Actor* CouchCoop_OnActorSpawned(PlayState* play, Actor* actor);
Actor* CouchCoop_BeginOwnedActor(PlayState* play, Actor* actor);
void CouchCoop_EndOwnedActor(PlayState* play, Actor* saved);
void CouchCoop_OnActorDestroyed(Actor* actor);

#ifdef __cplusplus
}

void CouchCoop_RegisterHooks();
#endif

#endif // COUCH_COOP_H
