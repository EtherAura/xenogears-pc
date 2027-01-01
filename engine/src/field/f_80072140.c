
#include "common.h"
#include "psyq.h"
#include "main/memory.h"
#include "main/sprite.h"
#include "main/debug_font.h"
#include "field/screen_effects.h"
#include "gte.h"
#include "pollhost.h"
#include "stack.h"
#include "field/field.h"
#include "pc_interpolation.h"
#include "pc_photo.h"
#include "pc_slide.h"
#include "pc_retail_heap.h"
#include "pc_speedup.h"
#include "pc_gameplay.h"
#include "pc_camera.h"
#include "pc_scene.h"
#include "pc_game.h"
#include "pc_host.h"

void updateFieldDebugMouseCamera(void); /* debugger overlay */
s32 checkCameraCollision(VECTOR* pos, SVECTOR* line, s16* out);
s32 getAngleSin(s32 angle);
s32 getAngleCos(s32 angle);
extern s32 cameraCollisionState;
extern u16 compassData0[8];
extern u16 compassData1[8][16];
extern RECT compassDataRect;
extern s16 compassCardinalPointsLocation[4][2];
extern s16 compassArrowCurrentDirection;
extern s16 compassArrowTargetDirection;
extern s32 fieldCompassVar;
extern DR_MODE gDialogDrModes[2][16] PORT_ALIAS;
void drawCompassArrowSegment(OTag* ot, FieldQuad* quad, MATRIX* m, s32 buf);
void drawCompassLetters(OTag* ot, FieldQuad* quad, MATRIX* m, s32 buf);
extern u16 padButtonForScriptsPad1;            /* Noah: padButtonForScripts[1].m0_buttons */
extern u16 padButtonForDialogs;
extern u16 padButtonForDialogs2;
extern u16 g_padButtonForField;
extern u16 padButtonForField2;
extern u16 newPadButtonForScripts;            /* Noah: newPadButtonForScripts[0].m0_buttons (main) */
extern u16 newPadButtonForScripts2;            /* Noah: newPadButtonForScripts[1].m0_buttons (main) */
extern u16 newPadButtonForDialogs;            /* Noah: newPadButtonForDialogs (main) */
extern u16 newPadButtonForDialogs2;            /* Noah: newPadButtonForDialogs2 (main) */
extern u16 newPadButtonForField;            /* Noah: newPadButtonForField (main) */
extern u16 newPadButtonForField2;            /* Noah: newPadButtonForField2 (main) */
extern u16 inputAllowedMask2;
extern u16 inputAllowedMask;
extern s32 playMusicAuthorized;
extern s32 fieldMouseState[5]; /* mouse state (getMouseState) */
s32 loadInputFromVSyncBuffer(void);
void resetInputs(void);
s32 getMouseState(s32 port, s32* out);
extern s32 fieldProfileTimestamp;
extern s32 fieldCpuTime;
extern s32 paletteFadeUploadPending;
extern u8* paletteFadeBuffer;
extern RECT paletteFadeRect;
extern s32 fieldTransitionMode;
extern s32 dialogWindowFlag2;
void updateCamera(void);
void renderObjects(void);
static void pcFieldShiftBegin(s32 which); /* Enhanced, xg-hbc.19.3 (below) */
VECTOR pcFieldFollowerDraw(s32 i, const sFieldScriptEntity* se); /* f_8008083C.c */
void pcFieldSpriteSteps(s32 second);
void executeSpriteBytecode2(SpriteActorCore* actor);
static s32 pcFieldSecondDue; /* xg-hbc.19.3: the native frame's second sprite step is still to take */
static u16 pcFieldNativePad[6];
static s32 pcFieldNativeScope;
static s32 pcFieldTickVBlank;
void pcFieldClockRelease(void);
void pcPadVSyncBufferKeep(void);
void pcPadVSyncBufferPutBack(void); /* main/pad.c */
void pcFieldScriptMoveBefore(void);
void pcFieldScriptMoveAfter(void);

s32 pcFieldSplit(s32 d);
s32 pcFieldSubFrames(void);
s32 pcFieldOffTick(void);
s32 pcFieldScriptBack(s32 i, VECTOR* back);
s32 pcFieldSubFrames(void);
static s32 pcFieldWholeShift(s32 pos, s32 b);
static s16 pcFieldMechaActor[10];
static s32 pcFieldMechaActors;
#define PC_FIELD_SCRIPT_ACTORS 128
static s32 pcFieldPicShift[PC_FIELD_SCRIPT_ACTORS][3];
static void pcFieldShiftEnd(s32 which);
void updateParticles(void);
void renderFieldDebugLines(void);
void updateAndRenderScreenDistortion(void);
void renderDebugCameraDigits(void);
void drawWideImageSprites(void);
void renderFieldDebugText(void);
void updateDelayedFrees(void);
void shapeTransfert(void);
void executeFieldMoveImageCommands(void);
extern s32 fieldPolyCount;            /* Noah: fieldPolyCount (main) */
extern s32 fieldPolyCount2;            /* Noah: fieldPolyCount2 (main) */
extern s32 objectClippingMask;            /* Noah: objectClippingMask (main) */
extern s32 fieldModelDynamicVerticesUpdate_actorIndex;
extern s32 fieldModelDynamicVerticesUpdate_nodeIndex;
void setFogNearColor(u8 r, u8 g, u8 b);
void SetFarColor(s32 r, s32 g, s32 b);
void SetFogNearFar(s32 a, s32 b, s32 h);
void setupLightMatrix(MATRIX* m);
void setAmbientColorFixed(u16 r, u16 g, u16 b);
void updateDynamicVertices(void* dyn);
s32 isObjectOcluded(sFieldEntitySub0* sub);
extern s32 fieldMapNumber;
void pcFieldWideFrameStart(void);
s32 submitModelForRendering(ModelBlock* b, u8* prims, OTag* ot, s32 renderMode);
/* Retail calls it with four arguments: the fifth is whatever the stack holds.
 * After a field load (initFieldData -> doPCCollisionCheckAfterLoading, the
 * only caller) that slot holds a return address into
 * loadMechaOVerlayAndRegisterMechas left by an earlier call (Redux: US
 * 0x80077C78 for both calls), so EntityMoveCheck1 takes its "param_5 != 0,
 * >= 2" branch: the actor's ground height becomes its own height. Noah passes
 * 0, which instead leaves the walkmesh height and drops actors standing above
 * or below it (field sweep: fields 23, 26, 42...). */
#define EntityMoveCheck1(actorId, y, e, se) EntityMoveCheck1(actorId, y, e, se, 0x80077C78)
s32 findCharacterInParty(s32 character);
void initFollowStructForPlayer(s32 actorId);
extern s32 fieldScriptEntityAlreadyInitialized;
extern s32 fieldScriptInitVar0;
void deleteFieldEntitySub4(SpriteActorCore* actor);
SpriteActorCore* createSpriteActor(void* bundle, s16 clutX, s16 clutY, s16 vramX, s16 vramY, s16 arg5);
SpriteActorCore* createSpriteActorEX(void* bundle, s16 clutX, s16 clutY, s16 vramX, s16 vramY, s16 arg5, s32 vramParam);
void OP_INIT_ENTITY_SCRIPT_sub0Sub3(SpriteActorCore* actor, s32 count);
void getBoundingVolumeFromSprite(SpriteActorCore* actor, s32 unused, s32* pX, s32* pY, s32* pZ);
void OP_INIT_ENTITY_SCRIPT_sub0Sub5(SpriteActorCore* actor, s32 value);
void spriteActorSetPlayingAnimation(SpriteActorCore* actor, s32 animationId);
void fieldActorCallback(SpriteActorCore* actor);
extern s32 disableCharacterShadowsRendering;
extern s32 gearSwitchingEnabled;
extern s32 gDepthDivider;            /* OT depth shift (main) */
extern s32 mechaList3[];
extern CVECTOR fogNearColor;           /* fog colour for dpcs (main) */
u16 getCameraDirection(void);
void renderSpriteActor(SpriteActorCore* actor, OTag* ot);
void renderSpriteActorUpperPart(SpriteActorCore* actor, OTag* ot, s32 arg2);
void renderSpriteActorLowerPart(SpriteActorCore* actor, OTag* ot, s32 arg2);
extern s32 updateCameraInterpolationVar0;
extern s32 updateCameraInterpolationVar1;
extern FieldBss_800AF880 fieldSceneState;
void createRotationMatrix(SVECTOR* rot, MATRIX* m);
MATRIX* MulMatrix2(MATRIX* m0, MATRIX* m1);
void RotTrans(SVECTOR* v0, VECTOR* v1, s32* flag);
void AddPrims(void* ot, void* p0, void* p1);
void spriteActorSetColor(SpriteActorCore* actor, s32 r, s32 g, s32 b);
void updateFieldDebugLineMatrices(void);
extern s32 fieldDebugDisable;
extern s32 g_frameOddOrEven;
extern sFieldRenderContext* pCurrentFieldRenderingContext;
extern s32 fieldUseGroundOT;
extern s32 g_updateAllEntitiesSub2Var0;
extern u8 cameraDirectionToDollyBitmask[8];
extern s16 isFogSetup;
extern FieldBss_800B2184 op9DVar1;
extern s32 totalObjects;
extern s32 disableMechaRendering;
extern s32 D_800ADB50;
extern void* backgroundPoly;
extern s32 fieldMovieDisplayBuffer;
void setupObjectRenderModesSub0(sFieldEntitySub0* sub);
void updateMechasPosForField(void);
void renderMechas(MATRIX* m, MechaFieldArgs2* args, OTag* ot, s32 oddOrEven, s32 arg4);
void logFieldRenderingEvent(const char* name);
void renderBackgroundPoly(void* poly, SVECTOR* eye, SVECTOR* at, MATRIX* m, OTag* ot, s32 oddOrEven);
void updateFieldInputs(void);
#define PC_FIELD_TURN_SLOTS 129
#define PC_FIELD_TURN_COMPASS 128
static s16 pcFieldTurnEnd[PC_FIELD_TURN_SLOTS]; /* xg-hbc.13: the tick's turn result, applied on the frame between */
static s16 pcFieldTurnStart[PC_FIELD_TURN_SLOTS]; /* xg-hbc.19.3: where the tick's turn started */
s32 pcFieldLerp(s32 prev, s32 cur, s32 k);
s32 pcFieldSubIndex(void);
s32 pcFieldTurn(s32 slot, s32 cur, s32 target, s32 step);
void updateCameraDolly(void);
s32 updateCameraInterpolationSub1(VECTOR* pos, s32 elevation);
void updateCameraInterpolationSub2(void);
void updateScriptAndMoveEntities(void);
s32 length2d(s32 x, s32 y);
void updateCameraInterpolation(void);
void setSpriteActorAngle(void* actor, s16 angle);
void spriteActorSetDirection(void* actor, s32 direction);
extern MATRIX g_cameraMatrix2;
extern MATRIX renderModelRotationMatrix;
extern s32 cameraDeltaTan;
void setIdentityMatrix(MATRIX* m);
void initFontPalettes(s16 x, s16 y);
extern u8 renderCharsDisabled;
void clearShapeTransfertTableEntry(s32 index);
void setCharacterRenderingOT(OTag* ot);
void setCurrentRenderingMatrix(MATRIX* m);
void uploadCharacterSprites(void);
void execSpritesCallbacksList1(void);
void execSpritesCallbacksList2(void);
void OP_INIT_ENTITY_SCRIPT_sub0Sub9(SpriteActorCore* actor);
static void drawFieldSprites(OTag* ot, s32 oddOrEven, MATRIX* gameProjection, int hideLeader);
void renderCharShadows(OTag* ot, s32 oddOrEven);
void exectueEntitiesUpdateFunction(void);
void stepDialogWindows(void);
void addDialogWindowsToOT(OTag* ot, s32 oddOrEven);
void lookAtDivided(MATRIX* m, VECTOR* eye, VECTOR* at, VECTOR* up);
void copyMatrix(MATRIX* dst, MATRIX* src);
void copyMatrixTranslation(MATRIX* dst, MATRIX* src);
void copyMatrixRotation(MATRIX* dst, MATRIX* src);
u32 stepInterpolateDirectionSub(s32 cur, s32 target, s32 step);
void computeCameraEyeFromAt(VECTOR* pos, VECTOR* center);

void resetMatrixTranslation(MATRIX* m) {
    m->t[2] = 0;
    m->t[1] = 0;
    m->t[0] = 0;
}

void computeProjectionMatrix(void) {
    VECTOR scale;
    MATRIX unused;
    MATRIX tmp;
    s32 flag[2];

    createRotationMatrix(&fieldSceneState.m150_projectionAngles, &fieldSceneState.m130_projectionTempMatrix);
    resetMatrixTranslation(&fieldSceneState.m130_projectionTempMatrix);
    CompMatrix(&fieldSceneState.m130_projectionTempMatrix, &fieldSceneState.m110_cameraMatrix, &tmp);
    copyMatrix(&fieldSceneState.m110_cameraMatrix, &tmp);
    createRotationMatrix(&fieldSceneState.m1D4_projectionAngles, &fieldSceneState.m224_projectionTempMatrix);
    resetMatrixTranslation(&fieldSceneState.m224_projectionTempMatrix);
    createRotationMatrix(&fieldSceneState.m1D4_projectionAngles, &fieldSceneState.m1E4_projectionMatrix);
    MulMatrix2(&fieldSceneState.m110_cameraMatrix, &fieldSceneState.m1E4_projectionMatrix);
    SetRotMatrix(&fieldSceneState.m110_cameraMatrix);
    SetTransMatrix(&fieldSceneState.m110_cameraMatrix);
    RotTrans(&fieldSceneState.m1DC_cameraRotation, (VECTOR*)fieldSceneState.m1E4_projectionMatrix.t, flag);
    scale.vx = fieldSceneState.m244_worldScaleFactor;
    scale.vy = fieldSceneState.m244_worldScaleFactor;
    scale.vz = fieldSceneState.m244_worldScaleFactor;
    ScaleMatrix(&fieldSceneState.m1E4_projectionMatrix, &scale);
    SetRotMatrix(&fieldSceneState.m1E4_projectionMatrix);
    SetTransMatrix(&fieldSceneState.m1E4_projectionMatrix);
}

void updateScriptActor3dRotation(s32 index) {
    VECTOR scale;

    scale.vx = fieldSceneState.m290_actorArray[index].m4C_scriptEntity->mF4_scale3d[0];
    scale.vy = fieldSceneState.m290_actorArray[index].m4C_scriptEntity->mF4_scale3d[1];
    scale.vz = fieldSceneState.m290_actorArray[index].m4C_scriptEntity->mF4_scale3d[2];
    createRotationMatrix(&fieldSceneState.m290_actorArray[index].m50_modelRotation, &fieldSceneState.m290_actorArray[index].mC_matrix);
    ScaleMatrix(&fieldSceneState.m290_actorArray[index].mC_matrix, &scale);
}

void setProjectionMatrixForField(void) {
    computeProjectionMatrix();
    SetRotMatrix(&fieldSceneState.m1E4_projectionMatrix);
    SetTransMatrix(&fieldSceneState.m1E4_projectionMatrix);
    if (fieldDebugDisable == 0) {
        updateFieldDebugLineMatrices();
    }
}

s32 updateCameraDollySub0(u32 mask, s32 dir) {
    s32 i;
    s32 n;

    for (i = 0, n = 0; i < 8; i++) {
        if (!(mask & cameraDirectionToDollyBitmask[dir++ & 7])) {
            return n;
        }
        n++;
    }
    return 0;
}

s32 updateCameraDollySub1(u32 mask, s32 dir) {
    s32 i;
    s32 n;

    for (i = 0, n = 0; i < 8; i++) {
        if (!(mask & cameraDirectionToDollyBitmask[dir-- & 7])) {
            return n;
        }
        n++;
    }
    return 0;
}

/* Noah: updateCameraInterpolationSub1Sub0 (intersection of two 2D lines) */
void updateCameraInterpolationSub1Sub0(s16* a, s16* b, s16* out) {
    VECTOR na;
    VECTOR nb;
    VECTOR d;
    s32 t;
    s32 r;

    d.vx = a[2] - a[0];
    d.vy = 0;
    d.vz = a[3] - a[1];
    VectorNormal(&d, &na);
    d.vx = b[2] - b[0];
    d.vy = 0;
    d.vz = b[3] - b[1];
    VectorNormal(&d, &nb);
    t = (nb.vx * na.vz - nb.vz * na.vx) >> 12;
    if (t == 0) {
        r = 0;
    } else {
        r = ((b[1] - a[1]) * na.vx - (b[0] - a[0]) * na.vz) / t;
    }
    out[0] = b[0] + (r * nb.vx >> 12);
    out[1] = b[1] + (r * nb.vz >> 12);
}

/* Noah: resetCameraData. The stores after setIdentityMatrix are relative to
 * the register holding &m104: GCC only does that once a pointer to the whole
 * aggregate is live, and it then folds the p-> stores back to absolute ones
 * (retail: cameraEye.vy/vz absolute, everything else relative). */
void resetCameraData(void) {
    FieldBss_800AF880* p;

    fieldSceneState.m104_op99Var5 = 8;
    fieldSceneState.m108_op99Var6 = 8;
    fieldSceneState.m16C_cameraDollyVar1 = 0x400000;
    fieldSceneState.m170_opA0_var1 = 0x8000000;
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = 0x800;
    fieldSceneState.m1B0_cameraShakeAmplitude[2] = 0;
    fieldSceneState.m1B0_cameraShakeAmplitude[1] = 0;
    fieldSceneState.m1B0_cameraShakeAmplitude[0] = 0;
    fieldSceneState.m1BC_cameraShakeStep[2] = 0;
    fieldSceneState.m1BC_cameraShakeStep[1] = 0;
    fieldSceneState.m1BC_cameraShakeStep[0] = 0;
    fieldSceneState.m1A8_cameraShakeEnabled = 0;
    fieldSceneState.m1AC_cameraShakeStopping = 0;
    fieldSceneState.m158_op99Var7 = 0;
    fieldSceneState.m10E_cameraTan = 0;
    fieldSceneState.m10C_camera2Tan = 0;
    fieldSceneState.m174_dollySet = 0;
    fieldSceneState.m175_dollyStop = 0;
    fieldSceneState.m176_cameraDollyVar0 = 0;
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vx = 0;
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vz = 0;
    fieldSceneState.m18C_opA0_var0 = 0x800;
    fieldSceneState.m150_projectionAngles.vx = 0;
    fieldSceneState.m150_projectionAngles.vy = 0;
    fieldSceneState.m150_projectionAngles.vz = 0;
    setIdentityMatrix(&fieldSceneState.m130_projectionTempMatrix);
    p = &fieldSceneState;
    fieldSceneState.m0_cameraEye.vx = 0;
    p->m0_cameraEye.vy = 0;
    p->m0_cameraEye.vz = 0;
    fieldSceneState.m10_cameraAt.vx = 0;
    fieldSceneState.m10_cameraAt.vy = 0;
    fieldSceneState.m10_cameraAt.vz = 0;
    fieldSceneState.m20_cameraUp.vx = 0;
    fieldSceneState.m20_cameraUp.vy = 0x10000000;
    fieldSceneState.m20_cameraUp.vz = 0;
    fieldSceneState.m60_cameraOffset.vx = 0;
    fieldSceneState.m60_cameraOffset.vy = 0;
    fieldSceneState.m60_cameraOffset.vz = 0;
    fieldSceneState.m30_cameraEye2.vx = 0;
    fieldSceneState.m30_cameraEye2.vy = 0;
    fieldSceneState.m30_cameraEye2.vz = 0;
    fieldSceneState.m40_cameraAt2.vx = 0;
    fieldSceneState.m40_cameraAt2.vy = 0;
    fieldSceneState.m40_cameraAt2.vz = 0;
    fieldSceneState.m50_cameraUp2.vx = 0;
    fieldSceneState.m50_cameraUp2.vy = 0x10000000;
    fieldSceneState.m50_cameraUp2.vz = 0;
    fieldSceneState.m17C_sceneDIP = 0x1E;
    fieldSceneState.m178_sceneSCRZ = 0x200;
    fieldSceneState.m180_OP_A4Var0 = 0;
    fieldSceneState.m190_OP_B6SubVar0 = 0;
    fieldSceneState.m19C_op9DVar0 = 0;
    fieldSceneState.m17E_sceneScale = 0x1000;
    fieldSceneState.mB4_cameraInterpolationMode = 0;
    fieldSceneState.mBC_cameraInterpolationFlags = 0;
    fieldSceneState.mBE_cameraInterpolationTargetNumSteps = 0;
    fieldSceneState.mE0_cameraInterpolationPositionNumSteps = 0;
}

/* Enhanced (xg-7zuu6): a script can set the heading without moving the
 * 16.16 accumulator (OPX_6E, OP_B5 during setup). Starting L1/R1 from that
 * old angle takes the first seven steps the wrong way, then snaps to the
 * right endpoint. Rebase only a new player turn, never one in progress. */
static void pcStartPlayerDolly(s32 direction) {
    s32 heading = fieldSceneState.m18C_opA0_var0 & 0xFFF;
    if (((fieldSceneState.m170_opA0_var1 >> 16) & 0xFFF) != heading) {
        fieldSceneState.m170_opA0_var1 = heading << 16;
    }
    fieldSceneState.m16C_cameraDollyVar1 = direction * 0x400000;
    fieldSceneState.m176_cameraDollyVar0 = 8;
    fieldSceneState.m18C_opA0_var0 += direction * 0x200;
}

