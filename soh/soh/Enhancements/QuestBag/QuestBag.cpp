#include "QuestBag.h"

#include <libultraship/bridge.h>
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/item-tables/ItemTableManager.h"
#include "soh/Enhancements/custom-message/CustomMessageManager.h"
#include "soh/SaveManager.h"
#include "soh/OTRGlobals.h"

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "soh/cvar_prefixes.h"
extern PlayState* gPlayState;
s32 Object_Spawn(ObjectContext* objectCtx, s16 objectId);
}

namespace {

#define DSLOT_FREE 22          // adult trade slot until the bag is found
#define DSLOT_BAG 23           // child trade slot until the bag is found
#define DSLOT_TRADE_CHILD 24
#define DSLOT_TRADE_ADULT 25
#define DSLOT_GERUDOS_CARD 26
#define DSLOT_STONE_OF_AGONY 27
#define DSLOT_SCOOTER 28
#define DSLOT_MASK_ROMANI 29 // the Happy Mask Salesman's masks (bag cells; empty until bought)
#define DSLOT_MASK_POSTMAN 30
#define DSLOT_MASK_KAFEI 31

u8* Order() {
    return gSaveContext.ship.dankInvOrder;
}

bool HasBag() {
    return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_BAG) != 0;
}

// Inventory slot a display slot stands for (-1: none; QUEST_BAG_SLOT_SCOOTER / _MASK_*).
s32 InvSlotOfDisplay(s32 d) {
    if (d < 22) {
        return d;
    }
    bool bag = HasBag();
    switch (d) {
        case DSLOT_FREE:
            return bag ? -1 : SLOT_TRADE_ADULT;
        case DSLOT_BAG:
            return bag ? -1 : SLOT_TRADE_CHILD;
        case DSLOT_TRADE_CHILD:
            return bag ? SLOT_TRADE_CHILD : -1;
        case DSLOT_TRADE_ADULT:
            return bag ? SLOT_TRADE_ADULT : -1;
        case DSLOT_SCOOTER:
            return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_SCOOTER) ? QUEST_BAG_SLOT_SCOOTER : -1;
        case DSLOT_MASK_ROMANI:
            return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_MASK_ROMANI) ? QUEST_BAG_SLOT_MASK_ROMANI : -1;
        case DSLOT_MASK_POSTMAN:
            return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_MASK_POSTMAN) ? QUEST_BAG_SLOT_MASK_POSTMAN : -1;
        case DSLOT_MASK_KAFEI:
            return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_MASK_KAFEI) ? QUEST_BAG_SLOT_MASK_KAFEI : -1;
        default:
            return -1;
    }
}

u8 ItemOfDisplay(s32 d) {
    bool bag = HasBag();
    if (d == DSLOT_BAG && bag) {
        return ITEM_QUEST_BAG;
    }
    if (d == DSLOT_GERUDOS_CARD) {
        return (bag && CHECK_QUEST_ITEM(QUEST_GERUDO_CARD)) ? ITEM_GERUDO_CARD : ITEM_NONE;
    }
    if (d == DSLOT_STONE_OF_AGONY) {
        return (bag && CHECK_QUEST_ITEM(QUEST_STONE_OF_AGONY)) ? ITEM_STONE_OF_AGONY : ITEM_NONE;
    }
    s32 slot = InvSlotOfDisplay(d);
    switch (slot) {
        case QUEST_BAG_SLOT_SCOOTER:
            return ITEM_SCOOTER;
        case QUEST_BAG_SLOT_MASK_ROMANI:
            return ITEM_MASK_ROMANI;
        case QUEST_BAG_SLOT_MASK_POSTMAN:
            return ITEM_MASK_POSTMAN;
        case QUEST_BAG_SLOT_MASK_KAFEI:
            return ITEM_MASK_KAFEI;
    }
    return (slot >= 0) ? gSaveContext.inventory.items[slot] : ITEM_NONE;
}

void ResetOrder() {
    for (int i = 0; i < QUEST_BAG_POSITIONS; i++) {
        Order()[i] = (u8)i;
    }
}

// ---- Getting the bag: a chest in Link's house ---------------------------------------------------

