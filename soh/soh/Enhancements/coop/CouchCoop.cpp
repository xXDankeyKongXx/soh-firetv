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
#include "soh/OTRGlobals.h"
#include "soh/frame_interpolation.h"

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "soh/cvar_prefixes.h"
#include "objects/object_link_boy/object_link_boy.h"
#include "objects/object_link_child/object_link_child.h"
#include "textures/parameter_static/parameter_static.h"
extern PlayState* gPlayState;
Gfx* Gfx_TextureIA8(Gfx* displayListHead, void* texture, s16 textureWidth, s16 textureHeight, s16 rectLeft,
                    s16 rectTop, s16 rectWidth, s16 rectHeight, u16 dsdx, u16 dtdy);
Gfx* Gfx_TextureI8(Gfx* displayListHead, void* texture, s16 textureWidth, s16 textureHeight, s16 rectLeft,
                   s16 rectTop, s16 rectWidth, s16 rectHeight, u16 dsdx, u16 dtdy);
extern const char* digitTextures[];   // rupee counter digits (z_parameter.c)
extern const char* _gAmmoDigit0Tex[]; // ammo digits (z_parameter.c)
int16_t OTRGetRectDimensionFromLeftEdge(float v);
int16_t OTRGetRectDimensionFromRightEdge(float v);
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
u8 gCouchCoopViewPass = 0;

