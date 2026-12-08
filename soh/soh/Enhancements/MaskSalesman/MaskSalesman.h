#ifndef MASK_SALESMAN_H
#define MASK_SALESMAN_H

// The Happy Mask Salesman on the Kokiri Forest bridge (Majora's Mask's look, animations and voice) and the
// three Majora's Mask masks he sells to Young Link: Romani's Mask (99), the Postman's Mask (50) and Kafei's
// Mask (50). Design: docs/superpowers/specs/2026-12-08-mask-salesman-bridge-design.md.
//
// Ownership and the "met him" bits live in the Quest Bag's save data (QUEST_BAG_FLAG_*); the masks are Quest Bag
// items (ITEM_MASK_ROMANI...). Assets come from dank.o2r (soh/dank_assets/mm).

#include <z64.h>

#ifdef __cplusplus
extern "C" {
#endif

// Link has met the salesman in his Castle Town shop (or, for saves from before this mod, has borrowed a mask).
u8 MaskSalesman_HasMet(void);
void MaskSalesman_SetMet(void);

// The masks' get-item models (src/code/dank_masks.c).
struct GetItemEntry;
void DankMask_DrawGetItem(PlayState* play, struct GetItemEntry* entry);
// Link's head-limb matrix from this frame's draw (z_player_lib.c) and the worn mask drawn there (z_player.c).
extern MtxF gDankMaskHeadMf;
void DankMask_DrawWorn(PlayState* play, u8 currentMask);

#ifdef __cplusplus
}

#include "soh/Enhancements/custom-message/CustomMessageManager.h"

void MaskSalesman_RegisterHooks();
// Fills in TEXT_SALESMAN_LIST's prices ("Sold out" for masks already bought).
void MaskSalesman_FillList(CustomMessage& message);
#endif

#endif // MASK_SALESMAN_H
