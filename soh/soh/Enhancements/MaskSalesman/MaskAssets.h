#ifndef MASK_ASSETS_H
#define MASK_ASSETS_H

// Majora's Mask models from dank.o2r (soh/dank_assets/mm/README.md).
#include <libultraship/libultra.h>
#include "z64item.h"

#define dgRomaniMaskDL "__OTR__objects/object_mask_romerny/object_mask_romerny_DL_0007A0"
#define dgPostmansMaskDL "__OTR__objects/object_mask_posthat/object_mask_posthat_DL_000290"
#define dgKafeisMaskDL "__OTR__objects/object_mask_kerfay/gKafeisMaskDL"
static const char gRomaniMaskDL[] = dgRomaniMaskDL;
static const char gPostmansMaskDL[] = dgPostmansMaskDL;
static const char gKafeisMaskDL[] = dgKafeisMaskDL;

#define dgHappyMaskSalesmanSkel "__OTR__objects/object_osn/gHappyMaskSalesmanSkel"
#define dgHappyMaskSalesmanIdleAnim "__OTR__objects/object_osn/gHappyMaskSalesmanIdleAnim"
#define dgHappyMaskSalesmanHandsClaspedAnim "__OTR__objects/object_osn/gHappyMaskSalesmanHandsClaspedAnim"
#define dgHappyMaskSalesmanEyeOpenTex "__OTR__objects/object_osn/gHappyMaskSalesmanEyeOpenTex"
#define dgHappyMaskSalesmanEyeClosedHappyTex "__OTR__objects/object_osn/gHappyMaskSalesmanEyeClosedHappyTex"
#define dgHappyMaskSalesmanSmileTex "__OTR__objects/object_osn/gHappyMaskSalesmanSmileTex"
static const char gHappyMaskSalesmanSkel[] = dgHappyMaskSalesmanSkel;
static const char gHappyMaskSalesmanIdleAnim[] = dgHappyMaskSalesmanIdleAnim;
static const char gHappyMaskSalesmanHandsClaspedAnim[] = dgHappyMaskSalesmanHandsClaspedAnim;
static const char gHappyMaskSalesmanEyeOpenTex[] = dgHappyMaskSalesmanEyeOpenTex;
static const char gHappyMaskSalesmanEyeClosedHappyTex[] = dgHappyMaskSalesmanEyeClosedHappyTex;
static const char gHappyMaskSalesmanSmileTex[] = dgHappyMaskSalesmanSmileTex;

// The masks' vertices are in MM Link's head-limb space: about 2000 units across, centred near (530, -660, 0),
// x pointing up out of the head. The get-item draw recentres and turns them to face the camera.
#define DANK_MASK_GI_SCALE 0.05f
#define DANK_MASK_CENTER_X 530.0f
#define DANK_MASK_CENTER_Y -660.0f

// Fit on Young Link's head (head-limb units), tuned by eye on the TV.
#define DANK_MASK_WORN_X 0.0f
#define DANK_MASK_WORN_Y 0.0f
#define DANK_MASK_WORN_Z 0.0f
#define DANK_MASK_WORN_SCALE 1.0f

// The worn model for a mask item (ITEM_MASK_ROMANI...), NULL for anything else.
static inline Gfx* DankMask_WornDL(u16 item) {
    switch (item) {
        case ITEM_MASK_ROMANI: return (Gfx*)gRomaniMaskDL;
        case ITEM_MASK_POSTMAN: return (Gfx*)gPostmansMaskDL;
        case ITEM_MASK_KAFEI: return (Gfx*)gKafeisMaskDL;
        default: return NULL;
    }
}

#endif
