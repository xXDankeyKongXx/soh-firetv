/**
 * Scooter mod: Link takes out a kick scooter and rides it.
 *
 * Takes over the controls while riding, on the Razor Freestyle Scooter (N64) layout: one button both
 * accelerates (hold) and jumps (press and release), a second brakes, the turn is relative to the rider
 * and the d-pad does tricks. Razor keeps these on the C buttons; here they sit on A and B, because the
 * scooter's own C button is taken by putting it away.
 *  - hold A: Link pumps with his back leg, again and again, to build speed
 *  - let go of A: he brings the leg up and coasts with both feet on the deck
 *  - tap A: ollie
 *  - stopped: hands on the bar, one foot down on the ground, tipped slightly toward it
 *  - B: brake (and hold still on a hill)
 *  - stick left/right: steer, relative to Link and not the camera; in the air, spin
 *  - d-pad, on the ground or in the air (on the ground he pops up first):
 *      right: tailwhip, left: reverse tailwhip, up: backflip, down (hold): no-footer
 *  - land a spin or a trick unfinished, or still holding the no-footer, and Link bails (loses his speed)
 *  - the scooter tilts with the ground; hills speed you up going down, and slow you going up until you
 *    roll back unless you pump or brake
 *  - the scooter's C button again puts it away
 *
 * Units are OoT world units per frame at 20 fps. Child Link runs at about 5.5.
 */

extern Gfx* gDankScooterDL; // src/code/dank_scooter.c

#define SCOOTER_TOP_KICK_SPEED 9.5f // kicking only helps up to here
#define SCOOTER_MAX_SPEED 14.0f     // downhill can take you past it, up to this
#define SCOOTER_KICK_FRAMES 12
#define SCOOTER_KICK_PUSH_FRAME 5
#define SCOOTER_ROLL_BACK_SPEED 3.5f // fastest it rolls backwards down a hill
#define SCOOTER_SLOPE_ACCEL 0.35f    // per frame, times the sine of the slope
#define SCOOTER_KICK_PUSH 3.0f
#define SCOOTER_OLLIE_TAP_FRAMES 4   // A released within this many frames is an ollie, not a pump
#define SCOOTER_OLLIE_VELOCITY 6.5f  // about 21 units of air
#define SCOOTER_MAX_TILT 0x2800      // steepest the scooter leans with the ground
#define SCOOTER_TILT_STEP 0x500
#define SCOOTER_APPEAR_FRAMES 6
#define SCOOTER_TRICK_STEP 0x1800     // whips and flips take 11 frames
#define SCOOTER_TRICK_POP_VELOCITY 7.5f // a trick from the ground pops a bit higher than an ollie
#define SCOOTER_STOPPED_SPEED 0.3f

typedef enum ScooterTrick {
    SCOOTER_TRICK_NONE,
    SCOOTER_TRICK_WHIP,
    SCOOTER_TRICK_REVERSE_WHIP,
    SCOOTER_TRICK_BACKFLIP,
    SCOOTER_TRICK_NO_FOOTER
} ScooterTrick;

typedef struct ScooterState {
    f32 speed;
    s16 heading;      // direction of travel
    s16 kickTimer;    // frames into the current kick, 0 = not kicking
    s16 aHeld;        // frames A has been held on the ground
    s16 putAwayQueued; // C button pressed in the air: put away on landing
    s16 airborne;
    s16 airTimer;
    s32 spin;         // accumulated air spin
    s16 spinVel;
    s32 trickProgress; // whip or flip, 0..0x10000
    s16 trick;        // ScooterTrick in progress
    s16 tricksDone;   // finished since leaving the ground
    s16 lean;         // roll into carves
    s16 pitch;        // nose up/down with the ground, positive is downhill
    s16 roll;         // side tilt with the ground
    s16 appear;       // take-out animation, 0..SCOOTER_APPEAR_FRAMES
    s16 landCrouch;   // knees soaking up a landing
    s16 bailTimer;
} ScooterState;

static ScooterState sScooter;
static s32 sScooterRequest = false;
static Player* sScooterRequester = NULL;
static s16 sScooterPutAwayTimer = 0;  // shrink-away animation after stepping off
static Vec3f sScooterPutAwayPos;
static s16 sScooterPutAwayYaw;

static s32 Player_ScooterOnButton(PlayState* play, Input* input) {
    static u16 sCButtons[] = { BTN_CLEFT, BTN_CDOWN, BTN_CRIGHT };
    s32 i;

    for (i = 0; i < 3; i++) {
        if (CHECK_BTN_ALL(input->press.button, sCButtons[i]) &&
            (gSaveContext.equips.buttonItems[i + 1] == ITEM_SCOOTER)) {
            return true;
        }
    }
    return false;
}

