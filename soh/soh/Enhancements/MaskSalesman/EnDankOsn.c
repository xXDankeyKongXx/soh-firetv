/**
 * dank-oot-mod: the Happy Mask Salesman on the Kokiri Forest bridge (EnDankOsn.h).
 *
 * Talk: the first time, TEXT_SALESMAN_FIRST and then the mask list; after that, TEXT_SALESMAN_GREET's Yes / No.
 * No (or B) gets TEXT_SALESMAN_BYE. Picking a mask: "sold out" if Link has it, the shops' not-enough-Rupees line if
 * he can't pay, otherwise the Rupees go and the mask is handed over (GI_MASK_*). His Majora's Mask laugh plays when
 * a talk starts and when he says goodbye.
 */
#include "EnDankOsn.h"
#include "MaskAssets.h"
#include "MaskSalesman.h"
#include "SalesmanVoice.h"
#include "global.h"
#include "soh/Enhancements/QuestBag/QuestBag.h"

#define TEXT_NEED_RUPEES 0x85 // the shops' "You don't have enough Rupees!"

s16 gEnDankOsnId;

static void EnDankOsn_Idle(EnDankOsn* this, PlayState* play);
static void EnDankOsn_Talk(EnDankOsn* this, PlayState* play);
static void EnDankOsn_GiveMask(EnDankOsn* this, PlayState* play);

static ColliderCylinderInit sCylinderInit = {
    {
        COLTYPE_NONE,
        AT_NONE,
        AC_NONE,
        OC1_ON | OC1_TYPE_ALL,
        OC2_TYPE_1,
        COLSHAPE_CYLINDER,
    },
    {
        ELEMTYPE_UNK0,
        { 0x00000000, 0x00, 0x00 },
        { 0x00000000, 0x00, 0x00 },
        TOUCH_NONE,
        BUMP_NONE,
        OCELEM_ON,
    },
    { 30, 40, 0, { 0, 0, 0 } },
};

// Majora's Mask's display lists call segment 0x0C for their render mode (MM's Scene_SetRenderModeXlu(play, 0, 1)):
// a table of three two-command lists (surface, decal, interpenetrating) that they call by byte offset, 0x00, 0x10
// or 0x20 (his head calls 0x0C000010). The renderer adds that offset as bytes, so the table must reach past 0x20:
// with the Fire TV's 8-byte commands a one-entry table sent the head into whatever data followed it (a crash).
static Gfx sOpaRenderModeDL[] = {
    gsDPSetRenderMode(G_RM_AA_ZB_OPA_SURF, G_RM_AA_ZB_OPA_SURF2),
    gsSPEndDisplayList(),
    gsDPSetRenderMode(G_RM_AA_ZB_OPA_DECAL, G_RM_AA_ZB_OPA_DECAL2),
    gsSPEndDisplayList(),
    gsDPSetRenderMode(G_RM_AA_ZB_OPA_INTER, G_RM_AA_ZB_OPA_INTER2),
    gsSPEndDisplayList(),
};

static const struct {
    u8 item;
    u16 getItemId;
    s16 price;
} sMasks[] = {
    { ITEM_MASK_ROMANI, GI_MASK_ROMANI, MASK_ROMANI_PRICE },
    { ITEM_MASK_POSTMAN, GI_MASK_POSTMAN, MASK_POSTMAN_PRICE },
    { ITEM_MASK_KAFEI, GI_MASK_KAFEI, MASK_KAFEI_PRICE },
};

void EnDankOsn_Init(Actor* thisx, PlayState* play) {
    EnDankOsn* this = (EnDankOsn*)thisx;

    ActorShape_Init(&this->actor.shape, 0.0f, ActorShadow_DrawCircle, 20.0f);
    SkelAnime_InitFlex(play, &this->skelAnime, (FlexSkeletonHeader*)gHappyMaskSalesmanSkel,
                       (AnimationHeader*)gHappyMaskSalesmanIdleAnim, this->jointTable, this->morphTable,
                       DANK_OSN_LIMB_MAX);
    Collider_InitCylinder(play, &this->collider);
    Collider_SetCylinder(play, &this->collider, &this->actor, &sCylinderInit);
    this->actor.colChkInfo.mass = MASS_IMMOVABLE;
    this->actor.targetMode = 6;
    this->homeYaw = this->actor.shape.rot.y = this->actor.world.rot.y;
    this->actionFunc = EnDankOsn_Idle;
}

void EnDankOsn_Destroy(Actor* thisx, PlayState* play) {
    EnDankOsn* this = (EnDankOsn*)thisx;

    Collider_DestroyCylinder(play, &this->collider);
}

static void EnDankOsn_SayGoodbye(PlayState* play, EnDankOsn* this) {
    Message_ContinueTextbox(play, TEXT_SALESMAN_BYE);
    SalesmanVoice_Play(&this->actor, SALESMAN_VOICE_GOODBYE);
}