void updateCameraDolly(void) {
    s32 a;

    if (fieldSceneState.m174_dollySet != 0xFF && fieldSceneState.m175_dollyStop != 0xFF) {
        if (fieldSceneState.m176_cameraDollyVar0 == 0) {
            if (fieldSceneState.m174_dollySet & cameraDirectionToDollyBitmask[(fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xFFF) >> 9]) {
                if (fieldSceneState.m16C_cameraDollyVar1 != -0x400000 && fieldSceneState.m16C_cameraDollyVar1 != 0x400000) {
                    fieldSceneState.m16C_cameraDollyVar1 = 0x400000;
                    fieldSceneState.m18C_opA0_var0 += 0x200;
                }
                fieldSceneState.m176_cameraDollyVar0 = 8;
            }
            if (fieldSceneState.m175_dollyStop & cameraDirectionToDollyBitmask[(fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xFFF) >> 9]) {
                a = updateCameraDollySub0(fieldSceneState.m175_dollyStop, (fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xFFF) >> 9);
                if (updateCameraDollySub1(fieldSceneState.m175_dollyStop, (fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xFFF) >> 9) < a) {
                    fieldSceneState.m16C_cameraDollyVar1 = -0x400000;
                    fieldSceneState.m18C_opA0_var0 -= 0x200;
                } else {
                    fieldSceneState.m16C_cameraDollyVar1 = 0x400000;
                    fieldSceneState.m18C_opA0_var0 += 0x200;
                }
                fieldSceneState.m176_cameraDollyVar0 = 8;
            }
        }
        if ((padButtonForScripts & 4) && !(fieldSceneState.m158_op99Var7 & 0x8000) && fieldSceneState.m176_cameraDollyVar0 == 0 &&
            !(fieldSceneState.m175_dollyStop & cameraDirectionToDollyBitmask[(fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy - 0x200 & 0xFFF) >> 9])) {
            pcStartPlayerDolly(-1);
        }
        if ((padButtonForScripts & 8) && !(fieldSceneState.m158_op99Var7 & 0x8000) && fieldSceneState.m176_cameraDollyVar0 == 0 &&
            !(fieldSceneState.m175_dollyStop & cameraDirectionToDollyBitmask[(fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy + 0x200 & 0xFFF) >> 9])) {
            pcStartPlayerDolly(1);
        }
    }
    if (fieldSceneState.m176_cameraDollyVar0 != 0) {
        fieldSceneState.m170_opA0_var1 += fieldSceneState.m16C_cameraDollyVar1;
        fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = fieldSceneState.m170_opA0_var1 >> 16;
        if (--fieldSceneState.m176_cameraDollyVar0 == 0) {
            fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = fieldSceneState.m18C_opA0_var0;
        }
    } else {
        fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = fieldSceneState.m18C_opA0_var0;
    }
    if (fieldDebugDisable == 0) {
        updateFieldDebugMouseCamera();
    }
}

/* Enhanced (xg-hbc.11, camera smoothness; xg-hbc.19.3, the preview method): a
 * scripted camera move's step (the target and eye moves, the scale, DIP and
 * SCRZ animations) is the native frame's whole on the tick, the counters there
 * too, so the camera's targets (which the follow converges on, pcFieldCamAxis)
 * and the projection (the off-screen verdicts) are the Original's; a frame
 * between previews the next tick's step a part a frame (only while the move
 * goes on: its counter), and the tick puts the values back before it steps
 * (pcFieldPreviewRestore, f_8008083C.c). Taken in halves on the tick, the
 * targets were half way when the follow measured its step: the camera began
 * every scripted move a native frame late. */
enum { CARRY_TARGET = 0, CARRY_EYE = 3, CARRY_SCALE = 6, CARRY_DIP, CARRY_SCRZ, CARRY_COUNT };
static void pcFieldMoveStep(s32* acc, s32 step, s32 slot) {
    (void)slot;
    if (pcFieldSubFrames() == 1 || !pcFieldOffTick()) {
        *acc += step;
        return;
    }
    *acc += pcFieldSplit(step); /* the preview: the next tick's step, a part a frame */
}
static void pcFieldMoveCarryApply(void) {
}
/* The follow's convergence at 60 Hz: the native step (diff / divisor, taken only
 * past the native dead zone) is computed on the tick frame and applied in
 * equal parts, the others on the frames between (pcFieldSplit). The camera is
 * where the Original's is at every tick and moves evenly in between. */
static s32 pcFieldCamCarry[6]; /* the tick's whole step */
extern s32 g_updateAllEntitiesSub2Var0;
static void pcFieldCamAxis(s32* cur, s32 target, s32 divisor, s32 thresholdSq, s32 idx) {
    s32 step = 0;
    if (pcFieldOffTick()) {
        *cur += pcFieldSplit(pcFieldCamCarry[idx]);
        return;
    }
    if ((*cur >> 16) != (target >> 16)) {
        s32 d = (target - *cur) >> 16;
        if (d * d >= thresholdSq) {
            step = R3000_DIV(target - *cur, divisor);
        }
    }
    if (g_updateAllEntitiesSub2Var0 != 0) {
        /* the transition's first frames draw from the frame's own camera (no frame of lag,
         * updateAllEntities): the tick takes the whole step, so that its picture (and the actors'
         * off-screen verdicts it decides, which the next native frame's movement reads) has the
         * native frame's camera (xg-hbc.19.3) */
        *cur += step;
        pcFieldCamCarry[idx] = 0;
        return;
    }
    *cur += pcFieldSplit(step);
    pcFieldCamCarry[idx] = step;
}

s32 updateCameraInterpolationSub1(VECTOR* pos, s32 elevation) {
    SVECTOR col[2];
    s16 line[4];
    s16 col2[4];
    s16 out[2];
    VECTOR p;
    MATRIX unused;

    p.vx = pos->vx;
    p.vy = 0;
    p.vz = pos->vz;
    if (checkCameraCollision(&p, col, col2) == -1) {
        line[0] = col[0].vx;
        line[1] = col[0].vz;
        line[2] = col[1].vx;
        line[3] = col[1].vz;
        updateCameraInterpolationSub1Sub0(line, col2, out);
        fieldSceneState.m40_cameraAt2.vx = out[0] << 16;
        fieldSceneState.m40_cameraAt2.vz = out[1] << 16;
        if (op9DVar1.m49_cameraFollowHeight == 0) {
            if (cameraCollisionState == 0) {
                fieldSceneState.m40_cameraAt2.vy = elevation << 16;
                cameraCollisionState = 1;
            }
        } else {
            fieldSceneState.m40_cameraAt2.vy = pos->vy - 0x200000;
        }
    } else {
        fieldSceneState.m40_cameraAt2.vx = pos->vx;
        cameraCollisionState = 0;
        fieldSceneState.m40_cameraAt2.vy = pos->vy;
        fieldSceneState.m40_cameraAt2.vz = pos->vz;
        fieldSceneState.m40_cameraAt2.vy -= 0x200000;
    }
    fieldSceneState.m30_cameraEye2.vy = ((-(getAngleSin((fieldSceneState.m17C_sceneDIP * 0x5B >> 3) + 0xC00) * fieldSceneState.m178_sceneSCRZ * 0x20) >> 16) *
                                    fieldSceneState.m17E_sceneScale * 16) + fieldSceneState.m40_cameraAt2.vy;
    fieldSceneState.m30_cameraEye2.vz = ((getAngleCos((fieldSceneState.m17C_sceneDIP * 0x5B >> 3) + 0xC00) * fieldSceneState.m178_sceneSCRZ * 0x20 >> 16) *
                                    fieldSceneState.m17E_sceneScale * 16) + fieldSceneState.m40_cameraAt2.vz;
    fieldSceneState.m30_cameraEye2.vx = fieldSceneState.m40_cameraAt2.vx;
    computeCameraEyeFromAt(&fieldSceneState.m30_cameraEye2, &fieldSceneState.m40_cameraAt2);
    if (fieldSceneState.m158_op99Var7 & 1) {
        if (fieldSceneState.m19C_op9DVar0 != 0) {
            pcFieldMoveStep(&fieldSceneState.m1A0_op9DVar3, fieldSceneState.m1A4_op9DVar2, CARRY_SCALE);
            fieldSceneState.m17E_sceneScale = fieldSceneState.m1A0_op9DVar3 >> 16;
        }
        if (!pcFieldOffTick() && --fieldSceneState.m19C_op9DVar0 == 0) {
            fieldSceneState.m158_op99Var7 &= 0xFFFE;
        }
    }
    if (fieldSceneState.m158_op99Var7 & 8) {
        pcFieldMoveStep(&fieldSceneState.m184_OP_A4Var1, fieldSceneState.m188_OP_A4Var2, CARRY_DIP);
        fieldSceneState.m17C_sceneDIP = fieldSceneState.m184_OP_A4Var1 >> 16;
        if (!pcFieldOffTick() && --fieldSceneState.m180_OP_A4Var0 == 0) {
            fieldSceneState.m158_op99Var7 &= 0xFFF7;
        }
    }
    FALLOFF_RETURN(0); /* result unused */
}

void updateCameraInterpolationSub2(void) {
    s32 at;
    s32 eye;
    s32 d;

    if (fieldSceneState.m158_op99Var7 & 0x10) {
        if (fieldSceneState.m190_OP_B6SubVar0 != 0) {
            pcFieldMoveStep(&fieldSceneState.m194_OP_B6Var2, fieldSceneState.m198_OP_B6Var1, CARRY_SCRZ);
            fieldSceneState.m178_sceneSCRZ = fieldSceneState.m194_OP_B6Var2 >> 16;
        }
        if (!pcFieldOffTick() && --fieldSceneState.m190_OP_B6SubVar0 < 0) {
            fieldSceneState.m158_op99Var7 &= 0xFFEF;
            fieldSceneState.m190_OP_B6SubVar0 = 0;
        }
    }
    if (op9DVar1.m54_cameraSnapFrames != 0) {
        fieldSceneState.m104_op99Var5 = 1;
        fieldSceneState.m108_op99Var6 = 1;
        if (!pcFieldOffTick()) op9DVar1.m54_cameraSnapFrames--;
    }
    at = fieldSceneState.m104_op99Var5 * fieldSceneState.m104_op99Var5;
    eye = fieldSceneState.m108_op99Var6 * fieldSceneState.m108_op99Var6;
    if (pcFieldSubFrames() > 1) { /* Enhanced: the native step in parts (pcFieldCamAxis) */
        pcFieldCamAxis(&fieldSceneState.m0_cameraEye.vx, fieldSceneState.m30_cameraEye2.vx, fieldSceneState.m108_op99Var6, eye, 0);
        pcFieldCamAxis(&fieldSceneState.m0_cameraEye.vz, fieldSceneState.m30_cameraEye2.vz, fieldSceneState.m108_op99Var6, eye, 1);
        pcFieldCamAxis(&fieldSceneState.m0_cameraEye.vy, fieldSceneState.m30_cameraEye2.vy, fieldSceneState.m108_op99Var6, eye, 2);
        pcFieldCamAxis(&fieldSceneState.m10_cameraAt.vx, fieldSceneState.m40_cameraAt2.vx, fieldSceneState.m104_op99Var5, at, 3);
        pcFieldCamAxis(&fieldSceneState.m10_cameraAt.vz, fieldSceneState.m40_cameraAt2.vz, fieldSceneState.m104_op99Var5, at, 4);
        pcFieldCamAxis(&fieldSceneState.m10_cameraAt.vy, fieldSceneState.m40_cameraAt2.vy, fieldSceneState.m104_op99Var5, at, 5);
    } else {
    if ((fieldSceneState.m0_cameraEye.vx >> 16) != (fieldSceneState.m30_cameraEye2.vx >> 16)) {
        d = (fieldSceneState.m30_cameraEye2.vx - fieldSceneState.m0_cameraEye.vx) >> 16;
        if (d * d >= eye) {
            fieldSceneState.m0_cameraEye.vx += R3000_DIV(fieldSceneState.m30_cameraEye2.vx - fieldSceneState.m0_cameraEye.vx, fieldSceneState.m108_op99Var6);
        }
    }
    if ((fieldSceneState.m0_cameraEye.vz >> 16) != (fieldSceneState.m30_cameraEye2.vz >> 16)) {
        d = (fieldSceneState.m30_cameraEye2.vz - fieldSceneState.m0_cameraEye.vz) >> 16;
        if (d * d >= eye) {
            fieldSceneState.m0_cameraEye.vz += R3000_DIV(fieldSceneState.m30_cameraEye2.vz - fieldSceneState.m0_cameraEye.vz, fieldSceneState.m108_op99Var6);
        }
    }
    if ((fieldSceneState.m0_cameraEye.vy >> 16) != (fieldSceneState.m30_cameraEye2.vy >> 16)) {
        d = (fieldSceneState.m30_cameraEye2.vy - fieldSceneState.m0_cameraEye.vy) >> 16;
        if (d * d >= eye) {
            fieldSceneState.m0_cameraEye.vy += R3000_DIV(fieldSceneState.m30_cameraEye2.vy - fieldSceneState.m0_cameraEye.vy, fieldSceneState.m108_op99Var6);
        }
    }
    if ((fieldSceneState.m10_cameraAt.vx >> 16) != (fieldSceneState.m40_cameraAt2.vx >> 16)) {
        d = (fieldSceneState.m40_cameraAt2.vx - fieldSceneState.m10_cameraAt.vx) >> 16;
        if (d * d >= at) {
            fieldSceneState.m10_cameraAt.vx += R3000_DIV(fieldSceneState.m40_cameraAt2.vx - fieldSceneState.m10_cameraAt.vx, fieldSceneState.m104_op99Var5);
        }
    }
    if ((fieldSceneState.m10_cameraAt.vz >> 16) != (fieldSceneState.m40_cameraAt2.vz >> 16)) {
        d = (fieldSceneState.m40_cameraAt2.vz - fieldSceneState.m10_cameraAt.vz) >> 16;
        if (d * d >= at) {
            fieldSceneState.m10_cameraAt.vz += R3000_DIV(fieldSceneState.m40_cameraAt2.vz - fieldSceneState.m10_cameraAt.vz, fieldSceneState.m104_op99Var5);
        }
    }
    if ((fieldSceneState.m10_cameraAt.vy >> 16) != (fieldSceneState.m40_cameraAt2.vy >> 16)) {
        d = (fieldSceneState.m40_cameraAt2.vy - fieldSceneState.m10_cameraAt.vy) >> 16;
        if (d * d >= at) {
            fieldSceneState.m10_cameraAt.vy += R3000_DIV(fieldSceneState.m40_cameraAt2.vy - fieldSceneState.m10_cameraAt.vy, fieldSceneState.m104_op99Var5);
        }
    }
    }
    if (pcFieldOffTick()) {
        return; /* Enhanced: the shake (its random draws, steps and counter) on the tick frames; the offset holds */
    }
    fieldSceneState.m60_cameraOffset.vx = 0;
    fieldSceneState.m60_cameraOffset.vy = 0;
    fieldSceneState.m60_cameraOffset.vz = 0;
    if (fieldSceneState.m1A8_cameraShakeEnabled != 0) {
        if (fieldSceneState.m1AA_cameraShakeCounter != 0) {
            fieldSceneState.m1B0_cameraShakeAmplitude[0] += fieldSceneState.m1BC_cameraShakeStep[0];
            fieldSceneState.m1B0_cameraShakeAmplitude[1] += fieldSceneState.m1BC_cameraShakeStep[1];
            fieldSceneState.m1B0_cameraShakeAmplitude[2] += fieldSceneState.m1BC_cameraShakeStep[2];
        } else if (fieldSceneState.m1AC_cameraShakeStopping != 0) {
            fieldSceneState.m1B0_cameraShakeAmplitude[2] = 0;
            fieldSceneState.m1B0_cameraShakeAmplitude[1] = 0;
            fieldSceneState.m1B0_cameraShakeAmplitude[0] = 0;
            fieldSceneState.m1A8_cameraShakeEnabled = 0;
            fieldSceneState.m1AC_cameraShakeStopping = 0;
        }
        fieldSceneState.m60_cameraOffset.vx = rand() * (fieldSceneState.m1B0_cameraShakeAmplitude[0] >> 16);
        fieldSceneState.m60_cameraOffset.vy = rand() * (fieldSceneState.m1B0_cameraShakeAmplitude[1] >> 16);
        fieldSceneState.m60_cameraOffset.vz = rand() * (fieldSceneState.m1B0_cameraShakeAmplitude[2] >> 16);
        if (fieldSceneState.m60_cameraOffset.vx < 0) {
            fieldSceneState.m60_cameraOffset.vx = 0;
            fieldSceneState.m1B0_cameraShakeAmplitude[0] = 0;
        }
        if (fieldSceneState.m60_cameraOffset.vy < 0) {
            fieldSceneState.m60_cameraOffset.vy = 0;
            fieldSceneState.m1B0_cameraShakeAmplitude[1] = 0;
        }
        if (fieldSceneState.m60_cameraOffset.vz < 0) {
            fieldSceneState.m60_cameraOffset.vz = 0;
            fieldSceneState.m1B0_cameraShakeAmplitude[2] = 0;
        }
        if (fieldSceneState.m1AA_cameraShakeCounter > 0) {
            fieldSceneState.m1AA_cameraShakeCounter--;
        }
    }
}

void updateCameraInterpolation(void) {
    VECTOR pos;
    VECTOR normal;
    SVECTOR tri;
    s32 l3;
    s32 l4;

    pcFieldMoveCarryApply(); /* Enhanced: the frame between finishes the tick's scripted steps */
    switch (fieldSceneState.mB4_cameraInterpolationMode) {
    case 2:
        if (!pcFieldOffTick()) { /* Enhanced: the mode counters at the native cadence */
            updateCameraInterpolationVar0 = 0;
            updateCameraInterpolationVar1++;
            if (updateCameraInterpolationVar1 > 0x40) {
                fieldSceneState.mB4_cameraInterpolationMode = 0;
            }
        }
        goto common;
    case 0:
        if (pcFieldOffTick()) goto common; /* Enhanced: the divisor relaxation counts native frames */
        updateCameraInterpolationVar1 = 0;
        if (!(updateCameraInterpolationVar0 & 3)) {
            if (fieldSceneState.m104_op99Var5 < 9) {
                fieldSceneState.m104_op99Var5 = 8;
            } else {
                fieldSceneState.m104_op99Var5 -= 2;
            }
            if (fieldSceneState.m108_op99Var6 < 9) {
                fieldSceneState.m108_op99Var6 = 8;
            } else {
                fieldSceneState.m108_op99Var6 -= 2;
            }
        }
        updateCameraInterpolationVar0++;
common:
        if (!pcFieldOffTick()) { /* Enhanced: the dolly's 8-frame turns count native frames */
            updateCameraDolly();
        }
        pos.vx = fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity->m20_position.vx;
        pos.vy = fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity->m20_position.vy;
        pos.vz = fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity->m20_position.vz;
        updateCameraInterpolationSub1(&pos, fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity->m72_elevation);
        if (!(fieldSceneState.m158_op99Var7 & 0x4000)) {
            findTriangleInWalkMesh(fieldSceneState.m30_cameraEye2.vx >> 16, fieldSceneState.m30_cameraEye2.vz >> 16, fieldSceneState.m2D4_numWalkMesh - 1,
                          &tri, &normal);
            if ((fieldSceneState.m30_cameraEye2.vy >> 16) > tri.vy) {
                fieldSceneState.m30_cameraEye2.vy = tri.vy << 16;
            }
        }
        if (fieldSceneState.mB4_cameraInterpolationMode == 2 && !pcFieldOffTick()) {
            l3 = length2d((fieldSceneState.m40_cameraAt2.vx >> 16) - (fieldSceneState.m10_cameraAt.vx >> 16),
                          (fieldSceneState.m40_cameraAt2.vz >> 16) - (fieldSceneState.m10_cameraAt.vz >> 16));
            l4 = length2d((fieldSceneState.m30_cameraEye2.vx >> 16) - (fieldSceneState.m0_cameraEye.vx >> 16),
                          (fieldSceneState.m30_cameraEye2.vz >> 16) - (fieldSceneState.m0_cameraEye.vz >> 16));
            if (l3 < 0x80 && l4 < 0x80) {
                fieldSceneState.mB4_cameraInterpolationMode = 0;
            }
        }
        break;
    case 1:
        updateCameraInterpolationVar0 = 0;
        updateCameraInterpolationVar1 = 0;
        if (fieldSceneState.mBC_cameraInterpolationFlags & 1) {
            if (fieldSceneState.mBE_cameraInterpolationTargetNumSteps != 0) {
                pcFieldMoveStep(&fieldSceneState.mC0_cameraInterpolationTargetStartPosition[0], fieldSceneState.mD0_cameraInterpolationTargetStep[0], CARRY_TARGET + 0);
                pcFieldMoveStep(&fieldSceneState.mC0_cameraInterpolationTargetStartPosition[1], fieldSceneState.mD0_cameraInterpolationTargetStep[1], CARRY_TARGET + 1);
                pcFieldMoveStep(&fieldSceneState.mC0_cameraInterpolationTargetStartPosition[2], fieldSceneState.mD0_cameraInterpolationTargetStep[2], CARRY_TARGET + 2);
            }
            if (!pcFieldOffTick() && --fieldSceneState.mBE_cameraInterpolationTargetNumSteps == 0) {
                fieldSceneState.mBC_cameraInterpolationFlags &= ~1;
            }
            fieldSceneState.m40_cameraAt2.vx = fieldSceneState.mC0_cameraInterpolationTargetStartPosition[0];
            fieldSceneState.m40_cameraAt2.vy = fieldSceneState.mC0_cameraInterpolationTargetStartPosition[1];
            fieldSceneState.m40_cameraAt2.vz = fieldSceneState.mC0_cameraInterpolationTargetStartPosition[2];
        }
        if (fieldSceneState.mBC_cameraInterpolationFlags & 2) {
            if (fieldSceneState.mE0_cameraInterpolationPositionNumSteps != 0) {
                pcFieldMoveStep(&fieldSceneState.mE4_cameraInterpolationStartPosition[0], fieldSceneState.mF4_cameraInterpolationPositionStep[0], CARRY_EYE + 0);
                pcFieldMoveStep(&fieldSceneState.mE4_cameraInterpolationStartPosition[1], fieldSceneState.mF4_cameraInterpolationPositionStep[1], CARRY_EYE + 1);
                pcFieldMoveStep(&fieldSceneState.mE4_cameraInterpolationStartPosition[2], fieldSceneState.mF4_cameraInterpolationPositionStep[2], CARRY_EYE + 2);
            }
            if (!pcFieldOffTick() && --fieldSceneState.mE0_cameraInterpolationPositionNumSteps == 0) {
                fieldSceneState.mBC_cameraInterpolationFlags &= ~2;
            }
            fieldSceneState.m30_cameraEye2.vx = fieldSceneState.mE4_cameraInterpolationStartPosition[0];
            fieldSceneState.m30_cameraEye2.vy = fieldSceneState.mE4_cameraInterpolationStartPosition[1];
            fieldSceneState.m30_cameraEye2.vz = fieldSceneState.mE4_cameraInterpolationStartPosition[2];
        }
        break;
    }
    updateCameraInterpolationSub2();
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy &= 0xFFF;
}