static void Player_ScooterStepOff(PlayState* play, Player* this) {
    Math_Vec3f_Copy(&sScooterPutAwayPos, &this->actor.world.pos);
    sScooterPutAwayYaw = this->actor.shape.rot.y;
    sScooterPutAwayTimer = SCOOTER_APPEAR_FRAMES;

    this->actor.shape.rot.x = 0;
    this->actor.shape.rot.z = 0;
    this->actor.shape.rot.y = sScooter.heading;
    this->linearVelocity = 0.0f;
    func_80853080(this, play);
    Player_PlaySfx(this, NA_SE_PL_CHANGE_ARMS);
}

/**
 * Called at the top of the player's update when the scooter's C button was pressed last frame.
 */
static void Player_TryStartScooter(PlayState* play, Player* this) {
    if ((this == GET_PLAYER(play)) && !LINK_IS_ADULT && (this->actor.bgCheckFlags & 1) &&
        !(this->stateFlags1 & (PLAYER_STATE1_CARRYING_ACTOR | PLAYER_STATE1_IN_WATER | PLAYER_STATE1_CLIMBING_LADDER |
                               PLAYER_STATE1_HANGING_OFF_LEDGE | PLAYER_STATE1_CLIMBING_LEDGE | PLAYER_STATE1_ON_HORSE)) &&
        (this->heldActor == NULL) && (play->csCtx.state == CS_STATE_IDLE)) {

        Player_InitItemAction(play, this, PLAYER_IA_NONE);
        Player_SetupAction(play, this, Player_Action_Scooter, 0);
        Player_AnimPlayLoop(play, this, &gPlayerAnim_link_normal_push_wait);
        gScooterPose.stand = 0.0f;

        memset(&sScooter, 0, sizeof(sScooter));
        sScooter.heading = this->actor.shape.rot.y;
        sScooter.speed = CLAMP_MAX(this->linearVelocity, 4.0f); // hop on at a run and keep going
        sScooterPutAwayTimer = 0;

        Player_PlaySfx(this, NA_SE_PL_CHANGE_ARMS);
        Player_PlayVoiceSfx(this, NA_SE_VO_LI_SWORD_N);
    } else {
        Sfx_PlaySfxCentered(NA_SE_SY_ERROR);
    }
}

/**
 * Stick left/right, positive is right. Ignores the camera.
 */
static s32 Player_ScooterSteer(Input* input) {
    s32 steer = input->rel.stick_x;

    return (ABS(steer) < 10) ? 0 : steer;
}

/**
 * Reads the ground under the scooter along its heading. Returns the sine of the slope in the direction of
 * travel, positive going downhill, and steps pitch and roll toward the ground's tilt.
 */
static f32 Player_ScooterFollowGround(Player* this, s16 heading) {
    ScooterState* s = &sScooter;
    CollisionPoly* floor = this->actor.floorPoly;
    f32 sinY = Math_SinS(heading);
    f32 cosY = Math_CosS(heading);
    f32 nx;
    f32 ny;
    f32 nz;
    f32 alongSlope;
    f32 acrossSlope;
    s16 pitchTarget;
    s16 rollTarget;

    if (floor == NULL) {
        return 0.0f;
    }
    nx = COLPOLY_GET_NORMAL(floor->normal.x);
    ny = COLPOLY_GET_NORMAL(floor->normal.y);
    nz = COLPOLY_GET_NORMAL(floor->normal.z);
    if (ny < 0.1f) {
        return 0.0f; // a wall, not ground
    }

    // the floor normal leans toward the downhill side
    alongSlope = (nx * sinY) + (nz * cosY);
    acrossSlope = (nx * cosY) - (nz * sinY);

    pitchTarget = Math_Atan2S(1.0f, alongSlope / ny);
    rollTarget = Math_Atan2S(1.0f, -acrossSlope / ny);
    Math_ScaledStepToS(&s->pitch, CLAMP(pitchTarget, -SCOOTER_MAX_TILT, SCOOTER_MAX_TILT), SCOOTER_TILT_STEP);
    Math_ScaledStepToS(&s->roll, CLAMP(rollTarget, -SCOOTER_MAX_TILT, SCOOTER_MAX_TILT), SCOOTER_TILT_STEP);

    return alongSlope;
}

/**
 * The trick asked for by a d-pad press this frame.
 */
