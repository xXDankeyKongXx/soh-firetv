#include "CouchCoop.h"

#include <algorithm>
#include <string>
#include <vector>
#include <libultraship/bridge.h>
#include <libultraship/libultraship.h>
#include <SDL2/SDL.h>
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/nametag.h"
#include "soh/Enhancements/cosmetics/CosmeticsEditor.h"
#include "soh/ResourceManagerHelpers.h"

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "soh/cvar_prefixes.h"
#include "objects/object_link_boy/object_link_boy.h"
#include "objects/object_link_child/object_link_child.h"
extern PlayState* gPlayState;
void Player_UseItem(PlayState* play, Player* player, s32 item);
void Player_Draw(Actor* actor, PlayState* play);
}

#define COOP_MAX_PLAYERS 4
#define COOP_NAME_MAX 8

// Logic runs at 20 frames per second.
#define COOP_KO_FRAMES 100          // 5 s knocked out before coming back
#define COOP_SPAWN_DELAY_FRAMES 10  // let Player 1 settle into a new scene first
#define COOP_LOST_FRAMES 30         // 1.5 s without floor/too far before being pulled back
#define COOP_MAX_DIST 1100.0f       // further than this from Player 1 = pulled back
#define COOP_MAX_DROP 500.0f        // this far below Player 1 = fell, pulled back

s32 gCouchCoopSpawningSlot = -1;

