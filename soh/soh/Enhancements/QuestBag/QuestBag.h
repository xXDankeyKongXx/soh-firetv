#ifndef QUEST_BAG_H
#define QUEST_BAG_H

// Quest Bag and item rearranging, ported from dank-oot-mod (the N64 decomp mod).
//
// The Quest Bag is found in a chest in Link's house. It takes the bottom-right spot of Select Item
// (the old child trade slot) and opens into a 3x3 bag. The trade items move into the bag, two bag
// cells show the Gerudo's Card and Stone of Agony, and the rest hold the Scooter and the masks the
// Happy Mask Salesman sells. Holding A on an item
// for 3 seconds picks it up so it can be moved anywhere on Select Item or into the bag.
//
// Unlike the N64 mod, the game's inventory itself is unchanged (so saves and everything that reads
// the inventory keep working): only where things are shown changes. Each Select Item position
// (0-23) and bag cell (24-32) shows a "display slot":
//   0-21  the inventory slot of the same number
//   22    the adult trade slot, or nothing once the bag is found (its item moves into the bag)
//   23    the child trade slot, or the Quest Bag once it's found
//   24    (bag) the child trade item         25  (bag) the adult trade item
//   26    (bag) Gerudo's Card, display only  27  (bag) Stone of Agony, display only
//   28    (bag) the Scooter                  29-31  (bag) Romani's, the Postman's, Kafei's Mask
//   32    (bag) empty
// The Scooter and the masks show up once owned (bought); until then their cells are empty.
// gSaveContext.ship.dankInvOrder[position] = display slot. It's saved in the "dankMod" section.

#include <z64.h>

#define QUEST_BAG_POSITIONS 33
#define QUEST_BAG_FIRST_POS 24
#define QUEST_BAG_CELLS 9
#define QUEST_BAG_COLS 3
#define QUEST_BAG_ROWS 3
#define QUEST_BAG_GRID_POS 23 // where the bag itself is shown

#define QUEST_BAG_FLAG_HAS_BAG (1 << 0)
#define QUEST_BAG_FLAG_HAS_SCOOTER (1 << 1)
#define QUEST_BAG_FLAG_MET_SALESMAN (1 << 2)   // talked to the Happy Mask Salesman in his Castle Town shop
#define QUEST_BAG_FLAG_BRIDGE_TALKED (1 << 3)  // had the first talk with him on the Kokiri Forest bridge
#define QUEST_BAG_FLAG_HAS_MASK_ROMANI (1 << 4)
#define QUEST_BAG_FLAG_HAS_MASK_POSTMAN (1 << 5)
#define QUEST_BAG_FLAG_HAS_MASK_KAFEI (1 << 6)

// The Scooter and the masks have no inventory slot; these stand for them in C-button slot bookkeeping.
#define QUEST_BAG_SLOT_MASK_ROMANI 0x7C
#define QUEST_BAG_SLOT_MASK_POSTMAN 0x7D
#define QUEST_BAG_SLOT_MASK_KAFEI 0x7E
#define QUEST_BAG_SLOT_SCOOTER 0x7F

#define TEXT_QUEST_BAG_GET 0x7F10
#define TEXT_SCOOTER_GET 0x7F11
#define TEXT_SCOOTER_SHOP_DESC 0x7F12 // Kokiri Shop: cursor on the Scooter
#define TEXT_SCOOTER_SHOP_BUY 0x7F13  // Kokiri Shop: Buy / Don't buy
// The Happy Mask Salesman on the Kokiri Forest bridge (soh/Enhancements/MaskSalesman)
#define TEXT_SALESMAN_FIRST 0x7F14    // first talk, then the mask list
#define TEXT_SALESMAN_GREET 0x7F15    // later talks: Yes / No
#define TEXT_SALESMAN_BYE 0x7F16      // after No
#define TEXT_SALESMAN_LIST 0x7F17     // three choices, one per mask
#define TEXT_SALESMAN_SOLD_OUT 0x7F18 // picked a mask already bought
#define TEXT_MASK_ROMANI_GET 0x7F19
#define TEXT_MASK_POSTMAN_GET 0x7F1A
#define TEXT_MASK_KAFEI_GET 0x7F1B
#define TEXT_DANK_FIRST TEXT_QUEST_BAG_GET
// The Hero's Shield in the Castle Town Bazaar (in place of the Recovery Heart)
#define TEXT_HEROS_SHIELD_GET 0x7F1C
#define TEXT_HEROS_SHIELD_SHOP_DESC 0x7F1D
#define TEXT_HEROS_SHIELD_SHOP_BUY 0x7F1E
#define TEXT_DANK_LAST TEXT_HEROS_SHIELD_SHOP_BUY
#define SCOOTER_SHOP_PRICE 99
#define MASK_ROMANI_PRICE 99
#define MASK_POSTMAN_PRICE 50
#define MASK_KAFEI_PRICE 50
#define HEROS_SHIELD_PRICE 150

#ifdef __cplusplus
extern "C" {
#endif

u8 QuestBag_HasBag(void);
u8 QuestBag_HasScooter(void);
// Whether Link has bought ITEM_MASK_ROMANI / ITEM_MASK_POSTMAN / ITEM_MASK_KAFEI.
u8 QuestBag_HasMask(u8 item);
// src/code/dank_scooter.c
struct PlayState;
void DankScooter_DrawModel(struct PlayState* play, float scale);
// src/code/z_player_lib.c: the Hero's Shield's get-item model (the matrix is already set up)
void HerosShield_DrawGetItem(struct PlayState* play);
// Item_Give for the dank-oot-mod items (IS_DANK_ITEM).
void QuestBag_GiveItem(u8 item);

// What's shown at a Select Item position (0-23) or bag cell position (24-32).
u8 QuestBag_ItemAtPos(s32 pos);
// Inventory slot of what's at a position, QUEST_BAG_SLOT_SCOOTER / _MASK_*, or -1 (bag, display-only, empty).
s32 QuestBag_InvSlotAtPos(s32 pos);
// Where an inventory slot (or QUEST_BAG_SLOT_SCOOTER / _MASK_*) is shown: 0-23, 24-32 (in the bag), or -1.
s32 QuestBag_PosOfInvSlot(s32 slot);
// The age check for a position (CHECK_AGE_REQ_SLOT for inventory slots).
u8 QuestBag_PosAgeOk(s32 pos);
// Whether what's at a position can be picked up and moved / put on a C button.
u8 QuestBag_PosMovable(s32 pos);
u8 QuestBag_PosAssignable(s32 pos);
void QuestBag_SwapPositions(s32 a, s32 b);
void QuestBag_ValidateOrder(void);

#ifdef __cplusplus
}

void QuestBag_RegisterHooks();
#endif

#endif // QUEST_BAG_H