static s32 Player_ScooterTrickInput(Input* input) {
    if (CHECK_BTN_ALL(input->press.button, BTN_DRIGHT)) {
        return SCOOTER_TRICK_WHIP;
    }
    if (CHECK_BTN_ALL(input->press.button, BTN_DLEFT)) {
        return SCOOTER_TRICK_REVERSE_WHIP;
    }
    if (CHECK_BTN_ALL(input->press.button, BTN_DUP)) {
        return SCOOTER_TRICK_BACKFLIP;
    }
    if (CHECK_BTN_ALL(input->press.button, BTN_DDOWN)) {
        return SCOOTER_TRICK_NO_FOOTER;
    }
    return SCOOTER_TRICK_NONE;
}

static void Player_ScooterStartTrick(Player* this, s32 trick) {
    ScooterState* s = &sScooter;

    s->trick = trick;
    s->trickProgress = 0;
    Player_PlayVoiceSfx(this, NA_SE_VO_LI_SWORD_N);
}

static void Player_ScooterPop(Player* this, f32 velocity) {
    ScooterState* s = &sScooter;

    this->actor.velocity.y = velocity;
    this->actor.bgCheckFlags &= ~1;
    s->airborne = true;
    s->airTimer = 0;
    s->spin = 0;
    s->spinVel = 0;
    s->kickTimer = 0;
    s->aHeld = 0;
    s->tricksDone = 0;
    Player_PlayJumpingSfx(this);
    Player_PlayVoiceSfx(this, NA_SE_VO_LI_AUTO_JUMP);
}

static void Player_ScooterLand(Player* this) {
    ScooterState* s = &sScooter;
    s16 spinLeft = (s16)s->spin;
    s32 clean = (ABS(spinLeft) < 0x2400) && ((s->trick == SCOOTER_TRICK_NONE) ||
                                             ((s->trick != SCOOTER_TRICK_NO_FOOTER) && (s->trickProgress > 0xC000)));

    Player_PlayLandingSfx(this);
    s->landCrouch = 5;

    if (!clean) {
        // came down sideways: Link bails and the scooter stalls
        s->speed *= 0.25f;
        s->bailTimer = 12;
        Player_PlayVoiceSfx(this, NA_SE_VO_LI_DAMAGE_S);
        Player_RequestRumble(this, 180, 10, 100, 0);
    } else if ((ABS(s->spin) >= 0x8000) || (s->tricksDone != 0) || (s->trick != SCOOTER_TRICK_NONE)) {
        // landed a trick: a little speed back, like the Razor game's landing boost
        s->speed = CLAMP_MAX(s->speed + 1.5f, SCOOTER_MAX_SPEED);
        Player_PlaySfx(this, NA_SE_SY_TRE_BOX_APPEAR);
    }

    s->heading += (s16)s->spin; // spins that land facing a new way carry on that way
    s->spin = 0;
    s->spinVel = 0;
    s->trickProgress = 0;
    s->trick = SCOOTER_TRICK_NONE;
    s->tricksDone = 0;
    s->airborne = false;
}