namespace {

struct Slot {
    Player* actor = nullptr; // extra Link (players 2-4); null when not spawned
    Input input = {};        // this frame's input (static storage: the player code keeps a pointer)
    s16 health = 0;          // in 1/16 hearts, like gSaveContext.health
    s16 magic = 0;           // like gSaveContext.magic (own meter; shown on the split-screen HUD)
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

// ---- Split screen (2 players) ------------------------------------------------------------------
// Player 1 keeps the game's own camera in the left half; Player 2 gets a simple follow camera in the
// right half. The whole world is drawn once per half (Play_Draw). Whenever the game needs the full
// screen (pause menu, cutscenes, scene transitions, another camera taking over) it goes back to a
// single view for that moment.

bool sSplitThisFrame = false;   // decided at the start of Play_Draw
bool sViewportSaved = false;
Viewport sFullViewport;          // play->view's own viewport while split
bool sInputYawOverride = false;  // Camera_GetInputDirYaw answers with Player 2's camera yaw

struct FollowCamera {
    Vec3f eye;
    Vec3f at;
    s16 yaw; // direction the camera looks (eye -> player), like Camera_GetInputDirYaw
    bool valid = false;
};
FollowCamera sCam;

bool SplitShown() {
    return sSplitThisFrame && sCam.valid;
}

bool SplitWanted(PlayState* play) {
    if (!Active() || PlayerCount() != 2 || !CVarGetInteger("gCoop.SplitScreen", 1)) {
        return false;
    }
    // Player 2 on the field, or knocked out with a camera still in place.
    Player* p2 = sSlots[1].actor;
    bool p2Here = p2 != nullptr && p2->actor.update != nullptr;
    if (!p2Here && !(sSlots[1].koTimer > 0 && sCam.valid)) {
        return false;
    }
    if (gSaveContext.gameMode != GAMEMODE_NORMAL || play->pauseCtx.state != 0 || play->pauseCtx.debugState != 0 ||
        R_PAUSE_MENU_MODE != 0 || play->csCtx.state != CS_STATE_IDLE || Player_InCsMode(play) ||
        play->transitionTrigger != TRANS_TRIGGER_OFF || play->transitionMode != TRANS_MODE_OFF ||
        play->activeCamera != MAIN_CAM || play->gameOverCtx.state != GAMEOVER_INACTIVE ||
        CVarGetInteger(CVAR_ENHANCEMENT("MirroredWorld"), 0)) {
        return false;
    }
    return true;
}

// A third-person camera behind Player 2: follows their facing while they run (but doesn't swing
// around when they run toward it), snaps behind them while Z is held, and stays out of walls.
void UpdateFollowCamera(PlayState* play, Player* p, const Input* input) {
    bool adult = LINK_IS_ADULT;
    Vec3f focus = p->actor.world.pos;
    focus.y += adult ? 58.0f : 42.0f;
    f32 dist = adult ? 230.0f : 190.0f;
    f32 lift = adult ? 70.0f : 55.0f;
    s16 facing = p->actor.shape.rot.y;

    if (!sCam.valid) {
        sCam.yaw = facing;
    } else if (input != nullptr && CHECK_BTN_ALL(input->cur.button, BTN_Z)) {
        Math_ApproachS(&sCam.yaw, facing, 2, 0x1800);
    } else if (p->linearVelocity > 2.0f && ABS((s16)(facing - sCam.yaw)) < 0x5800) {
        Math_ApproachS(&sCam.yaw, facing, 14, 0x180);
    }

    Vec3f desired;
    desired.x = focus.x - Math_SinS(sCam.yaw) * dist;
    desired.y = focus.y + lift;
    desired.z = focus.z - Math_CosS(sCam.yaw) * dist;

    Vec3f hit;
    CollisionPoly* poly = nullptr;
    s32 bgId = 0;
    if (BgCheck_CameraLineTest1(&play->colCtx, &focus, &desired, &hit, &poly, true, true, true, true, &bgId)) {
        // Pull in front of the wall a little.
        f32 dx = focus.x - hit.x, dy = focus.y - hit.y, dz = focus.z - hit.z;
        f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (len > 1.0f) {
            desired.x = hit.x + dx / len * 12.0f;
            desired.y = hit.y + dy / len * 12.0f;
            desired.z = hit.z + dz / len * 12.0f;
        } else {
            desired = hit;
        }
    }

    if (!sCam.valid || Math_Vec3f_DistXYZ(&sCam.at, &focus) > 500.0f) {
        sCam.eye = desired; // first frame or teleport: no swooping
        sCam.at = focus;
        sCam.valid = true;
    } else {
        sCam.eye.x += (desired.x - sCam.eye.x) * 0.4f;
        sCam.eye.y += (desired.y - sCam.eye.y) * 0.4f;
        sCam.eye.z += (desired.z - sCam.eye.z) * 0.4f;
        sCam.at.x += (focus.x - sCam.at.x) * 0.5f;
        sCam.at.y += (focus.y - sCam.at.y) * 0.5f;
        sCam.at.z += (focus.z - sCam.at.z) * 0.5f;
    }
}

// ---- Split-screen HUD -------------------------------------------------------------------------
// Each half shows its player's B button, hearts and magic along the top (Player 2's mirrored) with
// their C items underneath, and the rupee count in the bottom corner.

struct StockHudAlphas {
    u16 a, b, cLeft, cDown, cRight, health, magic, minimap;
    s16 start;
};
StockHudAlphas sStockAlphas;

const char* kHeartTextures[] = { gHeartEmptyTex, gHeartQuarterTex, gHeartHalfTex, gHeartThreeQuarterTex,
                                 gHeartFullTex };

s32 AmmoFor(u8 item) {
    switch (item) {
        case ITEM_STICK:
        case ITEM_NUT:
        case ITEM_BOMB:
        case ITEM_BOMBCHU:
        case ITEM_SLINGSHOT:
        case ITEM_BEAN:
            return AMMO(item);
        case ITEM_BOW:
        case ITEM_BOW_ARROW_FIRE:
        case ITEM_BOW_ARROW_ICE:
        case ITEM_BOW_ARROW_LIGHT:
            return AMMO(ITEM_BOW);
        default:
            return -1;
    }
}

void FillRect(Gfx** gfx, s16 x0, s16 y0, s16 x1, s16 y1, u8 r, u8 g, u8 b, u8 a) {
    gDPPipeSync((*gfx)++);
    gDPSetCombineMode((*gfx)++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetPrimColor((*gfx)++, 0, 0, r, g, b, a);
    gDPFillWideRectangle((*gfx)++, x0, y0, x1, y1);
}

void DrawButtonCircle(Gfx** gfx, s16 x, s16 y, s16 size, Color_RGB8 color, u8 alpha) {
    gDPPipeSync((*gfx)++);
    gDPSetCombineMode((*gfx)++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor((*gfx)++, 0, 0, color.r, color.g, color.b, alpha);
    *gfx = Gfx_TextureIA8(*gfx, (void*)gButtonBackgroundTex, 32, 32, x, y, size, size, (32 << 10) / size,
                          (32 << 10) / size);
}

void DrawItemIcon(Gfx** gfx, u8 item, s16 x, s16 y, s16 size, u8 alpha) {
    if (item >= ARRAY_COUNT(gItemIcons) || gItemIcons[item] == nullptr) {
        return;
    }
    gDPPipeSync((*gfx)++);
    gDPSetCombineMode((*gfx)++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    gDPSetPrimColor((*gfx)++, 0, 0, 255, 255, 255, alpha);
    gDPLoadTextureBlock((*gfx)++, gItemIcons[item], G_IM_FMT_RGBA, G_IM_SIZ_32b, 32, 32, 0,
                        G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD,
                        G_TX_NOLOD);
    gSPWideTextureRectangle((*gfx)++, x << 2, y << 2, (x + size) << 2, (y + size) << 2, G_TX_RENDERTILE, 0, 0,
                            (32 << 10) / size, (32 << 10) / size);
}

// Small white digits (ammo); right-aligned so the last digit ends at `right`.
void DrawSmallNumber(Gfx** gfx, s32 value, s16 right, s16 y, u8 r, u8 g, u8 b, u8 alpha) {
    char buf[8];
    int n = snprintf(buf, sizeof(buf), "%d", (int)std::clamp(value, 0, 999));
    gDPPipeSync((*gfx)++);
    gDPSetCombineMode((*gfx)++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor((*gfx)++, 0, 0, r, g, b, alpha);
    for (int i = 0; i < n; i++) {
        s16 x = right - (n - i) * 6;
        *gfx = Gfx_TextureIA8(*gfx, (void*)_gAmmoDigit0Tex[buf[i] - '0'], 8, 8, x, y, 8, 8, 1 << 10, 1 << 10);
    }
}

// One player's HUD in one half. `right` mirrors the layout against the right edge.
void DrawPlayerHud(PlayState* play, Gfx** gfx, int player, bool right, s16 edgeX, s16 health, s16 healthCapacity,
                   s16 magic, bool hasMagic, bool itemsUsable) {
    const StockHudAlphas& al = sStockAlphas;
    const s16 margin = 10, top = 12;
    const s16 bSize = 26, heart = 10, perRow = 10;
    const s16 itemSize = 20, itemStep = 24;

    // Mirroring helper: x positions are written for the left side and flipped for the right side.
    auto X = [&](s16 offset, s16 width) -> s16 { return right ? (s16)(edgeX - offset - width) : (s16)(edgeX + offset); };

    // B button (Player 1's B item; Player 2 swings the same sword).
    u8 bAlpha = (u8)std::min<u16>(al.b, 255);
    Color_RGB8 bColor = { 100, 255, 120 };
    DrawButtonCircle(gfx, X(margin, bSize), top, bSize, bColor, bAlpha);
    u8 bItem = gSaveContext.equips.buttonItems[0];
    if (bItem != ITEM_NONE) {
        DrawItemIcon(gfx, bItem, X(margin + 3, bSize - 6), top + 3, bSize - 6, bAlpha);
    }

    // Hearts, 10 per row.
    s16 heartsLeft = margin + bSize + 6;
    s16 hearts = (healthCapacity + 15) / 16;
    u8 hAlpha = (u8)std::min<u16>(al.health, 255);
    gDPPipeSync((*gfx)++);
    gDPSetCombineLERP((*gfx)++, PRIMITIVE, ENVIRONMENT, TEXEL0, ENVIRONMENT, TEXEL0, 0, PRIMITIVE, 0, PRIMITIVE,
                      ENVIRONMENT, TEXEL0, ENVIRONMENT, TEXEL0, 0, PRIMITIVE, 0);
    gDPSetPrimColor((*gfx)++, 0, 0, 255, 70, 50, hAlpha);
    gDPSetEnvColor((*gfx)++, 50, 40, 60, 255);
    for (s16 i = 0; i < hearts; i++) {
        s16 rem = std::clamp<s16>(health - i * 16, 0, 16);
        s16 col = i % perRow, row = i / perRow;
        *gfx = Gfx_TextureIA8(*gfx, (void*)kHeartTextures[rem / 4], 16, 16, X(heartsLeft + col * heart, heart),
                              top + row * heart, heart, heart, (16 << 10) / heart, (16 << 10) / heart);
    }
    s16 rows = std::max<s16>(1, (hearts + perRow - 1) / perRow);
    s16 y = top + rows * heart + 3;

    // Magic: white frame, dark inside, green fill.
    if (hasMagic && gSaveContext.magicCapacity > 0) {
        u8 mAlpha = (u8)std::min<u16>(al.magic, 255);
        s16 width = (gSaveContext.magicLevel >= 2) ? 96 : 64;
        s16 x0 = X(heartsLeft, width);
        FillRect(gfx, x0, y, x0 + width, y + 8, 255, 255, 255, mAlpha);
        FillRect(gfx, x0 + 1, y + 1, x0 + width - 1, y + 7, 0, 0, 0, mAlpha);
        s16 fill = (s16)((width - 4) * std::clamp<s32>(magic, 0, gSaveContext.magicCapacity) /
                         std::max<s16>(gSaveContext.magicCapacity, 1));
        if (fill > 0) {
            s16 fx0 = right ? (s16)(x0 + width - 2 - fill) : (s16)(x0 + 2);
            FillRect(gfx, fx0, y + 2, fx0 + fill, y + 6, 0, 200, 0, mAlpha);
        }
        y += 12;
    }

    // C items underneath (C-left, C-down, C-right; reversed on the mirrored side).
    const u16 cAlphas[3] = { al.cLeft, al.cDown, al.cRight };
    Color_RGB8 cColor = { 255, 160, 0 };
    for (int i = 0; i < 3; i++) {
        u8 a = (u8)std::min<u16>(cAlphas[i], 255);
        if (!itemsUsable) {
            a = a / 3; // Player 2 gets their own items in a later update; shown dimmed for now
        }
        s16 x = X(heartsLeft - 4 + i * itemStep, itemSize);
        DrawButtonCircle(gfx, x, y, itemSize, cColor, a);
        u8 item = gSaveContext.equips.buttonItems[i + 1];
        if (item == ITEM_NONE) {
            continue;
        }
        DrawItemIcon(gfx, item, x + 2, y + 2, itemSize - 4, a);
        s32 ammo = AmmoFor(item);
        if (ammo >= 0) {
            DrawSmallNumber(gfx, ammo, x + itemSize + 2, y + itemSize - 6, 255, 255, 255, a);
        }
    }

    // Rupees in the bottom corner.
    u8 rAlpha = (u8)std::min<u16>(al.magic, 255);
    s16 ry = SCREEN_HEIGHT - margin - 14;
    char digits[8];
    int n = snprintf(digits, sizeof(digits), "%d", (int)std::clamp<s32>(gSaveContext.rupees, 0, 9999));
    s16 iconX = right ? (s16)(edgeX - margin - n * 8 - 14) : (s16)(edgeX + margin);
    gDPPipeSync((*gfx)++);
    gDPSetCombineMode((*gfx)++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor((*gfx)++, 0, 0, 200, 255, 100, rAlpha);
    *gfx = Gfx_TextureIA8(*gfx, (void*)gRupeeCounterIconTex, 16, 16, iconX, ry, 12, 12, (16 << 10) / 12,
                          (16 << 10) / 12);
    gDPPipeSync((*gfx)++);
    gDPSetPrimColor((*gfx)++, 0, 0, 255, 255, 255, rAlpha);
    for (int i = 0; i < n; i++) {
        *gfx = Gfx_TextureI8(*gfx, (void*)digitTextures[digits[i] - '0'], 8, 16, iconX + 14 + i * 8, ry - 1, 8, 14,
                             1 << 10, (16 << 10) / 14);
    }
}

} // namespace

// Outside the anonymous namespace: OPEN_DISPS declares the frame-interpolation functions locally,
// and inside an anonymous namespace those declarations would get internal linkage.
static void DrawSplitHud(PlayState* play) {
    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_39Overlay(play->state.gfxCtx);

    s16 leftEdge = OTRGetRectDimensionFromLeftEdge(0.0f);
    s16 rightEdge = OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH);

    // Divider between the halves.
    FillRect(&OVERLAY_DISP, SCREEN_WIDTH / 2 - 1, 0, SCREEN_WIDTH / 2 + 1, SCREEN_HEIGHT, 0, 0, 0, 255);

    DrawPlayerHud(play, &OVERLAY_DISP, 0, false, leftEdge, gSaveContext.health, gSaveContext.healthCapacity,
                  gSaveContext.magic, gSaveContext.magicLevel > 0, true);

    const Slot& s2 = sSlots[1];
    s16 p2Health = (s2.actor != nullptr) ? s2.health : 0;
    DrawPlayerHud(play, &OVERLAY_DISP, 1, true, rightEdge, p2Health, MaxHealth(), s2.magic,
                  gSaveContext.magicLevel > 0, false);

    CLOSE_DISPS(play->state.gfxCtx);
}

namespace {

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
    s.magic = gSaveContext.magicCapacity;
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

    sInputYawOverride = (slot == 1 && SplitShown()); // split screen: steer relative to own camera
    play->playerUpdate(p, play, input);
    sInputYawOverride = false;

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
    sCam.valid = false;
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

extern "C" u8 CouchCoop_BeginFrame(PlayState* play) {
    bool split = SplitWanted(play);
    if (split && !sViewportSaved) {
        sFullViewport = play->view.viewport;
        sViewportSaved = true;
    }
    if (split) {
        Viewport left = sFullViewport;
        left.rightX = SCREEN_WIDTH / 2;
        View_SetViewport(&play->view, &left);
    } else if (sViewportSaved) {
        View_SetViewport(&play->view, &sFullViewport);
        sViewportSaved = false;
    }
    if (!split) {
        sCam.valid = sCam.valid && sSlots[1].actor != nullptr; // keep the camera only while Player 2 exists
    }
    sSplitThisFrame = split;
    return split ? 1 : 0;
}

extern "C" void CouchCoop_SetupSecondView(PlayState* play, View* view) {
    Player* p2 = sSlots[1].actor;
    if (p2 != nullptr && p2->actor.update != nullptr) {
        UpdateFollowCamera(play, p2, &sSlots[1].input);
    }
    view->eye = sCam.eye;
    view->lookAt = sCam.at;
    view->up.x = 0.0f;
    view->up.y = 1.0f;
    view->up.z = 0.0f;
    Viewport rightHalf = sFullViewport;
    rightHalf.leftX = SCREEN_WIDTH / 2;
    View_SetViewport(view, &rightHalf);
}

void DrawNameTags(); // nametag.cpp

extern "C" void CouchCoop_DrawSecondViewExtras(void) {
    DrawNameTags();
}

extern "C" void CouchCoop_BeginStockHud(PlayState* play) {
    if (!sSplitThisFrame) {
        return;
    }
    InterfaceContext* ic = &play->interfaceCtx;
    sStockAlphas = { ic->aAlpha, ic->bAlpha, ic->cLeftAlpha, ic->cDownAlpha, ic->cRightAlpha,
                     ic->healthAlpha, ic->magicAlpha, ic->minimapAlpha, ic->startAlpha };
    ic->aAlpha = ic->bAlpha = ic->cLeftAlpha = ic->cDownAlpha = ic->cRightAlpha = 0;
    ic->healthAlpha = ic->magicAlpha = ic->minimapAlpha = 0;
    ic->startAlpha = 0;
}

extern "C" void CouchCoop_EndStockHud(PlayState* play) {
    if (!sSplitThisFrame) {
        return;
    }
    InterfaceContext* ic = &play->interfaceCtx;
    ic->aAlpha = sStockAlphas.a;
    ic->bAlpha = sStockAlphas.b;
    ic->cLeftAlpha = sStockAlphas.cLeft;
    ic->cDownAlpha = sStockAlphas.cDown;
    ic->cRightAlpha = sStockAlphas.cRight;
    ic->healthAlpha = sStockAlphas.health;
    ic->magicAlpha = sStockAlphas.magic;
    ic->minimapAlpha = sStockAlphas.minimap;
    ic->startAlpha = sStockAlphas.start;
    DrawSplitHud(play);
}

extern "C" u8 CouchCoop_GetInputYawOverride(s16* yaw) {
    if (!sInputYawOverride) {
        return 0;
    }
    *yaw = sCam.yaw;
    return 1;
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