namespace {

struct Slot {
    Player* actor = nullptr; // extra Link (players 2-4); null when not spawned
    Input input = {};        // this frame's input (static storage: the player code keeps a pointer)
    s16 health = 0;          // in 1/16 hearts, like gSaveContext.health
    s16 koTimer = 0;         // frames until respawn after a knockout
    s16 lostTimer = 0;       // frames spent lost (no floor / far away)
    s8 tagState = -1;        // name tag color currently shown (0 normal, 1 low health)
};

Slot sSlots[COOP_MAX_PLAYERS]; // index 0 = Player 1 (never spawned), 1..3 = players 2-4
Actor* sTaggedP1 = nullptr;
s32 sSceneFrames = 0;
u32 sFrameCounter = 0;
bool sHairPatched = false;
bool sControllersAssigned = false;
Input sEmptyInput = {};

const u32 kDefaultTunic[COOP_MAX_PLAYERS] = { 0x1E691B, 0xC8281E, 0x2850D2, 0x8C32B4 };
const u32 kDefaultHair[COOP_MAX_PLAYERS] = { 0xFFAD1B, 0x6E3C14, 0x282828, 0xF0F0F0 };

std::string Key(int player, const char* field) {
    return "gCoop.P" + std::to_string(player + 1) + "." + field;
}

int PlayerCount() {
    return std::clamp((int)CVarGetInteger("gCoop.Players", 2), 1, COOP_MAX_PLAYERS);
}

bool Active() {
    return CVarGetInteger("gCoop.Enabled", 0) != 0 && PlayerCount() >= 2;
}

Color_RGB8 ColorSetting(int player, const char* field, u32 fallback) {
    u32 v = (u32)CVarGetInteger(Key(player, field).c_str(), (s32)fallback) & 0xFFFFFF;
    return Color_RGB8{ (u8)(v >> 16), (u8)(v >> 8), (u8)v };
}

std::string PlayerName(int player) {
    std::string name = CVarGetString(Key(player, "Name").c_str(), "");
    if (name.empty()) {
        name = "P" + std::to_string(player + 1);
    }
    if (name.size() > COOP_NAME_MAX) {
        name.resize(COOP_NAME_MAX);
    }
    return name;
}

int SlotForActor(const void* actor) {
    if (actor == nullptr) {
        return -1;
    }
    for (int i = 1; i < COOP_MAX_PLAYERS; i++) {
        if (sSlots[i].actor != nullptr && (const void*)sSlots[i].actor == actor) {
            return i;
        }
    }
    return -1;
}

s16 MaxHealth() {
    return std::max<s16>(gSaveContext.healthCapacity, 0x30);
}

// ---- Name tags --------------------------------------------------------------------------------

void TagActor(Actor* actor, int player, bool lowHealth) {
    NameTag_RemoveAllForActor(actor);
    NameTagOptions options = {};
    options.tag = "coop";
    options.yOffset = 0;
    options.textColor = lowHealth ? Color_RGBA8{ 255, 80, 80, 255 } : Color_RGBA8{ 0, 0, 0, 0 };
    NameTag_RegisterForActorWithOptions(actor, PlayerName(player).c_str(), options);
}

// ---- Hair -------------------------------------------------------------------------------------
// Link's hair is a texture; the Cosmetics editor tints it by switching the hair triangles to
// grayscale and setting a grayscale color at instruction 10 of each head display list. Co-op keeps
// the grayscale switches but removes that fixed color, and Player_DrawImpl sets each Link's own
// hair color right before drawing him. Mod (custom) models are left alone by the patch functions.

struct HairPatch {
    const char* dl;
    const char* name;
    int index;
    bool grayscaleOn; // true/false for the switches; the color slot uses a no-op
    bool isColorSlot;
};

const HairPatch kHairPatches[] = {
    { gLinkChildHeadNearDL, "Link_Hair1", 10, false, true },
    { gLinkChildHeadFarDL, "Link_Hair2", 10, false, true },
    { gLinkAdultHeadNearDL, "Link_Hair3", 10, false, true },
    { gLinkAdultHeadFarDL, "Link_Hair4", 10, false, true },
    { gLinkChildHeadNearDL, "Link_Hair5", 46, true, false },
    { gLinkChildHeadNearDL, "Link_Hair6", 54, false, false },
    { gLinkChildHeadNearDL, "Link_Hair7", 136, true, false },
    { gLinkChildHeadNearDL, "Link_Hair8", 162, false, false },
    { gLinkChildHeadFarDL, "Link_Hair9", 101, true, false },
    { gLinkChildHeadFarDL, "Link_Hair10", 118, false, false },
    { gLinkAdultHeadNearDL, "Link_Hair11", 125, true, false },
    { gLinkAdultHeadNearDL, "Link_Hair12", 159, false, false },
    { gLinkAdultHeadFarDL, "Link_Hair13", 102, true, false },
    { gLinkAdultHeadFarDL, "Link_Hair14", 122, false, false },
};

void ApplyHairPatches(bool on) {
    if (on == sHairPatched) {
        return;
    }
    for (const HairPatch& p : kHairPatches) {
        if (on && p.isColorSlot) {
            ResourceMgr_PatchGfxByName(p.dl, p.name, p.index, gsSPNoOp());
        } else if (on && p.grayscaleOn) {
            ResourceMgr_PatchGfxByName(p.dl, p.name, p.index, gsSPGrayscale(true));
        } else if (on) {
            ResourceMgr_PatchGfxByName(p.dl, p.name, p.index, gsSPGrayscale(false));
        } else {
            ResourceMgr_UnpatchGfxByName(p.dl, p.name);
        }
    }
    sHairPatched = on;
    if (!on) {
        ApplyOrResetCustomGfxPatches(true); // bring back the Cosmetics editor's own hair color, if set
    }
}

// ---- Controllers ------------------------------------------------------------------------------
// LUS reads every connected gamepad into port 1 and ignores them all on ports 2-4. Co-op gives
// each extra player one gamepad on their own port. The Fire TV remote and the on-screen/remote
// virtual controller always stay with Player 1. If there are fewer gamepads than players, Player 1
// plays with the remote and the gamepads go to players 2, 3, 4.

bool IsRealGamepad(int32_t instanceId) {
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_JoystickGetDeviceInstanceID(i) == instanceId) {
            if (SDL_JoystickIsVirtual(i)) {
                return false;
            }
            SDL_Joystick* joystick = SDL_JoystickFromInstanceID(instanceId);
            // TV remotes show up as D-pad-only "joysticks"; real gamepads have analog sticks.
            return joystick != nullptr && SDL_JoystickNumAxes(joystick) >= 2;
        }
    }
    return false;
}

