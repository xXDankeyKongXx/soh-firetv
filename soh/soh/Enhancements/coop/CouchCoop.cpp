#include "CouchCoop.h"
#include "soh/Enhancements/QuestBag/QuestBag.h"

#include <algorithm>
#include <map>
#include <unordered_map>
#include <string>
#include <vector>
#include <libultraship/bridge.h>
#include <libultraship/libultraship.h>
#include <utils/StrHash64.h>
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
#include "objects/gameplay_keep/gameplay_keep.h"
#include "objects/object_sa/object_sa.h"
#include "objects/object_md/object_md.h"
#include "objects/object_ma1/object_ma1.h"
#include "PlayasJoints.h"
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
void Player_DetachHeldActor(PlayState* play, Player* player);
void Player_Draw(Actor* actor, PlayState* play);
}

#define COOP_PLAYERS 2 // Player 1 and Player 2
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
    Player* actor = nullptr; // Player 2's Link; null when not spawned
    Input input = {};        // this frame's input (static storage: the player code keeps a pointer)
    s16 health = 0;          // in 1/16 hearts, like gSaveContext.health
    s16 magic = 0;           // like gSaveContext.magic (own meter; shown on the split-screen HUD)
    s16 koTimer = 0;         // frames until respawn after a knockout
    s16 lostTimer = 0;       // frames spent lost (no floor / far away)
    s8 tagState = -1;        // name tag color currently shown (0 normal, 1 low health)
    // Own item buttons, laid out like gSaveContext.equips.buttonItems: [1..3] C-left/down/right,
    // [4..7] D-up/down/left/right ([0], the B button, stays Player 1's sword).
    u8 items[8] = { ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE };
    bool itemsLoaded = false;
    // Own item menu (Start).
    bool menuOpen = false;
    s8 cursor = 0;
    s8 stickDir = 0;     // direction the stick is held in the menu (0 none, 1..4)
    s16 stickRepeat = 0; // frames until the held direction moves again
    s16 menuMessage = 0; // frames left to show the "set" hint after assigning
    bool bagOpen = false; // looking inside Player 1's Quest Bag
    s8 bagCursor = 0;     // 0..8
};

Slot sSlots[COOP_PLAYERS]; // index 0 = Player 1 (never spawned), 1 = Player 2
Actor* sTaggedP1 = nullptr;
s32 sSceneFrames = 0;
u32 sFrameCounter = 0;
bool sHairPatched = false;
bool sControllersAssigned = false;
Input sEmptyInput = {};

const u32 kDefaultTunic[COOP_PLAYERS] = { 0x1E691B, 0xC8281E };
const u32 kDefaultHair[COOP_PLAYERS] = { 0xFFAD1B, 0x6E3C14 };

std::string Key(int player, const char* field) {
    return "gCoop.P" + std::to_string(player + 1) + "." + field;
}