/* Noah: computeCameraEyeFromAt */
void computeCameraEyeFromAt(VECTOR* pos, VECTOR* center) {
    MATRIX m;
    VECTOR d;
    VECTOR r;

    PushMatrix();
    createRotationMatrix(&fieldSceneState.m164_cameraRotationBetweenEyeAndAt, &m);
    d.vx = center->vx - pos->vx;
    d.vy = center->vy - pos->vy;
    d.vz = center->vz - pos->vz;
    ApplyMatrixLV(&m, &d, &r);
    pos->vx = r.vx + center->vx;
    pos->vz = r.vz + center->vz;
    PopMatrix();
}

/* SVECTOR-ish (s32 pairs) -> keep the high halves: v[i] = v[i] >> 16 */
void truncateVectorFixedPoint(s32* v) {
    v[0] = ((s16*)v)[1];
    v[1] = ((s16*)v)[3];
    v[2] = ((s16*)v)[5];
}

void lookAtDivided(MATRIX* m, VECTOR* eye, VECTOR* at, VECTOR* up) {
    VECTOR d;
    VECTOR z;
    VECTOR x;
    VECTOR y;
    SVECTOR e;

    d.vx = (at->vx - eye->vx) >> 16;
    d.vy = (at->vy - eye->vy) >> 16;
    d.vz = (at->vz - eye->vz) >> 16;
    y.vx = up->vx;
    y.vy = up->vy;
    y.vz = up->vz;
    y.vx >>= 16;
    y.vy >>= 16;
    y.vz >>= 16;
    VectorNormal(&d, &z);
    OuterProduct12(&y, &z, &d);
    VectorNormal(&d, &x);
    OuterProduct12(&z, &x, &d);
    VectorNormal(&d, &y);
    m->m[0][0] = x.vx;
    m->m[0][1] = x.vy;
    m->m[0][2] = x.vz;
    m->m[1][0] = y.vx;
    m->m[1][1] = y.vy;
    m->m[1][2] = y.vz;
    m->m[2][0] = z.vx;
    m->m[2][1] = z.vy;
    m->m[2][2] = z.vz;
    e.vx = (eye->vx >> 16) * 3;
    e.vy = (eye->vy >> 16) * 3;
    e.vz = (eye->vz >> 16) * 3;
    ApplyMatrix(m, &e, &d);
    m->t[0] = -d.vx;
    m->t[1] = -d.vy;
    m->t[2] = -d.vz;
}

u32 stepInterpolateDirectionSub(s32 cur, s32 target, s32 step) {
    if (((cur - target) & 0xFFF) < 0x800) {
        cur -= step;
        if (((cur - target) & 0xFFF) >= 0x800) {
            cur = target;
        }
    } else {
        cur += step;
        if (((cur - target) & 0xFFF) < 0x800) {
            cur = target;
        }
    }
    return cur & 0xFFF;
}

u32 stepInterpolateDirection(s32 cur, s32 target, s32 step) {
    u32 r;

    if (g_updateAllEntitiesSub2Var0 == 0) {
        r = stepInterpolateDirectionSub(cur, target, step);
    } else {
        r = target & 0xFFF;
    }
    return r;
}

/* OP_UPDATE_CHARACTER hands movement to the player on the script tick. A
 * dialogue, pending transition or menu takes ownership of the field again. */
static int firstPersonPlayerControl(void) {
    extern s32 playerCanRun, fieldTransitionInProgress, fieldBattleRequested, g_menuIdToOpen;
    extern DialogWindow gDialogWindows[4];
    s32 i;
    if (!playerCanRun || fieldTransitionInProgress || fieldBattleRequested || g_menuIdToOpen != 0xff) return 0;
    for (i = 0; i < 4; i++) {
        if (gDialogWindows[i].m40E_state == 0) return 0;
    }
    return 1;
}

/* Enhanced (xg-ugy.9): the picture drawn from the view at full precision. lookAtDivided takes
 * the eye and target in whole world units, so a camera following the party is drawn in uneven
 * whole-unit steps (2, 3, 2, 2, 3 for an even 2.3) and its direction wobbles: at 60 Hz in an
 * upscaled picture the room judders. The frame draws pcFieldLookAtPrecise's view of the same
 * points (port/src/system/freecam.c) and decides with lookAtDivided's: the off-screen verdicts
 * (drawFieldSprites' gameProjection), the dialogue's place and the next frame keep the game's
 * matrices, as the first-person look keeps them. The drawn matrix is the call before's (the
 * double buffer below): each call's points are kept with the matrix lookAtDivided made of them,
 * and the precise view is drawn only while the game's drawn matrix is that one. It goes in after
 * updateCamera, whose sounds pan by the actors' places in the game's view
 * (getActorScreenPosition). Only in the 60 Hz field, so a native-cadence run (XG_FIELD60=0)
 * draws the Original's picture. */
static struct {
    VECTOR eye, at;
    MATRIX game;
    s32 valid;
} pcDrawCam[2]; /* [0] this call's points, [1] the call before's */
static s32 pcFieldDrawPrecise; /* this frame draws a precise view (updateAndRenderField restores the game's) */
static MATRIX pcDrawView;       /* that view, before setProjectionMatrixForField composes it */
static double pcDrawExactT[3];  /* the drawn view's exact translation (pcFieldLookAtPrecise) */
static double pcDrawOffset[3];  /* what the composed matrices' translation lacks of it (gtePrecisionViewOffset) */
/* Display-only smoothing for the follow camera's dead-zone boundary (pcFieldCamAxis)
 * and fractional DIP/Scale/SCRZ eye curves; never modifies fieldSceneState. */
static double pcDrawDeadOff[6];
static double pcDrawDeadVel[6];
static s32 pcDrawPrevRaw[6];
static s32 pcDrawSmoothInit;
static double pcDrawParamOff[3];
static s32 pcDrawParamActive;
static double pcFieldAngleSinF(double ang) {
    s32 a0 = (s32)ang;
    double f;
    if (ang < (double)a0) a0--;
    f = ang - (double)a0;
    return (double)getAngleSin(a0) + ((double)getAngleSin(a0 + 1) - (double)getAngleSin(a0)) * f;
}
static double pcFieldAngleCosF(double ang) {
    s32 a0 = (s32)ang;
    double f;
    if (ang < (double)a0) a0--;
    f = ang - (double)a0;
    return (double)getAngleCos(a0) + ((double)getAngleCos(a0 + 1) - (double)getAngleCos(a0)) * f;
}
static s32 pcFieldAddClamped(s32 base, double delta) {
    double v = (double)base + delta;
    if (v > 2147483647.0) return 2147483647;
    if (v < -2147483648.0) return -2147483647 - 1;
    return (s32)(v >= 0.0 ? v + 0.5 : v - 0.5);
}
static void pcFieldDrawSmoothReset(void) {
    s32 k;
    for (k = 0; k < 6; k++) {
        pcDrawDeadOff[k] = 0.0;
        pcDrawDeadVel[k] = 0.0;
        pcDrawPrevRaw[k] = 0;
    }
    pcDrawSmoothInit = 0;
    for (k = 0; k < 3; k++) pcDrawParamOff[k] = 0.0;
    pcDrawParamActive = 0;
}
static void pcFieldDrawSmoothApply(VECTOR* eye, VECTOR* at) {
    s32 n = pcFieldSubFrames();
    s32 mode = fieldSceneState.mB4_cameraInterpolationMode;
    s32 k;
    if (n <= 1 || pcFieldFrameIndex <= 1 || g_updateAllEntitiesSub2Var0 != 0 ||
        fieldSceneState.m1A8_cameraShakeEnabled != 0 || (mode != 0 && mode != 2)) {
        pcFieldDrawSmoothReset();
        return;
    }
    {
        s32 raw[6];
        s32 tgt[6];
        int freeOn = pcFreeCameraActive();
        raw[0] = fieldSceneState.m0_cameraEye.vx;
        raw[1] = fieldSceneState.m0_cameraEye.vy;
        raw[2] = fieldSceneState.m0_cameraEye.vz;
        raw[3] = fieldSceneState.m10_cameraAt.vx;
        raw[4] = fieldSceneState.m10_cameraAt.vy;
        raw[5] = fieldSceneState.m10_cameraAt.vz;
        tgt[0] = fieldSceneState.m30_cameraEye2.vx;
        tgt[1] = fieldSceneState.m30_cameraEye2.vy;
        tgt[2] = fieldSceneState.m30_cameraEye2.vz;
        tgt[3] = fieldSceneState.m40_cameraAt2.vx;
        tgt[4] = fieldSceneState.m40_cameraAt2.vy;
        tgt[5] = fieldSceneState.m40_cameraAt2.vz;
        if (!pcDrawSmoothInit) {
            for (k = 0; k < 6; k++) {
                pcDrawPrevRaw[k] = raw[k];
                pcDrawDeadOff[k] = 0.0;
                pcDrawDeadVel[k] = 0.0;
            }
            pcDrawSmoothInit = 1;
        } else {
            for (k = 0; k < 6; k++) {
                s32 step = raw[k] - pcDrawPrevRaw[k];
                double dstep = (double)step;
                double astep = dstep < 0.0 ? -dstep : dstep;
                pcDrawPrevRaw[k] = raw[k];
                if (astep > (double)(24 << 16)) {
                    pcDrawDeadOff[k] = 0.0;
                    pcDrawDeadVel[k] = 0.0;
                    continue;
                }
                if (step != 0) {
                    if (pcDrawDeadVel[k] == 0.0 && astep < (double)(4 << 16)) {
                        pcDrawDeadOff[k] -= 0.5 * dstep;
                    }
                    pcDrawDeadVel[k] = dstep;
                    pcDrawDeadOff[k] *= 0.72;
                    if (pcDrawDeadOff[k] > -256.0 && pcDrawDeadOff[k] < 256.0) {
                        pcDrawDeadOff[k] = 0.0;
                    }
                } else if (pcDrawDeadVel[k] != 0.0) {
                    double rem = (double)(tgt[k] - raw[k]) - pcDrawDeadOff[k];
                    double v = pcDrawDeadVel[k] * 0.65;
                    if (v * rem > 0.0) {
                        if ((v > 0.0 && v > rem) || (v < 0.0 && v < rem)) v = rem;
                        pcDrawDeadOff[k] += v;
                        if (pcDrawDeadOff[k] > (double)(4 << 16)) pcDrawDeadOff[k] = (double)(4 << 16);
                        if (pcDrawDeadOff[k] < -(double)(4 << 16)) pcDrawDeadOff[k] = -(double)(4 << 16);
                    }
                    pcDrawDeadVel[k] = (v > -256.0 && v < 256.0) ? 0.0 : v;
                }
            }
        }
        if (freeOn) {
            eye->vx = pcFieldAddClamped(eye->vx, pcDrawDeadOff[3]);
            eye->vy = pcFieldAddClamped(eye->vy, pcDrawDeadOff[4]);
            eye->vz = pcFieldAddClamped(eye->vz, pcDrawDeadOff[5]);
            at->vx = pcFieldAddClamped(at->vx, pcDrawDeadOff[3]);
            at->vy = pcFieldAddClamped(at->vy, pcDrawDeadOff[4]);
            at->vz = pcFieldAddClamped(at->vz, pcDrawDeadOff[5]);
        } else {
            eye->vx = pcFieldAddClamped(eye->vx, pcDrawDeadOff[0]);
            eye->vy = pcFieldAddClamped(eye->vy, pcDrawDeadOff[1]);
            eye->vz = pcFieldAddClamped(eye->vz, pcDrawDeadOff[2]);
            at->vx = pcFieldAddClamped(at->vx, pcDrawDeadOff[3]);
            at->vy = pcFieldAddClamped(at->vy, pcDrawDeadOff[4]);
            at->vz = pcFieldAddClamped(at->vz, pcDrawDeadOff[5]);
        }
    }
    /* Fractional DIP / Scale / SCRZ eye smoothness during scripted zoom/tilt. */
    if (!pcFreeCameraActive() && ((fieldSceneState.m158_op99Var7 & 0x19) != 0 || pcDrawParamActive)) {
        double want[3];
        s32 div = fieldSceneState.m108_op99Var6;
        double alpha;
        want[0] = want[1] = want[2] = 0.0;
        if ((fieldSceneState.m158_op99Var7 & 0x19) != 0) {
            double dipF = (fieldSceneState.m158_op99Var7 & 8) ? (double)fieldSceneState.m184_OP_A4Var1 / 65536.0
                                                               : (double)fieldSceneState.m17C_sceneDIP;
            double scrzF = (fieldSceneState.m158_op99Var7 & 0x10) ? (double)fieldSceneState.m194_OP_B6Var2 / 65536.0
                                                                  : (double)fieldSceneState.m178_sceneSCRZ;
            double scaleF = (fieldSceneState.m158_op99Var7 & 1) ? (double)fieldSceneState.m1A0_op9DVar3 / 65536.0
                                                                : (double)fieldSceneState.m17E_sceneScale;
            double ang = dipF * (double)0x5B / 8.0 + (double)0xC00;
            double dyExact = (-pcFieldAngleSinF(ang) * scrzF * 32.0 / 65536.0) * scaleF * 16.0;
            double dzExact = (pcFieldAngleCosF(ang) * scrzF * 32.0 / 65536.0) * scaleF * 16.0;
            double dyInt = (double)(((-(getAngleSin((fieldSceneState.m17C_sceneDIP * 0x5B >> 3) + 0xC00) *
                                        fieldSceneState.m178_sceneSCRZ * 0x20) >> 16) *
                                     fieldSceneState.m17E_sceneScale * 16));
            double dzInt = (double)(((getAngleCos((fieldSceneState.m17C_sceneDIP * 0x5B >> 3) + 0xC00) *
                                      fieldSceneState.m178_sceneSCRZ * 0x20 >> 16) *
                                     fieldSceneState.m17E_sceneScale * 16));
            double ddy = dyExact - dyInt;
            double ddz = dzExact - dzInt;
            if (ddy > -(double)(64 << 16) && ddy < (double)(64 << 16) &&
                ddz > -(double)(64 << 16) && ddz < (double)(64 << 16)) {
                MATRIX rm;
                createRotationMatrix(&fieldSceneState.m164_cameraRotationBetweenEyeAndAt, &rm);
                want[0] = ((double)rm.m[0][1] * (-ddy) + (double)rm.m[0][2] * (-ddz)) / 4096.0;
                want[1] = ddy;
                want[2] = ((double)rm.m[2][1] * (-ddy) + (double)rm.m[2][2] * (-ddz)) / 4096.0;
            }
        }
        if (div < 1) div = 1;
        alpha = 1.0 / (double)(div * n);
        if (alpha > 0.5) alpha = 0.5;
        pcDrawParamActive = 0;
        for (k = 0; k < 3; k++) {
            pcDrawParamOff[k] += (want[k] - pcDrawParamOff[k]) * alpha;
            if (pcDrawParamOff[k] > -256.0 && pcDrawParamOff[k] < 256.0 && want[k] == 0.0) {
                pcDrawParamOff[k] = 0.0;
            }
            if (pcDrawParamOff[k] != 0.0) pcDrawParamActive = 1;
        }
        eye->vx = pcFieldAddClamped(eye->vx, pcDrawParamOff[0]);
        eye->vy = pcFieldAddClamped(eye->vy, pcDrawParamOff[1]);
        eye->vz = pcFieldAddClamped(eye->vz, pcDrawParamOff[2]);
    }
}
static int pcSameMatrix(const MATRIX* a, const MATRIX* b) {
    s32 i, j;
    for (i = 0; i < 3; i++) {
        if (a->t[i] != b->t[i]) return 0;
        for (j = 0; j < 3; j++) {
            if (a->m[i][j] != b->m[i][j]) return 0;
        }
    }
    return 1;
}
static void pcFieldDrawRecord(const VECTOR* eye, const VECTOR* at) {
    pcDrawCam[1] = pcDrawCam[0];
    pcDrawCam[0].eye = *eye;
    pcDrawCam[0].at = *at;
    /* The step belongs to this pair of points, not the next frame when
     * they are drawn. Keep lookAtDivided and all gameplay on the chord. */
    if (pcFieldSubFrames() > 1 && !g_updateAllEntitiesSub2Var0) {
        pcFieldDrawOrbit(&pcDrawCam[0].eye, at,
                         (double)pcFieldCamCarry[0] - pcFieldCamCarry[3],
                         (double)pcFieldCamCarry[1] - pcFieldCamCarry[4],
                         pcFieldSubIndex() + 1, pcFieldSubFrames());
        pcFieldDrawSmoothApply(&pcDrawCam[0].eye, &pcDrawCam[0].at);
    } else {
        pcFieldDrawSmoothReset();
    }
    pcDrawCam[0].game = g_updateAllEntitiesSub2Var0 != 0 ? fieldSceneState.m110_cameraMatrix : g_cameraMatrix2;
    pcDrawCam[0].valid = 1;
}
static int pcFieldDrawIndex(void) {
    s32 drawn = g_updateAllEntitiesSub2Var0 != 0 ? 0 : 1;
    if (!pcDrawCam[drawn].valid || !pcSameMatrix(&pcDrawCam[drawn].game, &fieldSceneState.m110_cameraMatrix)) return -1;
    return drawn;
}
static int pcFieldDrawView(MATRIX* view) {
    s32 drawn;
    if (pcFieldSubFrames() == 1) return 0;
    drawn = pcFieldDrawIndex();
    if (drawn < 0) return 0;
    return pcFieldLookAtPrecise(view, pcDrawExactT, &pcDrawCam[drawn].eye, &pcDrawCam[drawn].at, &fieldSceneState.m20_cameraUp);
}
/* The game's view kept for the decisions, the drawn one composed in its place (m110 = m130 o view,
 * m1E4 from it), and the fraction its translation lost, which every matrix composed from m1E4
 * carries as it is. */
static void pcFieldDrawInstall(MATRIX* gameCamera, MATRIX* gameProjection) {
    const MATRIX* r = &fieldSceneState.m130_projectionTempMatrix;
    s32 i;
    *gameCamera = fieldSceneState.m110_cameraMatrix;
    *gameProjection = fieldSceneState.m1E4_projectionMatrix;
    fieldSceneState.m110_cameraMatrix = pcDrawView;
    setProjectionMatrixForField();
    for (i = 0; i < 3; i++) {
        pcDrawOffset[i] = (r->m[i][0] * pcDrawExactT[0] + r->m[i][1] * pcDrawExactT[1] + r->m[i][2] * pcDrawExactT[2]) / 4096.0 -
                          fieldSceneState.m110_cameraMatrix.t[i];
    }
}

enum { GAME_VIEW, FIRST_PERSON_VIEW, PHOTO_VIEW };

