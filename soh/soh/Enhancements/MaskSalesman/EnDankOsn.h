#ifndef EN_DANK_OSN_H
#define EN_DANK_OSN_H

// The Happy Mask Salesman on the Kokiri Forest bridge: Majora's Mask's model, animations, face and voice, selling
// Romani's, the Postman's and Kafei's Mask to Young Link. A custom actor (ActorDB), spawned by MaskSalesman.cpp.

#include <z64.h>

#define DANK_OSN_LIMB_MAX 19 // MM's HAPPY_MASK_SALESMAN_LIMB_MAX: 18 limbs + none
#define DANK_OSN_LIMB_HEAD 11

struct EnDankOsn;
typedef void (*EnDankOsnActionFunc)(struct EnDankOsn*, PlayState*);

typedef struct EnDankOsn {
    Actor actor;
    SkelAnime skelAnime;
    Vec3s jointTable[DANK_OSN_LIMB_MAX];
    Vec3s morphTable[DANK_OSN_LIMB_MAX];
    ColliderCylinder collider;
    EnDankOsnActionFunc actionFunc;
    s16 homeYaw;   // faces the Kokiri Forest end of the bridge when not talking
    s16 getItemId; // the mask being handed over
} EnDankOsn;

#ifdef __cplusplus
extern "C" {
#endif
extern s16 gEnDankOsnId; // ActorDB id (ActorDB.cpp)
void EnDankOsn_Init(Actor* thisx, PlayState* play);
void EnDankOsn_Destroy(Actor* thisx, PlayState* play);
void EnDankOsn_Update(Actor* thisx, PlayState* play);
void EnDankOsn_Draw(Actor* thisx, PlayState* play);
#ifdef __cplusplus
}
#endif

#endif