bool Active() {
    return CVarGetInteger("gCoop.Enabled", 0) != 0;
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
    for (int i = 1; i < COOP_PLAYERS; i++) {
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

void ApplyHairPatches(bool on, bool force = false) {
    if (on == sHairPatched && !force) {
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
// LUS reads every connected gamepad into port 1 and ignores them all on the other ports. Co-op gives
// Player 2 a gamepad on port 2. The Fire TV remote and the on-screen/remote
// virtual controller always stay with Player 1. With only one gamepad, Player 1 plays with the
// remote and the gamepad goes to Player 2.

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

void AssignControllers(bool coop) {
    const int players = COOP_PLAYERS;
    const uint8_t kControllerPorts = 4; // every LUS port: a gamepad is kept off all but its owner's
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
        for (uint8_t port = 0; port < kControllerPorts; port++) {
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

void PlaceNearPlayer1(Player* p, Player* p1, int slot) {
    static const f32 kOffsets[COOP_PLAYERS][2] = { { 0, 0 }, { -45, -35 } };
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

// ---- Per-player items -------------------------------------------------------------------------
// Each extra Link has its own C and D-pad items, chosen in its own item menu (Start). While that
// Link updates, its items are swapped into gSaveContext.equips so the normal item code handles its
// buttons; the item bag and ammo stay shared. Only items whose effects belong to the Link using
// them are offered (no ocarina, bottles, masks, spells, lens or magic arrows: those act on the
// whole game).

const u8 kCoopItems[] = { ITEM_STICK,     ITEM_NUT,      ITEM_BOMB,     ITEM_BOMBCHU, ITEM_SLINGSHOT,
                          ITEM_BOOMERANG, ITEM_BOW,      ITEM_HOOKSHOT, ITEM_LONGSHOT, ITEM_HAMMER };
#define COOP_ITEM_BUTTONS 8 // buttonItems layout: 0 = B, 1..3 = C, 4..7 = D-pad

bool CoopItemAllowed(u8 item) {
    return std::find(std::begin(kCoopItems), std::end(kCoopItems), item) != std::end(kCoopItems);
}

bool CoopItemAgeOk(u8 item) {
    return CVarGetInteger(CVAR_CHEAT("TimelessEquipment"), 0) || gItemAgeReqs[item] == 9 /* AGE_REQ_NONE */ ||
           gItemAgeReqs[item] == gSaveContext.linkAge;
}

// What `item` resolves to right now: what's in its inventory slot (so a Hookshot becomes the
// Longshot once upgraded), or ITEM_NONE if it isn't owned or can't be used at this age.
u8 CoopUsableItem(u8 item) {
    if (item == ITEM_NONE || item >= ITEM_NONE_FE || SLOT(item) >= ARRAY_COUNT(gSaveContext.inventory.items)) {
        return ITEM_NONE;
    }
    u8 have = INV_CONTENT(item);
    if (have == ITEM_NONE || !CoopItemAllowed(have) || !CoopItemAgeOk(have)) {
        return ITEM_NONE;
    }
    return have;
}

void LoadItems(int slot) {
    Slot& s = sSlots[slot];
    s.itemsLoaded = true;
    std::fill(std::begin(s.items), std::end(s.items), (u8)ITEM_NONE);
    std::string text = CVarGetString(Key(slot, "Items").c_str(), "");
    size_t pos = 0;
    for (int i = 1; i < COOP_ITEM_BUTTONS && pos < text.size(); i++) {
        size_t comma = text.find(',', pos);
        std::string part = text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        int value = atoi(part.c_str());
        s.items[i] = (value > 0 && value < ITEM_NONE_FE && CoopItemAllowed((u8)value)) ? (u8)value : (u8)ITEM_NONE;
        if (comma == std::string::npos) {
            break;
        }
        pos = comma + 1;
    }
}

void SaveItems(int slot) {
    std::string text;
    for (int i = 1; i < COOP_ITEM_BUTTONS; i++) {
        if (i > 1) {
            text += ",";
        }
        text += std::to_string(sSlots[slot].items[i]);
    }
    CVarSetString(Key(slot, "Items").c_str(), text.c_str());
    Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
}

const u8* ItemsFor(int slot) {
    Slot& s = sSlots[slot];
    if (!s.itemsLoaded) {
        LoadItems(slot);
    }
    return s.items;
}

// Swapping an extra Link's items in and out of the save context around its update.
struct EquipSwap {
    u8 buttonItems[8];
    u8 cButtonSlots[7];
    u8 buttonStatus[9];
};
bool sItemsSwapped = false;

void SwapItemsIn(int slot, EquipSwap& saved) {
    SaveContext& sc = gSaveContext;
    memcpy(saved.buttonItems, sc.equips.buttonItems, sizeof(saved.buttonItems));
    memcpy(saved.cButtonSlots, sc.equips.cButtonSlots, sizeof(saved.cButtonSlots));
    memcpy(saved.buttonStatus, sc.buttonStatus, sizeof(saved.buttonStatus));

    // When the game has every C button off (shops, minigames, some rooms), items are off for
    // everyone; otherwise each player's own buttons are on.
    bool blocked = sc.buttonStatus[1] == BTN_DISABLED && sc.buttonStatus[2] == BTN_DISABLED &&
                   sc.buttonStatus[3] == BTN_DISABLED;
    const u8* items = ItemsFor(slot);
    for (int i = 1; i < COOP_ITEM_BUTTONS; i++) {
        u8 item = CoopUsableItem(items[i]);
        sc.equips.buttonItems[i] = item;
        sc.equips.cButtonSlots[i - 1] = (item == ITEM_NONE) ? SLOT_NONE : SLOT(item);
        u8 status = (blocked || item == ITEM_NONE) ? BTN_DISABLED : BTN_ENABLED;
        sc.buttonStatus[(i <= 3) ? i : i + 1] = status; // D-pad statuses sit at 5..8
    }
    sItemsSwapped = true;
}

void SwapItemsOut(const EquipSwap& saved) {
    SaveContext& sc = gSaveContext;
    memcpy(sc.equips.buttonItems, saved.buttonItems, sizeof(saved.buttonItems));
    memcpy(sc.equips.cButtonSlots, saved.cButtonSlots, sizeof(saved.cButtonSlots));
    memcpy(sc.buttonStatus, saved.buttonStatus, sizeof(saved.buttonStatus));
    sItemsSwapped = false;
}

// Things an extra Link spawns belong to it (see CouchCoop.h).
struct OwnedActor {
    Actor* actor;
    s8 slot;
};
OwnedActor sOwned[32];
int sOwnedCount = 0;
s8 sOwnerSlot = 0; // extra Link whose actions are running right now (0 = none)

struct OwnerFrame {
    Actor* head;
    s8 ownerSlot;
};
OwnerFrame sOwnerStack[8];
int sOwnerDepth = 0;

int FindOwned(const Actor* actor) {
    for (int i = 0; i < sOwnedCount; i++) {
        if (sOwned[i].actor == actor) {
            return i;
        }
    }
    return -1;
}

void ForgetOwned(int index) {
    sOwned[index] = sOwned[--sOwnedCount];
}

// An extra Link is leaving: whatever it was holding or had in flight goes with it.
void KillOwnedActors(int slot) {
    for (int i = sOwnedCount - 1; i >= 0; i--) {
        if (sOwned[i].slot == slot) {
            Actor* a = sOwned[i].actor;
            ForgetOwned(i);
            a->parent = nullptr;
            a->child = nullptr;
            Actor_Kill(a);
        }
    }
}

// ---- Item menu --------------------------------------------------------------------------------
// Start opens a small menu for that player (in their own half when split). Stick moves the cursor;
// pressing a C button or a D-pad direction puts the highlighted item on that button (pressing it
// again takes it off); A on "Warp to P1" warps back to Player 1; B or Start closes.

#define COOP_MENU_COLUMNS 5
#define COOP_PAUSE_MAIN 6 // pauseCtx.state while the pause menu is open and idle

void MenuSfx(u16 sfx) {
    Audio_PlaySoundGeneral(sfx, &gSfxDefaultPos, 4, &gSfxDefaultFreqAndVolScale, &gSfxDefaultFreqAndVolScale,
                           &gSfxDefaultReverb);
}

// Items this player can pick from right now, in menu order.
std::vector<u8> MenuItems() {
    std::vector<u8> list;
    for (u8 item : kCoopItems) {
        if (CoopUsableItem(item) == item) { // skips the Hookshot once it's the Longshot
            list.push_back(item);
        }
    }
    // Once Player 1 has found the Quest Bag it's always the last entry: it opens a view of what
    // Player 1 put in the bag.
    if (QuestBag_HasBag()) {
        list.push_back(ITEM_QUEST_BAG);
    }
    return list;
}

// What's in Quest Bag cell `cell` (Player 1 decides), and whether this player can put it on a button.
u8 BagItem(int cell) {
    return QuestBag_ItemAtPos(QUEST_BAG_FIRST_POS + cell);
}

bool BagItemAssignable(u8 item) {
    return item != ITEM_NONE && CoopUsableItem(item) == item;
}

// Button index (buttonItems layout) for an item button pressed this frame, or -1.
int PressedItemButton(const Input& in) {
    static const u16 kButtons[COOP_ITEM_BUTTONS] = { 0,       BTN_CLEFT, BTN_CDOWN, BTN_CRIGHT,
                                                     BTN_DUP, BTN_DDOWN, BTN_DLEFT, BTN_DRIGHT };
    for (int i = 1; i < COOP_ITEM_BUTTONS; i++) {
        if (CHECK_BTN_ALL(in.press.button, kButtons[i])) {
            return i;
        }
    }
    return -1;
}

void Warp(Player* p, Player* p1, int slot, PlayState* play);

// Stick direction to act on this frame (0 none, 1 right, 2 left, 3 up, 4 down): moves on the first
// push, then repeats while held.
s8 MenuStickMove(Slot& s, const Input& in) {
    s8 dir = 0;
    if (in.rel.stick_x > 40) {
        dir = 1;
    } else if (in.rel.stick_x < -40) {
        dir = 2;
    } else if (in.rel.stick_y > 40) {
        dir = 3;
    } else if (in.rel.stick_y < -40) {
        dir = 4;
    }
    if (dir == 0) {
        s.stickDir = 0;
        return 0;
    }
    if (dir != s.stickDir) {
        s.stickDir = dir;
        s.stickRepeat = 6;
        return dir;
    }
    if (--s.stickRepeat <= 0) {
        s.stickRepeat = 2;
        return dir;
    }
    return 0;
}

void AssignItem(int slot, int button, u8 item) {
    Slot& s = sSlots[slot];
    if (s.items[button] == item) {
        s.items[button] = ITEM_NONE; // same button again: take it off
    } else {
        for (int i = 1; i < COOP_ITEM_BUTTONS; i++) {
            if (s.items[i] == item || CoopUsableItem(s.items[i]) == item) {
                s.items[i] = ITEM_NONE; // an item sits on one button at a time
            }
        }
        s.items[button] = item;
    }
    s.menuMessage = 20;
    SaveItems(slot);
    MenuSfx(NA_SE_SY_DECIDE);
}

// Inside the Quest Bag: the stick moves over the 3x3 cells, C/D-pad puts an item this player can
// use on a button, A or B goes back to the item list.
void UpdateBagView(int slot, const Input& in) {
    Slot& s = sSlots[slot];
    if (!QuestBag_HasBag() || CHECK_BTN_ANY(in.press.button, BTN_A | BTN_B)) {
        s.bagOpen = false;
        MenuSfx(NA_SE_SY_CANCEL);
        return;
    }
    s8 dir = MenuStickMove(s, in);
    int col = s.bagCursor % QUEST_BAG_COLS, row = s.bagCursor / QUEST_BAG_COLS;
    if (dir == 1) {
        col = (col + 1) % QUEST_BAG_COLS;
    } else if (dir == 2) {
        col = (col + QUEST_BAG_COLS - 1) % QUEST_BAG_COLS;
    } else if (dir == 3) {
        row = (row + QUEST_BAG_ROWS - 1) % QUEST_BAG_ROWS;
    } else if (dir == 4) {
        row = (row + 1) % QUEST_BAG_ROWS;
    }
    if (row * QUEST_BAG_COLS + col != s.bagCursor) {
        s.bagCursor = (s8)(row * QUEST_BAG_COLS + col);
        MenuSfx(NA_SE_SY_CURSOR);
    }
    int button = PressedItemButton(in);
    if (button > 0) {
        u8 item = BagItem(s.bagCursor);
        if (BagItemAssignable(item)) {
            AssignItem(slot, button, item);
        } else {
            MenuSfx(NA_SE_SY_ERROR);
        }
    }
}

void UpdateItemMenu(PlayState* play, int slot, Player* p, Player* p1, const Input& in) {
    Slot& s = sSlots[slot];
    std::vector<u8> items = MenuItems();
    int count = (int)items.size() + 1; // + "Warp to P1"
    s.cursor = std::clamp<s8>(s.cursor, 0, (s8)(count - 1));
    if (s.menuMessage > 0) {
        s.menuMessage--;
    }

    if (CHECK_BTN_ANY(in.press.button, BTN_START)) {
        s.menuOpen = false;
        s.bagOpen = false;
        MenuSfx(NA_SE_SY_CANCEL);
        return;
    }
    if (s.bagOpen) {
        UpdateBagView(slot, in);
        return;
    }
    if (CHECK_BTN_ANY(in.press.button, BTN_B)) {
        s.menuOpen = false;
        MenuSfx(NA_SE_SY_CANCEL);
        return;
    }

    s8 dir = MenuStickMove(s, in);
    if (dir != 0) {
        int warpIndex = count - 1;
        int c = s.cursor;
        int itemCount = (int)items.size();
        if (dir == 1 && c < warpIndex) {
            c++;
        } else if (dir == 2 && c > 0) {
            c--;
        } else if (dir == 3) { // up
            if (c == warpIndex) {
                c = itemCount > 0 ? ((itemCount - 1) / COOP_MENU_COLUMNS) * COOP_MENU_COLUMNS : c;
            } else if (c >= COOP_MENU_COLUMNS) {
                c -= COOP_MENU_COLUMNS;
            }
        } else if (dir == 4) { // down
            c = (c + COOP_MENU_COLUMNS < itemCount) ? c + COOP_MENU_COLUMNS : warpIndex;
        }
        if (c != s.cursor) {
            s.cursor = (s8)c;
            MenuSfx(NA_SE_SY_CURSOR);
        }
    }

    bool onWarp = s.cursor == count - 1;
    if (onWarp) {
        if (CHECK_BTN_ALL(in.press.button, BTN_A)) {
            if (Player1Ready(play, p1)) {
                Warp(p, p1, slot, play);
                s.menuOpen = false;
                MenuSfx(NA_SE_SY_DECIDE);
            } else {
                MenuSfx(NA_SE_SY_ERROR);
            }
        }
        return;
    }

    if (items[s.cursor] == ITEM_QUEST_BAG) {
        if (CHECK_BTN_ALL(in.press.button, BTN_A)) {
            s.bagOpen = true;
            s.stickDir = 0;
            MenuSfx(NA_SE_SY_DECIDE);
        } else if (PressedItemButton(in) > 0) {
            MenuSfx(NA_SE_SY_ERROR); // the bag itself doesn't go on a button
        }
        return;
    }

    int button = PressedItemButton(in);
    if (button > 0) {
        AssignItem(slot, button, items[s.cursor]);
    }
}

// Downed players (see "Downed and reviving" below).
struct DownState {
    bool down = false;
    s16 progress = 0; // frames A has been held by a reviver
};
DownState sDown[COOP_PLAYERS]; // by player index (0 = Player 1)

// ---- Carrying each other ----------------------------------------------------------------------
// Any player can walk up to another and press A to lift them overhead like a pot, then press A
// again to throw them (moving) or set them down (standing). The player being carried can press A
// to wriggle free. Lifting, carrying, throwing and setting down are the game's own pot-carrying
// code: the other Link is offered as something to lift. While carried, that Link's own update is
// skipped (the carrier holds it in place); once let go it flies until it lands.

enum CarryMode : u8 { CARRY_NONE, CARRY_HELD, CARRY_FLYING };
struct CarryState {
    CarryMode mode = CARRY_NONE;
    s16 timer = 0;
};
CarryState sCarry[COOP_PLAYERS]; // by player index (0 = Player 1)

// Player index of a Link (0 = Player 1), or -1.
int LinkIndex(PlayState* play, const Player* p) {
    if (p == nullptr) {
        return -1;
    }
    int slot = SlotForActor(p);
    if (slot >= 1) {
        return slot;
    }
    return (p->actor.category == ACTORCAT_PLAYER) ? 0 : -1;
}

Player* LinkAt(PlayState* play, int index) {
    Player* p = (index == 0) ? GET_PLAYER(play) : sSlots[index].actor;
    return (p != nullptr && p->actor.update != nullptr) ? p : nullptr;
}

const u32 kCarryBusyFlags = PLAYER_STATE1_DEAD | PLAYER_STATE1_CHARGING_SPIN_ATTACK | PLAYER_STATE1_HANGING_OFF_LEDGE |
                            PLAYER_STATE1_CLIMBING_LEDGE | PLAYER_STATE1_JUMPING | PLAYER_STATE1_FREEFALL |
                            PLAYER_STATE1_FIRST_PERSON | PLAYER_STATE1_CLIMBING_LADDER | PLAYER_STATE1_CARRYING_ACTOR |
                            PLAYER_STATE1_IN_CUTSCENE | PLAYER_STATE1_ON_HORSE | PLAYER_STATE1_IN_WATER |
                            PLAYER_STATE1_TALKING | PLAYER_STATE1_GETTING_ITEM | PLAYER_STATE1_LOADING |
                            PLAYER_STATE1_DAMAGED;

bool FreeToCarryOrBeCarried(PlayState* play, Player* p, int index) {
    return sCarry[index].mode == CARRY_NONE && !sDown[index].down && !(p->stateFlags1 & kCarryBusyFlags) && p->heldActor == nullptr &&
           p->actor.parent == nullptr && Player_GetExplosiveHeld(p) < 0 && !(index >= 1 && sSlots[index].menuOpen);
}

// Downed players can be lifted too (they stay lying down while carried).
bool CanBeLifted(PlayState* play, Player* t, int index) {
    if (sCarry[index].mode != CARRY_NONE || t->actor.parent != nullptr) {
        return false;
    }
    return sDown[index].down || FreeToCarryOrBeCarried(play, t, index);
}

// Offer the nearest other player in front of `carrier` as something it can lift with A. Called
// just before the carrier's player code runs (Player 1: at the end of the previous frame).
void OfferOtherPlayers(PlayState* play, Player* carrier) {
    int ci = LinkIndex(play, carrier);
    if (ci < 0 || !FreeToCarryOrBeCarried(play, carrier, ci) || play->csCtx.state != CS_STATE_IDLE) {
        return;
    }
    for (int ti = 0; ti < COOP_PLAYERS; ti++) {
        Player* t = (ti == ci) ? nullptr : LinkAt(play, ti);
        if (t == nullptr || !CanBeLifted(play, t, ti) || !(t->actor.bgCheckFlags & 1)) {
            continue;
        }
        if (ti == 0 && (Player_InCsMode(play) || play->msgCtx.msgMode != MSGMODE_NONE)) {
            continue;
        }
        if (Math_Vec3f_DistXZ(&carrier->actor.world.pos, &t->actor.world.pos) >= 50.0f ||
            fabsf(t->actor.world.pos.y - carrier->actor.world.pos.y) >= 20.0f) {
            continue;
        }
        s16 yawToward = Math_Vec3f_Yaw(&carrier->actor.world.pos, &t->actor.world.pos);
        s32 yawDiff = ABS((s16)(yawToward - carrier->actor.shape.rot.y));
        if (carrier->interactRangeActor != nullptr && carrier->interactRangeActor != &t->actor &&
            carrier->getItemDirection <= yawDiff) {
            continue; // something else in front is a better match
        }
        if (yawDiff >= 0x6000) {
            continue;
        }
        carrier->getItemId = GI_NONE;
        carrier->interactRangeActor = &t->actor;
        carrier->getItemDirection = yawDiff;
    }
}

const Input* InputForIndex(PlayState* play, int index) {
    return &play->state.input[index];
}

void LandFromCarry(PlayState* play, Player* t, CarryState& c) {
    c.mode = CARRY_NONE;
    c.timer = 0;
    t->actor.speedXZ = 0.0f;
    t->actor.velocity.x = t->actor.velocity.y = t->actor.velocity.z = 0.0f;
    t->linearVelocity = 0.0f;
    t->yaw = t->actor.shape.rot.y;
    if (!sDown[LinkIndex(play, t)].down) {
        play->func_11D54(t, play); // back to standing (a downed player keeps lying there)
    }
}

// Returns true when this Link is being carried or is in the air after being let go; its own
// update is skipped for that frame.
bool UpdateCarriedLink(PlayState* play, Player* t) {
    int index = LinkIndex(play, t);
    if (index < 0) {
        return false;
    }
    CarryState& c = sCarry[index];
    Actor* parent = t->actor.parent;
    bool held = parent != nullptr && parent->id == ACTOR_PLAYER && ((Player*)parent)->heldActor == &t->actor;

    if (held) {
        Player* carrier = (Player*)parent;
        if (c.mode != CARRY_HELD) {
            c.mode = CARRY_HELD;
            Player_PlaySfx(&t->actor, NA_SE_VO_LI_DAMAGE_S);
        }
        // The carrier's draw puts this Link in its hands; face the same way and stay still.
        t->actor.speedXZ = 0.0f;
        t->actor.velocity.x = t->actor.velocity.y = t->actor.velocity.z = 0.0f;
        t->linearVelocity = 0.0f;
        t->actor.shape.rot.y = t->actor.world.rot.y = t->yaw = carrier->actor.shape.rot.y;

        // A: wriggle free and hop down behind the carrier (not while down).
        if (!sDown[index].down && CHECK_BTN_ALL(InputForIndex(play, index)->press.button, BTN_A) &&
            !(index >= 1 && sSlots[index].menuOpen)) {
            Player_DetachHeldActor(play, carrier);
            t->actor.parent = nullptr;
            t->actor.world.rot.y = carrier->actor.shape.rot.y + 0x8000;
            t->actor.speedXZ = 3.0f;
            t->actor.velocity.y = 6.0f;
            c.mode = CARRY_FLYING;
            c.timer = 0;
            Player_PlaySfx(&t->actor, NA_SE_PL_JUMP);
        }
        return true;
    }

    if (c.mode == CARRY_HELD) {
        // Let go: thrown (the carrier set speed and direction) or set down (no speed).
        t->actor.parent = nullptr;
        c.mode = CARRY_FLYING;
        c.timer = 0;
    }
    if (c.mode == CARRY_FLYING) {
        c.timer++;
        t->actor.gravity = -1.2f;
        t->actor.minVelocityY = -20.0f;
        Actor_MoveXZGravity(&t->actor);
        Actor_UpdateBgCheckInfo(play, &t->actor, 26.0f, 14.0f, 50.0f, 0x1D);
        bool landed = (t->actor.bgCheckFlags & 1) && t->actor.velocity.y <= 0.0f && c.timer > 1;
        bool water = (t->actor.bgCheckFlags & 0x20) != 0;
        if (landed || water || c.timer > 60) {
            if (landed) {
                Player_PlaySfx(&t->actor, NA_SE_PL_LAND);
            }
            LandFromCarry(play, t, c);
            return landed && !water; // in water or after a long fall the player code takes over now
        }
        return true;
    }
    return false;
}

// A carrier is leaving (knocked out or gone): drop whoever it held.
void DropCarried(Player* carrier) {
    Actor* held = carrier->heldActor;
    if (held != nullptr && held->id == ACTOR_PLAYER && held->parent == &carrier->actor) {
        held->parent = nullptr;
        carrier->heldActor = nullptr;
        carrier->actor.child = nullptr;
    }
}

// ---- Downed and reviving ----------------------------------------------------------------------
// A player who runs out of hearts falls down instead of leaving (or, for Player 1, instead of the
// game ending) as long as someone else is still standing. Anyone standing can revive them by
// holding A next to them for 3 seconds; a prompt shows when they're close enough. When everyone is
// down, Player 1's normal death runs: fairy, then game over.

#define COOP_REVIVE_FRAMES 60   // 3 s at 20 logic frames per second
#define COOP_REVIVE_RANGE 70.0f


bool IsStanding(PlayState* play, int index) {
    Player* p = LinkAt(play, index);
    if (p == nullptr || sDown[index].down) {
        return false;
    }
    return (index == 0) ? gSaveContext.health > 0 : sSlots[index].health > 0;
}

bool AnyoneElseStanding(PlayState* play, int index) {
    for (int i = 0; i < COOP_PLAYERS; i++) {
        if (i != index && IsStanding(play, i)) {
            return true;
        }
    }
    return false;
}

void GoDown(PlayState* play, Player* p, int index) {
    sDown[index] = { true, 0 };
    DropCarried(p);
    p->actor.speedXZ = 0.0f;
    p->linearVelocity = 0.0f;
    p->actor.velocity.x = p->actor.velocity.z = 0.0f;
    LinkAnimation_Change(play, &p->skelAnime, (LinkAnimationHeader*)gPlayerAnim_link_derth_rebirth, 1.0f, 0.0f,
                         84.0f, ANIMMODE_ONCE, -6.0f);
    Player_PlaySfx(&p->actor, NA_SE_VO_LI_DOWN);
    if (index >= 1) {
        sSlots[index].menuOpen = false;
        sSlots[index].tagState = 2;
    }
    TagActor(&p->actor, index, true);
}

// While down: just finish the fall animation and lie there. Gravity keeps them on the floor.
void UpdateDowned(PlayState* play, Player* p) {
    LinkAnimation_Update(play, &p->skelAnime);
    p->actor.gravity = -1.0f;
    p->actor.speedXZ = 0.0f;
    Actor_MoveXZGravity(&p->actor);
    Actor_UpdateBgCheckInfo(play, &p->actor, 26.0f, 14.0f, 50.0f, 0x1D);
}

void Revive(PlayState* play, int index) {
    Player* p = LinkAt(play, index);
    sDown[index] = {};
    if (p == nullptr) {
        return;
    }
    if (index == 0) {
        gSaveContext.health = std::max<s16>(16, (gSaveContext.healthCapacity / 2) & ~0xF);
    } else {
        sSlots[index].health = std::max<s16>(16, (MaxHealth() / 2) & ~0xF);
        sSlots[index].tagState = -1; // name tag refreshed on its next update
    }
    if (index == 0) {
        TagActor(&p->actor, 0, false);
    }
    p->invincibilityTimer = 30;
    play->func_11D54(p, play); // stand back up
    MenuSfx(NA_SE_SY_CORRECT_CHIME);
}

// Everyone is down: let Player 1's own death sequence take over.
void EveryoneDown(PlayState* play) {
    sDown[0] = {};
    gSaveContext.health = 0;
}

// The downed player `reviver` (by index) is close enough to revive, or -1.
int ReviveTarget(PlayState* play, int reviver) {
    Player* r = LinkAt(play, reviver);
    if (r == nullptr || !IsStanding(play, reviver) || sCarry[reviver].mode != CARRY_NONE ||
        (r->stateFlags1 & (PLAYER_STATE1_CARRYING_ACTOR | PLAYER_STATE1_IN_CUTSCENE | PLAYER_STATE1_IN_WATER |
                           PLAYER_STATE1_TALKING | PLAYER_STATE1_ON_HORSE)) ||
        (reviver >= 1 && sSlots[reviver].menuOpen)) {
        return -1;
    }
    int best = -1;
    f32 bestDist = COOP_REVIVE_RANGE;
    for (int d = 0; d < COOP_PLAYERS; d++) {
        // Only someone lying on the ground: not while carried or in the air.
        Player* t = (d == reviver || !sDown[d].down || sCarry[d].mode != CARRY_NONE) ? nullptr : LinkAt(play, d);
        if (t == nullptr || fabsf(t->actor.world.pos.y - r->actor.world.pos.y) > 40.0f) {
            continue;
        }
        f32 dist = Math_Vec3f_DistXZ(&r->actor.world.pos, &t->actor.world.pos);
        if (dist < bestDist) {
            bestDist = dist;
            best = d;
        }
    }
    return best;
}

// Next to a downed player, A means two things: a tap lifts them (like any carry), holding it revives
// them. A is held back from the player code while it's down and handed over as a press when it's
// released quickly.
#define COOP_TAP_FRAMES 8 // released within 0.4 s = a tap
s16 sAHeldFrames[COOP_PLAYERS];

void FilterReviverInput(PlayState* play, int index, Input* input) {
    bool nearDowned = ReviveTarget(play, index) >= 0;
    s16& held = sAHeldFrames[index];
    if (!nearDowned && held == 0) {
        return;
    }
    if (CHECK_BTN_ALL(input->cur.button, BTN_A)) {
        held++;
        input->cur.button &= ~BTN_A;
        input->press.button &= ~BTN_A;
        return;
    }
    if (held > 0 && held <= COOP_TAP_FRAMES) {
        input->press.button |= BTN_A; // tap: lift them
    }
    held = 0;
}

// Once per frame: count up while someone holds A next to a downed player.
void UpdateRevives(PlayState* play) {
    if (play->pauseCtx.state != 0 || play->pauseCtx.debugState != 0 || play->csCtx.state != CS_STATE_IDLE ||
        gSaveContext.gameMode != GAMEMODE_NORMAL) {
        return;
    }
    bool helped[COOP_PLAYERS] = {};
    for (int r = 0; r < COOP_PLAYERS; r++) {
        int d = ReviveTarget(play, r);
        if (d >= 0 && CHECK_BTN_ALL(play->state.input[r].cur.button, BTN_A)) {
            helped[d] = true;
        }
    }
    for (int d = 0; d < COOP_PLAYERS; d++) {
        if (!sDown[d].down) {
            continue;
        }
        if (LinkAt(play, d) == nullptr) {
            sDown[d] = {}; // gone (scene change): comes back fresh
            continue;
        }
        if (helped[d]) {
            if (++sDown[d].progress >= COOP_REVIVE_FRAMES) {
                Revive(play, d);
            } else if (sDown[d].progress % 10 == 1) {
                MenuSfx(NA_SE_SY_CURSOR);
            }
        } else {
            sDown[d].progress = 0;
        }
    }
    // Nobody left standing: game over (Player 1's death, fairy first).
    if (sDown[0].down && !AnyoneElseStanding(play, 0)) {
        EveryoneDown(play);
    }
}

// ---- Character skins --------------------------------------------------------------------------
// Young Link can look like Saria, Mido or Malon (per player: gCoop.P<n>.ChildModel). The character
// is put on Link's own skeleton: Link is drawn as usual except his body pieces, so his animations,
// hands, sword, shield, items and masks all stay, and the character's body pieces are drawn on
// Link's matching joints (thighs on thighs, arms on arms...). Character pieces with no Link
// counterpart (Malon's dress) hang from their parent in the character's own resting pose. Heads
// do too: the characters' head pieces face a different way than Link's head joint (on his joint
// they bent forward as if the neck snapped), so they sit on the chest the way the character holds it.

struct SkinLimbRole {
    const char* dl;  // part of the character's display list name
    u8 linkLimb;     // PLAYER_LIMB_* it follows
    bool draw;       // false: only placed (hands: Link's hands, which hold the weapons, are drawn instead)
};

struct SkinDef {
    const char* id;
    const char* skeleton;
    const char* restAnim; // pose for the pieces that don't follow Link
    SkinLimbRole roles[20];
    const char* eyes[3];  // open, half, closed
    u8 eyeSegs[2];        // segments that take the eye texture (0 = unused)
    const char* mouth;
    u8 mouthSeg;
};

#define SKIN_LEGS(waist, rThigh, rShin, rFoot, lThigh, lShin, lFoot)                                         \
    { waist, PLAYER_LIMB_WAIST, true }, { rThigh, PLAYER_LIMB_R_THIGH, true }, { rShin, PLAYER_LIMB_R_SHIN, true }, \
        { rFoot, PLAYER_LIMB_R_FOOT, true }, { lThigh, PLAYER_LIMB_L_THIGH, true },                         \
        { lShin, PLAYER_LIMB_L_SHIN, true }, { lFoot, PLAYER_LIMB_L_FOOT, true }

const SkinDef kSkins[] = {
    { "saria",
      gSariaSkel,
      gSariaWaitArmsToSideAnim,
      { SKIN_LEGS("gSariaWaistDL", "gSariaRightThighDL", "gSariaRightShinDL", "gSariaRightFootDL",
                  "gSariaLeftThighDL", "gSariaLeftShinDL", "gSariaLeftFootDL"),
        { "gSariaChestDL", PLAYER_LIMB_TORSO, true },
        { "gSariaRightShoulderDL", PLAYER_LIMB_R_SHOULDER, true },
        { "gSariaRightArmDL", PLAYER_LIMB_R_FOREARM, true },
        { "gSariaRightHand", PLAYER_LIMB_R_HAND, false },
        { "gSariaLeftShoulderDL", PLAYER_LIMB_L_SHOULDER, true },
        { "gSariaLeftArmDL", PLAYER_LIMB_L_FOREARM, true },
        { "gSariaLeftHandDL", PLAYER_LIMB_L_HAND, false } },
      { gSariaEyeOpenTex, gSariaEyeHalfTex, gSariaEyeClosedTex },
      { 0x08, 0x09 },
      gSariaMouthClosed2Tex,
      0x0A },
    { "mido",
      gMidoSkel,
      gMidoHandsOnHipsIdleAnim,
      { SKIN_LEGS("gMidoWaistDL", "gMidoRightThighDL", "gMidoRightLegDL", "gMidoRightFootDL", "gMidoLeftThighDL",
                  "gMidoLeftLegDL", "gMidoLeftFootDL"),
        { "gMidoTorsoDL", PLAYER_LIMB_TORSO, true },
        { "gMidoRightUpperArmDL", PLAYER_LIMB_R_SHOULDER, true },
        { "gMidoRightForearmDL", PLAYER_LIMB_R_FOREARM, true },
        { "gMidoRightHandDL", PLAYER_LIMB_R_HAND, false },
        { "gMidoLeftUpperArmDL", PLAYER_LIMB_L_SHOULDER, true },
        { "gMidoLeftForearmDL", PLAYER_LIMB_L_FOREARM, true },
        { "gMidoLeftHandDL", PLAYER_LIMB_L_HAND, false } },
      { gMidoEyeOpenTex, gMidoEyeHalfTex, gMidoEyeClosedTex },
      { 0x08, 0 },
      nullptr,
      0 },
    { "malon",
      gMalonChildSkel,
      gMalonChildIdleAnim,
      { { "gMalonChildDressUpperDL", PLAYER_LIMB_WAIST, true },
        { "gMalonChildRightThighDL", PLAYER_LIMB_R_THIGH, true },
        { "gMalonChildRightShinDL", PLAYER_LIMB_R_SHIN, true },
        { "gMalonChildRightFoorDL", PLAYER_LIMB_R_FOOT, true }, // sic: the game's own name
        { "gMalonChildLeftThighDL", PLAYER_LIMB_L_THIGH, true },
        { "gMalonChildLeftShinDL", PLAYER_LIMB_L_SHIN, true },
        { "gMalonChildLeftFootDL", PLAYER_LIMB_L_FOOT, true },
        { "gMalonChildChestDL", PLAYER_LIMB_TORSO, true },
        { "gMalonChildRightShoulderDL", PLAYER_LIMB_R_SHOULDER, true },
        { "gMalonChildRightArmDL", PLAYER_LIMB_R_FOREARM, true },
        { "gMalonChildRightHandDL", PLAYER_LIMB_R_HAND, false },
        { "gMalonChildLeftShoulderDL", PLAYER_LIMB_L_SHOULDER, true },
        { "gMalonChildLeftArmDL", PLAYER_LIMB_L_FOREARM, true },
        { "gMalonChildLeftHandDL", PLAYER_LIMB_L_HAND, false } },
      { gMalonChildEyeOpenTex, gMalonChildEyeHalfTex, gMalonChildEyeClosedTex },
      { 0x08, 0 },
      gMalonChildNeutralMouthTex,
      0x09 },
};

// Per-character color options (gCoop.P<n>.<Character>.<Part> = 0xRRGGBB, or -1/unset for the
// character's own colors). A part is the textures it's made of; while those are drawn, the game's
// grayscale tint (the same one Link's hair color uses) turns them into the chosen color.
struct SkinTintPart {
    const char* part;          // CVar suffix: Hair, Outfit, Boots
    const char* textures[6];   // texture names (matched inside the texture's path)
};
struct SkinTints {
    const char* skinId;   // matches SkinDef::id
    const char* cvarName; // gCoop.P<n>.<cvarName>.<part>
    SkinTintPart parts[3];
    // Hair modeled as plain polygons colored with a primitive color (Mido's bangs and mullet):
    // which primitive colors are the hair's. nullptr: none.
    bool (*isHairColor)(u8 r, u8 g, u8 b);
};

// Mido's orange hair (not his skin, which is lighter and has more blue, or his green clothes).
bool IsMidoHairColor(u8 r, u8 g, u8 b) {
    return r >= 140 && b < 110 && r - g >= 45 && g < 190;
}
const SkinTints kSkinTints[] = {
    { "saria",
      "Saria",
      { { "Hair", { "gSariaHairTex" } },
        { "Outfit", { "gSariaGreenTex", "gSariaTorsoTex", "gSariaSleeveTex", "gSariaUnkGreenTex", "gSariaCollarTex" } },
        { "Boots", { "gSariaBootsTex" } } },
      nullptr },
    { "mido",
      "Mido",
      { { "Hair", { "gMidoHairCurl1Tex", "gMidoHairCurl2Tex", "gMidoGradientTex" } },
        { "Outfit", { "gMidoClothesTex", "gMidoPantsTex" } },
        { "Boots", { "gMidoShoeTex" } } },
      IsMidoHairColor },
};

struct SkinState {
    int def = -1;
    bool ready = false;
    SkelAnime skel; // the character's own skeleton in its resting pose
    s16 blinkTimer = 40;
    u8 eye = 0;
    u32 lastFrame = 0xFFFFFFFF;
};
SkinState sSkins[COOP_PLAYERS]; // by player index

// Link's joint matrices, captured while his skeleton is drawn (see CouchCoop_SkinLimb).
bool sSkinCapturing = false;
MtxF sLinkLimbMtx[PLAYER_LIMB_MAX];
bool sLinkLimbSeen[PLAYER_LIMB_MAX];

// ---- Imported characters ----------------------------------------------------------------------
// Characters imported in the launcher (SOH/coop_characters/<id>.cpsk, picked as "custom:<id>" for
// Young or Adult Link). The file has the model cut into pieces, each following one of Link's
// joints, with 64x64 texture tiles. To place a piece on its joint the game needs where that joint
// sits in Link's standing pose ("binding"): it watches a Link with a character standing still for
// a moment, records his joints, and from then on draws the character's pieces on them (Link shows
// as himself until then, about half a second after spawning).

struct CustomGroup {
    u8 limb, tile;
    std::vector<f32> verts; // 8 per corner: x y z (height 1), s t (0..1), nx ny nz
    std::vector<u16> tris;
};
struct CustomBuilt {
    bool ready = false;
    std::vector<std::vector<Vtx>> vtx;           // per group
    std::vector<Gfx> dl[PLAYER_LIMB_MAX];        // per Link limb, empty when nothing follows it
};
struct CustomSkin {
    bool loaded = false, failed = false;
    std::string name;
    std::vector<std::vector<u16>> tiles; // RGBA5551, big endian like N64 textures
    std::vector<CustomGroup> groups;
    CustomBuilt built[2];                // by age (0 adult, 1 child)
};
std::map<std::string, CustomSkin> sCustomSkins;

// Link's joints relative to his actor in his standing pose, by age.
MtxF sBindRel[2][PLAYER_LIMB_MAX];
bool sBindReady[2] = { false, false };
bool sBindSeen[2][PLAYER_LIMB_MAX];
s16 sStillFrames[COOP_PLAYERS];
MtxF sSkinActorMtx;

#define SKIN_CUSTOM_BASE 1000
std::vector<std::string> sCustomIds; // SkinFor code - SKIN_CUSTOM_BASE -> id

// ---- Play-as models ---------------------------------------------------------------------------
// Link models from mods (see soh/dank_assets/playas): MM Link and Donald Duck (ModLoader64 "play as" mods) and
// Classic Young / Adult Link (SoH model mods). They are Link's own skeleton with other pieces, so Link is drawn
// as usual and each piece is swapped for the model's: body pieces by joint, and the hands, sheath, items and
// masks Link's draw picks by which of Link's own display lists it picked (a fist holding the Kokiri Sword becomes
// the model's fist holding its sword, and so on). Link's joints sit where the model's skeleton puts them
// (PlayasJoints.h), the model's face textures replace Link's eyes and mouth (segments 8 and 9), and a model can
// recolour Link's own pieces it keeps by swapping their palettes (Classic Adult Link's hands).
#define SKIN_PLAYAS_BASE 2000

// The palettes Classic Adult Link's hands.otr recolours (Link's hands, gauntlets, boots and belt).
const char* const kClassicAdultPalettes[] = { "object_link_boyTLUT_005400", "object_link_boyTLUT_005800",
                                              "object_link_boyTLUT_00CD48", "object_link_boyTLUT_00CF50", nullptr };

struct PlayasDef {
    const char* id;              // gCoop.P<n>.ChildModel / AdultModel
    s32 age;                     // LINK_AGE_CHILD or LINK_AGE_ADULT
    const char* object;          // objects/<object>/gPlayas_<piece> in dank.o2r
    bool face;                   // has gPlayasEye<0-7>Tex / gPlayasMouth<0-3>Tex
    const char* const* palettes; // Link's palettes (object_link_boy / object_link_child) it has its own of, or null
};
const PlayasDef kPlayas[] = {
    { "mmlink", LINK_AGE_CHILD, "dank_playas_mmlink", true, nullptr },
    { "donald", LINK_AGE_CHILD, "dank_playas_donald", false, nullptr },
    { "classic", LINK_AGE_CHILD, "dank_classic_child", true, nullptr },
    { "classic", LINK_AGE_ADULT, "dank_classic_adult", true, kClassicAdultPalettes },
};

// Link's body joints -> the model's piece (hands and sheath go by display list, below).
const std::pair<int, const char*> kPlayasLimbs[] = {
    { PLAYER_LIMB_WAIST, "WAIST" },         { PLAYER_LIMB_R_THIGH, "RTHIGH" },
    { PLAYER_LIMB_R_SHIN, "RSHIN" },        { PLAYER_LIMB_R_FOOT, "RFOOT" },
    { PLAYER_LIMB_L_THIGH, "LTHIGH" },      { PLAYER_LIMB_L_SHIN, "LSHIN" },
    { PLAYER_LIMB_L_FOOT, "LFOOT" },        { PLAYER_LIMB_HEAD, "HEAD" },
    { PLAYER_LIMB_HAT, "HAT" },             { PLAYER_LIMB_COLLAR, "COLLAR" },
    { PLAYER_LIMB_L_SHOULDER, "LSHOULDER" }, { PLAYER_LIMB_L_FOREARM, "LFOREARM" },
    { PLAYER_LIMB_R_SHOULDER, "RSHOULDER" }, { PLAYER_LIMB_R_FOREARM, "RFOREARM" },
    { PLAYER_LIMB_TORSO, "TORSO" },
};

// Young Link's own display lists -> the model's piece. Near and far versions both.
const std::pair<const char*, const char*> kPlayasPieces[] = {
    // Left hand
    { gLinkChildLeftHandNearDL, "LHAND" },
    { gLinkChildLeftHandFarDL, "LHAND" },
    { gLinkChildLeftFistNearDL, "LFIST" },
    { gLinkChildLeftFistFarDL, "LFIST" },
    { gLinkChildLeftFistAndKokiriSwordNearDL, "LFIST_SWORD" },
    { gLinkChildLeftFistAndKokiriSwordFarDL, "LFIST_SWORD" },
    { gLinkChildLeftHandHoldingMasterSwordDL, "LHAND_PEDESTALSWORD" },
    { gLinkChildLeftFistAndBoomerangNearDL, "LFIST_BOOMERANG" },
    { gLinkChildLeftFistAndBoomerangFarDL, "LFIST_BOOMERANG" },
    { gLinkChildLeftHandUpNearDL, "LHAND_BOTTLE" },
    // Right hand
    { gLinkChildRightHandNearDL, "RHAND" },
    { gLinkChildRightHandFarDL, "RHAND" },
    { gLinkChildRightHandClosedNearDL, "RFIST" },
    { gLinkChildRightHandClosedFarDL, "RFIST" },
    { gLinkChildRightFistAndDekuShieldNearDL, "RFIST_SHIELD_DEKU" },
    { gLinkChildRightFistAndDekuShieldFarDL, "RFIST_SHIELD_DEKU" },
    { gLinkChildRightHandHoldingSlingshotNearDL, "RFIST_SLINGSHOT" },
    { gLinkChildRightHandHoldingSlingshotFarDL, "RFIST_SLINGSHOT" },
    { gLinkChildRightHandHoldingFairyOcarinaNearDL, "RHAND_OCARINA_FAIRY" },
    { gLinkChildRightHandHoldingFairyOcarinaFarDL, "RHAND_OCARINA_FAIRY" },
    { gLinkChildRightHandAndOotNearDL, "RHAND_OCARINA_TIME" },
    { gLinkChildRightHandHoldingOOTFarDL, "RHAND_OCARINA_TIME" },
    // Sheath, sword and shield on the back
    { gLinkChildSwordAndSheathNearDL, "SWORD_SHEATHED" },
    { gLinkChildSwordAndSheathFarDL, "SWORD_SHEATHED" },
    { gLinkChildDekuShieldSwordAndSheathNearDL, "SWORD_SHIELD_DEKU" },
    { gLinkChildDekuShieldSwordAndSheathFarDL, "SWORD_SHIELD_DEKU" },
    { gLinkChildHylianShieldSwordAndSheathNearDL, "SWORD_SHIELD_HYLIAN" },
    { gLinkChildHylianShieldSwordAndSheathFarDL, "SWORD_SHIELD_HYLIAN" },
    { gLinkChildSheathNearDL, "SWORD_SHEATH" },
    { gLinkChildSheathFarDL, "SWORD_SHEATH" },
    { gLinkChildDekuShieldAndSheathNearDL, "SHEATH0_DEKU" },
    { gLinkChildDekuShieldAndSheathFarDL, "SHEATH0_DEKU" },
    { gLinkChildHylianShieldAndSheathNearDL, "SHEATH0_HYLIAN" },
    { gLinkChildHylianShieldAndSheathFarDL, "SHEATH0_HYLIAN" },
    { gLinkChildDekuShieldWithMatrixDL, "SHIELD_DEKU_ODD" },
    // Items and gear drawn on their own
    { gLinkChildLinkDekuStickDL, "DEKU_STICK" },
    { gLinkChildBottleDL, "BOTTLE" },
    { gLinkChildSlingshotStringDL, "SLINGSHOT_STRING" },
    { gLinkChildGoronBraceletDL, "GORON_BRACELET" },
    // Masks
    { gLinkChildKeatonMaskDL, "MASK_KEATON" },
    { gLinkChildSkullMaskDL, "MASK_SKULL" },
    { gLinkChildSpookyMaskDL, "MASK_SPOOKY" },
    { gLinkChildBunnyHoodDL, "MASK_BUNNY" },
    { gLinkChildGoronMaskDL, "MASK_GORON" },
    { gLinkChildZoraMaskDL, "MASK_ZORA" },
    { gLinkChildGerudoMaskDL, "MASK_GERUDO" },
    { gLinkChildMaskOfTruthDL, "MASK_TRUTH" },
};

struct PlayasState {
    bool resolved = false;
    bool ok = false;
    Gfx* limbs[PLAYER_LIMB_MAX] = {};
    const PlayasJoints* joints = nullptr;
    std::unordered_map<const Gfx*, Gfx*> byPointer; // Link's loaded display list -> the model's
    std::unordered_map<std::string, Gfx*> byName;   // Link's display list path -> the model's
    std::unordered_map<uint64_t, uint64_t> palettes; // Link's palette (path hash) -> the model's
    std::unordered_map<const Gfx*, std::vector<Gfx>> recoloured; // Link's display list -> its recoloured copy
};
PlayasState sPlayasState[ARRAY_COUNT(kPlayas)];
int sPlayasDrawing = -1; // the play-as model of the Link being drawn, -1 for none

std::string PlayasPath(int i, const std::string& piece) {
    return std::string("__OTR__objects/") + kPlayas[i].object + "/" + piece;
}

// The model's pieces, loaded on first use. Pieces it doesn't have (or that aren't in dank.o2r) stay Link's.
PlayasState* LoadPlayas(int i) {
    PlayasState& st = sPlayasState[i];
    if (st.resolved) {
        return st.ok ? &st : nullptr;
    }
    st.resolved = true;
    auto piece = [&](const char* name) -> Gfx* {
        std::string path = PlayasPath(i, std::string("gPlayas_") + name);
        return ResourceMgr_FileExists(path.c_str()) ? ResourceMgr_LoadGfxByName(path.c_str()) : nullptr;
    };
    for (auto& [limb, name] : kPlayasLimbs) {
        st.limbs[limb] = piece(name);
        st.ok = st.ok || st.limbs[limb] != nullptr;
    }
    for (auto& [vanilla, name] : kPlayasPieces) {
        Gfx* mine = piece(name);
        if (mine == nullptr || !ResourceMgr_FileExists(vanilla)) {
            continue;
        }
        st.byName[vanilla] = mine;
        st.byPointer[ResourceMgr_LoadGfxByName(vanilla)] = mine;
    }
    for (const char* const* p = kPlayas[i].palettes; p != nullptr && *p != nullptr; p++) {
        std::string mine = std::string("objects/") + kPlayas[i].object + "/" + *p;
        if (ResourceMgr_FileExists(mine.c_str())) {
            const char* link = kPlayas[i].age == LINK_AGE_ADULT ? "objects/object_link_boy/" : "objects/object_link_child/";
            st.palettes[CRC64((link + std::string(*p)).c_str())] = CRC64(mine.c_str());
        }
    }
    for (auto& j : kPlayasJoints) {
        if (strcmp(j.object, kPlayas[i].object) == 0) {
            st.joints = &j;
        }
    }
    return st.ok ? &st : nullptr;
}

int PlayasFor(const std::string& id, s32 age) {
    for (int i = 0; i < (int)ARRAY_COUNT(kPlayas); i++) {
        if (id == kPlayas[i].id && kPlayas[i].age == age) {
            return LoadPlayas(i) != nullptr ? i : -1;
        }
    }
    return -1;
}

// A copy of one of Link's display lists (and the ones it calls) with the model's palettes in place of his.
// Display lists from resources name textures and other lists by path hash, in two-slot commands.
Gfx* Recoloured(PlayasState& st, Gfx* dList, int depth = 0) {
    auto found = st.recoloured.find(dList);
    if (found != st.recoloured.end()) {
        return found->second.data();
    }
    std::vector<Gfx> copy;
    for (Gfx* cmd = dList;; cmd++) {
        u8 op = (u8)(cmd->words.w0 >> 24);
        copy.push_back(*cmd);
        if (op == (u8)G_ENDDL || copy.size() > 20000) {
            break;
        }
        bool twoSlots = op == (u8)G_SETTIMG_OTR_HASH || op == (u8)G_DL_OTR_HASH || op == (u8)G_VTX_OTR_HASH ||
                        op == (u8)G_MARKER || op == (u8)G_BRANCH_Z_OTR || op == (u8)G_MTX_OTR ||
                        op == (u8)G_MOVEMEM_OTR;
        if (!twoSlots) {
            continue;
        }
        cmd++;
        uint64_t hash = ((uint64_t)(u32)cmd->words.w0 << 32) | (u32)cmd->words.w1;
        Gfx second = *cmd;
        if (op == (u8)G_SETTIMG_OTR_HASH) {
            auto swap = st.palettes.find(hash);
            if (swap != st.palettes.end()) {
                second.words.w0 = (u32)(swap->second >> 32);
                second.words.w1 = (u32)swap->second;
            }
        } else if (op == (u8)G_DL_OTR_HASH && depth < 8) {
            Gfx* child = (Gfx*)ResourceGetDataByCrc(hash);
            if (child != nullptr) { // call the child's copy instead (the slot after it does nothing)
                copy.back() = Gfx{ gsSPDisplayList(Recoloured(st, child, depth + 1)) };
                second = Gfx{ gsDPNoOp() };
            }
        }
        copy.push_back(second);
    }
    auto& stored = st.recoloured[dList] = std::move(copy);
    return stored.data();
}

CustomSkin* LoadCustomSkin(const std::string& id) {
    CustomSkin& s = sCustomSkins[id];
    if (s.loaded || s.failed) {
        return s.loaded ? &s : nullptr;
    }
    s.failed = true;
    std::string path = Ship::Context::GetPathRelativeToAppDirectory("coop_characters/" + id + ".cpsk");
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) {
        return nullptr;
    }
    std::vector<u8> data;
    u8 buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        data.insert(data.end(), buf, buf + n);
    }
    fclose(f);

    size_t o = 0;
    auto need = [&](size_t bytes) { return o + bytes <= data.size(); };
    auto u16le = [&]() { u16 v = data[o] | (data[o + 1] << 8); o += 2; return v; };
    auto f32le = [&]() { f32 v; memcpy(&v, &data[o], 4); o += 4; return v; }; // ARM and x86 are little endian
    if (!need(10) || memcmp(data.data(), "CPSK", 4) != 0) {
        return nullptr;
    }
    o = 8;
    u16 nameLen = u16le();
    if (!need(nameLen)) {
        return nullptr;
    }
    s.name.assign((const char*)&data[o], nameLen);
    o += nameLen;
    if (!need(2)) {
        return nullptr;
    }
    u16 tileCount = u16le();
    for (u16 t = 0; t < tileCount; t++) {
        if (!need(64 * 64 * 2)) {
            return nullptr;
        }
        std::vector<u16> tile(64 * 64);
        memcpy(tile.data(), &data[o], tile.size() * 2); // stays big endian, as the renderer expects
        o += tile.size() * 2;
        s.tiles.push_back(std::move(tile));
    }
    if (!need(2)) {
        return nullptr;
    }
    u16 groupCount = u16le();
    for (u16 g = 0; g < groupCount; g++) {
        if (!need(6)) {
            return nullptr;
        }
        CustomGroup grp;
        grp.limb = data[o];
        grp.tile = data[o + 1];
        o += 2;
        u16 vc = u16le(), tc = u16le();
        if (!need(vc * 32 + tc * 6) || grp.limb >= PLAYER_LIMB_MAX || grp.tile >= s.tiles.size()) {
            return nullptr;
        }
        grp.verts.resize(vc * 8);
        for (size_t i = 0; i < grp.verts.size(); i++) {
            grp.verts[i] = f32le();
        }
        grp.tris.resize(tc * 3);
        for (size_t i = 0; i < grp.tris.size(); i++) {
            grp.tris[i] = u16le();
            if (grp.tris[i] >= vc) {
                return nullptr;
            }
        }
        s.groups.push_back(std::move(grp));
    }
    s.loaded = true;
    s.failed = false;
    return &s;
}

// Records Link's joints relative to his actor (in his standing pose) for this age.
void CaptureBind(int age) {
    MtxF invActor;
    if (SkinMatrix_Invert(&sSkinActorMtx, &invActor) != 0) {
        return;
    }
    if (!sLinkLimbSeen[PLAYER_LIMB_HEAD] || !sLinkLimbSeen[PLAYER_LIMB_WAIST]) {
        return;
    }
    Matrix_Push();
    for (int limb = 1; limb < PLAYER_LIMB_MAX; limb++) {
        sBindSeen[age][limb] = sLinkLimbSeen[limb];
        if (!sLinkLimbSeen[limb]) {
            continue;
        }
        Matrix_Put(&invActor);
        Matrix_Mult(&sLinkLimbMtx[limb], MTXMODE_APPLY);
        Matrix_Get(&sBindRel[age][limb]);
    }
    Matrix_Pop();
    sBindReady[age] = true;
    for (auto& [id, skin] : sCustomSkins) {
        skin.built[age].ready = false; // rebuild every character for the new binding
    }
}

// Puts the character's corners into each joint's own space and makes the display lists.
bool BuildCustom(CustomSkin& s, int age) {
    CustomBuilt& b = s.built[age];
    if (b.ready) {
        return true;
    }
    if (!sBindReady[age]) {
        return false;
    }
    // Size: the character's neck (0.62 of its height) at Link's neck joint.
    f32 headY = sBindRel[age][PLAYER_LIMB_HEAD].yw;
    f32 height = std::clamp(headY / 0.62f, 1500.0f, 9000.0f);

    MtxF inv[PLAYER_LIMB_MAX];
    bool invOk[PLAYER_LIMB_MAX] = {};
    for (int limb = 1; limb < PLAYER_LIMB_MAX; limb++) {
        invOk[limb] = sBindSeen[age][limb] && SkinMatrix_Invert(&sBindRel[age][limb], &inv[limb]) == 0;
    }

    b.vtx.assign(s.groups.size(), {});
    for (auto& dl : b.dl) {
        dl.clear();
    }
    Matrix_Push();
    for (size_t gi = 0; gi < s.groups.size(); gi++) {
        const CustomGroup& g = s.groups[gi];
        if (!invOk[g.limb]) {
            continue;
        }
        Matrix_Put(&inv[g.limb]);
        std::vector<Vtx>& out = b.vtx[gi];
        size_t corners = g.verts.size() / 8;
        out.resize(corners);
        Vec3f zero = { 0, 0, 0 }, origin;
        Matrix_MultVec3f(&zero, &origin);
        for (size_t i = 0; i < corners; i++) {
            const f32* v = &g.verts[i * 8];
            Vec3f p = { v[0] * height, v[1] * height, v[2] * height }, lp;
            Matrix_MultVec3f(&p, &lp);
            Vec3f n = { v[5] * 100.0f, v[6] * 100.0f, v[7] * 100.0f }, ln;
            Matrix_MultVec3f(&n, &ln);
            ln.x -= origin.x;
            ln.y -= origin.y;
            ln.z -= origin.z;
            f32 len = sqrtf(ln.x * ln.x + ln.y * ln.y + ln.z * ln.z);
            if (len < 1e-6f) {
                len = 1.0f;
            }
            Vtx& o = out[i];
            memset(&o, 0, sizeof(o));
            o.n.ob[0] = (s16)std::clamp(lp.x, -32000.0f, 32000.0f);
            o.n.ob[1] = (s16)std::clamp(lp.y, -32000.0f, 32000.0f);
            o.n.ob[2] = (s16)std::clamp(lp.z, -32000.0f, 32000.0f);
            o.n.tc[0] = (s16)std::clamp(v[3] * 64.0f * 32.0f, -32000.0f, 32000.0f);
            o.n.tc[1] = (s16)std::clamp(v[4] * 64.0f * 32.0f, -32000.0f, 32000.0f);
            o.n.n[0] = (s8)(ln.x / len * 120.0f);
            o.n.n[1] = (s8)(ln.y / len * 120.0f);
            o.n.n[2] = (s8)(ln.z / len * 120.0f);
            o.n.a = 255;
        }
    }
    Matrix_Pop();

    // Display lists per joint: load each texture tile, then its triangles 10 at a time.
    for (int limb = 1; limb < PLAYER_LIMB_MAX; limb++) {
        size_t count = 0;
        for (const CustomGroup& g : s.groups) {
            if (g.limb == limb) {
                count += 16 + (g.tris.size() / 3) * 2;
            }
        }
        if (count == 0) {
            continue;
        }
        std::vector<Gfx>& dl = b.dl[limb];
        dl.resize(count + 4);
        Gfx* gfx = dl.data();
        for (size_t gi = 0; gi < s.groups.size(); gi++) {
            const CustomGroup& g = s.groups[gi];
            if (g.limb != limb || b.vtx[gi].empty()) {
                continue;
            }
            gDPLoadTextureBlock(gfx++, s.tiles[g.tile].data(), G_IM_FMT_RGBA, G_IM_SIZ_16b, 64, 64, 0,
                                G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP, 6, 6, G_TX_NOLOD,
                                G_TX_NOLOD);
            size_t triCount = g.tris.size() / 3;
            for (size_t t = 0; t < triCount; t += 10) {
                size_t n = std::min<size_t>(10, triCount - t); // each triangle has its own 3 corners
                gSPVertex(gfx++, (uintptr_t)&b.vtx[gi][g.tris[t * 3]], n * 3, 0);
                for (size_t k = 0; k < n; k++) {
                    u16 base = g.tris[t * 3];
                    gSP1Triangle(gfx++, g.tris[(t + k) * 3] - base, g.tris[(t + k) * 3 + 1] - base,
                                 g.tris[(t + k) * 3 + 2] - base, 0);
                }
            }
        }
        gSPEndDisplayList(gfx++);
    }
    b.ready = true;
    return true;
}

int SkinFor(PlayState* play, int index) {
    std::string id = CVarGetString(Key(index, LINK_IS_ADULT ? "AdultModel" : "ChildModel").c_str(), "");
    if (id.rfind("custom:", 0) == 0) {
        std::string custom = id.substr(7);
        if (LoadCustomSkin(custom) == nullptr) {
            return -1;
        }
        auto it = std::find(sCustomIds.begin(), sCustomIds.end(), custom);
        if (it == sCustomIds.end()) {
            sCustomIds.push_back(custom);
            it = sCustomIds.end() - 1;
        }
        return SKIN_CUSTOM_BASE + (int)(it - sCustomIds.begin());
    }
    int playas = PlayasFor(id, gSaveContext.linkAge);
    if (playas >= 0) {
        return SKIN_PLAYAS_BASE + playas;
    }
    if (LINK_IS_ADULT) {
        return -1; // Saria, Mido and Malon are Young Link only
    }
    for (int i = 0; i < (int)ARRAY_COUNT(kSkins); i++) {
        if (id == kSkins[i].id) {
            return i;
        }
    }
    return -1;
}

int ActiveSkin(PlayState* play, Player* p) {
    if (!Active() || play == nullptr) {
        return -1;
    }
    int index = LinkIndex(play, p);
    if (index < 0 || (index == 0 && (p->stateFlags1 & PLAYER_STATE1_FIRST_PERSON))) {
        return -1; // Player 1 looking through their own eyes: Link's draw hides him
    }
    return SkinFor(play, index);
}

void PrepareSkin(PlayState* play, int index, int def) {
    SkinState& st = sSkins[index];
    const SkinDef& d = kSkins[def];
    if (!st.ready || st.def != def) {
        // Tables come from the scene's heap, so this runs again after every scene change.
        SkelAnime_InitFlex(play, &st.skel, (FlexSkeletonHeader*)d.skeleton, (AnimationHeader*)d.restAnim, nullptr,
                           nullptr, 0);
        st.def = def;
        st.ready = true;
        st.lastFrame = 0xFFFFFFFF;
    }
    if (st.lastFrame == play->gameplayFrames) {
        return; // split screen draws twice a frame
    }
    st.lastFrame = play->gameplayFrames;
    SkelAnime_Update(&st.skel);
    if (--st.blinkTimer <= 0) {
        st.eye++;
        if (st.eye > 2) {
            st.eye = 0;
            st.blinkTimer = 40 + Rand_S16Offset(0, 60);
        } else {
            st.blinkTimer = 1;
        }
    }
}

const SkinLimbRole* RoleOf(const SkinDef& d, const char* dl) {
    if (dl == nullptr) {
        return nullptr;
    }
    for (const SkinLimbRole& r : d.roles) {
        if (r.dl != nullptr && strstr(dl, r.dl) != nullptr) {
            return &r;
        }
    }
    return nullptr;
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
    if (!Active() || !CVarGetInteger("gCoop.SplitScreen", 1)) {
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
    if (p->stateFlags1 & PLAYER_STATE1_FIRST_PERSON) {
        // Aiming (bow, slingshot, hookshot, boomerang) or looking around: see through their eyes.
        // Pitch is positive looking down, like the arrows they fire.
        s16 yaw = p->actor.focus.rot.y;
        s16 pitch = p->actor.focus.rot.x;
        Vec3f dir = { Math_SinS(yaw) * Math_CosS(pitch), -Math_SinS(pitch), Math_CosS(yaw) * Math_CosS(pitch) };
        const Vec3f& head = p->actor.focus.pos;
        sCam.eye = { head.x + dir.x * 12.0f, head.y + dir.y * 12.0f, head.z + dir.z * 12.0f };
        sCam.at = { sCam.eye.x + dir.x * 100.0f, sCam.eye.y + dir.y * 100.0f, sCam.eye.z + dir.z * 100.0f };
        sCam.yaw = yaw;
        sCam.valid = true;
        return;
    }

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
    s16 tex = (item >= ITEM_MEDALLION_FOREST && item <= ITEM_SKULL_TOKEN) ? 24 : 32; // quest icons are 24x24
    gDPLoadTextureBlock((*gfx)++, gItemIcons[item], G_IM_FMT_RGBA, G_IM_SIZ_32b, tex, tex, 0,
                        G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD,
                        G_TX_NOLOD);
    gSPWideTextureRectangle((*gfx)++, x << 2, y << 2, (x + size) << 2, (y + size) << 2, G_TX_RENDERTILE, 0, 0,
                            (tex << 10) / size, (tex << 10) / size);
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
                   s16 magic, bool hasMagic, const u8* items, bool showDpad) {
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
        s16 x = X(heartsLeft - 4 + i * itemStep, itemSize);
        DrawButtonCircle(gfx, x, y, itemSize, cColor, a);
        u8 item = items[i + 1];
        if (item == ITEM_NONE || item >= ITEM_NONE_FE) {
            continue;
        }
        DrawItemIcon(gfx, item, x + 2, y + 2, itemSize - 4, a);
        s32 ammo = AmmoFor(item);
        if (ammo >= 0) {
            DrawSmallNumber(gfx, ammo, x + itemSize + 2, y + itemSize - 6, 255, 255, 255, a);
        }
    }

    // D-pad items: a small cross to the side of the C buttons (up, down, left, right).
    if (showDpad) {
        const s16 d = 11, gap = 1;
        u8 a = (u8)std::min<u16>(al.cLeft, 255);
        s16 cx = heartsLeft - 4 + 3 * itemStep + 4 + d; // center cell, written for the left side
        s16 cy = y + 9;                                  // keeps the top cell clear of the magic bar
        const s16 offsets[4][2] = { { 0, -(d + gap) }, { 0, d + gap }, { -(d + gap), 0 }, { d + gap, 0 } };
        Color_RGB8 dColor = { 200, 200, 200 };
        for (int i = 0; i < 4; i++) {
            s16 ox = right ? -offsets[i][0] : offsets[i][0]; // left/right swap when mirrored
            s16 x = X(cx + ox, d);
            s16 yy = cy + offsets[i][1];
            DrawButtonCircle(gfx, x, yy, d, dColor, a / 2);
            u8 item = items[i + 4];
            if (item != ITEM_NONE && item < ITEM_NONE_FE) {
                DrawItemIcon(gfx, item, x + 1, yy + 1, d - 2, a);
            }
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

    u8 p1Items[COOP_ITEM_BUTTONS];
    for (int i = 0; i < COOP_ITEM_BUTTONS; i++) {
        p1Items[i] = gSaveContext.equips.buttonItems[i];
    }
    DrawPlayerHud(play, &OVERLAY_DISP, 0, false, leftEdge, gSaveContext.health, gSaveContext.healthCapacity,
                  gSaveContext.magic, gSaveContext.magicLevel > 0, p1Items,
                  CVarGetInteger(CVAR_ENHANCEMENT("DpadEquips"), 0) != 0);

    const Slot& s2 = sSlots[1];
    s16 p2Health = (s2.actor != nullptr) ? s2.health : 0;
    u8 p2Items[COOP_ITEM_BUTTONS];
    const u8* own = ItemsFor(1);
    for (int i = 0; i < COOP_ITEM_BUTTONS; i++) {
        p2Items[i] = (i == 0) ? (u8)ITEM_NONE : CoopUsableItem(own[i]);
    }
    DrawPlayerHud(play, &OVERLAY_DISP, 1, true, rightEdge, p2Health, MaxHealth(), s2.magic,
                  gSaveContext.magicLevel > 0, p2Items, true);

    CLOSE_DISPS(play->state.gfxCtx);
}

struct MenuLabel {
    s16 x, y;
    Color_RGB8 color;
    std::string text;
};

static void DrawBagView(PlayState* play, int slot, std::vector<MenuLabel>* labels);

// The open item menus, each in its player's own area of the screen (outside the anonymous
// namespace for the same OPEN_DISPS reason as DrawSplitHud).
static void DrawItemMenus(PlayState* play) {
    if ((play->pauseCtx.state != 0 && play->pauseCtx.state != COOP_PAUSE_MAIN) || play->pauseCtx.debugState != 0) {
        return; // pause menu opening/closing, saving or game over
    }
    bool any = false;
    for (int slot = 1; slot < COOP_PLAYERS; slot++) {
        any |= sSlots[slot].menuOpen && sSlots[slot].actor != nullptr;
    }
    if (!any) {
        return;
    }

    using Label = MenuLabel;
    std::vector<Label> labels;

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_39Overlay(play->state.gfxCtx);

    s16 leftEdge = OTRGetRectDimensionFromLeftEdge(0.0f);
    s16 rightEdge = OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH);
    const s16 cell = 28, icon = 20, pad = 6, titleH = 14, labelH = 8, warpH = 16, hintH = 12;
    const s16 width = COOP_MENU_COLUMNS * cell + pad * 2;

    for (int slot = 1; slot < COOP_PLAYERS; slot++) {
        Slot& s = sSlots[slot];
        if (!s.menuOpen || s.actor == nullptr) {
            continue;
        }
        if (s.bagOpen) {
            DrawBagView(play, slot, &labels);
            continue;
        }
        std::vector<u8> items = MenuItems();
        int rows = std::max(1, ((int)items.size() + COOP_MENU_COLUMNS - 1) / COOP_MENU_COLUMNS);
        s16 height = titleH + rows * (cell + labelH) + warpH + hintH + pad * 2;

        s16 x0, y0;
        if (SplitShown() && slot == 1) {
            x0 = SCREEN_WIDTH / 2 + (rightEdge - SCREEN_WIDTH / 2 - width) / 2; // middle of Player 2's half
            y0 = 76;
        } else if (slot == 2) {
            x0 = leftEdge + 12;
            y0 = SCREEN_HEIGHT - height - 16;
        } else {
            x0 = rightEdge - width - 12;
            y0 = (slot == 1) ? 40 : SCREEN_HEIGHT - height - 16;
        }

        Color_RGB8 tunic = ColorSetting(slot, "Tunic", kDefaultTunic[slot]);
        FillRect(&OVERLAY_DISP, x0 - 2, y0 - 2, x0 + width + 2, y0 + height + 2, tunic.r, tunic.g, tunic.b, 230);
        FillRect(&OVERLAY_DISP, x0, y0, x0 + width, y0 + height, 10, 10, 20, 225);

        labels.push_back({ (s16)(x0 + pad), (s16)(y0 + pad), { 255, 255, 255 }, PlayerName(slot) + " ITEMS" });

        s16 gridY = y0 + pad + titleH;
        if (items.empty()) {
            labels.push_back({ (s16)(x0 + pad), (s16)(gridY + 10), { 180, 180, 180 }, "No items yet" });
        }
        static const char* kButtonNames[COOP_ITEM_BUTTONS] = { "", "CL", "CD", "CR", "DU", "DD", "DL", "DR" };
        for (int i = 0; i < (int)items.size(); i++) {
            s16 cx = x0 + pad + (i % COOP_MENU_COLUMNS) * cell;
            s16 cy = gridY + (i / COOP_MENU_COLUMNS) * (cell + labelH);
            if (s.cursor == i) {
                FillRect(&OVERLAY_DISP, cx, cy, cx + cell - 2, cy + cell - 2 + labelH, 255, 255, 255, 70);
            }
            DrawItemIcon(&OVERLAY_DISP, items[i], cx + (cell - 2 - icon) / 2, cy + (cell - 2 - icon) / 2, icon, 255);
            s32 ammo = (items[i] == ITEM_QUEST_BAG) ? -1 : AmmoFor(items[i]);
            if (ammo >= 0) {
                DrawSmallNumber(&OVERLAY_DISP, ammo, cx + cell - 2, cy + cell - 10, 255, 255, 255, 255);
            }
            // Which of this player's buttons hold it.
            for (int b = 1; b < COOP_ITEM_BUTTONS; b++) {
                if (s.items[b] != ITEM_NONE && CoopUsableItem(s.items[b]) == items[i]) {
                    Color_RGB8 c = (b <= 3) ? Color_RGB8{ 255, 200, 0 } : Color_RGB8{ 200, 200, 255 };
                    labels.push_back({ (s16)(cx + (cell - 2 - 16) / 2), (s16)(cy + cell - 2), c, kButtonNames[b] });
                    break;
                }
            }
            Gfx_SetupDL_39Overlay(play->state.gfxCtx); // DrawItemIcon/DrawSmallNumber leave their own state
        }

        // "Warp to P1".
        s16 warpY = gridY + rows * (cell + labelH);
        bool onWarp = s.cursor == (s8)items.size();
        FillRect(&OVERLAY_DISP, x0 + pad, warpY, x0 + width - pad, warpY + warpH - 2, onWarp ? 255 : 80,
                 onWarp ? 255 : 80, onWarp ? 255 : 100, onWarp ? 90 : 60);
        labels.push_back({ (s16)(x0 + width / 2 - 40), (s16)(warpY + 3), { 255, 255, 255 }, "Warp to P1" });

        // Hint line.
        s16 hintY = warpY + warpH + 2;
        if (s.menuMessage > 0) {
            labels.push_back({ (s16)(x0 + pad), hintY, { 120, 255, 120 }, "Set!" });
        } else if (onWarp) {
            labels.push_back({ (s16)(x0 + pad), hintY, { 200, 200, 200 }, "A warp  B back" });
        } else if (!items.empty() && items[s.cursor] == ITEM_QUEST_BAG) {
            labels.push_back({ (s16)(x0 + pad), hintY, { 200, 200, 200 }, "A open  B back" });
        } else {
            labels.push_back({ (s16)(x0 + pad), hintY, { 200, 200, 200 }, "C/Dpad set B back" });
        }
    }

    // Text last, in one pass.
    GfxPrint printer;
    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, OVERLAY_DISP);
    for (const Label& l : labels) {
        GfxPrint_SetColor(&printer, l.color.r, l.color.g, l.color.b, 255);
        GfxPrint_SetPosPx(&printer, l.x, l.y);
        GfxPrint_Printf(&printer, "%s", l.text.c_str());
    }
    OVERLAY_DISP = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);

    CLOSE_DISPS(play->state.gfxCtx);
}

// Player 2's view inside the Quest Bag: the same kind of box, showing the 3x3 cells as Player 1
// arranged them. Items this player can use get their button names; the rest are Player 1's pointers.
static void DrawBagView(PlayState* play, int slot, std::vector<MenuLabel>* labels) {
    Slot& s = sSlots[slot];
    s16 leftEdge = OTRGetRectDimensionFromLeftEdge(0.0f);
    s16 rightEdge = OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH);
    const s16 cell = 30, icon = 22, pad = 6, titleH = 14, labelH = 8, hintH = 12;
    const s16 width = COOP_MENU_COLUMNS * 28 + pad * 2;
    const s16 height = titleH + QUEST_BAG_ROWS * (cell + labelH) + hintH + pad * 2;
    s16 x0, y0;
    if (SplitShown() && slot == 1) {
        x0 = SCREEN_WIDTH / 2 + (rightEdge - SCREEN_WIDTH / 2 - width) / 2;
        y0 = 76;
    } else if (slot == 2) {
        x0 = leftEdge + 12;
        y0 = SCREEN_HEIGHT - height - 16;
    } else {
        x0 = rightEdge - width - 12;
        y0 = (slot == 1) ? 40 : SCREEN_HEIGHT - height - 16;
    }
    s16 gridX = x0 + (width - QUEST_BAG_COLS * cell) / 2;
    s16 gridY = y0 + pad + titleH;

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_39Overlay(play->state.gfxCtx);
    FillRect(&OVERLAY_DISP, x0 - 2, y0 - 2, x0 + width + 2, y0 + height + 2, 200, 170, 90, 230);
    FillRect(&OVERLAY_DISP, x0, y0, x0 + width, y0 + height, 20, 14, 8, 230);

    static const char* kButtonNames[COOP_ITEM_BUTTONS] = { "", "CL", "CD", "CR", "DU", "DD", "DL", "DR" };
    for (int i = 0; i < QUEST_BAG_CELLS; i++) {
        s16 cx = gridX + (i % QUEST_BAG_COLS) * cell;
        s16 cy = gridY + (i / QUEST_BAG_COLS) * (cell + labelH);
        u8 item = BagItem(i);
        FillRect(&OVERLAY_DISP, cx + 1, cy + 1, cx + cell - 3, cy + cell - 3, 60, 45, 25, 200);
        if (s.bagCursor == i) {
            FillRect(&OVERLAY_DISP, cx, cy, cx + cell - 2, cy + cell - 2 + labelH, 255, 255, 255, 80);
        }
        if (item == ITEM_NONE) {
            continue;
        }
        DrawItemIcon(&OVERLAY_DISP, item, cx + (cell - 2 - icon) / 2, cy + (cell - 2 - icon) / 2, icon, 255);
        s32 ammo = BagItemAssignable(item) ? AmmoFor(item) : -1;
        if (ammo >= 0) {
            DrawSmallNumber(&OVERLAY_DISP, ammo, cx + cell - 2, cy + cell - 10, 255, 255, 255, 255);
        }
        for (int b = 1; b < COOP_ITEM_BUTTONS; b++) {
            if (s.items[b] != ITEM_NONE && CoopUsableItem(s.items[b]) == item) {
                Color_RGB8 c = (b <= 3) ? Color_RGB8{ 255, 200, 0 } : Color_RGB8{ 200, 200, 255 };
                labels->push_back({ (s16)(cx + (cell - 2 - 16) / 2), (s16)(cy + cell - 2), c, kButtonNames[b] });
                break;
            }
        }
        Gfx_SetupDL_39Overlay(play->state.gfxCtx); // DrawItemIcon/DrawSmallNumber leave their own state
    }
    CLOSE_DISPS(play->state.gfxCtx);

    labels->push_back({ (s16)(x0 + pad), (s16)(y0 + pad), { 255, 230, 160 }, "QUEST BAG" });
    s16 hintY = gridY + QUEST_BAG_ROWS * (cell + labelH) + 2;
    u8 item = BagItem(s.bagCursor);
    if (s.menuMessage > 0) {
        labels->push_back({ (s16)(x0 + pad), hintY, { 120, 255, 120 }, "Set!" });
    } else if (BagItemAssignable(item)) {
        labels->push_back({ (s16)(x0 + pad), hintY, { 200, 200, 200 }, "C/Dpad set B back" });
    } else if (item != ITEM_NONE) {
        labels->push_back({ (s16)(x0 + pad), hintY, { 255, 230, 160 }, "P1's pick  B back" });
    } else {
        labels->push_back({ (s16)(x0 + pad), hintY, { 200, 200, 200 }, "B back" });
    }
}

// Pause menu roster: a strip along the bottom of Player 1's pause screen with every player's name
// (in their tunic color) and hearts, and a reminder that Player 2 has their own item menu.
static void DrawPauseRoster(PlayState* play) {
    if (play->pauseCtx.state != COOP_PAUSE_MAIN || play->pauseCtx.debugState != 0) {
        return;
    }
    const int players = COOP_PLAYERS;

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_39Overlay(play->state.gfxCtx);

    s16 leftEdge = OTRGetRectDimensionFromLeftEdge(0.0f);
    s16 rightEdge = OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH);
    const s16 y0 = SCREEN_HEIGHT - 20, y1 = SCREEN_HEIGHT - 2;
    FillRect(&OVERLAY_DISP, leftEdge, y0, rightEdge, y1, 0, 0, 0, 170);

    struct Label {
        s16 x, y;
        Color_RGB8 color;
        std::string text;
    };
    std::vector<Label> labels;
    s16 seg = (rightEdge - leftEdge) / players;
    for (int i = 0; i < players; i++) {
        s16 sx = leftEdge + i * seg + 6;
        Color_RGB8 tunic = ColorSetting(i, "Tunic", kDefaultTunic[i]);
        FillRect(&OVERLAY_DISP, sx, y0 + 5, sx + 8, y0 + 13, tunic.r, tunic.g, tunic.b, 255);

        // Hearts as "now/max" after the name; knocked-out players show KO.
        std::string hearts;
        Color_RGB8 heartColor = { 255, 120, 100 };
        if (i == 0) {
            hearts = std::to_string((gSaveContext.health + 15) / 16) + "/" +
                     std::to_string(gSaveContext.healthCapacity / 16);
        } else if (sSlots[i].actor != nullptr) {
            hearts = std::to_string((sSlots[i].health + 15) / 16) + "/" + std::to_string(MaxHealth() / 16);
        } else {
            hearts = "KO";
            heartColor = { 160, 160, 160 };
        }
        // Fit the name into what's left of this player's part of the strip.
        int room = (seg - 12 - 10 - (s16)hearts.size() * 8 - 14) / 8;
        std::string name = PlayerName(i);
        if ((int)name.size() > std::max(room, 2)) {
            name.resize(std::max(room, 2));
        }
        labels.push_back({ (s16)(sx + 12), (s16)(y0 + 5), { 255, 255, 255 }, name });
        s16 hx = sx + 12 + (s16)name.size() * 8 + 6;
        gDPPipeSync(OVERLAY_DISP++);
        gDPSetCombineMode(OVERLAY_DISP++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
        gDPSetPrimColor(OVERLAY_DISP++, 0, 0, 255, 70, 50, 255);
        OVERLAY_DISP = Gfx_TextureIA8(OVERLAY_DISP, (void*)gHeartFullTex, 16, 16, hx, y0 + 4, 10, 10,
                                      (16 << 10) / 10, (16 << 10) / 10);
        labels.push_back({ (s16)(hx + 12), (s16)(y0 + 5), heartColor, hearts });
    }

    GfxPrint printer;
    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, OVERLAY_DISP);
    for (const Label& l : labels) {
        GfxPrint_SetColor(&printer, l.color.r, l.color.g, l.color.b, 255);
        GfxPrint_SetPosPx(&printer, l.x, l.y);
        GfxPrint_Printf(&printer, "%s", l.text.c_str());
    }
    // Reminder above the strip, only while Player 2's item menu is closed.
    if (!sSlots[1].menuOpen) {
        const char* hint = "P2: Start = your items";
        GfxPrint_SetColor(&printer, 200, 200, 200, 220);
        GfxPrint_SetPosPx(&printer, rightEdge - 8 - (s16)strlen(hint) * 8, y0 - 11);
        GfxPrint_Printf(&printer, "%s", hint);
    }
    OVERLAY_DISP = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);

    CLOSE_DISPS(play->state.gfxCtx);
}

// "Hold A to revive" prompts for players standing next to a downed player (in their own half when
// split, otherwise stacked near the bottom of the screen), with a fill bar for the 3 seconds; and a
// "wait for help" note in a downed player's own half.
static void DrawRevivePrompts(PlayState* play) {
    if (play->pauseCtx.state != 0 || play->pauseCtx.debugState != 0) {
        return;
    }
    const int players = COOP_PLAYERS;
    struct Prompt {
        int reviver;
        int target;
    };
    std::vector<Prompt> prompts;
    std::vector<int> downedHalves;
    bool split = SplitShown();
    for (int r = 0; r < players; r++) {
        int d = ReviveTarget(play, r);
        if (d >= 0) {
            prompts.push_back({ r, d });
        }
        if (split && r <= 1 && sDown[r].down) {
            downedHalves.push_back(r);
        }
    }
    if (prompts.empty() && downedHalves.empty()) {
        return;
    }

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_39Overlay(play->state.gfxCtx);

    s16 leftEdge = OTRGetRectDimensionFromLeftEdge(0.0f);
    s16 rightEdge = OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH);
    struct Label {
        s16 x, y;
        Color_RGB8 color;
        std::string text;
    };
    std::vector<Label> labels;
    auto centerX = [&](int player) -> s16 {
        if (!split) {
            return SCREEN_WIDTH / 2;
        }
        return (player == 0) ? (s16)((leftEdge + SCREEN_WIDTH / 2) / 2) : (s16)((SCREEN_WIDTH / 2 + rightEdge) / 2);
    };

    const s16 boxW = 140, boxH = 46;
    int stacked = 0;
    for (const Prompt& pr : prompts) {
        s16 cx = centerX(pr.reviver);
        s16 y0 = split ? 150 : (s16)(150 - stacked * (boxH + 4));
        if (!split) {
            stacked++;
        }
        s16 x0 = cx - boxW / 2;
        FillRect(&OVERLAY_DISP, x0, y0, x0 + boxW, y0 + boxH, 0, 0, 0, 170);
        std::string line1 = split ? "Hold A to revive" : (PlayerName(pr.reviver) + ": hold A");
        labels.push_back({ (s16)(cx - (s16)line1.size() * 4), (s16)(y0 + 4), { 255, 255, 255 }, line1 });
        std::string line2 = split ? PlayerName(pr.target) : ("to revive " + PlayerName(pr.target));
        Color_RGB8 tc = ColorSetting(pr.target, "Tunic", kDefaultTunic[pr.target]);
        labels.push_back({ (s16)(cx - (s16)line2.size() * 4), (s16)(y0 + 14), split ? tc : Color_RGB8{ 255, 255, 255 },
                          line2 });
        std::string line3 = "Tap A to carry";
        labels.push_back({ (s16)(cx - (s16)line3.size() * 4), (s16)(y0 + 24), { 170, 170, 170 }, line3 });
        // Progress bar.
        s16 bx0 = x0 + 10, bx1 = x0 + boxW - 10, by = y0 + boxH - 9;
        FillRect(&OVERLAY_DISP, bx0, by, bx1, by + 5, 60, 60, 60, 255);
        s16 fill = (s16)((bx1 - bx0) * std::min<s16>(sDown[pr.target].progress, COOP_REVIVE_FRAMES) / COOP_REVIVE_FRAMES);
        if (fill > 0) {
            FillRect(&OVERLAY_DISP, bx0, by, bx0 + fill, by + 5, 80, 230, 80, 255);
        }
    }
    for (int d : downedHalves) {
        s16 cx = centerX(d);
        std::string text = "Down! Wait for help";
        FillRect(&OVERLAY_DISP, cx - 84, 96, cx + 84, 110, 80, 0, 0, 170);
        labels.push_back({ (s16)(cx - (s16)text.size() * 4), 99, { 255, 200, 200 }, text });
    }

    GfxPrint printer;
    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, OVERLAY_DISP);
    for (const Label& l : labels) {
        GfxPrint_SetColor(&printer, l.color.r, l.color.g, l.color.b, 255);
        GfxPrint_SetPosPx(&printer, l.x, l.y);
        GfxPrint_Printf(&printer, "%s", l.text.c_str());
    }
    OVERLAY_DISP = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);

    CLOSE_DISPS(play->state.gfxCtx);
}

