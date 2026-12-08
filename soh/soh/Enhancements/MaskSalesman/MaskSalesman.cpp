#include "MaskSalesman.h"
#include "EnDankOsn.h"

#include <libultraship/bridge.h>
#include "soh/Enhancements/QuestBag/QuestBag.h"
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/item-tables/ItemTableManager.h"
#include "soh/OTRGlobals.h"

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
extern PlayState* gPlayState;
}

namespace {

// The creative director's lines, word for word (only line and box breaks added).
const char* kFirst = "I see you've found me again!^Make sure in your travels you&keep your eyes out for&more "
                     "masks.^Here you may purchase any of&these ones!\x0B"; // event: the list follows
const char* kGreet = "Greetings friend! Would you like&to buy any masks?&\x1B%gYes&No%w";
const char* kBye = "I hope you bring joy and&happiness to everyone!";
// Three choices; [[romani]] etc. become the price or "Sold out" (MaskSalesman_FillList).
const char* kList = "\x08\x1C%gRomani's Mask    [[romani]]&Postman's Mask   [[postman]]&Kafei's Mask     "
                    "[[kafei]]%w\x09";
const char* kSoldOut = "I'm afraid that one is sold out.";

struct MaskInfo {
    u8 item;
    u16 getItemId;
    u16 textId;
    const char* got;
};

const MaskInfo kMasks[] = {
    { ITEM_MASK_ROMANI, GI_MASK_ROMANI, TEXT_MASK_ROMANI_GET,
      "You got %rRomani's Mask%w!&Set it to %yC%w and wear it to get&milk from any cow!" },
    { ITEM_MASK_POSTMAN, GI_MASK_POSTMAN, TEXT_MASK_POSTMAN_GET,
      "You got the %rPostman's Mask%w!&Set it to %yC%w to wear it." },
    { ITEM_MASK_KAFEI, GI_MASK_KAFEI, TEXT_MASK_KAFEI_GET, "You got %rKafei's Mask%w!&Set it to %yC%w to wear it." },
};

void CreateMessage(u16 textId, const char* text) {
    CustomMessageManager::Instance->CreateMessage(customMessageTableID, textId, CustomMessage(text, text, text));
}

bool sRegistered = false;

void RegisterItemsAndMessages() {
    if (sRegistered) {
        return;
    }
    sRegistered = true;
    for (const MaskInfo& m : kMasks) {
        GetItemEntry entry = GET_ITEM(m.item, OBJECT_GI_ARROW, GID_ARROWS_SMALL, m.textId, 0x80, CHEST_ANIM_LONG,
                                      ITEM_CATEGORY_MAJOR, MOD_NONE, m.getItemId);
        entry.drawFunc = DankMask_DrawGetItem;
        ItemTableManager::Instance->AddItemEntry(MOD_NONE, m.getItemId, entry);
        CustomMessageManager::Instance->CreateGetItemMessage(customMessageTableID, (GetItemID)m.textId, (ItemID)m.item,
                                                             CustomMessage(m.got, m.got, m.got));
    }
    CreateMessage(TEXT_SALESMAN_FIRST, kFirst);
    CreateMessage(TEXT_SALESMAN_GREET, kGreet);
    CreateMessage(TEXT_SALESMAN_BYE, kBye);
    CreateMessage(TEXT_SALESMAN_LIST, kList);
    CreateMessage(TEXT_SALESMAN_SOLD_OUT, kSoldOut);
}

// He stands in the middle of the bridge between Kokiri Forest and Hyrule Field (Lost Woods), for Young Link, once
// Link has met him in his shop. The bridge's ends are Link's spawn points for the two bridge entrances; he goes
// halfway between them, on the floor, facing the Kokiri Forest end.
void SpawnOnBridge() {
    PlayState* play = gPlayState;
    if (play == nullptr || play->sceneNum != SCENE_LOST_WOODS || !LINK_IS_CHILD || !MaskSalesman_HasMet() ||
        play->setupEntranceList == nullptr || play->linkActorEntry == nullptr) {
        return;
    }
    EntranceEntry forestEnd = play->setupEntranceList[gEntranceTable[ENTR_LOST_WOODS_BRIDGE_EAST_EXIT].spawn];
    EntranceEntry fieldEnd = play->setupEntranceList[gEntranceTable[ENTR_LOST_WOODS_BRIDGE_WEST_EXIT].spawn];
    if (forestEnd.room != play->roomCtx.curRoom.num || fieldEnd.room != forestEnd.room) {
        return; // Link is elsewhere in the Lost Woods
    }
    for (Actor* a = play->actorCtx.actorLists[ACTORCAT_NPC].head; a != nullptr; a = a->next) {
        if (a->id == gEnDankOsnId) {
            return;
        }
    }
    // linkActorEntry points into the scene's spawn list at the current spawn
    ActorEntry* spawns = play->linkActorEntry - play->setupEntranceList[play->curSpawn].spawn;
    Vec3s a = spawns[forestEnd.spawn].pos;
    Vec3s b = spawns[fieldEnd.spawn].pos;
    Vec3f mid = { (a.x + b.x) / 2.0f, (a.y + b.y) / 2.0f + 50.0f, (a.z + b.z) / 2.0f };
    Vec3f forest = { (f32)a.x, (f32)a.y, (f32)a.z };
    CollisionPoly* poly;
    f32 floorY = BgCheck_EntityRaycastFloor2(play, &play->colCtx, &poly, &mid);
    if (floorY > BGCHECK_Y_MIN) {
        mid.y = floorY;
    } else {
        mid.y -= 50.0f;
    }
    Actor_Spawn(&play->actorCtx, play, gEnDankOsnId, mid.x, mid.y, mid.z, 0, Math_Vec3f_Yaw(&mid, &forest), 0, 0,
                false);
}

} // namespace