static int updateFieldEntitiesForView(MATRIX* gameCamera, MATRIX* gameProjection, VECTOR* photoAt) {
    VECTOR eye, at, lookEye, lookAt;
    s16 spriteHeading;
    int looking;
    s32 i;
    sFieldScriptEntity* se;
    s32 step;
    u32 target;
    u32 flags;
    s32 cur;

    /* Enhanced (xg-hbc.19.3, the preview method): the tick runs the native frame whole, from
     * where the tick before left the actors (pcFieldPreviewRestore), with every press of its
     * vblanks read by itself (the frames between previewed theirs); a frame between previews */
    updateScriptAndMoveEntities();
    createRotationMatrix(&op9DVar1.m0_renderModelRotationAngles, &renderModelRotationMatrix);
    renderModelRotationMatrix.t[2] = 0;
    renderModelRotationMatrix.t[1] = 0;
    renderModelRotationMatrix.t[0] = 0;
    fieldSceneState.m10E_cameraTan = ratan2(fieldSceneState.m10_cameraAt.vz - fieldSceneState.m0_cameraEye.vz,
                                       fieldSceneState.m10_cameraAt.vx - fieldSceneState.m0_cameraEye.vx) - 0x400;
    fieldSceneState.m10C_camera2Tan = ratan2(fieldSceneState.m40_cameraAt2.vz - fieldSceneState.m30_cameraEye2.vz,
                                        fieldSceneState.m40_cameraAt2.vx - fieldSceneState.m30_cameraEye2.vx) - 0x400;
    cameraDeltaTan = ratan2(length2d((fieldSceneState.m10_cameraAt.vx - fieldSceneState.m0_cameraEye.vx) >> 16,
                                 (fieldSceneState.m10_cameraAt.vz - fieldSceneState.m0_cameraEye.vz) >> 16),
                        (fieldSceneState.m10_cameraAt.vy - fieldSceneState.m0_cameraEye.vy) >> 16);
    STACK_SWITCH(PSX_SCRATCH(0x1F8003FC));
    updateCameraInterpolation(); /* Enhanced: inside, counters tick at the native cadence and the lerps are split per frame */
    STACK_RESTORE();
    eye.vx = fieldSceneState.m0_cameraEye.vx;
    eye.vy = fieldSceneState.m0_cameraEye.vy;
    eye.vz = fieldSceneState.m0_cameraEye.vz;
    eye.vx += fieldSceneState.m60_cameraOffset.vx;
    eye.vy += fieldSceneState.m60_cameraOffset.vy;
    eye.vz += fieldSceneState.m60_cameraOffset.vz;
    at.vx = fieldSceneState.m10_cameraAt.vx;
    at.vy = fieldSceneState.m10_cameraAt.vy;
    at.vz = fieldSceneState.m10_cameraAt.vz;
    at.vx += fieldSceneState.m60_cameraOffset.vx;
    at.vy += fieldSceneState.m60_cameraOffset.vy;
    at.vz += fieldSceneState.m60_cameraOffset.vz;
    looking = GAME_VIEW;
    if (gameProjection && pcFirstPersonWanted() && pcFirstPersonView(&lookEye, &lookAt, &spriteHeading, firstPersonPlayerControl()))
        looking = FIRST_PERSON_VIEW;
    pcFieldCamera(&eye, &at);
    if (g_updateAllEntitiesSub2Var0 != 0) {
        lookAtDivided(&fieldSceneState.m110_cameraMatrix, &eye, &at, &fieldSceneState.m20_cameraUp);
        g_cameraMatrix2 = fieldSceneState.m110_cameraMatrix;
    } else {
        fieldSceneState.m110_cameraMatrix = g_cameraMatrix2;
        lookAtDivided(&g_cameraMatrix2, &eye, &at, &fieldSceneState.m20_cameraUp);
    }
    pcFieldDrawRecord(&eye, &at); /* Enhanced (xg-ugy.9) */
    if (gameProjection && pcPhotoDrawing()) {
        /* Start where the player is looking. The game's drawn matrix
         * ordinarily belongs to the previous pair of points. */
        if (!looking) {
            s32 drawn = pcFieldDrawIndex();
            lookEye = drawn < 0 ? eye : pcDrawCam[drawn].eye;
            lookAt = drawn < 0 ? at : pcDrawCam[drawn].at;
        }
        if (pcPhotoFieldView(&lookEye, &lookAt, 1)) {
            spriteHeading = ratan2(lookAt.vz - lookEye.vz, lookAt.vx - lookEye.vx) - 0x400;
            *photoAt = lookAt;
            looking = PHOTO_VIEW;
        }
    }
    pcFieldDrawPrecise = gameProjection && !looking && pcFieldDrawView(&pcDrawView);
    STACK_SWITCH(PSX_SCRATCH(0x1F8003FC));
    if (looking) {
        computeProjectionMatrix();
        *gameCamera = fieldSceneState.m110_cameraMatrix;
        *gameProjection = fieldSceneState.m1E4_projectionMatrix;
        lookAtDivided(&fieldSceneState.m110_cameraMatrix, &lookEye, &lookAt, &fieldSceneState.m20_cameraUp);
    } else {
        spriteHeading = fieldSceneState.m10E_cameraTan;
    }
    setProjectionMatrixForField();
    STACK_RESTORE();
    for (i = 0; i < g_totalActors; i++) {
        if ((fieldSceneState.m290_actorArray[i].m58_flags & 0xF40) && !(fieldSceneState.m290_actorArray[i].m58_flags & 0x20)) {
            se = fieldSceneState.m290_actorArray[i].m4C_scriptEntity;
            flags = se->m4_flags;
            if (flags & 0x100000) continue;
            int onGameCamera = (flags & 0x600) != 0x200;
            if (onGameCamera && !(se->m0_fieldScriptFlags & 0x8000)) {
                target = se->m14_currentTriangleFlag;
                if (!(target & 0x200000) || (step = 0x200, (se->m0_fieldScriptFlags & 0x1800))) {
                    if (!(flags & 0x2000)) {
                        step = se->m11E_rotationSpeed;
                    } else {
                        step = op9DVar1.m30_spriteTurnSpeed;
                    }
                    cur = se->m108_rotation3;
                    target = se->m106_currentRotation;
                } else {
                    target >>= 11;
                    target -= 2;
                    target &= 7;
                    target <<= 9;
                    cur = se->m108_rotation3;
                }
                se->m108_rotation3 = pcFieldTurn(i, cur, target, step); /* Enhanced: the native turn step over the two 60 Hz frames */
            }
            if (renderCharsDisabled == 0 && (onGameCamera || (looking && fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet))) {
                if (!(se->m4_flags & 0x1000000)) {
                    setSpriteActorAngle(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet,
                                  spriteHeading + fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m108_rotation3);
                } else {
                    spriteActorSetDirection(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet,
                                            fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m108_rotation3);
                }
            }
        }
    }
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("MATRIX    ");
    }
    return looking;
}

/* The map inspector also advances field scripts, without drawing a player view. */
void updateAllEntities(void) {
    updateFieldEntitiesForView(NULL, NULL, NULL);
}

void setupObjectRenderModes(void) {
    s32 i;
    sFieldEntity* e;
    sFieldEntitySub0* sub;

    for (i = 0; i < totalObjects; i++) {
        e = &fieldSceneState.m290_actorArray[i];
        if (!(e->m58_flags & 0x40)) {
            sub = e->m0_model;
            setupObjectRenderModesSub0(sub);
            if (isFogSetup != 0) {
                if (e->m58_flags & 0x10) {
                    sub->m12_renderMode = 5;
                } else {
                    sub->m12_renderMode = 4;
                }
            } else if (e->m58_flags & 0xC) {
                sub->m12_renderMode = 1;
            } else if (e->m58_flags & 0x4000) {
                sub->m12_renderMode = 3;
            } else if (e->m58_flags & 0x10) {
                sub->m12_renderMode = 2;
            } else {
                sub->m12_renderMode = 0;
            }
        }
    }
}

/* Noah: clearFieldOrderingTable (first half) */
void setupFieldRenderingContext(void) {
    if (fieldDebugDisable == 0) {
        POLLHOST();
    }
    g_frameOddOrEven = (g_frameOddOrEven + 1) % 2;
    pCurrentFieldRenderingContext = &fieldRenderContext[g_frameOddOrEven];
    ClearOTagR(pCurrentFieldRenderingContext->m80D4_uiOT, 8);
}

void clearFieldOrderingTable(void) {
    PC_ONLY(pcFieldWideFrameStart()); /* src/field/f_800A55B8.c */
    setupFieldRenderingContext();
    ClearOTagR(pCurrentFieldRenderingContext->mCC_OT, 0x1000);
    if (fieldUseGroundOT != 0) {
        ClearOTagR(pCurrentFieldRenderingContext->m40D0_secondaryOT, 0x1000);
    }
}

void copyMatrix(MATRIX* dst, MATRIX* src) {
    copyMatrixRotation(dst, src);
    copyMatrixTranslation(dst, src);
}

/* copy the translation */
void copyMatrixTranslation(MATRIX* dst, MATRIX* src) {
    dst->t[0] = src->t[0];
    dst->t[1] = src->t[1];
    dst->t[2] = src->t[2];
}

/* copy the rotation */
void copyMatrixRotation(MATRIX* dst, MATRIX* src) {
    dst->m[0][0] = src->m[0][0];
    dst->m[0][1] = src->m[0][1];
    dst->m[0][2] = src->m[0][2];
    dst->m[1][0] = src->m[1][0];
    dst->m[1][1] = src->m[1][1];
    dst->m[1][2] = src->m[1][2];
    dst->m[2][0] = src->m[2][0];
    dst->m[2][1] = src->m[2][1];
    dst->m[2][2] = src->m[2][2];
}

void renderCompass(void) {
    MATRIX m232;
    MATRIX m200;
    MATRIX m168;
    MATRIX m136;
    MATRIX m104;
    SVECTOR rot;
    VECTOR eye;
    VECTOR at;
    s32 i;
    s32 j;
    u8 stop;

    PcFieldCompassAnchor compassAnchor = pcFieldCompassAnchor();
    int showCompass = compassAnchor != PC_FIELD_COMPASS_OFF;
    int drawCompass = showCompass && !op9DVar1.m4D_compassDisabled &&
                      !g_updateAllEntitiesSub2Var0 && !fieldCompassVar;

    /* The compass is a tilted 3D model. At eye level it would be edge-on;
     * keep its game updates running while the player looks around. */
    drawCompass = drawCompass && !pcFirstPersonActive();
    stop = fieldSceneState.m175_dollyStop;
    for (i = 0; i < 8; i++) {
        if (stop & compassData0[i]) {
            for (j = 0; j < 16; j++) {
                compassData1[0][i * 16 + j] = 0;
            }
        } else {
            for (j = 0; j < 16; j++) {
                compassData1[0][i * 16 + j] = compassData2[j];
            }
        }
    }
    compassDataRect.w = 0x80;
    LoadImage(&compassDataRect, compassData1);
    SetGeomScreen(0x80);
    SetGeomOffset(0x10A, 0xA6);
    at.vx = 0;
    at.vy = 0;
    at.vz = 0;
    eye.vx = 0;
    eye.vy = fieldSceneState.m0_cameraEye.vy - fieldSceneState.m10_cameraAt.vy;
    eye.vz = -length2d((fieldSceneState.m0_cameraEye.vx - fieldSceneState.m10_cameraAt.vx) >> 16,
                      (fieldSceneState.m0_cameraEye.vz - fieldSceneState.m10_cameraAt.vz) >> 16) << 16;
    lookAtDivided(&m200, &eye, &at, &fieldSceneState.m20_cameraUp);
    setIdentityMatrix(&m232);
    m232.t[2] = 0x80;
    SetRotMatrix(&m232);
    SetTransMatrix(&m232);
    compassArrowTargetDirection = fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity->m106_currentRotation + (s16)(fieldSceneState.m10E_cameraTan + 0x400);
    compassArrowCurrentDirection = pcFieldTurn(PC_FIELD_TURN_COMPASS, compassArrowCurrentDirection, compassArrowTargetDirection, 0x40); /* Enhanced: see pcFieldTurn */
    rot.vx = 0;
    rot.vy = compassArrowCurrentDirection;
    rot.vz = 0;
    resetMatrixTranslation(&m168);
    createRotationMatrix(&rot, &m168);
    MulMatrix2(&m200, &m168);
    m168.t[2] = 0x1000;
    CompMatrix(&m232, &m168, &m136);
    if (drawCompass) {
        for (i = 0x14; i < 0x15; i++) {
            drawCompassArrowSegment(pCurrentFieldRenderingContext->m80D4_uiOT, &fieldCompassVar2[i], &m136, g_frameOddOrEven);
        }
    }
    setIdentityMatrix(&m168);
    MulMatrix2(&m200, &m168);
    m168.t[2] = 0x1000;
    CompMatrix(&m232, &m168, &m136);
    MulMatrix0(&m232, &m168, &fieldSceneState.m204_worldScaleMatrix);
    SetRotMatrix(&m232);
    SetTransMatrix(&m232);
    setIdentityMatrix(&m168);
    MulMatrix2(&fieldSceneState.m110_cameraMatrix, &m168);
    m168.t[2] = 0x1000;
    CompMatrix(&m232, &m168, &m136);
    copyMatrix(&m232, &m136);
    rot.vx = 0x400;
    rot.vy = 0;
    rot.vz = 0;
    createRotationMatrix(&rot, &m104);
    if (drawCompass) {
        for (i = 0x10; i < 0x14; i++) {
            setIdentityMatrix(&m168);
            m168.t[0] = *compassCardinalPointsLocation[i - 0x10];
            m168.t[2] = *(compassCardinalPointsLocation[i - 0x10] + 1);
            CompMatrix(&m232, &m168, &m136);
            copyMatrixRotation(&m136, &m104);
            drawCompassLetters(pCurrentFieldRenderingContext->m80D4_uiOT, &fieldCompassVar2[i], &m136, g_frameOddOrEven);
        }
        for (i = 0; i < 0x10; i++) {
            drawCompassArrowSegment(pCurrentFieldRenderingContext->m80D4_uiOT, &fieldCompassVar2[i], &m232, g_frameOddOrEven);
        }
        for (i = 0x15; i < 0x19; i++) {
            drawCompassArrowSegment(pCurrentFieldRenderingContext->m80D4_uiOT, &fieldCompassVar2[i], &m232, g_frameOddOrEven);
        }
    }
    if (showCompass) {
        int compassDx = pcFieldCompassViewOffset(compassAnchor);
        /* All compass polygons share the same offset and HUD texture treatment. */
        for (i = 0; i < 0x19; i++) {
            pcWidePrim(&fieldCompassVar2[i].m20_poly[g_frameOddOrEven], compassDx, 0);
            pcTextureClass(&fieldCompassVar2[i].m20_poly[g_frameOddOrEven], PC_TEX_HUD);
        }
        addPrim(pCurrentFieldRenderingContext->m80D4_uiOT, &gDialogDrModes[g_frameOddOrEven][1]);
    }
    SetGeomOffset(0xA0, 0x70);
    SetGeomScreen(fieldSceneState.m178_sceneSCRZ);
    /* On the PS1 m232.t[1..2] and the first four halves of m200 are the stack
     * words under the next frame's wall-slide edge buffer (f_8008083C.c
     * pcSlideEdgeStack). */
    pcSlideEdgeStack[0] = m232.t[1];
    pcSlideEdgeStack[1] = m232.t[2];
    pcSlideEdgeStack[2] = (u16)m200.m[0][0] | ((u32)(u16)m200.m[0][1] << 16);
    pcSlideEdgeStack[3] = (u16)m200.m[0][2] | ((u32)(u16)m200.m[1][0] << 16);
}

s32 shoudlGroundOTBeEnabled(void) {
    s32 i;
    sFieldEntity* e;

    for (i = 0; i < totalObjects; i++) {
        e = &fieldSceneState.m290_actorArray[i];
        if (!(e->m58_flags & 0x40)) {
            if (e->m58_flags & 0x8000) {
                return 1;
            }
        }
    }
    return 0;
}

void updateFieldInputs(void) {
    padButtonForScripts = 0;
    padButtonForScriptsPad1 = 0;
    padButtonForDialogs = 0;
    padButtonForDialogs2 = 0;
    g_padButtonForField = 0;
    padButtonForField2 = 0;
    if (pcFieldOffTick()) {
        pcPadVSyncBufferKeep(); /* Enhanced (xg-hbc.19.3): a frame between peeks (the tick takes them) */
    }
    while (loadInputFromVSyncBuffer()) {
        padButtonForScripts |= newPadButtonForScripts & inputAllowedMask2;
        padButtonForScriptsPad1 |= newPadButtonForScripts2;
        padButtonForDialogs |= newPadButtonForDialogs & inputAllowedMask2;
        padButtonForDialogs2 |= newPadButtonForDialogs2;
        g_padButtonForField |= newPadButtonForField & inputAllowedMask2;
        padButtonForField2 |= newPadButtonForField2;
    }
    padButtonForScripts &= inputAllowedMask;
    padButtonForDialogs &= inputAllowedMask;
    g_padButtonForField &= inputAllowedMask;
    if (pcFieldOffTick()) {
        pcPadVSyncBufferPutBack();
    } else {
        resetInputs();
    }
    getMouseState(1, fieldMouseState);
    if (g_updateAllEntitiesSub2Var0 != 0) {
        padButtonForScripts = 0;
        padButtonForScriptsPad1 = 0;
        padButtonForDialogs = 0;
        padButtonForDialogs2 = 0;
        g_padButtonForField = 0;
        padButtonForField2 = 0;
    }
    {
        extern s32 pcFieldBattleJumpAllowed(void); /* port/src/game/field/battlejump.c */
        if (playMusicAuthorized == 0 && !pcFieldBattleJumpAllowed()) {
            padButtonForDialogs &= ~0x80;
        }
    }
    /* Enhanced (xg-hbc.19.3, the preview method): the tick reads every input
     * sample of its native frame itself (pcFieldSubAdvance), so nothing is
     * carried from the frames between to the script VM; the frame's presses
     * are kept here for the native frame's end (pcFieldNativeFrameDone). The
     * per-frame readers of padButtonForScripts (the talk/interaction check in
     * updateEntityEventCode3, run and menu input in fieldEntryPoint) see them
     * on their own frame. Captured after the field's input lock
     * (g_updateAllEntitiesSub2Var0, the transition's first frames) and the
     * music mask above (xg-hbc.14). */
    {
        /* every press of the native frame's vblanks, for its end (pcFieldNativeFrameDone) */
        u16 own[6];
        s32 k;
        own[0] = padButtonForScripts;
        own[1] = padButtonForScriptsPad1;
        own[2] = padButtonForDialogs;
        own[3] = padButtonForDialogs2;
        own[4] = g_padButtonForField;
        own[5] = padButtonForField2;
        for (k = 0; k < 6; k++) {
            if (!pcFieldOffTick()) pcFieldNativePad[k] = own[k]; /* the native frame's input, read by its tick */
        }
    }
}

