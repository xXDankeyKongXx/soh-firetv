/**
 * dank-oot-mod: the Majora's Mask masks the Happy Mask Salesman sells on the Kokiri Forest bridge (models from
 * dank.o2r, soh/dank_assets/mm): their get-item models over Link's head.
 */
#include "global.h"
#include "soh/Enhancements/MaskSalesman/MaskSalesman.h"
#include "soh/Enhancements/MaskSalesman/MaskAssets.h"
#include "soh/Enhancements/item-tables/ItemTableTypes.h"

// Get-item draw (over Link's head; the matrix already has the get-item scale).
void DankMask_DrawGetItem(PlayState* play, GetItemEntry* entry) {
    Gfx* dl = DankMask_WornDL(entry->itemId);
    if (dl == NULL) {
        return;
    }
    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_25Opa(play->state.gfxCtx);
    Matrix_Push();
    Matrix_Scale(DANK_MASK_GI_SCALE, DANK_MASK_GI_SCALE, DANK_MASK_GI_SCALE, MTXMODE_APPLY);
    Matrix_RotateY(-M_PI / 2, MTXMODE_APPLY); // the face (head-limb -y, after the turn below +x) toward the camera
    Matrix_RotateZ(M_PI / 2, MTXMODE_APPLY);  // head-limb x (up out of the head) -> y
    Matrix_Translate(-DANK_MASK_CENTER_X, -DANK_MASK_CENTER_Y, 0.0f, MTXMODE_APPLY);
    gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(POLY_OPA_DISP++, dl);
    Matrix_Pop();
    CLOSE_DISPS(play->state.gfxCtx);
}