void AssignControllers(bool coop, int players) {
    auto deck = Ship::Context::GetInstance()->GetControlDeck();
    if (deck == nullptr) {
        return;
    }
    auto devices = deck->GetConnectedPhysicalDeviceManager();
    auto names = devices->GetConnectedSDLGamepadNames();

    std::vector<int32_t> pads;
    for (const auto& [id, name] : names) {
        if (IsRealGamepad(id)) {
            pads.push_back(id);
        }
    }
    std::sort(pads.begin(), pads.end()); // connection order

    int firstPadPlayer = ((int)pads.size() >= players) ? 0 : 1;
    for (const auto& [id, name] : names) {
        int owner = 0;
        auto it = std::find(pads.begin(), pads.end(), id);
        if (coop && it != pads.end()) {
            int player = firstPadPlayer + (int)(it - pads.begin());
            owner = (player < players) ? player : 0; // spare gamepads also control Player 1
        }
        for (uint8_t port = 0; port < COOP_MAX_PLAYERS; port++) {
            bool ignored = devices->PortIsIgnoringInstanceId(port, id);
            if (port == owner && ignored) {
                devices->UnignoreInstanceIdForPort(port, id);
            } else if (port != owner && !ignored) {
                devices->IgnoreInstanceIdForPort(port, id);
            }
        }
    }

    if (coop) {
        for (uint8_t port = 1; port < players; port++) {
            auto controller = deck->GetControllerByPort(port);
            if (controller != nullptr && !controller->HasMappingsForPhysicalDeviceType(Ship::SDLGamepad)) {
                controller->AddDefaultMappings(Ship::SDLGamepad);
            }
        }
    }
    sControllersAssigned = coop;
}

// ---- Extra Links ------------------------------------------------------------------------------

s32 SwordItem() {
    u8 item = gSaveContext.equips.buttonItems[0];
    if (item == ITEM_SWORD_KOKIRI || item == ITEM_SWORD_MASTER || item == ITEM_SWORD_BGS ||
        item == ITEM_SWORD_KNIFE) {
        return item;
    }
    return ITEM_NONE;
}

void PlaceNearPlayer1(Player* p, Player* p1, int slot) {
    static const f32 kOffsets[COOP_MAX_PLAYERS][2] = { { 0, 0 }, { -45, -35 }, { 45, -35 }, { 0, -70 } };
    f32 s = Math_SinS(p1->actor.shape.rot.y);
    f32 c = Math_CosS(p1->actor.shape.rot.y);
    f32 ox = kOffsets[slot][0], oz = kOffsets[slot][1];
    p->actor.world.pos.x = p1->actor.world.pos.x + ox * c + oz * s;
    p->actor.world.pos.y = p1->actor.world.pos.y + 5.0f;
    p->actor.world.pos.z = p1->actor.world.pos.z - ox * s + oz * c;
    p->actor.prevPos = p->actor.world.pos;
    p->actor.home.pos = p->actor.world.pos;
    p->actor.shape.rot.y = p->actor.world.rot.y = p->yaw = p1->actor.shape.rot.y;
    p->actor.velocity.x = p->actor.velocity.y = p->actor.velocity.z = 0.0f;
    p->linearVelocity = 0.0f;
}

bool Player1Ready(PlayState* play, Player* p1) {
    return p1 != nullptr && gSaveContext.gameMode == GAMEMODE_NORMAL && play->transitionTrigger == TRANS_TRIGGER_OFF &&
           play->csCtx.state == CS_STATE_IDLE &&
           !(p1->stateFlags1 & (PLAYER_STATE1_LOADING | PLAYER_STATE1_DEAD | PLAYER_STATE1_IN_CUTSCENE));
}