void renderObjects(void) {
    s32 hiddenActor = pcFirstPersonActive() ? op9DVar1.mE8_playerControlledActor : -1;
    SVECTOR rot;
    VECTOR scale2;
    VECTOR scale1;
    MATRIX world;
    MATRIX proj;
    MATRIX rotm;
    s32 i;
    sFieldEntity* e;
    sFieldEntitySub0* sub;
    s32 force;
    u16 v;
    s32 stepX;
    s32 stepY;
    s32 stepZ;
    double view[3][4];
    s32 exact = 0;
    s32 direct;

    fieldPolyCount = 0;
    fieldPolyCount2 = 0;
    pcSceneryReset(); /* PC: the free camera's scenery fade (pc_camera.h) */
    if (op9DVar1.mA_isFogSetup != 0) {
        setFogNearColor(op9DVar1.mC_fogNearColor[0], op9DVar1.mC_fogNearColor[1], op9DVar1.mC_fogNearColor[2]);
        SetFarColor(op9DVar1.m10_fogFarColor[0], op9DVar1.m10_fogFarColor[1], op9DVar1.m10_fogFarColor[2]);
        SetFogNearFar(op9DVar1.m14_fogNear, op9DVar1.m16_fogFar, fieldSceneState.m178_sceneSCRZ);
    }
    scale1.vx = 0x800;
    scale1.vy = 0x800;
    scale1.vz = 0x800;
    scale2.vx = fieldSceneState.m244_worldScaleFactor;
    scale2.vy = fieldSceneState.m244_worldScaleFactor;
    scale2.vz = fieldSceneState.m244_worldScaleFactor;
    ScaleMatrix(&fieldSceneState.m204_worldScaleMatrix, &scale2);
    CompMatrix(&fieldSceneState.m1E4_projectionMatrix, &renderModelRotationMatrix, &world);
    if (pcFieldDrawPrecise && gtePrecisionEnabled()) {
        s32 drawn = g_updateAllEntitiesSub2Var0 != 0 ? 0 : 1;
        exact = pcFieldObjectView(view, &world, &pcDrawCam[drawn].eye, &pcDrawCam[drawn].at, &fieldSceneState.m20_cameraUp);
    }
    objectClippingMask = 0;
    /* Enhanced (xg-hbc.19.3): the scene objects' drift (OP 0x80-family steps) is a native
     * frame's step: at 60 Hz each frame takes its part (pcFieldSplit; it went twice as fast) */
    stepX = pcFieldSplit(op9DVar1.m2A_objectStepX);
    stepY = pcFieldSplit(op9DVar1.m2E_objectStepY);
    stepZ = pcFieldSplit(op9DVar1.m2C_objectStepZ);
    op9DVar1.m38_objectOffsetX += stepX;
    op9DVar1.m3C_objectOffsetY += stepY;
    op9DVar1.m40_objectOffsetZ += stepZ;
    for (i = 0; i < totalObjects; i++) {
        fieldSceneState.m290_actorArray[i].m2C_matrixBackup = fieldSceneState.m290_actorArray[i].mC_matrix;
        force = 0;
        direct = 0;
        if (fieldSceneState.m290_actorArray[i].m58_flags & 0x40) {
            continue;
        }
        e = &fieldSceneState.m290_actorArray[i];
        if (i < g_totalActors) {
            switch (e->m4C_scriptEntity->m12C_x0) {
            case 1:
                rot.vx = e->m4C_scriptEntity->m70_rotationForRendering;
                rot.vy = 0;
                rot.vz = 0;
                goto rotate;
            case 2:
                rot.vx = 0;
                rot.vy = e->m4C_scriptEntity->m70_rotationForRendering;
                rot.vz = 0;
                goto rotate;
            case 3:
                rot.vx = 0;
                rot.vy = 0;
                rot.vz = e->m4C_scriptEntity->m70_rotationForRendering;
            rotate:
                createRotationMatrix(&rot, &rotm);
                MulMatrix2(&fieldSceneState.m290_actorArray[i].mC_matrix, &rotm);
                rotm.t[0] = fieldSceneState.m290_actorArray[i].mC_matrix.t[0];
                rotm.t[1] = fieldSceneState.m290_actorArray[i].mC_matrix.t[1];
                rotm.t[2] = fieldSceneState.m290_actorArray[i].mC_matrix.t[2];
                CompMatrix(&fieldSceneState.m1E4_projectionMatrix, &rotm, &proj);
                break;
            default:
                v = e->m4C_scriptEntity->m128_attachedMechaBone;
                if (v != 0xFFFF) {
                    getMechaBoneMatrix(&fieldSceneState.m290_actorArray[i].m2C_matrixBackup, &fieldSceneState.m290_actorArray[i].m2C_matrixBackup,
                                  v >> 12, v & 0xFFF);
                    CompMatrix(&fieldSceneState.m1E4_projectionMatrix, &fieldSceneState.m290_actorArray[i].m2C_matrixBackup, &rotm);
                    CompMatrix(&rotm, &fieldSceneState.m290_actorArray[i].mC_matrix, &proj);
                    CompMatrix(&fieldSceneState.m290_actorArray[i].m2C_matrixBackup, &fieldSceneState.m290_actorArray[i].mC_matrix,
                               &fieldSceneState.m290_actorArray[i].m2C_matrixBackup);
                } else {
                    if (e->m4C_scriptEntity->m75_parentActorId == 0xFF) {
                        goto moved;
                    }
                    CompMatrix(&fieldSceneState.m1E4_projectionMatrix,
                               &fieldSceneState.m290_actorArray[fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m75_parentActorId].m2C_matrixBackup, &rotm);
                    CompMatrix(&rotm, &fieldSceneState.m290_actorArray[i].mC_matrix, &proj);
                    CompMatrix(&fieldSceneState.m290_actorArray[fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m75_parentActorId].m2C_matrixBackup,
                               &fieldSceneState.m290_actorArray[i].mC_matrix, &fieldSceneState.m290_actorArray[i].m2C_matrixBackup);
                }
                break;
            }
        } else {
            if ((op9DVar1.m4E_objectMoveFlags & 0x7F) == 0) {
                e->mC_matrix.t[0] += stepX;
                e->mC_matrix.t[1] += stepY;
                e->mC_matrix.t[2] += stepZ;
            }
        moved:
            if ((op9DVar1.m4E_objectMoveFlags & 0x7F) == 1) {
                e->mC_matrix.t[0] += stepX;
                e->mC_matrix.t[1] += stepY;
                e->mC_matrix.t[2] += stepZ;
            }
            if (op9DVar1.m4E_objectMoveFlags & 0x80) {
                force = 1;
            }
            gte_CompMatrix(&world, &e->mC_matrix, &proj);
            direct = exact && !(e->m58_flags & 3);
            if (fieldSceneState.m290_actorArray[i].m58_flags & 3) {
                if ((fieldSceneState.m290_actorArray[i].m58_flags & 3) == 1) {
                    MulMatrix0(&fieldSceneState.m204_worldScaleMatrix, &fieldSceneState.m290_actorArray[i].mC_matrix, &proj);
                } else {
                    copyMatrixRotation(&proj, &fieldSceneState.m290_actorArray[i].mC_matrix);
                    ScaleMatrix(&proj, &scale2);
                }
                MulMatrix2(&fieldSceneState.m130_projectionTempMatrix, &proj);
            }
        }
        sub = e->m0_model;
        if (sub->m12_renderMode == 1) {
            rotm = proj;
            ScaleMatrix(&rotm, &scale1);
            setupLightMatrix(&rotm);
            setAmbientColorFixed(fieldSceneState.m284_ambient[0], fieldSceneState.m284_ambient[1], fieldSceneState.m284_ambient[2]);
        }
        objectClippingMask = 0;
        if ((e->m58_flags & 0x20) || i == hiddenActor) {
            continue;
        }
        if ((e->m58_flags & 0x2000) && sub->m14_dynamicVertices != 0) {
            fieldModelDynamicVerticesUpdate_actorIndex = i;
            fieldModelDynamicVerticesUpdate_nodeIndex = 0;
            updateDynamicVertices(sub->m14_dynamicVertices);
        }
        if (direct) {
            double delta[3][4];
            pcFieldObjectDelta(delta, view, &e->mC_matrix, &proj);
            /* Enhanced: preserve 16.16 fractional actor position on moving 3D props. */
            if (i < g_totalActors && e->m4C_scriptEntity != NULL) {
                const sFieldScriptEntity* se = e->m4C_scriptEntity;
                double frac[3];
                s32 r, k;
                frac[0] = (double)se->m20_position.vx / 65536.0 - (double)(s16)e->mC_matrix.t[0];
                frac[1] = (double)se->m20_position.vy / 65536.0 - (double)(s16)e->mC_matrix.t[1];
                frac[2] = (double)se->m20_position.vz / 65536.0 - (double)(s16)e->mC_matrix.t[2];
                for (k = 0; k < 3; k++) {
                    if (frac[k] < -1.5 || frac[k] > 1.5) frac[k] = 0.0;
                }
                if (frac[0] != 0.0 || frac[1] != 0.0 || frac[2] != 0.0) {
                    for (r = 0; r < 3; r++) {
                        delta[r][3] += view[r][0] * frac[0] + view[r][1] * frac[1] + view[r][2] * frac[2];
                    }
                }
            }
            gtePrecisionObjectOffset(delta);
        } else if (i < g_totalActors && e->m4C_scriptEntity != NULL && gtePrecisionEnabled() &&
                   !(e->m58_flags & 3) &&
                   (e->m4C_scriptEntity->m12C_x0 <= 3 ||
                    (e->m4C_scriptEntity->m128_attachedMechaBone == 0xFFFF && e->m4C_scriptEntity->m75_parentActorId == 0xFF))) {
            const sFieldScriptEntity* se = e->m4C_scriptEntity;
            const MATRIX* baseM = (se->m12C_x0 >= 1 && se->m12C_x0 <= 3) ? &fieldSceneState.m1E4_projectionMatrix : &world;
            double frac[3];
            s32 r, k;
            frac[0] = (double)se->m20_position.vx / 65536.0 - (double)(s16)e->mC_matrix.t[0];
            frac[1] = (double)se->m20_position.vy / 65536.0 - (double)(s16)e->mC_matrix.t[1];
            frac[2] = (double)se->m20_position.vz / 65536.0 - (double)(s16)e->mC_matrix.t[2];
            for (k = 0; k < 3; k++) {
                if (frac[k] < -1.5 || frac[k] > 1.5) frac[k] = 0.0;
            }
            if (frac[0] != 0.0 || frac[1] != 0.0 || frac[2] != 0.0) {
                double propOff[3];
                double baseOff[3];
                int hadBase = gtePrecisionViewOffsetGet(baseOff);
                for (r = 0; r < 3; r++) {
                    propOff[r] = (hadBase ? baseOff[r] : 0.0) +
                                 ((double)baseM->m[r][0] * frac[0] +
                                  (double)baseM->m[r][1] * frac[1] +
                                  (double)baseM->m[r][2] * frac[2]) / 4096.0;
                }
                gtePrecisionViewOffset(propOff);
                direct = 2;
            }
        }
        gte_SetRotMatrix(&proj);
        gte_SetTransMatrix(&proj);
        if (isObjectOcluded(sub) == 0 || force == 1) {
            PC_ONLY(pcInterpolationObject(e, sub->m4_pModelBlock));
            gte_SetRotMatrix(&proj);
            gte_SetTransMatrix(&proj);
            if (!(e->m58_flags & 0x8000)) {
                pcSceneryScope = i >= g_totalActors; /* PC: the room's meshes, for the free camera's fade */
                submitModelForRendering(sub->m4_pModelBlock, sub->m8_primBuffers[g_frameOddOrEven], pCurrentFieldRenderingContext->mCC_OT, sub->m12_renderMode);
                pcSceneryScope = 0;
            } else {
                submitModelForRendering(sub->m4_pModelBlock, sub->m8_primBuffers[g_frameOddOrEven], pCurrentFieldRenderingContext->m40D0_secondaryOT, sub->m12_renderMode);
            }
            PC_ONLY(pcInterpolationObject(0, 0));
        }
        else if (pcWideCull != 0 || pcVerticalCull != 0) {
            /* Off the 4:3 screen: drawn into the wide picture only, if it
             * shows in its margins (port/src/game/field/wide.c). */
            pcInterpolationObject(e, sub->m4_pModelBlock);
            pcFieldWideObject(sub, &proj,
                              !(e->m58_flags & 0x8000) ? pCurrentFieldRenderingContext->mCC_OT
                                                       : pCurrentFieldRenderingContext->m40D0_secondaryOT);
            pcInterpolationObject(0, 0);
        }
        if (direct) gtePrecisionViewOffset(pcFieldDrawPrecise ? pcDrawOffset : NULL);
        if (pcWideCull != 0 && i >= g_totalActors) {
            /* PC: a room whose wall stops short of its floor gets the wall's
             * mirror image in the wide picture (port/src/game/field/wide.c). */
            pcFieldWideMirror(sub, &proj,
                              !(e->m58_flags & 0x8000) ? pCurrentFieldRenderingContext->mCC_OT
                                                       : pCurrentFieldRenderingContext->m40D0_secondaryOT,
                              pCurrentFieldRenderingContext->m40D0_secondaryOT, i - g_totalActors);
        }
    }
    if (pcFreeCameraActive()) {
        /* PC: fade the scenery between the free camera and the tracked actor (its feet and a
         * head height above them, projected as the sprites are) */
        sFieldEntity* a = &fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked];
        SVECTOR feet = {0, 0, 0, 0}, head = {0, -96, 0, 0};
        s32 sf, sh, pp, fl, df, dh;
        gte_CompMatrix(&fieldSceneState.m1E4_projectionMatrix, &a->mC_matrix, &proj);
        gte_SetRotMatrix(&proj);
        gte_SetTransMatrix(&proj);
        gte_RotTransPers(&feet, &sf, &pp, &fl, &df);
        gte_RotTransPers(&head, &sh, &pp, &fl, &dh);
        pcSceneryFade((s16)sf, sf >> 16, (s16)sh, sh >> 16, df >> gDepthDivider);
    }
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("MODEL     ");
    }
}

/* The actor each loaded Gear stands for this frame (renderFieldCharacterSprites
 * hands the Gears their places in that order), and the part of the actor's
 * scripted step the frame has not reached, in the root's whole units. */
void pcFieldGearShift(const sLoadedMechas* m, s32* shiftX, s32* shiftZ) {
    s32 j;
    *shiftX = *shiftZ = 0;
    for (j = 0; j < pcFieldMechaActors && j < 10; j++) {
        if (loadedMechas[j] == m) {
            s32 i = pcFieldMechaActor[j];
            VECTOR b;
            if (i >= 0 && i < g_totalActors && pcFieldScriptBack(i, &b)) {
                sFieldScriptEntity* se = fieldSceneState.m290_actorArray[i].m4C_scriptEntity;
                *shiftX = pcFieldWholeShift(se->m20_position.vx, b.vx);
                *shiftZ = pcFieldWholeShift(se->m20_position.vz, b.vz);
                if (i < PC_FIELD_SCRIPT_ACTORS) { /* the oracle's drawn position */
                    pcFieldPicShift[i][0] = *shiftX;
                    pcFieldPicShift[i][2] = *shiftZ;
                }
            }
            return;
        }
    }
}

void renderMechasInField(void) {
    if (disableMechaRendering == 0) {
        if (op9DVar1.mE0_numMechas != 0) {
            updateMechasPosForField();
            SetBackColor(op9DVar1.mD8_mechaBackColor[0], op9DVar1.mD8_mechaBackColor[1], op9DVar1.mD8_mechaBackColor[2]);
            /* Enhanced: the Gears' animation accumulator (mechaInitVar0 += 1 + flag, a step for
             * two) advances a native frame's step on the tick (flag 1) and nothing on the frames
             * between (flag -1): the native cadence, on the Original's frames (phase 3 had flag 0, a
             * step every other call, at 60 Hz in step with the ticks only by chance; xg-hbc.19.3). */
            pcGearPoseField(pcFieldSubFrames() > 1); /* Enhanced: drawn through their steps (xg-hbc.19.3, fm_801E34BC.c) */
            PC_ONLY(pcPhotoFieldGears());
            renderMechas(&fieldSceneState.m1E4_projectionMatrix, op9DVar1.m98_mechaFieldArgs2, pCurrentFieldRenderingContext->mCC_OT, g_frameOddOrEven,
                         pcFieldSubFrames() > 1 ? (pcFieldOffTick() ? -1 : 1) : 1);
            pcGearPoseField(0);
        }
        if (fieldDebugDisable == 0) {
            logFieldRenderingEvent("GEAR      ");
        }
    }
}

/* Enhanced (xg-hbc.19.3): the actors' sprite animation at 60 Hz. The native
 * frame steps each sprite's bytecode fieldDrawEnvsInitialized + 1 times (two:
 * OP_INIT_ENTITY_SCRIPT_sub0Sub9, for the actors renderChars picks); the
 * tick takes the first half (in its renderChars), the frame between the rest
 * at its start (pcFieldSubAdvance), before its preview: both are the game's
 * own steps at the native scales, the in-between frames the data has shown. */
extern s32 fieldDrawEnvsInitialized;
void pcFieldSpriteSteps(s32 second) {
    s32 i;
    s32 n = fieldDrawEnvsInitialized + 1;
    /* Enhanced (xg-wj8l): second half runs from fieldPerFrameReset/pcFieldSubAdvance
     * after updateAndRenderField turned pcGameplaySpritePrecise off; keep both
     * halves on identical arithmetic in 20/15 fps rooms. */
    s32 prevPrecise = pcGameplaySpritePrecise();
    pcGameplaySetSpritePrecise(pcFieldSubFrames() > 2);
    n = second ? n / 2 : n - n / 2;
    for (i = 0; i < g_totalActors; i++) {
        sFieldEntity* e = &fieldSceneState.m290_actorArray[i];
        SpriteActorCore* a = e->m4_pVramSpriteSheet;
        s32 run = 0;
        s32 k;
        if (!(e->m58_flags & 0x20) && (e->m58_flags & 0x40)) {
            run = (e->m4C_scriptEntity->m4_flags & 0x600) != 0x200 && !(e->m4C_scriptEntity->m4_flags & 0x1000) &&
                  !(e->m4C_scriptEntity->m0_fieldScriptFlags & 1);
        } else if (e->m4C_scriptEntity->m4_flags & 0x1000000) {
            run = 1;
        }
        if (!run || a == NULL) continue;
        for (k = 0; k < n; k++) {
            if (a->m9E_wait != 0) {
                if (--a->m9E_wait == 0) {
                    executeSpriteBytecode2(a);
                }
            }
        }
    }
    pcGameplaySetSpritePrecise(prevPrecise);
}

/* Enhanced (xg-hbc.19.3): the sprite tasks (effect sprites, save points;
 * update list 2) step on the ticks only, after the tick's draw list drew them
 * (list 1 before list 2, as natively): the tick shows the step before, the
 * frames between the tick's. A frame between draws them part of the way from
 * where the tick took each (prev) to where it left it (cur), k/N, so the tick
 * after shows cur as the Original's frame does, one native frame after its
 * step. Drawing only: the position is put back after list 1. A task the tick
 * started, ended or moved more than 0x80 units is drawn where it is. */
extern TaskHeader* spriteCallback2Var2; /* main/task.c: the update tasks */
void savePointCallback8(TaskHeader* task);        /* main/sprite_actor.c: a sprite task's update */
void savePointCallback8Counted(TaskHeader* task); /* ... counted */
void pcFieldPicAdd(int slot, int value);
#define PC_FIELD_TASKS 64
#define PC_FIELD_TASK_CUT (0x80 << 16)
static struct {
    TaskHeader* task;
    SpriteActorCore* actor;
    VECTOR prev, cur;
    s8 valid;
} pcFieldTasks[PC_FIELD_TASKS];
static s32 pcFieldTaskCount;
static s32 pcFieldTaskIsSprite(TaskHeader* t) {
    return (t->m8_updateCallback == savePointCallback8 || t->m8_updateCallback == savePointCallback8Counted) && t->m4_data != NULL;
}
static s32 pcFieldTaskListed(TaskHeader* task, SpriteActorCore* actor) {
    TaskHeader* t;
    for (t = spriteCallback2Var2; t != NULL; t = t->m18_pNext) {
        if (t == task) return t->m4_data == actor && pcFieldTaskIsSprite(t);
    }
    return 0;
}
static void pcFieldTasksBefore(void) {
    TaskHeader* t;
    pcFieldTaskCount = 0;
    if (pcFieldSubFrames() == 1) return;
    for (t = spriteCallback2Var2; t != NULL && pcFieldTaskCount < PC_FIELD_TASKS; t = t->m18_pNext) {
        if (pcFieldTaskIsSprite(t)) {
            SpriteActorCore* a = (SpriteActorCore*)t->m4_data;
            pcFieldTasks[pcFieldTaskCount].task = t;
            pcFieldTasks[pcFieldTaskCount].actor = a;
            pcFieldTasks[pcFieldTaskCount].prev.vx = a->m0_position.vx;
            pcFieldTasks[pcFieldTaskCount].prev.vy = a->m0_position.vy;
            pcFieldTasks[pcFieldTaskCount].prev.vz = a->m0_position.vz;
            pcFieldTasks[pcFieldTaskCount].valid = 0;
            pcFieldTaskCount++;
        }
    }
}
static void pcFieldTasksAfter(void) {
    s32 i;
    for (i = 0; i < pcFieldTaskCount; i++) {
        SpriteActorCore* a = pcFieldTasks[i].actor;
        s32 d[3];
        s32 c;
        pcFieldTasks[i].valid = 0;
        if (!pcFieldTaskListed(pcFieldTasks[i].task, a)) continue; /* ended (its memory may be gone) */
        pcFieldTasks[i].cur.vx = a->m0_position.vx;
        pcFieldTasks[i].cur.vy = a->m0_position.vy;
        pcFieldTasks[i].cur.vz = a->m0_position.vz;
        d[0] = pcFieldTasks[i].cur.vx - pcFieldTasks[i].prev.vx;
        d[1] = pcFieldTasks[i].cur.vy - pcFieldTasks[i].prev.vy;
        d[2] = pcFieldTasks[i].cur.vz - pcFieldTasks[i].prev.vz;
        for (c = 0; c < 3; c++) {
            if (d[c] > PC_FIELD_TASK_CUT || d[c] < -PC_FIELD_TASK_CUT) break;
        }
        pcFieldTasks[i].valid = c == 3 && (d[0] | d[1] | d[2]) != 0;
    }
}
/* Around list 1: on 1 the frame between's positions, on 0 the game's back. */
static void pcFieldTasksDraw(s32 on) {
    s32 n = pcFieldSubFrames();
    s32 k = pcFieldSubIndex();
    s32 i;
    if (n == 1 || !pcFieldOffTick() || k <= 0) return;
    for (i = 0; i < pcFieldTaskCount; i++) {
        SpriteActorCore* a = pcFieldTasks[i].actor;
        if (!pcFieldTasks[i].valid) continue;
        if (on) {
            if (!pcFieldTaskListed(pcFieldTasks[i].task, a) || a->m0_position.vx != pcFieldTasks[i].cur.vx ||
                a->m0_position.vy != pcFieldTasks[i].cur.vy || a->m0_position.vz != pcFieldTasks[i].cur.vz) {
                pcFieldTasks[i].valid = 0; /* moved or ended since the tick: drawn where it is */
                continue;
            }
            a->m0_position.vx = pcFieldLerp(pcFieldTasks[i].prev.vx, pcFieldTasks[i].cur.vx, k);
            a->m0_position.vy = pcFieldLerp(pcFieldTasks[i].prev.vy, pcFieldTasks[i].cur.vy, k);
            a->m0_position.vz = pcFieldLerp(pcFieldTasks[i].prev.vz, pcFieldTasks[i].cur.vz, k);
        } else {
            a->m0_position.vx = pcFieldTasks[i].cur.vx;
            a->m0_position.vy = pcFieldTasks[i].cur.vy;
            a->m0_position.vz = pcFieldTasks[i].cur.vz;
        }
    }
}
/* The oracle's record of the sprite tasks as list 1 draws them. */
static void pcFieldTasksPicture(void) {
    TaskHeader* t;
    if (!portFieldPictureEnabled()) return;
    for (t = spriteCallback2Var2; t != NULL; t = t->m18_pNext) {
        if (t->m8_updateCallback == savePointCallback8 && t->m4_data != NULL) {
            SpriteActorCore* a = (SpriteActorCore*)t->m4_data;
            pcFieldPicAdd(PC_FIELD_PIC_TASKS, a->m34_currentSpriteFrame);
            pcFieldPicAdd(PC_FIELD_PIC_TASKS, a->m0_position.vx >> 16);
            pcFieldPicAdd(PC_FIELD_PIC_TASKS, a->m0_position.vy >> 16);
            pcFieldPicAdd(PC_FIELD_PIC_TASKS, a->m0_position.vz >> 16);
        }
    }
}

static void renderChars(MATRIX* gameProjection, int hideLeader) {
    s32 i;

    if (renderCharsDisabled != 1) {
        clearShapeTransfertTableEntry(g_frameOddOrEven);
        setCharacterRenderingOT(pCurrentFieldRenderingContext->mCC_OT);
        setCurrentRenderingMatrix(&fieldSceneState.m1E4_projectionMatrix);
        uploadCharacterSprites();
        pcFieldTasksDraw(1); /* Enhanced (xg-hbc.19.3) */
        pcFieldTasksPicture();
        execSpritesCallbacksList1();
        pcFieldTasksDraw(0);
        if (!pcFieldOffTick()) {
            /* Enhanced (xg-hbc.19.3): the sprite tasks (effect sprites, save points: two animation
             * steps and a move a call) update once a native frame; every 60 Hz frame they ran at
             * twice the speed */
            pcFieldTasksBefore();
            execSpritesCallbacksList2();
            pcFieldTasksAfter();
        }
        pcFieldShiftBegin(1); /* Enhanced (xg-hbc.19.3) */
        drawFieldSprites(pCurrentFieldRenderingContext->mCC_OT, g_frameOddOrEven, gameProjection, hideLeader);
        pcFieldShiftEnd(1);
        if (pcFieldSubFrames() == 1) {
            for (i = 0; i < g_totalActors; i++) {
                if (!(fieldSceneState.m290_actorArray[i].m58_flags & 0x20) && (fieldSceneState.m290_actorArray[i].m58_flags & 0x40)) {
                    if ((fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m4_flags & 0x600) != 0x200 && !(fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m4_flags & 0x1000) &&
                        !(fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m0_fieldScriptFlags & 1)) {
                        OP_INIT_ENTITY_SCRIPT_sub0Sub9(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet);
                    }
                } else if (fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m4_flags & 0x1000000) {
                    OP_INIT_ENTITY_SCRIPT_sub0Sub9(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet);
                }
            }
        } else if (!pcFieldOffTick()) {
            pcFieldSpriteSteps(0); /* Enhanced: the tick takes the native frame's first animation step */
            pcFieldSecondDue = 1;
        }
        pcFieldShiftBegin(2); /* Enhanced (xg-hbc.19.3) */
        renderCharShadows(pCurrentFieldRenderingContext->mCC_OT, g_frameOddOrEven);
        pcFieldShiftEnd(2);
        if (fieldDebugDisable == 0) {
            logFieldRenderingEvent("CHAR      ");
        }
    }
}

void linkOT(OTag* dst, OTag* ot, s32 index) {
    AddPrims(dst, ot + index, ot);
}