void SpawnChestInLinksHouse() {
    PlayState* play = gPlayState;
    if (play == nullptr || play->sceneNum != SCENE_LINKS_HOUSE || HasBag() || IS_RANDO) {
        return;
    }
    // Already spawned in this room?
    for (Actor* a = play->actorCtx.actorLists[ACTORCAT_CHEST].head; a != nullptr; a = a->next) {
        if (a->id == ACTOR_EN_BOX && ((a->params >> 5) & 0x7F) == GI_QUEST_BAG) {
            return;
        }
    }
    if (Object_GetIndex(&play->objectCtx, OBJECT_BOX) < 0) {
        Object_Spawn(&play->objectCtx, OBJECT_BOX);
    }
    // Same spot as the N64 mod: by the wall, facing into the room. Small chest, treasure flag 1.
    s16 params = (5 /* ENBOX_TYPE_SMALL */ << 12) | (GI_QUEST_BAG << 5) | 1;
    Actor_Spawn(&play->actorCtx, play, ACTOR_EN_BOX, -70.0f, 0.0f, 72.0f, 0, -0x4000, 0, params, false);
}

// ---- Get-item entries and their messages ---------------------------------------------------------

bool sRegistered = false;

extern "C" void DankScooter_DrawGetItem(PlayState* play, GetItemEntry* entry);

static void HerosShield_DrawGetItemEntry(PlayState* play, GetItemEntry* entry) {
    HerosShield_DrawGetItem(play);
}

void RegisterItemsAndMessages() {
    if (sRegistered) {
        return;
    }
    sRegistered = true;
    ItemTableManager::Instance->AddItemEntry(
        MOD_NONE, GI_QUEST_BAG,
        GET_ITEM(ITEM_QUEST_BAG, OBJECT_GI_DEKUPOUCH, GID_BULLET_BAG, TEXT_QUEST_BAG_GET, 0x80, CHEST_ANIM_LONG,
                 ITEM_CATEGORY_MAJOR, MOD_NONE, GI_QUEST_BAG));
    CustomMessageManager::Instance->CreateGetItemMessage(
        customMessageTableID, (GetItemID)TEXT_QUEST_BAG_GET, ITEM_QUEST_BAG,
        CustomMessage("You got the %rQuest Bag%w!&It holds the special items you&collect on your side quests. "
                      "Open&it with %bA%w on the Select Item screen.",
                      "You got the %rQuest Bag%w!&It holds the special items you&collect on your side quests. "
                      "Open&it with %bA%w on the Select Item screen.",
                      "You got the %rQuest Bag%w!&It holds the special items you&collect on your side quests. "
                      "Open&it with %bA%w on the Select Item screen."));

    // The Scooter: one of a kind, from the Kokiri Shop
    GetItemEntry scooter =
        GET_ITEM(ITEM_SCOOTER, OBJECT_GI_ARROW, GID_ARROWS_SMALL, TEXT_SCOOTER_GET, 0x80, CHEST_ANIM_LONG,
                 ITEM_CATEGORY_MAJOR, MOD_NONE, GI_SCOOTER);
    scooter.drawFunc = DankScooter_DrawGetItem;
    ItemTableManager::Instance->AddItemEntry(MOD_NONE, GI_SCOOTER, scooter);
    const char* got = "You got the %rScooter%w!&Set it to %yC%w and press it to hop on.&Hold %bA%w to pump, tap "
                      "%bA%w to ollie,&%rB%w to brake, %yD-pad%w for tricks!";
    CustomMessageManager::Instance->CreateGetItemMessage(customMessageTableID, (GetItemID)TEXT_SCOOTER_GET,
                                                         ITEM_SCOOTER, CustomMessage(got, got, got));
    const char* desc = "\x08%rScooter  99 Rupees%w&Zip around the forest on wheels!&Only one in stock.\x0A";
    CustomMessageManager::Instance->CreateMessage(customMessageTableID, TEXT_SCOOTER_SHOP_DESC,
                                                  CustomMessage(desc, desc, desc));
    const char* buy = "\x08%rScooter%w  %r99 Rupees%w\x09\x1B%gBuy&Don't buy%w\x09";
    CustomMessageManager::Instance->CreateMessage(customMessageTableID, TEXT_SCOOTER_SHOP_BUY,
                                                  CustomMessage(buy, buy, buy));

    // The Hero's Shield (Majora's Mask): one of a kind, from the Castle Town Bazaar
    GetItemEntry hero =
        GET_ITEM(ITEM_SHIELD_HERO, OBJECT_GI_SHIELD_2, GID_SHIELD_HYLIAN, TEXT_HEROS_SHIELD_GET, 0x80, CHEST_ANIM_LONG,
                 ITEM_CATEGORY_MAJOR, MOD_NONE, GI_HEROS_SHIELD);
    hero.drawFunc = HerosShield_DrawGetItemEntry;
    ItemTableManager::Instance->AddItemEntry(MOD_NONE, GI_HEROS_SHIELD, hero);
    const char* heroGot = "You got the %rHero's Shield%w!&A metal shield that won't burn.&Only Young Link can use it.";
    CustomMessageManager::Instance->CreateGetItemMessage(customMessageTableID, (GetItemID)TEXT_HEROS_SHIELD_GET,
                                                         ITEM_SHIELD_HERO, CustomMessage(heroGot, heroGot, heroGot));
    const char* heroDesc =
        "\x08%rHero's Shield  150 Rupees%w&A sturdy metal shield. It won't&burn! Only one in stock.\x0A";
    CustomMessageManager::Instance->CreateMessage(customMessageTableID, TEXT_HEROS_SHIELD_SHOP_DESC,
                                                  CustomMessage(heroDesc, heroDesc, heroDesc));
    const char* heroBuy = "\x08%rHero's Shield%w  %r150 Rupees%w\x09\x1B%gBuy&Don't buy%w\x09";
    CustomMessageManager::Instance->CreateMessage(customMessageTableID, TEXT_HEROS_SHIELD_SHOP_BUY,
                                                  CustomMessage(heroBuy, heroBuy, heroBuy));
}