void CoopPlayer_Init(Actor* actor, PlayState* play);
void CoopPlayer_Update(Actor* actor, PlayState* play);
void CoopPlayer_Draw(Actor* actor, PlayState* play);
void CoopPlayer_Destroy(Actor* actor, PlayState* play);

void SpawnSlot(PlayState* play, Player* p1, int slot) {
    gCouchCoopSpawningSlot = slot;
    Actor* actor = Actor_Spawn(&play->actorCtx, play, ACTOR_PLAYER, p1->actor.world.pos.x, p1->actor.world.pos.y,
                               p1->actor.world.pos.z, 0, p1->actor.shape.rot.y, 0, 0, false);
    gCouchCoopSpawningSlot = -1;
    if (actor == nullptr) {
        sSlots[slot].actor = nullptr;
        return;
    }
    PlaceNearPlayer1((Player*)actor, p1, slot);
}

void Warp(Player* p, Player* p1, int slot, PlayState* play) {
    PlaceNearPlayer1(p, p1, slot);
    p->stateFlags1 &= ~(PLAYER_STATE1_HANGING_OFF_LEDGE | PLAYER_STATE1_CLIMBING_LEDGE | PLAYER_STATE1_CLIMBING_LADDER);
    play->func_11D54(p, play); // back to standing
    sSlots[slot].lostTimer = 0;
    Player_PlaySfx(&p->actor, NA_SE_PL_MAGIC_WIND_WARP);
}

void CoopPlayer_Init(Actor* actor, PlayState* play) {
    Player* p = (Player*)actor;
    int slot = SlotForActor(actor);
    if (slot < 0) {
        Actor_Kill(actor);
        return;
    }

    // Modeled on EnTorch2_Init (Dark Link) and Anchor's DummyPlayer_Init.
    p->itemAction = p->heldItemAction = -1;
    p->heldItemId = ITEM_NONE;
    Player_UseItem(play, p, ITEM_NONE);
    Player_SetModelGroup(p, Player_ActionToModelGroup(p, p->heldItemAction));
    play->playerInit(p, play, gPlayerSkelHeaders[gSaveContext.linkAge]);
    play->func_11D54(p, play);
    Player_SetEquipmentData(play, p);

    actor->room = -1; // stay across room changes in the same scene
    actor->flags |= ACTOR_FLAG_LOCK_ON_DISABLED | ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_DRAW_CULLING_DISABLED;

    Slot& s = sSlots[slot];
    s.health = MaxHealth();
    s.lostTimer = 0;
    s.input = {};
    s.tagState = 0;
    TagActor(actor, slot, false);
}