// A limb's display list with grayscale tint switched on around the tinted parts' textures, for one
// player's colors. Rebuilt when their colors change.
struct TintedDL {
    s32 colors[3] = { -2, -2, -2 };
    std::vector<Gfx> gfx;
};
std::map<std::pair<int, const void*>, TintedDL> sTintedDLs;

const SkinTints* TintsFor(const SkinDef& d) {
    for (const SkinTints& t : kSkinTints) {
        if (strcmp(t.skinId, d.id) == 0) {
            return &t;
        }
    }
    return nullptr;
}

// Which part a texture belongs to (-1: none, -2: a palette, which doesn't change the tint).
int TintPartOf(const SkinTints& t, const char* texName) {
    if (texName == nullptr) {
        return -1;
    }
    if (strstr(texName, "TLUT") != nullptr) {
        return -2;
    }
    for (int i = 0; i < 3; i++) {
        for (const char* tex : t.parts[i].textures) {
            if (tex != nullptr && strstr(texName, tex) != nullptr) {
                return i;
            }
        }
    }
    return -1;
}

bool IsTwoWordCommand(s8 op) {
    return op == (s8)G_SETTIMG_OTR_HASH || op == (s8)G_DL_OTR_HASH || op == (s8)G_VTX_OTR_HASH ||
           op == (s8)G_BRANCH_Z_OTR || op == (s8)G_MARKER || op == (s8)G_MTX_OTR;
}