void Player_Action_Scooter(Player* this, PlayState* play) {
    ScooterState* s = &sScooter;
    Input* input = sControlInput;
    s32 onGround = (this->actor.bgCheckFlags & 1) != 0;
    s32 steer = Player_ScooterSteer(input);
    s32 braking = false;
    s32 trickInput = Player_ScooterTrickInput(input);
    s32 standing;
    s16 flip = 0;
    s16 leanTarget = 0;
    f32 kickPose = 0.0f;
    f32 crouchPose = 0.0f;

    LinkAnimation_Update(play, &this->skelAnime);

    if (s->appear < SCOOTER_APPEAR_FRAMES) {
        s->appear++;
    }

    // rolling over a crest or down a slope: stay on the ground; a real drop still leaves it
    if (!onGround && !s->airborne &&
        ((this->actor.world.pos.y - this->actor.floorHeight) < (6.0f + fabsf(s->speed) * 0.7f))) {
        this->actor.world.pos.y = this->actor.floorHeight;
        this->actor.velocity.y = 0.0f;
        onGround = true;
    }

    if (Player_ScooterOnButton(play, input)) {
        s->putAwayQueued = true;
    }
    if (s->putAwayQueued && onGround) {
        Player_ScooterStepOff(play, this);
        return;
    }

    this->actor.gravity = -1.0f;

    if (onGround) {
        f32 slope;

        if (s->airborne) {
            Player_ScooterLand(this);
        }

        slope = Player_ScooterFollowGround(this, s->heading);

        if (s->bailTimer != 0) {
            s->bailTimer--;
            s->kickTimer = 0;
            s->aHeld = 0;
            crouchPose = 0.8f;
        } else {
            s32 turnRate = (fabsf(s->speed) < 1.5f) ? 1500 : (1300 - (s32)(fabsf(s->speed) * 60.0f));

            turnRate = CLAMP_MIN(turnRate, 420);
            s->heading -= (s16)((turnRate * steer) / 60);
            leanTarget = CLAMP(steer * 96, -0x1800, 0x1800) * CLAMP_MAX(fabsf(s->speed) / 6.0f, 1.0f);

            if (trickInput != SCOOTER_TRICK_NONE) {
                Player_ScooterPop(this, SCOOTER_TRICK_POP_VELOCITY);
                Player_ScooterStartTrick(this, trickInput);
            } else if (CHECK_BTN_ALL(input->cur.button, BTN_B)) {
                // brake, and hold still on a hill
                if (fabsf(s->speed) > 0.5f) {
                    func_800F4138(&this->actor.projectedPos, NA_SE_PL_SLIP_LEVEL - SFX_FLAG, fabsf(s->speed));
                }
                Math_StepToF(&s->speed, 0.0f, 0.6f);
                s->kickTimer = 0;
                s->aHeld = 0;
                braking = true;
            } else if (CHECK_BTN_ALL(input->cur.button, BTN_A)) {
                // hold A: keep pumping
                if (s->aHeld < 0x7FFF) {
                    s->aHeld++;
                }
                if ((s->kickTimer == 0) && (s->speed < SCOOTER_TOP_KICK_SPEED)) {
                    s->kickTimer = 1;
                }
            } else {
                // tap A: ollie
                if ((s->aHeld != 0) && (s->aHeld <= SCOOTER_OLLIE_TAP_FRAMES)) {
                    Player_ScooterPop(this, SCOOTER_OLLIE_VELOCITY);
                }
                s->aHeld = 0;
            }

            // one pump: the back leg swings down, pushes, and comes back
            if (s->kickTimer != 0) {
                kickPose = Math_SinS((s->kickTimer * 0x8000) / SCOOTER_KICK_FRAMES);
                if (s->kickTimer == SCOOTER_KICK_PUSH_FRAME) {
                    s->speed +=
                        SCOOTER_KICK_PUSH * (1.0f - (CLAMP_MIN(s->speed, 0.0f) / (SCOOTER_TOP_KICK_SPEED + 3.0f)));
                    Player_PlaySteppingSfx(this, 1.0f);
                }
                if (++s->kickTimer > SCOOTER_KICK_FRAMES) {
                    s->kickTimer = 0;
                }
            }
        }

        if (!braking) {
            f32 slopeAccel = slope * SCOOTER_SLOPE_ACCEL;

            // rolling resistance
            if (s->kickTimer == 0) {
                Math_StepToF(&s->speed, 0.0f, 0.03f + fabsf(s->speed) * 0.012f);
            }
            // gravity along the slope; barely-sloped ground doesn't start the scooter rolling by itself
            if ((s->speed != 0.0f) || (fabsf(slopeAccel) > 0.05f) || (s->kickTimer != 0)) {
                s->speed += slopeAccel;
            }
        }
        s->speed = CLAMP(s->speed, -SCOOTER_ROLL_BACK_SPEED, SCOOTER_MAX_SPEED);

        if (fabsf(s->speed) > 1.0f) {
            func_800F4138(&this->actor.projectedPos, NA_SE_EV_FLOOR_ROLLING - SFX_FLAG,
                          0.6f + fabsf(s->speed) * 0.05f);
        }

        if (s->landCrouch != 0) {
            s->landCrouch--;
            crouchPose = CLAMP_MIN(crouchPose, s->landCrouch / 5.0f);
        }
    } else {
        // in the air: off a ledge or an ollie
        if (!s->airborne) {
            s->airborne = true;
            s->airTimer = 0;
        }
        s->airTimer++;
        s->kickTimer = 0;

        // left/right spins
        Math_ScaledStepToS(&s->spinVel, -steer * 45, 400);
        s->spin += s->spinVel;

        crouchPose = 0.5f; // tucked

        if ((s->trick == SCOOTER_TRICK_NONE) && (trickInput != SCOOTER_TRICK_NONE)) {
            Player_ScooterStartTrick(this, trickInput);
        }

        // level out in the air
        Math_ScaledStepToS(&s->pitch, 0, 0x200);
        Math_ScaledStepToS(&s->roll, 0, 0x200);
    }

    // the trick under way, whichever way it was started
    if (s->airborne && (s->trick == SCOOTER_TRICK_NO_FOOTER)) {
        kickPose = 1.0f;
        crouchPose = 0.0f;
        if (!CHECK_BTN_ALL(input->cur.button, BTN_DDOWN)) {
            s->trick = SCOOTER_TRICK_NONE;
            s->tricksDone++;
        }
    } else if (s->airborne && (s->trick != SCOOTER_TRICK_NONE)) {
        s->trickProgress += SCOOTER_TRICK_STEP;
        if (s->trickProgress >= 0x10000) {
            s->trickProgress = 0;
            s->trick = SCOOTER_TRICK_NONE;
            s->tricksDone++;
        } else if (s->trick == SCOOTER_TRICK_BACKFLIP) {
            flip = -(s16)s->trickProgress;
        }
    }

    // ran into a wall head-on: bump off
    if ((this->actor.bgCheckFlags & 8) && (s->speed > 3.0f)) {
        s16 wallDiff = this->actor.wallYaw - s->heading;

        if (ABS(wallDiff) > 0x5800) {
            s->speed *= 0.3f;
            Player_PlaySfx(this, NA_SE_PL_BODY_HIT);
            Player_RequestRumble(this, 120, 6, 120, 0);
        }
    }

    Math_ScaledStepToS(&s->lean, leanTarget, 0x300);

    this->linearVelocity = s->speed;
    this->yaw = s->heading;
    this->actor.shape.rot.y = s->heading + (s16)s->spin;
    this->actor.shape.rot.x = s->pitch + flip;
    this->actor.shape.rot.z = s->lean + s->roll;

    // stopped: one foot comes down to the ground; moving: both feet on the deck unless pumping
    standing = onGround && !s->airborne && (s->bailTimer == 0) && (s->kickTimer == 0) &&
               (fabsf(s->speed) < SCOOTER_STOPPED_SPEED) && !CHECK_BTN_ALL(input->cur.button, BTN_A);
    Math_StepToF(&gScooterPose.stand, standing ? 1.0f : 0.0f, 0.25f);
    this->actor.shape.rot.z += (s16)(gScooterPose.stand * gScooterPose.standLean);

    gScooterPose.kick = kickPose;
    gScooterPose.crouch = crouchPose;
}