void CoopPlayer_Update(Actor* actor, PlayState* play) {
    Player* p = (Player*)actor;
    int slot = SlotForActor(actor);
    Player* p1 = GET_PLAYER(play);
    if (slot < 0 || p1 == nullptr || !Active() || slot >= PlayerCount()) {
        Actor_Kill(actor);
        return;
    }
    Slot& s = sSlots[slot];

    // This player's controller (port = player number - 1).
    s.input = play->state.input[slot];
    Input* input = &s.input;
    bool regroup = CHECK_BTN_ALL(input->press.button, BTN_START);
    input->cur.button &= ~BTN_START;
    input->press.button &= ~BTN_START;

    // The item buttons aren't handled for non-main Links, so draw the sword ourselves when B is
    // pressed with empty hands (same sword as Player 1's B button).
    s32 sword = SwordItem();
    if (CHECK_BTN_ALL(input->press.button, BTN_B) && sword != ITEM_NONE && Player_GetMeleeWeaponHeld(p) == 0 &&
        !(p->stateFlags1 & (PLAYER_STATE1_IN_WATER | PLAYER_STATE1_HANGING_OFF_LEDGE | PLAYER_STATE1_CLIMBING_LADDER))) {
        Player_UseItem(play, p, sword);
    }

    // Damage: the player code plays the hit reaction but doesn't touch the shared hearts for
    // non-main Links, so keep this Link's own health here.
    s16 pendingDamage = (p->cylinder.base.acFlags & AC_HIT) ? p->actor.colChkInfo.damage : 0;
    s8 invincibleBefore = p->invincibilityTimer;
    bool damagedBefore = (p->stateFlags1 & PLAYER_STATE1_DAMAGED) != 0;

    play->playerUpdate(p, play, input);

    bool tookHit = (invincibleBefore <= 0 && p->invincibilityTimer > 0) ||
                   (!damagedBefore && (p->stateFlags1 & PLAYER_STATE1_DAMAGED));
    if (tookHit) {
        s16 damage = pendingDamage > 0 ? pendingDamage : 0x08;
        damage *= (1 << CVarGetInteger(CVAR_ENHANCEMENT("DamageMult"), 0));
        s.health -= damage;
    }
    p->actor.colChkInfo.damage = 0;

    if (s.health <= 0) {
        // Knocked out: vanish and come back next to Player 1 after a few seconds.
        Player_PlaySfx(&p->actor, NA_SE_VO_LI_DOWN);
        s.koTimer = COOP_KO_FRAMES;
        Actor_Kill(actor);
        return;
    }

    s8 tagState = (s.health * 3 <= MaxHealth()) ? 1 : 0;
    if (tagState != s.tagState) {
        s.tagState = tagState;
        TagActor(actor, slot, tagState == 1);
    }

    // Pulled back to Player 1 when asked (Start), far behind, or fallen/out of bounds.
    bool noFloor = p->actor.floorHeight <= BGCHECK_Y_MIN + 1.0f;
    bool far = Math_Vec3f_DistXYZ(&p->actor.world.pos, &p1->actor.world.pos) > COOP_MAX_DIST;
    bool fell = p->actor.world.pos.y < p1->actor.world.pos.y - COOP_MAX_DROP && !(p1->stateFlags1 & PLAYER_STATE1_IN_WATER);
    if (noFloor || far || fell) {
        s.lostTimer++;
    } else {
        s.lostTimer = 0;
    }
    if (Player1Ready(play, p1) && (regroup || s.lostTimer >= COOP_LOST_FRAMES)) {
        Warp(p, p1, slot, play);
    }
}

void CoopPlayer_Draw(Actor* actor, PlayState* play) {
    Player_Draw(actor, play);
}

void CoopPlayer_Destroy(Actor* actor, PlayState* play) {
    Player* p = (Player*)actor;
    int slot = SlotForActor(actor);

    NameTag_RemoveAllForActor(actor);
    if (p->skelAnime.skeleton != nullptr) { // fully initialized
        Effect_Delete(play, p->meleeWeaponEffectIndex);
        Collider_DestroyCylinder(play, &p->cylinder);
        Collider_DestroyQuad(play, &p->meleeWeaponQuads[0]);
        Collider_DestroyQuad(play, &p->meleeWeaponQuads[1]);
        Collider_DestroyQuad(play, &p->shieldQuad);
        ResourceMgr_UnregisterSkeleton(&p->skelAnime);
        ResourceMgr_UnregisterSkeleton(&p->upperSkelAnime);
    }
    if (slot >= 0) {
        sSlots[slot].actor = nullptr;
    }
}

// ---- Per-frame management ---------------------------------------------------------------------

void OnPlayerUpdate() {
    PlayState* play = gPlayState;
    if (play == nullptr) {
        return;
    }
    Player* p1 = GET_PLAYER(play);
    if (p1 == nullptr) {
        return;
    }
    sSceneFrames++;

    if (sTaggedP1 != &p1->actor) {
        sTaggedP1 = &p1->actor;
        TagActor(&p1->actor, 0, false);
    }

    int players = PlayerCount();
    for (int slot = 1; slot < COOP_MAX_PLAYERS; slot++) {
        Slot& s = sSlots[slot];
        if (slot >= players || s.actor != nullptr) {
            continue;
        }
        if (s.koTimer > 0) {
            s.koTimer--;
            continue;
        }
        if (sSceneFrames >= COOP_SPAWN_DELAY_FRAMES && Player1Ready(play, p1)) {
            SpawnSlot(play, p1, slot);
        }
    }
}