// The display list to draw for this limb: the original, or a tinted copy when this player picked
// colors for this character.
Gfx* TintedLimbDL(int index, const SkinDef& d, Gfx* dl) {
    const SkinTints* t = TintsFor(d);
    if (t == nullptr || dl == nullptr) {
        return dl;
    }
    s32 colors[3];
    bool any = false;
    for (int i = 0; i < 3; i++) {
        std::string key = std::string("gCoop.P") + std::to_string(index + 1) + "." + t->cvarName + "." + t->parts[i].part;
        colors[i] = CVarGetInteger(key.c_str(), -1);
        any |= colors[i] >= 0;
    }
    if (!any) {
        return dl;
    }
    TintedDL& entry = sTintedDLs[{ index, (const void*)dl }];
    if (memcmp(entry.colors, colors, sizeof(colors)) == 0 && !entry.gfx.empty()) {
        return entry.gfx.data();
    }
    memcpy(entry.colors, colors, sizeof(colors));
    entry.gfx.clear();

    Gfx* src = ResourceMgr_LoadGfxByName((const char*)dl);
    if (src == nullptr) {
        return dl;
    }
    int current = -1;    // tint currently on (part index) or -1
    int texPart = -1;    // part of the texture currently loaded
    bool hairPrim = false; // the primitive color currently set is the hair's
    auto apply = [&]() {
        int want = (texPart >= 0 && colors[texPart] >= 0) ? texPart : -1;
        if (want < 0 && hairPrim && colors[0] >= 0) {
            want = 0; // plain hair polygons
        }
        if (want == current) {
            return;
        }
        if (want >= 0) {
            u32 c = (u32)colors[want];
            Gfx on[] = { gsDPSetGrayscaleColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 255),
                         gsSPGrayscale(true) };
            entry.gfx.push_back(on[0]);
            entry.gfx.push_back(on[1]);
        } else {
            Gfx off[] = { gsSPGrayscale(false) };
            entry.gfx.push_back(off[0]);
        }
        current = want;
    };
    for (int i = 0; i < 20000; i++) {
        Gfx cmd = src[i];
        s8 op = (s8)(cmd.words.w0 >> 24);
        if (op == (s8)G_SETPRIMCOLOR && t->isHairColor != nullptr) {
            u32 c = (u32)cmd.words.w1;
            hairPrim = t->isHairColor((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF);
            apply();
        }
        if (op == (s8)G_SETTIMG_OTR_HASH || op == (s8)G_SETTIMG_OTR_FILEPATH || op == (s8)G_SETTIMG) {
            const char* name = ""; // plain G_SETTIMG: segment textures (eyes, mouth), never tinted
            if (op == (s8)G_SETTIMG_OTR_HASH) {
                uint64_t hash = ((uint64_t)src[i + 1].words.w0 << 32) + (uint64_t)src[i + 1].words.w1;
                name = ResourceGetNameByCrc(hash);
            } else if (op == (s8)G_SETTIMG_OTR_FILEPATH) {
                name = (const char*)cmd.words.w1;
            }
            int part = TintPartOf(*t, name);
            if (part != -2) {
                texPart = part;
                apply();
            }
        }
        if (op == (s8)G_ENDDL) {
            Gfx off[] = { gsSPGrayscale(false) };
            entry.gfx.push_back(off[0]);
            entry.gfx.push_back(cmd);
            return entry.gfx.data();
        }
        entry.gfx.push_back(cmd);
        if (IsTwoWordCommand(op)) {
            entry.gfx.push_back(src[++i]);
        }
    }
    entry.gfx.clear(); // no end found: leave it alone
    return dl;
}