void renderBackgroundPolyIfEnabled(void) {
    SVECTOR eye;
    SVECTOR at;

    if (OPX_80Params.m32_OPX_82Param4 != 0 && D_800ADB50 == 0) {
        eye.vx = (s16)(fieldSceneState.m0_cameraEye.vx >> 16);
        eye.vy = (s16)(fieldSceneState.m0_cameraEye.vy >> 16);
        eye.vz = (s16)(fieldSceneState.m0_cameraEye.vz >> 16);
        at.vx = (s16)(fieldSceneState.m10_cameraAt.vx >> 16);
        at.vy = (s16)(fieldSceneState.m10_cameraAt.vy >> 16);
        at.vz = (s16)(fieldSceneState.m10_cameraAt.vz >> 16);
        /* A background as big as the screen (the title's picture, the map
         * screens) is a picture, not a panorama: the wide picture does not
         * repeat it into its margins (src/main/background_render.c lays the
         * margin strips while pcWideView is set). */
        if (OPX_80Params.m0_OPX_80Params[2] <= 0x140 && OPX_80Params.m0_OPX_80Params[3] >= 0xE0 &&
            !pcWideCapturedScene(OPX_80Params.m0_OPX_80Params[0], OPX_80Params.m0_OPX_80Params[1],
                                 OPX_80Params.m0_OPX_80Params[2], OPX_80Params.m0_OPX_80Params[3])) {
            s32 view = pcWideView;

            pcWideView = 0;
            renderBackgroundPoly(backgroundPoly, &eye, &at, &fieldSceneState.m1E4_projectionMatrix,
                                 pCurrentFieldRenderingContext->m40D0_secondaryOT + op9DVar1.m50_linkOTIndex - 1,
                                 g_frameOddOrEven);
            pcWideView = view;
            return;
        }
        renderBackgroundPoly(backgroundPoly, &eye, &at, &fieldSceneState.m1E4_projectionMatrix,
                             pCurrentFieldRenderingContext->m40D0_secondaryOT + op9DVar1.m50_linkOTIndex - 1, g_frameOddOrEven);
    }
}

/* xg-hbc.11 phase 1: the time scales follow the frame cap (walk speed and
 * sprite animation per frame divided, sprite gravity by the square: the sprite
 * code's own dt scaling). Since xg-hbc.19.3 only the frames between scale:
 * they preview the next native frame a part a frame (pcFieldPreview*,
 * f_8008083C.c); the tick restores and runs the native frame whole. */
s32 pcFieldTimeScale(s32 base) {
    /* xg-hbc.19.3, the preview method: the tick runs the native frame at the native scales, a
     * frame between previews 1/N of the next one */
    return pcFieldSubFrames() > 1 && pcFieldOffTick() ? base * pcFieldSubFrames() : base;
}

s32 pcFieldFrameIndex;

s32 pcFieldStepDown(s32 step) {
    s32 n = pcFieldSubFrames();
    if (n == 1) return step;
    return step > 1 ? (step + n - 1) / n : step;
}

/* A facing turn at 60 Hz (xg-hbc.13): the native step (stepInterpolateDirection,
 * with its snap at the end) is computed on the tick frame and applied in two
 * halves, the second on the frame between, so the facing is the Original's at
 * every tick and halfway in between. Half steps taken every frame (the first
 * version) completed a turn up to a native frame early: the snap compared the
 * remaining angle with the half step, and the player stepped off a frame
 * before the Original did (a 3.6-unit lead for the rest of a walk, an NPC
 * reaction a frame early). The slot is the actor's index, or the compass. */
s32 pcFieldTurn(s32 slot, s32 cur, s32 target, s32 step) {
    s32 end;
    s32 delta;
    if (pcFieldSubFrames() == 1 || slot < 0 || slot >= PC_FIELD_TURN_SLOTS) {
        return stepInterpolateDirection(cur, target, step);
    }
    if (slot != PC_FIELD_TURN_COMPASS) {
        /* an actor (xg-hbc.19.3, the preview method): the tick turns it the native step from where
         * the tick before left it (restored), a frame between previews a part of the next one */
        return stepInterpolateDirection(cur, target, pcFieldOffTick() ? pcFieldStepDown(step) : step);
    }
    if (pcFieldOffTick()) {
        /* the compass: the rest of the tick's turn, a part each (xg-hbc.19.3) */
        delta = ((pcFieldTurnEnd[slot] - pcFieldTurnStart[slot] + 0x800) & 0xFFF) - 0x800;
        return (pcFieldTurnStart[slot] + pcFieldLerp(0, delta, pcFieldSubIndex() + 1)) & 0xFFF;
    }
    end = stepInterpolateDirection(cur, target, step);
    pcFieldTurnEnd[slot] = (s16)end;
    pcFieldTurnStart[slot] = (s16)cur;
    delta = ((end - cur + 0x800) & 0xFFF) - 0x800; /* the signed turn, wrapping */
    return (cur + pcFieldLerp(0, delta, 1)) & 0xFFF;
}

/* xg-hbc.19.3: what still steps at the native cadence inside the 60 Hz field
 * (faders, particles, the transition strips, scripted moves, the dialogue
 * windows' opening, the Gears' poses) is drawn through the native frame:
 * with N 60 Hz frames to a native frame (pcFieldSubFrames) and the frame's
 * place in it (pcFieldSubIndex: 0 the tick, which steps), a quantity the
 * tick took from prev to cur is drawn at prev + (cur - prev) * k / N on the
 * frame whose k is pcFieldSubIndex() + 1: the tick halfway (at N = 2), the
 * frame between where the step went, as the camera's halves
 * (pcFieldCamAxis). The game's values are never changed. */
s32 pcFieldSubFrames(void) {
    /* the native frame's vblanks (2 + dialogWindowFlag2, op D6), one 60 Hz frame each */
    s32 n = 2 + dialogWindowFlag2;
    if (pcGameplayFieldFrameVBlanks(2) != 1) return 1;
    if (n > 2 && !pcGameplayField60Slow()) return 1; /* the 20/15 fps rooms too (field60slow, on by default: a comparison switch) */
    return n < 2 ? 2 : n > 6 ? 6 : n;
}
static s32 pcFieldSub; /* the frame's place in its native frame (0: the tick) */
s32 pcFieldSubIndex(void) {
    if (pcFieldSubFrames() == 1 || pcFieldFrameIndex <= 0) return 0;
    return pcFieldSub;
}
/* fieldPerFrameReset (f_800775C0.c), after it advanced pcFieldFrameIndex: the
 * next frame's place. A schedule change (op D6, on a tick) counts from the
 * frame after: the native frame it ran in lasts the new schedule. */
static s32 pcFieldTicks; /* native frames begun (ticks), for what the frames between look up */
void pcFieldPreviewKeep(void);
void pcFieldPreviewRestore(void);
void pcFieldPreviewDrop(void); /* f_8008083C.c */
/* The frames' places follow the vblanks: a native frame lasts N vblanks from
 * its tick (or longer, when its work does: the PS1's frame then ends with the
 * work), and a frame starting N or more vblanks after the tick is the next
 * tick: a tick whose work runs into the next vblanks leaves fewer frames
 * between (none, past N), and the ticks keep the Original's vblanks. The
 * frames between are work the PS1 does not do: they take no stepped-clock
 * time (hwClockHold, held from here to the frame's wait, updateAndRenderField). */
static s32 pcFieldHeld;
void pcFieldClockRelease(void) {
    if (pcFieldHeld) {
        pcFieldHeld = 0;
        hwClockHold(0);
    }
}
/* Before the field leaves its frame loop after a tick (pcFieldPreviewSettle): the
 * native frame's other vblanks pass without frames between, so that what
 * follows (a field change, a battle, a menu) starts on the Original's vblank;
 * the next frame in the field is then a tick. */
void pcFieldNativeFrameEnd(void) {
    s32 n = pcFieldSubFrames();
    if (n == 1 || pcFieldFrameIndex <= 0) return;
    while (VSync(-1) < pcFieldTickVBlank + n) {
    }
}
/* The native frame's end (xg-hbc.19.3): what the game does after a frame (the
 * field loop's checks and transitions, updateMusicState) runs once a native
 * frame, after its last 60 Hz frame (pcFieldNativeFrameGoesOn false), at the
 * Original's vblank, as on its tick (pcFieldOffTick false in that scope), with
 * the presses of all its vblanks and the parity of native frames. */
/* The native frames' parity (g_frameOddOrEven as the Original's frames flip
 * it): the loop's post-frame work runs its battle/transition handover on
 * odd frames. At 60 Hz every frame flips g_frameOddOrEven (clearFieldOrderingTable),
 * the frames between too, so the native parity is the game's value with one
 * flip taken back per frame between so far. Derived, not mirrored: the flips
 * outside the loop (bootField's and the transitions' setupFieldRenderingContext,
 * swapFieldRenderContext) reach it through g_frameOddOrEven as natively.
 * (Mirroring missed bootField's: the parity ran inverted and the handover to
 * a battle came a native frame early, xg-hbc.19.6's f22-p24 and f326.) */
static s32 pcFieldBetweenCount; /* frames between since the field began */
s32 pcFieldNativeFrameGoesOn(void) {
    s32 n = pcFieldSubFrames();
    s32 on;
    if (n == 1 || pcFieldFrameIndex <= 0) return 0;
    /* From a tick's end to its frame between's start (this test, the loop's
     * top, fieldPerFrameReset) is PC-only work too: held, so that the native
     * frame's post-frame work keeps the Original's microsecond (3 us a native
     * frame before; xg-hbc.19.6) */
    if (!pcFieldHeld) {
        pcFieldHeld = 1;
        hwClockHold(1);
    }
    on = VSync(-1) < pcFieldTickVBlank + n;
    if (!on) pcFieldClockRelease();
    return on;
}
void pcFieldNativeEndScope(void) {
    if (pcFieldSubFrames() > 1) pcFieldNativeScope = 1;
}
void pcFieldNativeFrameDone(void) {
    if (pcFieldSubFrames() == 1) return;
    pcFieldPreviewRestore();
    padButtonForScripts = pcFieldNativePad[0];
    padButtonForScriptsPad1 = pcFieldNativePad[1];
    padButtonForDialogs = pcFieldNativePad[2];
    padButtonForDialogs2 = pcFieldNativePad[3];
    g_padButtonForField = pcFieldNativePad[4];
    padButtonForField2 = pcFieldNativePad[5];
    pcFieldNativeScope = 1;
}
s32 pcFieldNativeParity(void) {
    return pcFieldSubFrames() > 1 ? (g_frameOddOrEven ^ (pcFieldBetweenCount & 1)) : g_frameOddOrEven;
}
void pcFieldSubAdvance(void) {
    s32 n = pcFieldSubFrames();
    s32 now = VSync(-1); /* (held when a frame between follows: pcFieldNativeFrameGoesOn) */
    pcFieldClockRelease();
    pcFieldNativeScope = 0;
    if (pcFieldFrameIndex <= 1) {
        pcFieldPreviewDrop(); /* a new field */
        pcFieldSecondDue = 0;
        pcFieldBetweenCount = 0;
    }
    if (n == 1 || pcFieldFrameIndex <= 1 || now - pcFieldTickVBlank >= n || now - pcFieldTickVBlank <= 0) {
        pcFieldSub = 0;
    } else {
        pcFieldSub = now - pcFieldTickVBlank;
    }
    if (pcFieldSub == 0) {
        pcFieldTicks++;
        pcFieldTickVBlank = now;
        if (pcFieldSecondDue) {
            /* the native frame before had no frame between: its second step now */
            pcFieldSecondDue = 0;
            pcFieldSpriteSteps(1);
        }
        pcFieldPreviewRestore(); /* the native frame starts where the tick before left it */
    } else {
        if (pcFieldSecondDue) {
            pcFieldSecondDue = 0;
            pcFieldSpriteSteps(1); /* the native frame's second animation step */
        }
        pcFieldPreviewKeep(); /* (once a native frame) before the preview moves anything */
        pcFieldBetweenCount++;
        pcFieldHeld = 1;
        hwClockHold(1);
    }
}
s32 pcFieldTickCount(void) {
    return pcFieldTicks;
}
s32 pcFieldLerp(s32 prev, s32 cur, s32 k) {
    s32 n = pcFieldSubFrames();
    if (k >= n) return cur;
    return prev + (s32)(((long long)(cur - prev) * k) / n);
}
/* A per-frame step d of the native frame, cut for this 60 Hz frame: the N
 * frames of a native frame add d*(k+1)/N - d*k/N each, d in all (exact at
 * the tick). For what the field adds every frame however it runs (the scene
 * objects' drift, the wave's phase, the texture scrolls). */
s32 pcFieldSplit(s32 d) {
    s32 n = pcFieldSubFrames();
    s32 k = pcFieldSubIndex();
    if (n == 1) return d;
    return (s32)(((long long)d * (k + 1)) / n - ((long long)d * k) / n);
}
/* The drawn value of a quantity the tick stepped from prev to cur. */
s32 pcFieldDrawn(s32 prev, s32 cur) {
    return pcFieldLerp(prev, cur, pcFieldSubIndex() + 1);
}

/* Scripted moves (xg-hbc.19.3). The scripts' own moves (OP_10/11 walk a
 * straight line a step per script tick, OP_57 jumps, the set-position ops)
 * change an actor's position inside the script VM, which at 60 Hz runs on
 * the ticks: what the VM moved an actor this tick (pcFieldScriptStep, from
 * the positions before and after it) is drawn through the native frame
 * like the rest, the game's positions untouched: around the drawing that
 * reads them (renderObjects, the sprites, the shadows) the actor is put
 * back by the part of the step the frame has not reached and then restored.
 * A step past PC_FIELD_SCRIPT_JUMP units is a cut, drawn where it lands.
 * Gears (their bones follow the position in the drawing) are drawn by their
 * pose (pcGearPose*). */
#define PC_FIELD_SCRIPT_JUMP (0x80 << 16)
static VECTOR pcFieldScriptBefore[PC_FIELD_SCRIPT_ACTORS];
VECTOR pcFieldScriptStep[PC_FIELD_SCRIPT_ACTORS];
static s32 pcFieldScriptActors;
void pcFieldScriptMoveBefore(void) {
    s32 i;
    pcFieldScriptActors = g_totalActors < PC_FIELD_SCRIPT_ACTORS ? g_totalActors : PC_FIELD_SCRIPT_ACTORS;
    for (i = 0; i < pcFieldScriptActors; i++) {
        pcFieldScriptBefore[i] = fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m20_position;
    }
}
void pcFieldScriptMoveAfter(void) {
    s32 i;

    s32 n = g_totalActors < pcFieldScriptActors ? g_totalActors : pcFieldScriptActors;
    for (i = 0; i < PC_FIELD_SCRIPT_ACTORS; i++) {
        VECTOR* d = &pcFieldScriptStep[i];
        d->vx = d->vy = d->vz = 0;
        if (i < n && pcFieldSubFrames() > 1) {
            VECTOR* p = &fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m20_position;
            d->vx = p->vx - pcFieldScriptBefore[i].vx;
            d->vy = p->vy - pcFieldScriptBefore[i].vy;
            d->vz = p->vz - pcFieldScriptBefore[i].vz;
            if (d->vx > PC_FIELD_SCRIPT_JUMP || d->vx < -PC_FIELD_SCRIPT_JUMP || d->vy > PC_FIELD_SCRIPT_JUMP ||
                d->vy < -PC_FIELD_SCRIPT_JUMP || d->vz > PC_FIELD_SCRIPT_JUMP || d->vz < -PC_FIELD_SCRIPT_JUMP) {
                d->vx = d->vy = d->vz = 0;
            }
        }
    }
}
/* The part of actor i's scripted step this frame's picture has not reached (16.16), 0 if none. */
s32 pcFieldScriptBack(s32 i, VECTOR* back) {
    s32 n = pcFieldSubFrames();
    s32 left = n - 1 - pcFieldSubIndex();
    VECTOR* d;
    if (n == 1 || left <= 0 || i < 0 || i >= PC_FIELD_SCRIPT_ACTORS) return 0;
    d = &pcFieldScriptStep[i];
    if ((d->vx | d->vy | d->vz) == 0) return 0;
    back->vx = (s32)(((long long)d->vx * left) / n);
    back->vy = (s32)(((long long)d->vy * left) / n);
    back->vz = (s32)(((long long)d->vz * left) / n);
    return 1;
}
/* Around the drawing: which = 0 the models' matrices (renderObjects), 1 the
 * sprites' positions (renderFieldCharacterSprites draws them from the sprite;
 * its off-screen test and depth keep the game's matrix), 2 the shadows'
 * matrices. */
static struct {
    s16 on;
    s32 t[3];
    FP_VEC3 sprite;
} pcFieldShiftKept[PC_FIELD_SCRIPT_ACTORS];
static s32 pcFieldShifting;
/* The whole-unit change of an actor's matrix (its position's integer part) when the position goes back by b. */
static s32 pcFieldWholeShift(s32 pos, s32 b) {
    return ((pos - b) >> 16) - (pos >> 16);
}
static void pcFieldShiftBegin(s32 which) {
    s32 i;
    s32 n;
    pcFieldShifting = 0;
    if (which != 1 && pcFieldSubFrames() == 1) return;
    n = g_totalActors < PC_FIELD_SCRIPT_ACTORS ? g_totalActors : PC_FIELD_SCRIPT_ACTORS;
    for (i = 0; i < n; i++) {
        sFieldEntity* e = &fieldSceneState.m290_actorArray[i];
        sFieldScriptEntity* se = e->m4C_scriptEntity;
        VECTOR b = {0};
        pcFieldShiftKept[i].on = 0;
        if (se == NULL || (se->m4_flags & 0x2000)) continue;
        pcFieldScriptBack(i, &b);
        if (which == 1 && (e->m58_flags & 0x60) == 0x40 && (se->m0_fieldScriptFlags & 0x1000000)) {
            /* Follow the full trail only while drawing, then put the sprite
             * back before its bytecode runs. Culling still uses the game matrix. */
            VECTOR draw = pcFieldFollowerDraw(i, se);
            b.vx -= draw.vx - se->m20_position.vx;
            b.vy -= draw.vy - se->m20_position.vy;
            b.vz -= draw.vz - se->m20_position.vz;
        }
        if ((b.vx | b.vy | b.vz) == 0) continue;
        pcFieldShiftKept[i].on = 1;
        pcFieldShifting = 1;
        pcFieldPicShift[i][0] = pcFieldWholeShift(se->m20_position.vx, b.vx); /* the oracle's drawn position */
        pcFieldPicShift[i][1] = pcFieldWholeShift(se->m20_position.vy, b.vy);
        pcFieldPicShift[i][2] = pcFieldWholeShift(se->m20_position.vz, b.vz);
        pcFieldShiftKept[i].t[0] = e->mC_matrix.t[0];
        pcFieldShiftKept[i].t[1] = e->mC_matrix.t[1];
        pcFieldShiftKept[i].t[2] = e->mC_matrix.t[2];
        if (which == 1) {
            if (e->m4_pVramSpriteSheet != NULL) {
                pcFieldShiftKept[i].sprite = e->m4_pVramSpriteSheet->m0_position;
                e->m4_pVramSpriteSheet->m0_position.vx -= b.vx;
                e->m4_pVramSpriteSheet->m0_position.vy -= b.vy;
                e->m4_pVramSpriteSheet->m0_position.vz -= b.vz;
            }
        } else {
            e->mC_matrix.t[0] += pcFieldWholeShift(se->m20_position.vx, b.vx);
            e->mC_matrix.t[1] += pcFieldWholeShift(se->m20_position.vy, b.vy);
            e->mC_matrix.t[2] += pcFieldWholeShift(se->m20_position.vz, b.vz);
        }
    }
}
static void pcFieldShiftEnd(s32 which) {
    s32 i;
    s32 n;
    if (!pcFieldShifting) return;
    pcFieldShifting = 0;
    n = g_totalActors < PC_FIELD_SCRIPT_ACTORS ? g_totalActors : PC_FIELD_SCRIPT_ACTORS;
    for (i = 0; i < n; i++) {
        sFieldEntity* e = &fieldSceneState.m290_actorArray[i];
        if (!pcFieldShiftKept[i].on) continue;
        pcFieldShiftKept[i].on = 0;
        if (which == 1) {
            if (e->m4_pVramSpriteSheet != NULL) e->m4_pVramSpriteSheet->m0_position = pcFieldShiftKept[i].sprite;
            continue;
        }
        if (e->m2C_matrixBackup.t[0] == e->mC_matrix.t[0] && e->m2C_matrixBackup.t[1] == e->mC_matrix.t[1] &&
            e->m2C_matrixBackup.t[2] == e->mC_matrix.t[2]) {
            /* the backup the frame took of the matrix (the scripts and particles read it): the game's */
            e->m2C_matrixBackup.t[0] = pcFieldShiftKept[i].t[0];
            e->m2C_matrixBackup.t[1] = pcFieldShiftKept[i].t[1];
            e->m2C_matrixBackup.t[2] = pcFieldShiftKept[i].t[2];
        }
        e->mC_matrix.t[0] = pcFieldShiftKept[i].t[0];
        e->mC_matrix.t[1] = pcFieldShiftKept[i].t[1];
        e->mC_matrix.t[2] = pcFieldShiftKept[i].t[2];
    }
}

s32 pcFieldOffTick(void) {
    /* pcFieldFrameIndex counts from 1 at the field's first frame (advanced by
     * fieldPerFrameReset, before the frame's input update): the first frame of
     * each pair (odd index) is the tick, the second is skipped. Before the first
     * frame (index 0: the load's collision check places the actors) everything
     * runs as a tick. */
    return pcFieldSubFrames() > 1 && pcFieldFrameIndex != 0 && pcFieldSub != 0 && !pcFieldNativeScope;
}

/* ---- Enhanced oracle (xg-hbc.19.3): what each field frame's picture shows ----
 * XG_SWEEP_PICTURE=1 with XG_SWEEP_LOG: one FP line a frame, written once the
 * frame is drawn (port/src/game/field/sweep.c). The drawing code adds what it
 * draws into pcFieldPic (pcFieldPicAdd: particles, faders, dialogue windows,
 * distortion, Gears), in world terms where it can (the camera moves every
 * frame anyway), so work/field60b/cadence.py can tell which quantities still
 * step every other frame. Host-side only; the game never reads it. */