static void EnDankOsn_Buy(PlayState* play, EnDankOsn* this, s32 choice) {
    if (choice < 0 || choice >= ARRAY_COUNT(sMasks)) {
        EnDankOsn_SayGoodbye(play, this);
    } else if (QuestBag_HasMask(sMasks[choice].item)) {
        Message_ContinueTextbox(play, TEXT_SALESMAN_SOLD_OUT);
    } else if (gSaveContext.rupees < sMasks[choice].price) {
        Message_ContinueTextbox(play, TEXT_NEED_RUPEES);
    } else {
        Rupees_ChangeBy(-sMasks[choice].price);
        Message_CloseTextbox(play);
        this->getItemId = sMasks[choice].getItemId;
        this->actionFunc = EnDankOsn_GiveMask;
        Actor_OfferGetItem(&this->actor, play, this->getItemId, 10000.0f, 50.0f);
    }
}

static void EnDankOsn_Idle(EnDankOsn* this, PlayState* play) {
    Math_SmoothStepToS(&this->actor.shape.rot.y, this->homeYaw, 4, 0x800, 0x100);
    if (Actor_ProcessTalkRequest(&this->actor, play)) {
        SalesmanVoice_Play(&this->actor, SALESMAN_VOICE_GREET);
        this->actionFunc = EnDankOsn_Talk;
    } else {
        this->actor.textId =
            (gSaveContext.ship.dankFlags & QUEST_BAG_FLAG_BRIDGE_TALKED) ? TEXT_SALESMAN_GREET : TEXT_SALESMAN_FIRST;
        func_8002F2CC(&this->actor, play, 100.0f); // offer to talk
    }
}

static void EnDankOsn_Talk(EnDankOsn* this, PlayState* play) {
    MessageContext* msgCtx = &play->msgCtx;
    Input* input = &play->state.input[0];
    u16 textId = msgCtx->textId;

    Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 4, 0x800, 0x100);

    switch (Message_GetState(msgCtx)) {
        case TEXT_STATE_EVENT:
            if (Message_ShouldAdvance(play)) {
                if (textId == TEXT_SALESMAN_FIRST) {
                    gSaveContext.ship.dankFlags |= QUEST_BAG_FLAG_BRIDGE_TALKED;
                    Message_ContinueTextbox(play, TEXT_SALESMAN_LIST);
                } else {
                    Message_CloseTextbox(play);
                    this->actionFunc = EnDankOsn_Idle;
                }
            }
            break;

        case TEXT_STATE_CHOICE:
            if (Message_ShouldAdvance(play)) {
                s32 cancel = CHECK_BTN_ALL(input->press.button, BTN_B);
                if (textId == TEXT_SALESMAN_GREET) {
                    if (!cancel && (msgCtx->choiceIndex == 0)) {
                        Message_ContinueTextbox(play, TEXT_SALESMAN_LIST);
                    } else {
                        EnDankOsn_SayGoodbye(play, this);
                    }
                } else if (textId == TEXT_SALESMAN_LIST) {
                    EnDankOsn_Buy(play, this, cancel ? -1 : msgCtx->choiceIndex);
                }
            }
            break;

        default:
            if (Actor_TextboxIsClosing(&this->actor, play)) {
                this->actionFunc = EnDankOsn_Idle;
            }
            break;
    }
}

static void EnDankOsn_GiveMask(EnDankOsn* this, PlayState* play) {
    if (Actor_HasParent(&this->actor, play)) {
        this->actor.parent = NULL;
        this->actionFunc = EnDankOsn_Idle;
    } else {
        Actor_OfferGetItem(&this->actor, play, this->getItemId, 10000.0f, 50.0f);
    }
}

void EnDankOsn_Update(Actor* thisx, PlayState* play) {
    EnDankOsn* this = (EnDankOsn*)thisx;

    SkelAnime_Update(&this->skelAnime);
    this->actionFunc(this, play);
    this->actor.world.rot.y = this->actor.shape.rot.y;
    Actor_SetFocus(&this->actor, 60.0f);
    Collider_UpdateCylinder(&this->actor, &this->collider);
    CollisionCheck_SetOC(play, &play->colChkCtx, &this->collider.base);
}

void EnDankOsn_Draw(Actor* thisx, PlayState* play) {
    EnDankOsn* this = (EnDankOsn*)thisx;

    OPEN_DISPS(play->state.gfxCtx);
    Gfx_SetupDL_25Opa(play->state.gfxCtx);
    // His usual face in Majora's Mask: eyes closed in a smile
    gSPSegment(POLY_OPA_DISP++, 0x08, (uintptr_t)gHappyMaskSalesmanEyeClosedHappyTex);
    gSPSegment(POLY_OPA_DISP++, 0x09, (uintptr_t)gHappyMaskSalesmanSmileTex);
    gSPSegment(POLY_OPA_DISP++, 0x0C, (uintptr_t)sOpaRenderModeDL);
    gDPSetEnvColor(POLY_OPA_DISP++, 255, 255, 255, 255);
    SkelAnime_DrawFlexOpa(play, this->skelAnime.skeleton, this->skelAnime.jointTable, this->skelAnime.dListCount,
                          NULL, NULL, this);
    CLOSE_DISPS(play->state.gfxCtx);
}