// ---- Save data ----------------------------------------------------------------------------------

void InitData(bool isDebug) {
    gSaveContext.ship.dankFlags = 0;
    ResetOrder();
}

void SaveData(SaveContext* saveContext, int sectionID, bool fullSave) {
    SaveManager::Instance->SaveData("flags", saveContext->ship.dankFlags);
    SaveManager::Instance->SaveArray("order", QUEST_BAG_POSITIONS, [&](size_t i) {
        SaveManager::Instance->SaveData("", saveContext->ship.dankInvOrder[i]);
    });
}

void LoadData() {
    SaveManager::Instance->LoadData("flags", gSaveContext.ship.dankFlags);
    SaveManager::Instance->LoadArray("order", QUEST_BAG_POSITIONS, [](size_t i) {
        SaveManager::Instance->LoadData("", gSaveContext.ship.dankInvOrder[i]);
    });
    QuestBag_ValidateOrder();
}

} // namespace

extern "C" u8 QuestBag_HasBag(void) {
    return HasBag() ? 1 : 0;
}

extern "C" u8 QuestBag_HasScooter(void) {
    return (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_HAS_SCOOTER) ? 1 : 0;
}

// The save bit that records owning a dank-oot-mod item, or 0.
static u8 FlagOfItem(u8 item) {
    switch (item) {
        case ITEM_QUEST_BAG:
            return QUEST_BAG_FLAG_HAS_BAG;
        case ITEM_SCOOTER:
            return QUEST_BAG_FLAG_HAS_SCOOTER;
        case ITEM_MASK_ROMANI:
            return QUEST_BAG_FLAG_HAS_MASK_ROMANI;
        case ITEM_MASK_POSTMAN:
            return QUEST_BAG_FLAG_HAS_MASK_POSTMAN;
        case ITEM_MASK_KAFEI:
            return QUEST_BAG_FLAG_HAS_MASK_KAFEI;
        default:
            return 0;
    }
}

extern "C" u8 QuestBag_HasMask(u8 item) {
    return (IS_DANK_MASK(item) && (gSaveContext.ship.dankFlags & FlagOfItem(item))) ? 1 : 0;
}