/* Give these explicit initializers so the MinGW module link keeps their alignment for
 * the vectorized copies in pcFieldPicHold. */
u32 pcFieldPic[PC_FIELD_PIC_COUNT] = {0};
s32 pcFieldPicCount[PC_FIELD_PIC_COUNT] = {0};
/* Enhanced (xg-hbc.19.4): a picture between two vblanks outside the field
 * loop (f_800A55B8.c) leaves the frame's picture record as it was. */
void pcFieldPicHold(s32 on) {
    static u32 keptPic[PC_FIELD_PIC_COUNT];
    static s32 keptCount[PC_FIELD_PIC_COUNT];
    s32 i;

    for (i = 0; i < PC_FIELD_PIC_COUNT; i++) {
        if (on) {
            keptPic[i] = pcFieldPic[i];
            keptCount[i] = pcFieldPicCount[i];
        } else {
            pcFieldPic[i] = keptPic[i];
            pcFieldPicCount[i] = keptCount[i];
        }
    }
}

void pcFieldPicAdd(int slot, int value) {
    pcFieldPic[slot] = pcFieldPic[slot] * 31u + (u32)value;
    pcFieldPicCount[slot]++;
}
/* Particles: how many of those drawn moved since they were last drawn (a frame
 * that draws particles and moves none holds their picture). */
static struct { const void* p; s32 x, y, z; u32 frame; } pcFieldPicParts[2048];
void pcFieldPicParticle(const void* p, s32 x, s32 y, s32 z) {
    u32 k;
    u32 i;
    if (!portFieldPictureEnabled()) return;
    k = (u32)(((uptr)p >> 4) * 2654435761u) & 2047;
    for (i = 0; i < 2048; i++, k = (k + 1) & 2047) {
        if (pcFieldPicParts[k].p == p || pcFieldPicParts[k].p == NULL || pcFieldPicParts[k].frame + 4 < (u32)pcFieldFrameIndex) break;
    }
    if (pcFieldPicParts[k].p == p && pcFieldPicParts[k].frame + 1 == (u32)pcFieldFrameIndex &&
        (pcFieldPicParts[k].x != x || pcFieldPicParts[k].y != y || pcFieldPicParts[k].z != z)) {
        pcFieldPic[PC_FIELD_PIC_PARTICLES]++; /* moved since the frame before */
    }
    pcFieldPicCount[PC_FIELD_PIC_PARTICLES]++;
    pcFieldPicParts[k].p = p;
    pcFieldPicParts[k].x = x;
    pcFieldPicParts[k].y = y;
    pcFieldPicParts[k].z = z;
    pcFieldPicParts[k].frame = (u32)pcFieldFrameIndex;
}
static void pcFieldPictureLog(void) {
    static s32 v[32 + 64 * 5];
    s32 n = 0;
    s32 i;
    s32 count;
    u32 h;
    MATRIX* p = &fieldSceneState.m1E4_projectionMatrix;

    if (!portFieldPictureEnabled()) {
        return;
    }
    /* the sprite tasks: pcFieldTasksPicture, as list 1 draws them */
    v[n++] = pcFieldFrameIndex;
    v[n++] = pcFieldOffTick();
    v[n++] = dialogWindowFlag2;
    v[n++] = p->t[0];
    v[n++] = p->t[1];
    v[n++] = p->t[2];
    v[n++] = p->m[0][0];
    v[n++] = p->m[0][2];
    v[n++] = p->m[1][1];
    v[n++] = p->m[2][0];
    v[n++] = compassArrowCurrentDirection;
    for (i = 0; i < PC_FIELD_PIC_COUNT; i++) {
        v[n++] = (s32)pcFieldPic[i];
        v[n++] = pcFieldPicCount[i];
        pcFieldPic[i] = 0;
        pcFieldPicCount[i] = 0;
    }
    v[n++] = fieldSceneState.m17E_sceneScale;
    v[n++] = fieldSceneState.m17C_sceneDIP;
    v[n++] = fieldSceneState.m178_sceneSCRZ;
    h = 0;
    for (i = g_totalActors; i < totalObjects; i++) {
        h = h * 31u + (u32)fieldSceneState.m290_actorArray[i].mC_matrix.t[0];
        h = h * 31u + (u32)fieldSceneState.m290_actorArray[i].mC_matrix.t[1];
        h = h * 31u + (u32)fieldSceneState.m290_actorArray[i].mC_matrix.t[2];
    }
    v[n++] = (s32)h;
    count = g_totalActors < 64 ? g_totalActors : 64;
    v[n++] = count;
    for (i = 0; i < count; i++) {
        sFieldEntity* e = &fieldSceneState.m290_actorArray[i];
        SpriteActorCore* s = e->m4_pVramSpriteSheet;
        v[n++] = e->m2C_matrixBackup.t[0] + pcFieldPicShift[i][0]; /* as drawn this frame (renderObjects / renderFieldCharacterSprites) */
        v[n++] = e->m2C_matrixBackup.t[1] + pcFieldPicShift[i][1];
        v[n++] = e->m2C_matrixBackup.t[2] + pcFieldPicShift[i][2];
        pcFieldPicShift[i][0] = pcFieldPicShift[i][1] = pcFieldPicShift[i][2] = 0;
        v[n++] = s != NULL ? s->m34_currentSpriteFrame : -1;
        v[n++] = e->m4C_scriptEntity != NULL ? e->m4C_scriptEntity->m108_rotation3 : 0;
    }
    portFieldSweepPicture(v, n);
}

/* Enhanced (xg-rgcf.5, docs/PORT_HD2D.md): tell the port which tables the scene is in,
 * so the display copy can keep each pixel's view depth and blur by it before
 * the UI table is drawn (include/pc_scene.h). The chain DrawOTag walks is
 * uiOT[7], the ground table, the scene table, then uiOT[6] down to 0: the
 * dialogue windows, the compass and the faders. A slot is view depth / 16
 * (OTZ >> gDepthDivider). The focus is the camera's look-at point: the
 * tracked actor in play, the script's target in a scripted shot. A
 * background as big as the screen is a picture, kept sharp (the same test
 * as renderBackgroundPolyIfEnabled). The 1x picture is not involved.
 * looking: the frame was drawn from eye level (first-person look), where the
 * look-at point is the game camera's: it is registered with the eye-level view
 * (saved before the game's matrices are put back) and a focus the port takes
 * from the picture's depth at its centre. */
static MATRIX pcEyeProjection; /* the view a first-person (or precise, xg-ugy.9) picture was drawn with */

/* Enhanced (xg-rgcf.5.18): while a dialogue window is open, the view depth of
 * the actor it belongs to (the one on top when several are open), a little
 * above its feet, where the game points the window; 0 when none is open, its
 * actor is not drawn as a sprite, or it is behind the camera. */
static s32 pcDialogSpeakerDepth(MATRIX* m) {
    extern DialogWindow gDialogWindows[4];
    extern s32 g_totalActors;
    s32 i, pick = -1, actor, x, y, z, depth;
    for (i = 0; i < 4; i++) {
        if (gDialogWindows[i].m40E_state != 0 || gDialogWindows[i].m418_actorId >= g_totalActors) continue;
        if (pick < 0 || gDialogWindows[i].m412_onTop != 0) pick = i;
    }
    if (pick < 0) return 0;
    actor = gDialogWindows[pick].m418_actorId;
    if (fieldSceneState.m290_actorArray[actor].m4_pVramSpriteSheet == NULL) return 0;
    x = fieldSceneState.m290_actorArray[actor].mC_matrix.t[0];
    y = fieldSceneState.m290_actorArray[actor].mC_matrix.t[1] - 0x40;
    z = fieldSceneState.m290_actorArray[actor].mC_matrix.t[2];
    depth = ((m->m[2][0] * x + m->m[2][1] * y + m->m[2][2] * z) >> 12) + m->t[2];
    return depth > 0 ? depth : 0;
}

static void pcFieldSceneDepth(int looking, const VECTOR* photoAt) {
    extern s32 playerCanRun;
    extern u8 menuReturnState0;
    MATRIX* m = looking == PHOTO_VIEW ? &pcEyeProjection : &fieldSceneState.m1E4_projectionMatrix;
    const VECTOR* at = looking == PHOTO_VIEW ? photoAt : &fieldSceneState.m10_cameraAt;
    s32 x = at->vx >> 16;
    s32 y = at->vy >> 16;
    s32 z = at->vz >> 16;
    /* Only an eye-level look measures the centre over several frames.
     * A moved photo has just one, with its own target and projection. */
    s32 focus = looking == FIRST_PERSON_VIEW ? PC_SCENE_FOCUS_CENTRE
        : ((m->m[2][0] * x + m->m[2][1] * y + m->m[2][2] * z) >> 12) + m->t[2];
    s32 picture = -1;

    if (pcPhotoFieldPainted()) {
        /* After a lost fight that picture is the fight's last one, copied off the screen with the
         * effects on it: they are not laid on it again (it came out darker, with sunbeams over it). */
        if (menuReturnState0 == 1 && (fieldMapNumber & 0xFFF) == 0x1EA) return;
        picture = op9DVar1.m50_linkOTIndex - 1;
    }
    /* The scenery's rotation and projection, for the scene lighting (xg-rgcf.5.1):
     * the frame's centre and distance are the ones the field sets for its
     * scene (SetGeomOffset(0xA0, 0x70), SetGeomScreen(sceneSCRZ)). */
    pcSceneSpeaker(looking == FIRST_PERSON_VIEW ? 0 : pcDialogSpeakerDepth(m));
    /* A scripted shot (xg-htn.35.165): the script tick gave the player no control
     * (OP_UPDATE_CHARACTER sets playerCanRun each tick it does). */
    pcSceneScripted(looking != FIRST_PERSON_VIEW && playerCanRun == 0);
    if (looking || pcFieldDrawPrecise) m = &pcEyeProjection; /* the picture's own view, not the game's restored one */
    pcSceneView(m->m, m->t, fieldSceneState.m178_sceneSCRZ, 0xA0, 0x70, fieldMapNumber & 0xFFF);
    pcSceneDepth(pCurrentFieldRenderingContext->mCC_OT, 0x1000,
                 fieldUseGroundOT != 0 ? pCurrentFieldRenderingContext->m40D0_secondaryOT : 0, 0x1000,
                 4 << gDepthDivider, &pCurrentFieldRenderingContext->m80D4_uiOT[6], focus, picture);
}

void updateAndRenderField(void) {
    MATRIX gameCamera, gameProjection;
    VECTOR photoAt;
    int looking;
    RECT rect;
    s32 start;
    s32 now;
    s32 t;

    if (!pcFieldOffTick() && !pcFieldHeld)
        pcPhotoPoint(PC_PHOTO_ROOM);
    portFieldSweepFrame(); /* XG_SWEEP_LOG (port/src/game/field/sweep.c) */
    pcGameplaySetSpritePrecise(pcFieldSubFrames() > 2); /* Enhanced: the 20/15 fps rooms' sprite steps (main/sprite_actor.c) */
    pcInterpolationFrameBegin(fieldMapNumber & 0xFFF, pCurrentFieldRenderingContext->m0_drawEnv.clip.x,
                              pCurrentFieldRenderingContext->m0_drawEnv.clip.y,
                              pCurrentFieldRenderingContext->m0_drawEnv.clip.w,
                              pCurrentFieldRenderingContext->m0_drawEnv.clip.h);
    fieldProfileTimestamp = VSync(1);
    start = VSync(-1);
    PC_ONLY(gtePrecisionBeginDraw());
    looking = updateFieldEntitiesForView(&gameCamera, &gameProjection, &photoAt);
    if (!pcFieldOffTick()) {
        /* Enhanced (xg-hbc.19.3): the actors' attached sounds (start, stop, volume and pan by
         * distance: updateCameraAt) once a native frame, from its state, not from a preview */
        updateCamera();
    }
    if (pcFieldDrawPrecise) pcFieldDrawInstall(&gameCamera, &gameProjection); /* Enhanced (xg-ugy.9): drawn from here */
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("SEFFECT   ");
    }
    updateScreenEffectSlots(pCurrentFieldRenderingContext->m80D4_uiOT, g_frameOddOrEven);
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("MESSAGE   ");
    }
    if (!pcPhotoDrawing())
        renderCompass();
    gtePrecisionViewOffset(pcFieldDrawPrecise ? pcDrawOffset : NULL); /* Enhanced (xg-ugy.9): the world drawn from the camera */
    if (pcFieldDrawPrecise && (fieldSceneState.m158_op99Var7 & 0x10) &&
        (fieldSceneState.m194_OP_B6Var2 >> 16) == fieldSceneState.m178_sceneSCRZ) {
        gtePrecisionScreen((double)fieldSceneState.m194_OP_B6Var2 / 65536.0);
    } else {
        gtePrecisionScreen(0.0);
    }
    STACK_SWITCH(PSX_SCRATCH(0x1F8003FC));
    pcFieldShiftBegin(0); /* Enhanced: scripted moves drawn through the tick (xg-hbc.19.3) */
    renderObjects();
    pcFieldShiftEnd(0);
    pcPhotoFieldHide();
    pcPhotoFieldPose();
    renderChars(looking || pcFieldDrawPrecise ? &gameProjection : NULL, looking == FIRST_PERSON_VIEW);
    updateParticles();
    if (fieldDebugDisable == 0) {
        renderFieldDebugLines();
    }
    updateAndRenderScreenDistortion();
    STACK_RESTORE();
    renderDebugCameraDigits();
    renderBackgroundPolyIfEnabled();
    renderMechasInField();
    PC_ONLY(pcPhotoFieldShown());
    drawWideImageSprites();
    gtePrecisionViewOffset(NULL);
    gtePrecisionScreen(0.0);
    if (fieldDebugDisable == 0) {
        renderFieldDebugText();
        logFieldRenderingEvent("FntPrint  ");
    }
    fieldCpuTime = VSync(1);
    DrawSync(0);
    if (!pcFieldOffTick()) stepDialogWindows(); /* Enhanced: the dialog counters at the native cadence */
    pcGameplaySetDialogStepSkip(pcFieldOffTick()); /* ... and the text printer (main/dialog.c) */
    if (!pcPhotoDrawing())
        addDialogWindowsToOT(pCurrentFieldRenderingContext->m80D4_uiOT, g_frameOddOrEven);
    pcGameplaySetDialogStepSkip(0);
    pcFieldPictureLog(); /* Enhanced oracle: the picture's values (XG_SWEEP_PICTURE) */
    if (looking || pcFieldDrawPrecise) {
        /* The next script tick projects actors to place dialogue. Leave the game's
         * view in all three matrices after the eye-level (or precise, xg-ugy.9) picture
         * is submitted. */
        pcEyeProjection = fieldSceneState.m1E4_projectionMatrix; /* Enhanced: for the scene effects (pcFieldSceneDepth) */
        fieldSceneState.m110_cameraMatrix = gameCamera;
        fieldSceneState.m1E4_projectionMatrix = gameProjection;
        if (renderCharsDisabled != 1) setCurrentRenderingMatrix(&gameProjection);
    }
    if (pcFieldHeld) {
        /* Enhanced: a frame between's work takes no stepped-clock time
         * (pcFieldSubAdvance), its DrawOTag below included (released after the
         * frame cap). Its vblank it reaches as the Original's frame reached
         * its second: polling VSync(-1) (the frame cap's loop), each poll a
         * safe point, so the frame ends on the Original's microsecond, not a
         * VSync(0) wait's resume later; the native frame's post-frame work
         * (the loop's checks, updateMusicState: the music stream's sectors to
         * the SPU, its restart against the sequencer's ticks) then keeps the
         * Original's timing (field 26 p35's audio, xg-hbc.19.6). */
        s32 target = pcFieldTickVBlank + pcFieldSubIndex() + 1;
        hwClockHold(0);
        while (VSync(-1) < target) {
        }
        pcVSyncFlipMark(); /* the next tick's flip waits for its own vblank (xg-xqha) */
        hwClockHold(1);
    } else {
        pcFieldVSync();
    }
    updateDelayedFrees();
    /* Present the completed front buffer before clearing the back buffer.
     * Enhanced GPU work can carry the next library safe point past a
     * vblank; clearing first would expose the empty buffer being reused. */
    PutDispEnv(&pCurrentFieldRenderingContext->mB8_displayEnv);
    if (g_updateAllEntitiesSub2Var0 == 0) {
        ClearImage(&pCurrentFieldRenderingContext->m5C_backgroundRect.clip, op9DVar1.m18_backgroundClearColor[0], op9DVar1.m18_backgroundClearColor[1], op9DVar1.m18_backgroundClearColor[2]);
    } else if (fieldTransitionMode == 3) {
        rect.x = 0x2C0;
        rect.y = 0x100;
        rect.w = 0x140;
        rect.h = 0xE0;
        MoveImage(&rect, 0, g_frameOddOrEven << 8);
    } else {
        ClearImage(&pCurrentFieldRenderingContext->m5C_backgroundRect.clip, 0, 0, 0);
    }
    PutDrawEnv(&pCurrentFieldRenderingContext->m0_drawEnv);
    if (fieldDebugDisable == 0) {
        fieldProfileTimestamp = VSync(1);
    }
    shapeTransfert();
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("ShapeTrans");
    }
    executeFieldMoveImageCommands();
    if (paletteFadeUploadPending != 0) {
        LoadImage(&paletteFadeRect, paletteFadeBuffer);
        paletteFadeUploadPending = 0;
    }
    if (fieldDebugDisable == 0) {
        logFieldRenderingEvent("LineScroll");
    }
    if (g_updateAllEntitiesSub2Var0 == 0) {
        if (fieldUseGroundOT != 0) {
            linkOT(&pCurrentFieldRenderingContext->mCC_OT[op9DVar1.m50_linkOTIndex], pCurrentFieldRenderingContext->m40D0_secondaryOT, op9DVar1.m50_linkOTIndex);
        }
        linkOT(&pCurrentFieldRenderingContext->m80D4_uiOT[7], pCurrentFieldRenderingContext->mCC_OT, op9DVar1.m50_linkOTIndex);
        pcFieldSceneDepth(looking, &photoAt); /* Enhanced (xg-rgcf.5): the scene's depth, for the display copy's depth of field */
        /* Enhanced (xg-3hyf.1): black past the room in the wide picture, under it */
        pcFieldWideCover(&pCurrentFieldRenderingContext->m80D4_uiOT[7], &pCurrentFieldRenderingContext->m0_drawEnv,
                         &pCurrentFieldRenderingContext->m5C_backgroundRect, &pCurrentFieldRenderingContext->mB8_displayEnv);
    }
    pcDrawSceneOTag(&pCurrentFieldRenderingContext->m80D4_uiOT[7],
                   g_updateAllEntitiesSub2Var0 == 0 ? &pCurrentFieldRenderingContext->m80D4_uiOT[6] : NULL);
    pcInterpolationFrameEnd();
    gtePrecisionEndDraw();
    pcPhotoDrawn(&fieldRenderContext[g_frameOddOrEven ^ 1].mB8_displayEnv);
    do {
        now = VSync(-1);
        t = pcFieldSubFrames() > 1 ? 1 : dialogWindowFlag2 + 2; /* Enhanced: 60 Hz field (xg-hbc.11), every schedule (xg-hbc.19.3) */
    } while (now < start + t);
    pcFieldClockRelease(); /* Enhanced: the frame between's work is done (above) */
    pcGameplaySetSpritePrecise(0);
}

void updateFieldDialogsOverMovie(void) {
    RECT rect;

    updateFieldInputs();
    exectueEntitiesUpdateFunction();
    stepDialogWindows();
    addDialogWindowsToOT(pCurrentFieldRenderingContext->m80D4_uiOT, g_frameOddOrEven);
    DrawSync(0);
    VSync(0);
    rect.x = 0x140;
    rect.w = 0x140;
    rect.y = ((fieldMovieDisplayBuffer + 1) & 1) << 8;
    rect.h = 0xE0;
    MoveImage(&rect, 0, g_frameOddOrEven << 8);
    PutDispEnv(&pCurrentFieldRenderingContext->mB8_displayEnv);
    PutDrawEnv(&pCurrentFieldRenderingContext->m0_drawEnv);
    DrawOTag(&pCurrentFieldRenderingContext->m80D4_uiOT[7]);
}

/* Build a rotation matrix whose second row is the given (unit) up vector. */
void computeMatrixFromUpVector(MATRIX* m, VECTOR* up) {
    VECTOR z = { 0, 0, 0x1000, 0 };
    VECTOR x;
    VECTOR t;

    OuterProduct12(&z, up, &t);
    VectorNormal(&t, &x);
    OuterProduct12(&x, up, &t);
    VectorNormal(&t, &z);
    m->m[0][0] = x.vx;
    m->m[0][1] = x.vy;
    m->m[0][2] = x.vz;
    m->m[1][0] = up->vx;
    m->m[1][1] = up->vy;
    m->m[1][2] = up->vz;
    m->m[2][0] = z.vx;
    m->m[2][1] = z.vy;
    m->m[2][2] = z.vz;
}

void setSpriteColorIfNoFog(SpriteActorCore* actor, u8* rgb) {
    if (isFogSetup == 0) {
        spriteActorSetColor(actor, rgb[0], rgb[1], rgb[2]);
    }
}

/* The map viewer supplies its own camera. */
void renderFieldCharacterSprites(OTag* ot, s32 oddOrEven) {
    drawFieldSprites(ot, oddOrEven, NULL, 0);
}

static void projectFieldSprite(MATRIX* projection, MATRIX* actor, SVECTOR* point, s32* sxy, s32* p, s32* flag, s32* depth) {
    MATRIX m;
    gte_CompMatrix(projection, actor, &m);
    gte_SetRotMatrix(&m);
    gte_SetTransMatrix(&m);
    gte_RotTransPers(point, sxy, p, flag, depth);
}