/**
 * Draws the scooter under Link (or shrinking away after he steps off).
 */
static void Player_DrawScooter(PlayState* play, Player* this) {
    ScooterState* s = &sScooter;
    f32 scale;
    s32 riding = (Player_Action_Scooter == this->actionFunc);

    if (riding) {
        scale = (f32)s->appear / SCOOTER_APPEAR_FRAMES;
    } else if (sScooterPutAwayTimer != 0) {
        scale = (f32)sScooterPutAwayTimer / SCOOTER_APPEAR_FRAMES;
        sScooterPutAwayTimer--;
    } else {
        return;
    }

    OPEN_DISPS(play->state.gfxCtx);

    if (riding) {
        Matrix_SetTranslateRotateYXZ(this->actor.world.pos.x, this->actor.world.pos.y, this->actor.world.pos.z,
                                     &this->actor.shape.rot);
    } else {
        Vec3s rot;

        rot.x = rot.z = 0;
        rot.y = sScooterPutAwayYaw;
        Matrix_SetTranslateRotateYXZ(sScooterPutAwayPos.x, sScooterPutAwayPos.y, sScooterPutAwayPos.z, &rot);
    }

    if (riding && ((s->trick == SCOOTER_TRICK_WHIP) || (s->trick == SCOOTER_TRICK_REVERSE_WHIP))) {
        // tailwhip: the deck swings around the stem axis while Link holds the bar
        Matrix_Translate(0.0f, 0.0f, 11.0f, MTXMODE_APPLY);
        Matrix_RotateY(BINANG_TO_RAD((s16)((s->trick == SCOOTER_TRICK_WHIP) ? s->trickProgress : -s->trickProgress)),
                       MTXMODE_APPLY);
        Matrix_Translate(0.0f, 0.0f, -11.0f, MTXMODE_APPLY);
    }

    Matrix_Scale(0.1f * scale, 0.1f * scale, 0.1f * scale, MTXMODE_APPLY);
    gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);

    gDPPipeSync(POLY_OPA_DISP++);
    gSPTexture(POLY_OPA_DISP++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
    gSPLoadGeometryMode(POLY_OPA_DISP++, G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_LIGHTING | G_FOG);
    gDPSetCombineLERP(POLY_OPA_DISP++, PRIMITIVE, 0, SHADE, 0, 0, 0, 0, 1, 0, 0, 0, COMBINED, 0, 0, 0, COMBINED);
    gSPDisplayList(POLY_OPA_DISP++, gDankScooterDL);
    gDPPipeSync(POLY_OPA_DISP++);

    CLOSE_DISPS(play->state.gfxCtx);
}