extern "C" void QuestBag_GiveItem(u8 item) {
    gSaveContext.ship.dankFlags |= FlagOfItem(item);
    QuestBag_ValidateOrder();
}

extern "C" void QuestBag_ValidateOrder(void) {
    u8* order = Order();
    bool seen[QUEST_BAG_POSITIONS] = {};
    for (int i = 0; i < QUEST_BAG_POSITIONS; i++) {
        if (order[i] >= QUEST_BAG_POSITIONS || seen[order[i]]) {
            ResetOrder();
            break;
        }
        seen[order[i]] = true;
    }
    if (HasBag() && order[QUEST_BAG_GRID_POS] != DSLOT_BAG) {
        // The bag always sits in the bottom-right spot: swap whatever is there with it.
        for (int i = 0; i < QUEST_BAG_POSITIONS; i++) {
            if (order[i] == DSLOT_BAG) {
                order[i] = order[QUEST_BAG_GRID_POS];
                order[QUEST_BAG_GRID_POS] = DSLOT_BAG;
                break;
            }
        }
    }
}

extern "C" u8 QuestBag_ItemAtPos(s32 pos) {
    if (pos < 0 || pos >= QUEST_BAG_POSITIONS) {
        return ITEM_NONE;
    }
    return ItemOfDisplay(Order()[pos]);
}

extern "C" s32 QuestBag_InvSlotAtPos(s32 pos) {
    if (pos < 0 || pos >= QUEST_BAG_POSITIONS) {
        return -1;
    }
    return InvSlotOfDisplay(Order()[pos]);
}

extern "C" s32 QuestBag_PosOfInvSlot(s32 slot) {
    for (int i = 0; i < QUEST_BAG_POSITIONS; i++) {
        if (InvSlotOfDisplay(Order()[i]) == slot) {
            return i;
        }
    }
    return -1;
}

extern "C" u8 QuestBag_PosAgeOk(s32 pos) {
    s32 slot = QuestBag_InvSlotAtPos(pos);
    if (CVarGetInteger(CVAR_CHEAT("TimelessEquipment"), 0)) {
        return 1;
    }
    if (slot >= QUEST_BAG_SLOT_MASK_ROMANI && slot <= QUEST_BAG_SLOT_SCOOTER) { // Scooter and masks: Young Link
        return LINK_IS_CHILD ? 1 : 0;
    }
    if (slot < 0) {
        return 1;
    }
    return (gSlotAgeReqs[slot] == 9 /* AGE_REQ_NONE */ || gSlotAgeReqs[slot] == gSaveContext.linkAge) ? 1 : 0;
}

extern "C" u8 QuestBag_PosMovable(s32 pos) {
    u8 item = QuestBag_ItemAtPos(pos);
    return (pos != QUEST_BAG_GRID_POS || !HasBag()) && item != ITEM_NONE && item != ITEM_QUEST_BAG;
}

extern "C" u8 QuestBag_PosAssignable(s32 pos) {
    u8 item = QuestBag_ItemAtPos(pos);
    s32 slot = QuestBag_InvSlotAtPos(pos);
    return item != ITEM_NONE && item != ITEM_SOLD_OUT && item != ITEM_QUEST_BAG && slot >= 0 && QuestBag_PosAgeOk(pos);
}

extern "C" void QuestBag_SwapPositions(s32 a, s32 b) {
    if (a < 0 || b < 0 || a >= QUEST_BAG_POSITIONS || b >= QUEST_BAG_POSITIONS) {
        return;
    }
    u8 t = Order()[a];
    Order()[a] = Order()[b];
    Order()[b] = t;
    QuestBag_ValidateOrder();
}

void QuestBag_RegisterHooks() {
    SaveManager::Instance->AddInitFunction(InitData);
    SaveManager::Instance->AddLoadFunction("dankMod", 1, LoadData);
    SaveManager::Instance->AddSaveFunction("dankMod", 1, SaveData, true, SECTION_PARENT_NONE);
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneSpawnActors>([]() { SpawnChestInLinksHouse(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnLoadGame>([](int32_t fileNum) {
        RegisterItemsAndMessages();
        QuestBag_ValidateOrder();
    });
}