void OnRoomActorsSpawned() {
    // Fires for every scene and room load. Extra Links survive room changes (room -1), so only
    // restart the settle delay; destroyed ones have already cleared their slot.
    sSceneFrames = 0;
}

void OnPlayDestroyed() {
    // All actors (and their name tags) are gone with the old scene.
    for (Slot& s : sSlots) {
        s.actor = nullptr;
        s.koTimer = 0;
        s.lostTimer = 0;
    }
    sTaggedP1 = nullptr;
    sSceneFrames = 0;
}

void OnGameFrame() {
    bool active = Active();
    // Re-apply the controller split every second: connecting or removing a gamepad resets it.
    if ((sFrameCounter++ % 20) == 0 && (active || sControllersAssigned)) {
        AssignControllers(active, PlayerCount());
    }
    if (active && !sHairPatched && gPlayState != nullptr) {
        ApplyHairPatches(true);
    } else if (!active && sHairPatched) {
        ApplyHairPatches(false);
    }
}

} // namespace

// ---- C interface ------------------------------------------------------------------------------

extern "C" void CouchCoop_PrepareSpawnedActor(PlayState* play, Actor* actor) {
    int slot = gCouchCoopSpawningSlot;
    gCouchCoopSpawningSlot = -1;
    if (slot < 1 || slot >= COOP_MAX_PLAYERS) {
        return;
    }
    // Actor_Spawn put it in the PLAYER list; move it out so GET_PLAYER stays Player 1 and the
    // player code treats this Link as a secondary one (like Dark Link). It keeps ACTOR_PLAYER as
    // its id so the actor table's load count stays balanced.
    Actor_ChangeCategory(play, &play->actorCtx, actor, ACTORCAT_NPC);
    actor->init = CoopPlayer_Init;
    actor->update = CoopPlayer_Update;
    actor->draw = CoopPlayer_Draw;
    actor->destroy = CoopPlayer_Destroy;
    sSlots[slot].actor = (Player*)actor;
}

extern "C" u8 CouchCoop_IsActive(void) {
    return Active() ? 1 : 0;
}

extern "C" Input* CouchCoop_FilterDebugInput(Input* input) {
    if (Active()) {
        sEmptyInput = {};
        return &sEmptyInput;
    }
    return input;
}

extern "C" u8 CouchCoop_GetTunicColor(void* actor, s32 tunic, Color_RGB8* out) {
    if (!Active() || gPlayState == nullptr) {
        return 0;
    }
    int slot = SlotForActor(actor);
    if (slot < 0) {
        // Player 1 only changes the Kokiri tunic, so Goron/Zora tunics keep their meaning.
        if (actor == nullptr || actor != (void*)GET_PLAYER(gPlayState) || tunic != PLAYER_TUNIC_KOKIRI) {
            return 0;
        }
        slot = 0;
    }
    *out = ColorSetting(slot, "Tunic", kDefaultTunic[slot]);
    return 1;
}

extern "C" u8 CouchCoop_GetHairColor(void* actor, Color_RGB8* out) {
    if (!sHairPatched) {
        return 0;
    }
    int slot = SlotForActor(actor);
    if (slot < 0) {
        slot = 0; // Player 1, and any other Link drawn with the shared head model
    }
    *out = ColorSetting(slot, "Hair", kDefaultHair[slot]);
    return 1;
}

void CouchCoop_RegisterHooks() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnGameFrameUpdate>([]() { OnGameFrame(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneSpawnActors>([]() { OnRoomActorsSpawned(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayDestroy>([]() { OnPlayDestroyed(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayerUpdate>([]() {
        if (Active()) {
            OnPlayerUpdate();
        }
    });
}