// Walks the character's skeleton in draw order (like SkelAnime_DrawFlex), putting each piece on its
// Link joint, or on its parent in the resting pose.
static void DrawSkinLimb(PlayState* play, int player, const SkinDef& d, void** limbs, Vec3s* joints, int limbIndex,
                         Mtx** mtx) {
    StandardLimb* limb = (StandardLimb*)SEGMENTED_TO_VIRTUAL(limbs[limbIndex]);
    const char* dl = (const char*)limb->dList;
    const SkinLimbRole* role = RoleOf(d, dl);

    Matrix_Push();
    if (role != nullptr && sLinkLimbSeen[role->linkLimb]) {
        Matrix_Put(&sLinkLimbMtx[role->linkLimb]);
    } else if (limbIndex == 0 && sLinkLimbSeen[PLAYER_LIMB_ROOT]) {
        Matrix_Put(&sLinkLimbMtx[PLAYER_LIMB_ROOT]);
    } else {
        Vec3f pos = { (f32)limb->jointPos.x, (f32)limb->jointPos.y, (f32)limb->jointPos.z };
        Matrix_TranslateRotateZYX(&pos, &joints[limbIndex + 1]);
    }
    if (dl != nullptr) {
        MATRIX_TOMTX(*mtx);
        if (role == nullptr || role->draw) {
            OPEN_DISPS(play->state.gfxCtx);
            gSPMatrix(POLY_OPA_DISP++, *mtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
            gSPDisplayList(POLY_OPA_DISP++, TintedLimbDL(player, d, limb->dList));
            CLOSE_DISPS(play->state.gfxCtx);
        }
        (*mtx)++;
    }
    if (limb->child != LIMB_DONE) {
        DrawSkinLimb(play, player, d, limbs, joints, limb->child, mtx);
    }
    Matrix_Pop();
    if (limb->sibling != LIMB_DONE) {
        DrawSkinLimb(play, player, d, limbs, joints, limb->sibling, mtx);
    }
}

// Draws an imported character's pieces on Link's current joints.
static void DrawCustomSkin(PlayState* play, CustomBuilt& b) {
    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_25Opa(play->state.gfxCtx);
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetTextureLUT(POLY_OPA_DISP++, G_TT_NONE);
    gSPTexture(POLY_OPA_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
    gDPSetCombineMode(POLY_OPA_DISP++, G_CC_MODULATEIDECALA, G_CC_PASS2);
    gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BOTH); // ripped models aren't always wound consistently
    gDPSetEnvColor(POLY_OPA_DISP++, 0, 0, 0, 255);
    Matrix_Push();
    for (int limb = 1; limb < PLAYER_LIMB_MAX; limb++) {
        if (b.dl[limb].empty() || !sLinkLimbSeen[limb]) {
            continue;
        }
        Mtx* m = (Mtx*)Graph_Alloc(play->state.gfxCtx, sizeof(Mtx));
        Matrix_Put(&sLinkLimbMtx[limb]);
        MATRIX_TOMTX(m);
        gSPMatrix(POLY_OPA_DISP++, m, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, b.dl[limb].data());
    }
    Matrix_Pop();
    gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    CLOSE_DISPS(play->state.gfxCtx);
}

// Draws the character's pieces on Link's joints captured during his draw just before.
static void DrawSkin(PlayState* play, Player* p, int def) {
    int index = LinkIndex(play, p);
    PrepareSkin(play, index, def);
    SkinState& st = sSkins[index];
    const SkinDef& d = kSkins[def];
    if (st.skel.skeleton == nullptr || st.skel.dListCount <= 0) {
        return;
    }

    Mtx* mtx = (Mtx*)Graph_Alloc(play->state.gfxCtx, st.skel.dListCount * sizeof(Mtx));
    Gfx* empty = (Gfx*)Graph_Alloc(play->state.gfxCtx, sizeof(Gfx));
    gSPEndDisplayList(empty);

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_25Opa(play->state.gfxCtx);
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetEnvColor(POLY_OPA_DISP++, 0, 0, 0, 255);
    gSPSegment(POLY_OPA_DISP++, 0x0C, (uintptr_t)empty);
    gSPSegment(POLY_OPA_DISP++, 0x0D, (uintptr_t)mtx); // the character's flex pieces stitch to each other through these
    const char* eye = d.eyes[st.eye];
    for (u8 seg : d.eyeSegs) {
        if (seg != 0) {
            gSPSegment(POLY_OPA_DISP++, seg, (uintptr_t)SEGMENTED_TO_VIRTUAL((void*)eye));
        }
    }
    if (d.mouth != nullptr) {
        gSPSegment(POLY_OPA_DISP++, d.mouthSeg, (uintptr_t)SEGMENTED_TO_VIRTUAL((void*)d.mouth));
    }
    CLOSE_DISPS(play->state.gfxCtx);

    Mtx* cursor = mtx;
    DrawSkinLimb(play, index, d, st.skel.skeleton, st.skel.jointTable, 0, &cursor);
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
    if (slot < 0 || p1 == nullptr || !Active() || slot >= COOP_PLAYERS) {
        Actor_Kill(actor);
        return;
    }
    Slot& s = sSlots[slot];

    // This player's controller (port = player number - 1).
    s.input = play->state.input[slot];
    Input* input = &s.input;

    // Being carried (or flying after being thrown): the carrier is in charge this frame.
    if (UpdateCarriedLink(play, p)) {
        s.lostTimer = 0;
        return;
    }

    // Down: lie there until someone revives them.
    if (sDown[slot].down) {
        UpdateDowned(play, p);
        s.lostTimer = 0;
        return;
    }

    // Start opens this player's own item menu; while it's open their Link stands still.
    if (s.menuOpen) {
        UpdateItemMenu(play, slot, p, p1, *input);
        s.input = {};
    } else if (CHECK_BTN_ALL(input->press.button, BTN_START) && gSaveContext.gameMode == GAMEMODE_NORMAL) {
        s.menuOpen = true;
        s.stickDir = 0;
        s.menuMessage = 0;
        MenuSfx(NA_SE_SY_WIN_OPEN);
        s.input = {};
    }
    input->cur.button &= ~BTN_START;
    input->press.button &= ~BTN_START;

    OfferOtherPlayers(play, p); // lets this Link lift another player with A
    FilterReviverInput(play, slot, input);

    // Damage: the player code plays the hit reaction but doesn't touch the shared hearts for
    // non-main Links, so keep this Link's own health here.
    s16 pendingDamage = (p->cylinder.base.acFlags & AC_HIT) ? p->actor.colChkInfo.damage : 0;
    s8 invincibleBefore = p->invincibilityTimer;
    bool damagedBefore = (p->stateFlags1 & PLAYER_STATE1_DAMAGED) != 0;

    // Run the player code with this Link's own item buttons swapped in; anything it spawns
    // (arrows, bombs, hookshot...) belongs to it.
    EquipSwap savedEquips;
    SwapItemsIn(slot, savedEquips);
    s8 prevOwner = sOwnerSlot;
    sOwnerSlot = (s8)slot;
    sInputYawOverride = (slot == 1 && SplitShown()); // split screen: steer relative to own camera
    play->playerUpdate(p, play, input);
    sInputYawOverride = false;
    sOwnerSlot = prevOwner;
    SwapItemsOut(savedEquips);

    bool tookHit = (invincibleBefore <= 0 && p->invincibilityTimer > 0) ||
                   (!damagedBefore && (p->stateFlags1 & PLAYER_STATE1_DAMAGED));
    if (tookHit) {
        s16 damage = pendingDamage > 0 ? pendingDamage : 0x08;
        damage *= (1 << CVarGetInteger(CVAR_ENHANCEMENT("DamageMult"), 0));
        s.health -= damage;
    }
    p->actor.colChkInfo.damage = 0;

    if (s.health <= 0) {
        // Down until someone revives them; if nobody else is standing, it's game over.
        s.health = 0;
        bool othersStanding = AnyoneElseStanding(play, slot);
        GoDown(play, p, slot);
        if (!othersStanding) {
            EveryoneDown(play);
        }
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
    if (Player1Ready(play, p1) && s.lostTimer >= COOP_LOST_FRAMES) {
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
    DropCarried(p);
    if (slot >= 0) {
        sCarry[slot] = {};
        KillOwnedActors(slot);
        sSlots[slot].menuOpen = false;
    }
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
    OfferOtherPlayers(play, p1); // lets Player 1 lift another player with A next frame

    if (sTaggedP1 != &p1->actor) {
        sTaggedP1 = &p1->actor;
        TagActor(&p1->actor, 0, false);
    }

    for (int slot = 1; slot < COOP_PLAYERS; slot++) {
        Slot& s = sSlots[slot];
        if (s.actor != nullptr) {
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
    sOwnedCount = 0;
    sOwnerDepth = 0;
    for (CarryState& c : sCarry) {
        c = {};
    }
    for (DownState& d : sDown) {
        d = {};
    }
    for (s16& h : sAHeldFrames) {
        h = 0;
    }
    for (SkinState& sk : sSkins) {
        sk.ready = false; // their tables were on the old scene's heap
    }
    sOwnerSlot = 0;
    for (Slot& s : sSlots) {
        s.menuOpen = false;
        s.itemsLoaded = false; // another save file may come next
        s.actor = nullptr;
        s.koTimer = 0;
        s.lostTimer = 0;
    }
    sTaggedP1 = nullptr;
    sSceneFrames = 0;
    sCam.valid = false;
}

// While Player 1's pause menu is up the actors don't update, so the other players' item menus run
// from here: anyone can sort out their own buttons while the game is paused.
void UpdateMenusWhilePaused() {
    PlayState* play = gPlayState;
    if (play == nullptr || gSaveContext.gameMode != GAMEMODE_NORMAL || play->pauseCtx.state != COOP_PAUSE_MAIN ||
        play->pauseCtx.debugState != 0) {
        return;
    }
    Player* p1 = GET_PLAYER(play);
    for (int slot = 1; slot < COOP_PLAYERS; slot++) {
        Slot& s = sSlots[slot];
        if (s.actor == nullptr || s.actor->actor.update == nullptr) {
            continue;
        }
        const Input& in = play->state.input[slot];
        if (s.menuOpen) {
            UpdateItemMenu(play, slot, s.actor, p1, in);
        } else if (CHECK_BTN_ALL(in.press.button, BTN_START)) {
            s.menuOpen = true;
            s.stickDir = 0;
            s.menuMessage = 0;
            MenuSfx(NA_SE_SY_WIN_OPEN);
        }
    }
}

void OnGameFrame() {
    bool active = Active();
    // Re-apply the controller split every second: connecting or removing a gamepad resets it.
    if ((sFrameCounter++ % 20) == 0 && (active || sControllersAssigned)) {
        AssignControllers(active);
    }
    if (active && !sHairPatched && gPlayState != nullptr) {
        ApplyHairPatches(true);
    } else if (active && gPlayState != nullptr && (sFrameCounter % 20) == 0) {
        // Again every second: the Cosmetics editor (or a resource reload) can put the head display
        // lists back the way they were.
        ApplyHairPatches(true, true);
    } else if (!active && sHairPatched) {
        ApplyHairPatches(false);
    }
    if (active) {
        UpdateMenusWhilePaused();
        if (gPlayState != nullptr) {
            UpdateRevives(gPlayState);
        }
    }
}

} // namespace

// ---- C interface ------------------------------------------------------------------------------

extern "C" void CouchCoop_PrepareSpawnedActor(PlayState* play, Actor* actor) {
    int slot = gCouchCoopSpawningSlot;
    gCouchCoopSpawningSlot = -1;
    if (slot < 1 || slot >= COOP_PLAYERS) {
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
        if (Active()) {
            DrawPauseRoster(play);
            DrawRevivePrompts(play);
            DrawItemMenus(play);
        }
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
    DrawRevivePrompts(play);
    DrawItemMenus(play);
}

extern "C" u8 CouchCoop_GetInputYawOverride(s16* yaw) {
    if (!sInputYawOverride) {
        return 0;
    }
    *yaw = sCam.yaw;
    return 1;
}

extern "C" u8 CouchCoop_UpdateCarried(PlayState* play, Player* player) {
    if (!Active() || player == nullptr || SlotForActor(player) >= 1) {
        return 0; // extra Links handle this in their own update
    }
    if (UpdateCarriedLink(play, player)) {
        return 1;
    }
    if (sDown[0].down) {
        UpdateDowned(play, player);
        return 1;
    }
    return 0;
}

extern "C" u8 CouchCoop_Player1Falls(PlayState* play, Player* player) {
    if (!Active() || sDown[0].down || !(player->actor.bgCheckFlags & 1) ||
        (player->stateFlags1 & (PLAYER_STATE1_IN_WATER | PLAYER_STATE1_HANGING_OFF_LEDGE |
                                PLAYER_STATE1_CLIMBING_LEDGE | PLAYER_STATE1_CLIMBING_LADDER)) ||
        Inventory_HasSpecificBottle(ITEM_FAIRY) || !AnyoneElseStanding(play, 0)) {
        return 0; // the game's own death (fairy, game over)
    }
    GoDown(play, player, 0);
    return 1;
}

extern "C" void CouchCoop_FilterPlayer1Input(PlayState* play, Input* input) {
    if (Active()) {
        FilterReviverInput(play, 0, input);
    }
}

extern "C" u8 CouchCoop_HasSkin(PlayState* play, Player* player) {
    return ActiveSkin(play, player) >= 0 ? 1 : 0;
}

bool sHideLinkBody = false; // while capturing: hide Link's body pieces (not for an unbound character)

extern "C" void CouchCoop_BeginSkin(PlayState* play, Player* player) {
    std::fill(std::begin(sLinkLimbSeen), std::end(sLinkLimbSeen), false);
    Matrix_Get(&sSkinActorMtx);
    int def = ActiveSkin(play, player);
    sHideLinkBody = true;
    sPlayasDrawing = -1;
    if (def >= SKIN_PLAYAS_BASE) {
        sHideLinkBody = false; // Link's own pieces, swapped one by one in CouchCoop_SkinLimb
        sPlayasDrawing = def - SKIN_PLAYAS_BASE;
    } else if (def >= SKIN_CUSTOM_BASE) {
        int age = gSaveContext.linkAge != 0 ? 1 : 0;
        CustomSkin* skin = LoadCustomSkin(sCustomIds[def - SKIN_CUSTOM_BASE]);
        sHideLinkBody = skin != nullptr && sBindReady[age] && BuildCustom(*skin, age);
    }
    sSkinCapturing = true;
}

extern "C" void CouchCoop_SkinLimb(s32 limbIndex, Gfx** dList) {
    if (!sSkinCapturing || limbIndex <= 0 || limbIndex >= PLAYER_LIMB_MAX) {
        return;
    }
    Matrix_Get(&sLinkLimbMtx[limbIndex]);
    sLinkLimbSeen[limbIndex] = true;
    if (sPlayasDrawing >= 0) {
        PlayasState& st = sPlayasState[sPlayasDrawing];
        if (*dList == nullptr) {
            return; // hidden by Link's draw
        }
        *dList = st.limbs[limbIndex] != nullptr ? st.limbs[limbIndex] : CouchCoop_SkinDL(*dList);
        return;
    }
    if (!sHideLinkBody) {
        return;
    }
    // Keep Link's hands (they hold the sword, shield and items) and the sheath/shield on his back.
    if (limbIndex != PLAYER_LIMB_L_HAND && limbIndex != PLAYER_LIMB_R_HAND && limbIndex != PLAYER_LIMB_SHEATH) {
        *dList = nullptr;
    }
}

extern "C" Gfx* CouchCoop_SkinDL(Gfx* dList) {
    if (sPlayasDrawing < 0 || dList == nullptr) {
        return dList;
    }
    PlayasState& st = sPlayasState[sPlayasDrawing];
    if (ResourceMgr_OTRSigCheck((char*)dList)) {
        auto it = st.byName.find((const char*)dList);
        if (it != st.byName.end()) {
            return it->second;
        }
        if (st.palettes.empty() || !ResourceMgr_FileExists((const char*)dList)) {
            return dList;
        }
        dList = ResourceMgr_LoadGfxByName((const char*)dList);
    } else {
        auto it = st.byPointer.find(dList);
        if (it != st.byPointer.end()) {
            return it->second;
        }
    }
    return st.palettes.empty() ? dList : Recoloured(st, dList);
}

extern "C" void CouchCoop_SkinJoint(s32 limbIndex, Vec3f* pos) {
    if (!sSkinCapturing || sPlayasDrawing < 0 || limbIndex < PLAYER_LIMB_WAIST || limbIndex >= PLAYER_LIMB_MAX) {
        return;
    }
    const PlayasJoints* j = sPlayasState[sPlayasDrawing].joints;
    if (j != nullptr) {
        pos->x = j->pos[limbIndex][0];
        pos->y = j->pos[limbIndex][1];
        pos->z = j->pos[limbIndex][2];
    }
}

extern "C" void CouchCoop_SkinFace(PlayState* play, s32 eyeIndex, s32 mouthIndex) {
    if (sPlayasDrawing < 0 || !kPlayas[sPlayasDrawing].face) {
        return;
    }
    // Static per model and index: the segment keeps the pointer until the frame is drawn.
    static std::string sEyes[ARRAY_COUNT(kPlayas)][8];
    static std::string sMouths[ARRAY_COUNT(kPlayas)][4];
    int i = sPlayasDrawing;
    eyeIndex = CLAMP(eyeIndex, 0, 7);
    mouthIndex = CLAMP(mouthIndex, 0, 3);
    std::string& eye = sEyes[i][eyeIndex];
    std::string& mouth = sMouths[i][mouthIndex];
    if (eye.empty()) {
        eye = PlayasPath(i, "gPlayasEye" + std::to_string(eyeIndex) + "Tex");
    }
    if (mouth.empty()) {
        mouth = PlayasPath(i, "gPlayasMouth" + std::to_string(mouthIndex) + "Tex");
    }
    OPEN_DISPS(play->state.gfxCtx);
    gSPSegment(POLY_OPA_DISP++, 0x08, (uintptr_t)eye.c_str());
    gSPSegment(POLY_OPA_DISP++, 0x09, (uintptr_t)mouth.c_str());
    CLOSE_DISPS(play->state.gfxCtx);
}

extern "C" void CouchCoop_EndSkin(PlayState* play, Player* player) {
    sSkinCapturing = false;
    sPlayasDrawing = -1;
    int def = ActiveSkin(play, player);
    if (def >= SKIN_PLAYAS_BASE) {
        return; // drawn with Link
    } else if (def >= SKIN_CUSTOM_BASE) {
        int age = gSaveContext.linkAge != 0 ? 1 : 0;
        int index = LinkIndex(play, player);
        // Binding: Link standing still for half a second, sword away.
        static u32 sStillFrame[COOP_PLAYERS];
        if (index >= 0 && sStillFrame[index] != play->gameplayFrames) {
            sStillFrame[index] = play->gameplayFrames;
            bool still = player->linearVelocity == 0.0f && (player->actor.bgCheckFlags & 1) &&
                         player->heldItemAction == PLAYER_IA_NONE && player->heldActor == nullptr &&
                         !(player->stateFlags1 & (kCarryBusyFlags | PLAYER_STATE1_SHIELDING |
                                                  PLAYER_STATE1_HOSTILE_LOCK_ON | PLAYER_STATE1_PARALLEL)) &&
                         !sDown[index].down && sCarry[index].mode == CARRY_NONE;
            sStillFrames[index] = still ? sStillFrames[index] + 1 : 0;
            if (!sBindReady[age] && sStillFrames[index] >= 10) {
                CaptureBind(age);
            }
        }
        CustomSkin* skin = LoadCustomSkin(sCustomIds[def - SKIN_CUSTOM_BASE]);
        if (skin != nullptr && sHideLinkBody && skin->built[age].ready) {
            DrawCustomSkin(play, skin->built[age]);
        }
    } else if (def >= 0) {
        DrawSkin(play, player, def);
    }
}

extern "C" u8 CouchCoop_ItemsSwappedIn(void) {
    return sItemsSwapped ? 1 : 0;
}

extern "C" Actor* CouchCoop_BeginOwnedActor(PlayState* play, Actor* actor) {
    if (sOwnedCount == 0 || sOwnerDepth >= (int)ARRAY_COUNT(sOwnerStack)) {
        return nullptr;
    }
    int index = FindOwned(actor);
    if (index < 0) {
        return nullptr;
    }
    s8 slot = sOwned[index].slot;
    Player* owner = sSlots[slot].actor;
    if (owner == nullptr || owner->actor.update == nullptr) {
        return nullptr;
    }
    // GET_PLAYER reads the head of the PLAYER list; point it at the owner for this call.
    ActorListEntry& list = play->actorCtx.actorLists[ACTORCAT_PLAYER];
    sOwnerStack[sOwnerDepth++] = { list.head, sOwnerSlot };
    list.head = &owner->actor;
    sOwnerSlot = slot; // whatever it spawns belongs to the same player
    return &owner->actor;
}

extern "C" void CouchCoop_EndOwnedActor(PlayState* play, Actor* saved) {
    if (saved == nullptr || sOwnerDepth <= 0) {
        return;
    }
    const OwnerFrame& frame = sOwnerStack[--sOwnerDepth];
    play->actorCtx.actorLists[ACTORCAT_PLAYER].head = frame.head;
    sOwnerSlot = frame.ownerSlot;
}

extern "C" Actor* CouchCoop_OnActorSpawned(PlayState* play, Actor* actor) {
    if (sOwnerSlot <= 0 || actor == nullptr || actor->id == ACTOR_PLAYER) {
        return nullptr;
    }
    if (sOwnedCount < (int)ARRAY_COUNT(sOwned)) {
        sOwned[sOwnedCount++] = { actor, sOwnerSlot };
    }
    return CouchCoop_BeginOwnedActor(play, actor);
}

extern "C" void CouchCoop_OnActorDestroyed(Actor* actor) {
    if (sOwnedCount == 0) {
        return;
    }
    int index = FindOwned(actor);
    if (index >= 0) {
        ForgetOwned(index);
    }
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