void MaskSalesman_FillList(CustomMessage& message) {
    auto price = [](u8 item, int rupees) {
        return QuestBag_HasMask(item) ? std::string("Sold out") : std::to_string(rupees) + " Rupees";
    };
    message.Replace("[[romani]]", price(ITEM_MASK_ROMANI, MASK_ROMANI_PRICE));
    message.Replace("[[postman]]", price(ITEM_MASK_POSTMAN, MASK_POSTMAN_PRICE));
    message.Replace("[[kafei]]", price(ITEM_MASK_KAFEI, MASK_KAFEI_PRICE));
}

extern "C" u8 MaskSalesman_HasMet(void) {
    if (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_MET_SALESMAN) {
        return 1;
    }
    // Saves from before this mod: anyone who has borrowed (or sold, or paid for) a mask from the shop has met him.
    u8 trade = INV_CONTENT(ITEM_TRADE_CHILD);
    return (Flags_GetItemGetInf(ITEMGETINF_38) || Flags_GetItemGetInf(ITEMGETINF_39) ||
            Flags_GetItemGetInf(ITEMGETINF_3A) || Flags_GetItemGetInf(ITEMGETINF_3B) ||
            Flags_GetEventChkInf(EVENTCHKINF_PAID_BACK_KEATON_MASK_FEE) ||
            Flags_GetEventChkInf(EVENTCHKINF_PAID_BACK_SKULL_MASK_FEE) ||
            Flags_GetEventChkInf(EVENTCHKINF_PAID_BACK_SPOOKY_MASK_FEE) ||
            (trade >= ITEM_MASK_KEATON && trade <= ITEM_MASK_TRUTH))
               ? 1
               : 0;
}

extern "C" void MaskSalesman_SetMet(void) {
    gSaveContext.ship.dankFlags |= QUEST_BAG_FLAG_MET_SALESMAN;
}

void MaskSalesman_RegisterHooks() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnLoadGame>(
        [](int32_t fileNum) { RegisterItemsAndMessages(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneSpawnActors>([]() { SpawnOnBridge(); });
}