static void drawFieldSprites(OTag* ot, s32 oddOrEven, MATRIX* gameProjection, int hideLeader) {
    s32 hiddenActor = hideLeader ? op9DVar1.mE8_playerControlledActor : -1;
    SVECTOR v;
    SVECTOR pos;
    VECTOR scale;
    MATRIX unused; /* reserves 0x20 bytes of the frame */
    MATRIX rot;
    u8 color[4];
    s32 sxy;
    s32 p;
    s32 flag;
    s32 depth;
    s32 dip;
    s32 dir;
    s32 i;
    s32 j;
    sFieldScriptEntity* se;
    SpriteActorCore* sprite;
    s32 d;
    u16 flags;
    u32 f4;
    s32 x;
    s32 y;

    dip = fieldSceneState.m17C_sceneDIP;
    dir = getCameraDirection() & 0xFFFF;
    pcFieldMechaActors = 0; /* Enhanced (xg-hbc.19.3) */
    copyMatrixRotation(&rot, &fieldSceneState.m130_projectionTempMatrix);
    pos.vx = 0;
    pos.vy = (dip / 3) * -2;
    pos.vz = 0;
    j = 0;
    for (i = 0; i < g_totalActors; i++) {
        flags = fieldSceneState.m290_actorArray[i].m58_flags;
        if (flags & 0x40) {
            se = fieldSceneState.m290_actorArray[i].m4C_scriptEntity;
            sprite = fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet;
            f4 = se->m4_flags;
            fieldSceneState.m290_actorArray[i].m2C_matrixBackup = fieldSceneState.m290_actorArray[i].mC_matrix;
            if (!(f4 & 0x2000)) {
                /* The off-screen flag gates NPC scripts, animation and dialogue. Base it
                 * on the game camera even when the player is looking the other way. */
                MATRIX* scriptedView = gameProjection ? gameProjection : &fieldSceneState.m1E4_projectionMatrix;
                MATRIX* actor = &fieldSceneState.m290_actorArray[i].mC_matrix;
                projectFieldSprite(scriptedView, actor, &pos, &sxy, &p, &flag, &depth);
                y = sxy >> 16;
                x = (s16)sxy;
                /* With a wide picture, NPCs in its margins are on screen too
                 * (the user's choice: their animation, scripts and dialogs
                 * run there; XG_WIDE_NPC=ps1 keeps the PS1's test). */
                if ((u32)(y + 9) < 0x143 && (u32)(x + 0x27 + pcFieldNpcMargin()) < 0x18F + 2 * (u32)pcFieldNpcMargin()) {
                    se->m4_flags &= ~0x200;
                } else {
                    se->m4_flags |= 0x200;
                }
                if (i == hiddenActor) continue;
                if (gameProjection) projectFieldSprite(&fieldSceneState.m1E4_projectionMatrix, actor, &pos, &sxy, &p, &flag, &depth);
                if (disableCharacterShadowsRendering != 0 || (flags & 0x20) || flag < 0) {
                    continue;
                }
                if (pcFieldDoorwayHidden(i, se)) continue;
                scale.vx = se->mF4_scale3d[0] * 3 >> 2;
                scale.vy = se->mF4_scale3d[1] * 3 >> 2;
                scale.vz = se->mF4_scale3d[2] * 3 >> 2;
                if (se->mE4_playableCharacterId == 7 && gearSwitchingEnabled != 0) {
                    scale.vx = scale.vx * 5 >> 2;
                    scale.vy = scale.vy * 5 >> 2;
                    scale.vz = scale.vz * 5 >> 2;
                }
                ((SpriteObject*)sprite->m20_object)->mC_matrix = rot;
                ScaleMatrix(&((SpriteObject*)sprite->m20_object)->mC_matrix, &scale);
                if (fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m14_currentTriangleFlag & 0x200000) {
                    switch ((dir - ((fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m14_currentTriangleFlag >> 11) - 2 & 7)) & 7) {
                    case 1:
                    case 2:
                    case 3:
                        v.vx = 0;
                        v.vy = -0x80;
                        v.vz = 0;
                        depth = RotTransPers(&v, &sxy, &p, &flag);
                        break;
                    case 5:
                    case 6:
                    case 7:
                        v.vx = 0;
                        v.vy = 0x80;
                        v.vz = 0;
                        depth = RotTransPers(&v, &sxy, &p, &flag);
                        break;
                    }
                }
                if (op9DVar1.m1D3_spriteFogDisabled == 0 && op9DVar1.mA_isFogSetup != 0) {
                    gte_ldrgb(&fogNearColor);
                    gte_dpcs();
                    gte_strgb(color);
                    spriteActorSetColor(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet, color[0], color[1], color[2]);
                }
                depth >>= gDepthDivider;
                if (depth >= 2) {
                    depth -= 2;
                }
                if ((u16)(se->mE8_currentAnimationId + 0x22) < 2) {
                    if (se->m4_flags & 0x2000000) {
                        continue;
                    }
                    spriteActorSetColor(sprite, se->mFC_spriteColor[0], se->mFC_spriteColor[1], se->mFC_spriteColor[2]);
                    sprite->m3C_x8 = 0xEF;
                    renderSpriteActor(sprite, ot + depth - 16);
                    v.vx = 0;
                    v.vy = 0x12C;
                    v.vz = 0;
                    d = RotTransPers(&v, &sxy, &p, &flag) >> gDepthDivider;
                    spriteActorSetColor(sprite, se->mFF_spriteColor2[0], se->mFF_spriteColor2[1], se->mFF_spriteColor2[2]);
                    sprite->m3C_x8 = 0xF7;
                    renderSpriteActor(sprite, &ot[d]);
                } else {
                    sprite->m3C_x8 = 0;
                    if (se->m4_flags & 0x2000000) {
                        continue;
                    }
                    if (se->m134_x5 == 0) {
                        setSpriteColorIfNoFog(sprite, se->mFC_spriteColor);
                        renderSpriteActor(sprite, &ot[depth]);
                        continue;
                    }
                    if (se->m134_x5 & 1) {
                        setSpriteColorIfNoFog(sprite, se->mFC_spriteColor);
                        v.vx = 0;
                        v.vy = (se->mEE_spriteSplitHeight - dip / 3) * 2;
                        v.vz = 0;
                        d = RotTransPers(&v, &sxy, &p, &flag) >> gDepthDivider;
                        if (d >= 2) {
                            d -= 2;
                        }
                        renderSpriteActorUpperPart(sprite, &ot[d], se->mEE_spriteSplitHeight);
                    }
                    if (se->m134_x5 & 2) {
                        setSpriteColorIfNoFog(sprite, se->mFF_spriteColor2);
                        renderSpriteActorLowerPart(sprite, &ot[depth], se->mEE_spriteSplitHeight);
                    }
                }
            } else if (disableMechaRendering == 0) {
                if (!(se->m0_fieldScriptFlags & 0x10000) && !(se->m14_currentTriangleFlag & 0x200002) && !(se->m4_flags & 0x800)) {
                    loadedMechas[j]->m4A_flags &= ~1;
                } else {
                    loadedMechas[j]->m4A_flags |= 1;
                }
                if (!(flags & 0x20) && i != hiddenActor) {
                    loadedMechas[j]->m34_visible = 1;
                } else {
                    loadedMechas[j]->m34_visible = 0;
                }
                if (!(se->m4_flags & 0x20000)) {
                    loadedMechas[j]->m4_bones[0].m54_rotationAngles.vy = se->m108_rotation3 + 0xC00;
                } else {
                    se->m106_currentRotation = se->m108_rotation3 = loadedMechas[j]->m4_bones[0].m54_rotationAngles.vy - 0xC00;
                }
                loadedMechas[j]->m1C_scale = se->mF4_scale3d[0] * mechaList3[j] >> 12;
                loadedMechas[j]->m60_groundY = se->m20_position.vy >> 16;
                loadedMechas[j]->m4_bones[0].m5C_translation[0] = se->m20_position.vx >> 16;
                loadedMechas[j]->m4_bones[0].m5C_translation[2] = se->m20_position.vz >> 16;
                if (j < 10) pcFieldMechaActor[j] = (s16)i; /* Enhanced (xg-hbc.19.3) */
                j++;
                pcFieldMechaActors = j;
                se->m4_flags &= ~0x200;
            }
        }
    }
}

void renderCharShadows(OTag* ot, s32 oddOrEven) {
    s32 hiddenActor = pcFirstPersonActive() ? op9DVar1.mE8_playerControlledActor : -1;
    VECTOR z;
    VECTOR d;
    VECTOR c;
    MATRIX m;
    MATRIX r;
    MATRIX proj;
    VECTOR scale;
    s32 p;
    s32 flag;
    s32 i;
    sFieldEntity* e;
    sFieldScriptEntity* se;
    s32 otz;
    s32 sx;
    s32 sy;
    s32 sz;

    proj = fieldSceneState.m1E4_projectionMatrix;
    if (disableCharacterShadowsRendering == 0) {
        for (i = 0; i < g_totalActors; i++) {
            if (i == hiddenActor) continue;
            e = &fieldSceneState.m290_actorArray[i];
            if ((*(u32*)&e->m58_flags & 0x60) == 0x40) {
                se = e->m4C_scriptEntity;
                if (pcFieldDoorwayHidden(i, se)) continue;
                if (!(se->m4_flags & 0x102200)) {
                if (!(se->m4_flags & 0x800) && !(se->m0_fieldScriptFlags & 0x10000) &&
                    !(se->m14_currentTriangleFlag & 0x200002)) {
                    z.vx = 0;
                    z.vy = 0;
                    z.vz = 0x1000;
                    gte_OuterProduct12(&z, &e->m4C_scriptEntity->m50_surfaceNormal, &c);
                    VectorNormal(&c, &d);
                    gte_OuterProduct12(&d, &e->m4C_scriptEntity->m50_surfaceNormal, &c);
                    VectorNormal(&c, &z);
                    m.m[0][0] = d.vx;
                    m.m[0][1] = d.vy;
                    m.m[0][2] = d.vz;
                    m.m[1][0] = e->m4C_scriptEntity->m50_surfaceNormal.vx;
                    m.m[1][1] = e->m4C_scriptEntity->m50_surfaceNormal.vy;
                    m.m[1][2] = e->m4C_scriptEntity->m50_surfaceNormal.vz;
                    m.m[2][0] = z.vx;
                    m.m[2][1] = z.vy;
                    m.m[2][2] = z.vz;
                    m.t[0] = e->mC_matrix.t[0];
                    m.t[1] = e->m4_pVramSpriteSheet->m84_maxY;
                    m.t[2] = e->mC_matrix.t[2];
                    gte_CompMatrix(&fieldSceneState.m1E4_projectionMatrix, &m, &r);
                    sx = e->m4C_scriptEntity->mF4_scale3d[0] * 0xC00;
                    scale.vx = sx >> 12;
                    sy = e->m4C_scriptEntity->mF4_scale3d[1] * 0xC00;
                    scale.vy = sy >> 12;
                    sz = e->m4C_scriptEntity->mF4_scale3d[2] * 0xC00;
                    scale.vz = sz >> 12;
                    if (gearSwitchingEnabled != 0 && (e->m4C_scriptEntity->m0_fieldScriptFlags & 0x400)) {
                        scale.vx = sx >> 14;
                        scale.vy = sy >> 14;
                        scale.vz = sz >> 14;
                    }
                    ScaleMatrix(&r, &scale);
                    gte_SetRotMatrix(&r);
                    gte_SetTransMatrix(&r);
                    {
                        double baseOff[3] = {0.0, 0.0, 0.0};
                        int hadBase = gtePrecisionViewOffsetGet(baseOff);
                        int precShadow = gtePrecisionEnabled();
                        if (precShadow) {
                            VECTOR draw = pcFieldFollowerDraw(i, se);
                            double px = (double)draw.vx / 65536.0;
                            double py = (double)draw.vy / 65536.0;
                            double pz = (double)draw.vz / 65536.0;
                            double dx = px - (double)m.t[0], dy = py - (double)m.t[1], dz = pz - (double)m.t[2];
                            double shadowOff[3];
                            s32 k;
                            if (dx < -1.5 || dx > 1.5) px = (double)m.t[0];
                            if (dy < -1.5 || dy > 1.5) py = (double)m.t[1];
                            if (dz < -1.5 || dz > 1.5) pz = (double)m.t[2];
                            for (k = 0; k < 3; k++) {
                                double exact = ((double)fieldSceneState.m1E4_projectionMatrix.m[k][0] * px +
                                                (double)fieldSceneState.m1E4_projectionMatrix.m[k][1] * py +
                                                (double)fieldSceneState.m1E4_projectionMatrix.m[k][2] * pz) / 4096.0 +
                                               (double)fieldSceneState.m1E4_projectionMatrix.t[k] + (hadBase ? baseOff[k] : 0.0);
                                shadowOff[k] = exact - (double)r.t[k];
                            }
                            gtePrecisionViewOffset(shadowOff);
                        }
                        otz = RotAverage4(&((FieldQuad*)e->m8_2dSprite)->m0_vertices[0], &((FieldQuad*)e->m8_2dSprite)->m0_vertices[1],
                                          &((FieldQuad*)e->m8_2dSprite)->m0_vertices[2], &((FieldQuad*)e->m8_2dSprite)->m0_vertices[3],
                                          &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven].x0, &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven].x1,
                                          &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven].x2, &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven].x3,
                                          &p, &flag);
                        if (precShadow) {
                            gtePrecisionViewOffset(hadBase ? baseOff : NULL);
                        }
                    }
                    otz >>= gDepthDivider;
                    PC_ONLY(pcInterpolationKeyType(e, e->m8_2dSprite, 0x10000, &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven], PC_INTERP_SHADOW));
                    addPrim(ot + otz, &((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven]);
                    /* The oval stays on the floor. The actor's matrix includes this subframe's jump. */
                    pcSceneFieldShadow(&((FieldQuad*)e->m8_2dSprite)->m20_poly[oddOrEven],
                                       m.t[0], m.t[1], m.t[2], e->mC_matrix.t[1]);
                }
                }
            }
        }
    }
}

void fieldActorCallback(SpriteActorCore* actor) {
    fieldSceneState.m290_actorArray[actor->m7C_extra->m14_actorId].m4C_scriptEntity->m4_flags |= 0x10000;
}

void resetFieldScriptEntityGraphicEntity(s32 actorId, s32 vramSlot, void* setup, s32 clutBank, s32 clutX, s32 m126, s32 m134_4) {
    FP_VEC3 bv;
    SpriteActorCore* sprite;
    s32 vramX;
    s32 vramY;

    resetMemoryAllocStats(8, 0);
    fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m127_vramSlot = vramSlot;
    fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m126_spriteSource = m126;
    fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m134_x0 = clutX;
    fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m130_x1C = clutBank;
    fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m134_x4 = m134_4;
    if (clutBank == 0) {
        vramY = fieldVramMapping.m[vramSlot].m2_vramY;
        vramX = fieldVramMapping.m[vramSlot].m0_vramX;
        if (clutX == 0) {
            if (fieldSceneState.m290_actorArray[actorId].m5A_spriteFlags & 1) {
                deleteFieldEntitySub4(fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet);
            }
            fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet = sprite = createSpriteActor(setup, 0x100, vramSlot + 0x1E0, vramX, vramY, 0x40);
        } else {
            if (fieldSceneState.m290_actorArray[actorId].m5A_spriteFlags & 1) {
                deleteFieldEntitySub4(fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet);
            }
            fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet = sprite = createSpriteActorEX(setup, clutX * 16 + 0x100, vramSlot + 0x1E0, vramX, vramY, 0x40, clutX);
        }
    } else {
        if (fieldSceneState.m290_actorArray[actorId].m5A_spriteFlags & 1) {
            deleteFieldEntitySub4(fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet);
        }
        if (clutBank == 1) {
            vramY = vramSlot * 0x40 + 0x100;
            sprite = createSpriteActor(setup, 0x100, vramSlot + 0xE0, 0x280, vramY, 8);
            OP_INIT_ENTITY_SCRIPT_sub0Sub3(fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet = sprite, 0x20);
        } else {
            vramY = vramSlot * 0x40 + 0x100;
            sprite = createSpriteActor(setup, 0x100, vramSlot + 0xE3, 0x2A0, vramY, 8);
            OP_INIT_ENTITY_SCRIPT_sub0Sub3(fieldSceneState.m290_actorArray[actorId].m4_pVramSpriteSheet = sprite, 0x20);
        }
    }
    fieldSceneState.m290_actorArray[actorId].m5A_spriteFlags |= 1;
    getBoundingVolumeFromSprite(sprite, 0, &bv.vx, &bv.vy, &bv.vz);
    OP_INIT_ENTITY_SCRIPT_sub0Sub5(sprite, 3);
    sprite->m2C_scale = 0xC00;
    sprite->m82_entityScale = 0x2000;
    if (fieldScriptEntityAlreadyInitialized == 0) {
        sprite->m0_position.vx = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vx;
        sprite->m0_position.vy = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vy;
        sprite->m0_position.vz = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vz;
        sprite->m84_maxY = fieldSceneState.m290_actorArray[actorId].mC_matrix.t[1];
        sprite->mC_step.vy = 0;
        sprite->mC_step.vx = 0;
        sprite->mC_step.vy = 0;
        sprite->mC_step.vz = 0;
        sprite->m1C_gravity = 0x10000;
        if (clutBank == 0) {
            fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m18_boundingVolume[1] = bv.vy * 2;
        } else {
            fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m18_boundingVolume[1] = 0x40;
        }
    }
    if (op9DVar1.mA_isFogSetup != 0) {
        sprite->m40_draw.raw |= 0x40000;
    }
    spriteActorSetPlayingAnimation(sprite, 0);
    spriteActorSetDirection(sprite, 0);
    resetMemoryAllocStats(8, 0);
    sprite->m7C_extra->m14_actorId = actorId;
    spriteActorSetCallback(sprite, fieldActorCallback);
    if (m134_4 == 0) {
        OP_INIT_ENTITY_SCRIPT_sub0Sub9(sprite);
        execSpritesCallbacksList2();
        if (sprite->m7C_extra->mC_animationSignal == 0xFF) {
            fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->mEA_forcedAnimation = 0xFF;
            fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m4_flags |= 0x1000000;
            sprite->m0_position.vx = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vx;
            sprite->m0_position.vy = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vy;
            sprite->m0_position.vz = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vz;
        }
    }
    fieldSceneState.m290_actorArray[actorId].m2C_matrixBackup.t[0] = fieldSceneState.m290_actorArray[actorId].mC_matrix.t[0] =
        fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vx >> 16;
    fieldSceneState.m290_actorArray[actorId].m2C_matrixBackup.t[1] = fieldSceneState.m290_actorArray[actorId].mC_matrix.t[1] =
        fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vy >> 16;
    fieldSceneState.m290_actorArray[actorId].m2C_matrixBackup.t[2] = fieldSceneState.m290_actorArray[actorId].mC_matrix.t[2] =
        fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vz >> 16;
    sprite->m84_maxY = fieldSceneState.m290_actorArray[actorId].mC_matrix.t[1];
    sprite->m0_position.vx = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vx;
    sprite->m0_position.vy = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vy;
    sprite->m0_position.vz = fieldSceneState.m290_actorArray[actorId].m4C_scriptEntity->m20_position.vz;
    fieldScriptInitVar0++;
}

/* set the semi-transparency bit of every CLUT entry */
void setClutSemiTransBits(u32* p, s32 size) {
    s32 n = size / 2;

    while (--n != -1) {
        *p++ |= 0x80008000;
    }
}

void uploadFieldImages(u32* data) {
    TIM_IMAGE tim;

    OpenTIM(data);
    while (ReadTIM(&tim)) {
        if (tim.caddr) {
            LoadImage(tim.crect, tim.caddr);
        }
        if (tim.paddr) {
            LoadImage(tim.prect, tim.paddr);
        }
    }
}

void doPCCollisionCheckAfterLoading(void) {
    s32 i;
    sFieldEntity* e;
    sFieldScriptEntity* se;
    s32 slot;
    SpriteActorCore* sprite;

    PC_ONLY(pcSlideEdgePartyInit(PC_SLIDE_PARTY_FIRST, fieldSceneState.m28C_totalObjects));
    EntityMoveCheck1(op9DVar1.mE8_playerControlledActor, fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].m4C_scriptEntity->m20_position.vy >> 16, &fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor],
                     fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].m4C_scriptEntity);
    for (i = 0; i < g_totalActors; i++) {
        e = &fieldSceneState.m290_actorArray[i];
        se = e->m4C_scriptEntity;
        if ((e->m58_flags & 0xF80) == 0x200) {
            slot = findCharacterInParty(se->mE4_playableCharacterId);
            if (slot != -1) {
                sprite = fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet;
                if (slot != 0) {
                    pcSlideEdgePartyInit(i, pcHeapElement(fieldSceneState.m290_actorArray, e,
                                        fieldSceneState.m28C_totalObjects, sizeof(sFieldEntity), 0x5C));
                    pcSlideEdgePartySprite(sprite);
                    EntityMoveCheck1(i, fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m20_position.vy >> 16, e, se);
                    sprite->m0_position.vx = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].m4_pVramSpriteSheet->m0_position.vx;
                    sprite->m0_position.vy = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].m4_pVramSpriteSheet->m0_position.vy;
                    sprite->m0_position.vz = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].m4_pVramSpriteSheet->m0_position.vz;
                    e->mC_matrix.t[0] = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].mC_matrix.t[0];
                    e->mC_matrix.t[1] = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].mC_matrix.t[1];
                    e->mC_matrix.t[2] = fieldSceneState.m290_actorArray[op9DVar1.mE8_playerControlledActor].mC_matrix.t[2];
                }
            }
        }
    }
    partyToFollowStructMapping[0] = partyToFollowStructMapping[1] = partyToFollowStructMapping[2] = 0;
    for (i = 0; i < 0x20; i++) {
        initFollowStructForPlayer(op9DVar1.mE8_playerControlledActor);
    }
}

void initFontSystem(void) {
    if (fieldDebugDisable == 0) {
        setDebugFontBuffer(0x80270000);
        initDebugFont(0x10, 0x10, 0x130, 0xE0, 0x400, 4, 0x3C0, 0x100, 0x100, 0x1FF, 0);
    }
    initFontPalettes(0x100, 0xF0);
}
