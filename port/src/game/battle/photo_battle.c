/* A photo draws the same battle again from the saved frame. Change only
 * that copy, after the Gear programs have set visibility and attachments,
 * before models, sprite frames or their shadows are submitted. */
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_camera.h"
#include "pc_game.h"
#include "pc_photo.h"
#include "../photo_figure.h"

extern s32 battleRenderCount;
extern BattleBlinkTask* characterBlinkTask;
extern u16 updateTargetSelectionMarkerSub0_var0;
extern u8 battleMechaVar5, battleSpritesDisabled;
s32 initMechaForBattleSub0_battle(s32 index);
void spriteActorSetRawTexture(SpriteActorCore* actor);

/* A custom match can put both teams in the eight enemy slots. */
static int hidden(int slot, int who) {
    return isBattleSlotFilled.m0_isBattleSlotFilled[slot] &&
           (who == PHOTO_HIDE_ALL || (who == PHOTO_HIDE_PARTY && !pcArenaRosterSide(slot)));
}

int pcPhotoBattleHide(const SpriteActorCore* actor) {
    int i, who;
    if (!pcPhotoDrawing() || !actor) return 0;
    who = photoHide();
    if (who == PHOTO_HIDE_NONE) return 0;
    /* The same draw callback serves event sprites outside the formation. */
    for (i = 0; i < 11; i++) {
        if (battleBssBlock.m8C8C_spriteActorCores[i] == actor) return hidden(i, who);
    }
    return 0;
}

/* Follow attached parts even when they keep their own visibility. A
 * detached part in flight has no owner here. */
static int owner(int part) {
    int n;
    for (n = 0; n < BATTLE_MECHA_COUNT && part >= 11 && part < BATTLE_MECHA_COUNT; n++) {
        if (part == 31 || !battleMechas[part]) break; /* 31: the battlefield */
        part = battleMechas[part]->m5C_attachMecha;
    }
    return part;
}

void pcPhotoBattleGears(void) {
    int i;
    if (!pcPhotoDrawing() || battleRenderCount != 1) return;
    for (i = 0; i < BATTLE_MECHA_COUNT; i++) {
        int gear = owner(i);
        if (!battleMechas[i] || i == 31) continue;
        if (gear < 11 && battleMechas[gear] && isBattleSlotFilled.m0_isBattleSlotFilled[gear])
            gearTurn(battleMechas[i], battleMechas[gear], photoPose(gear).turn);
        else
            gearTurn(battleMechas[i], battleMechas[i], 0);
    }
}

void pcPhotoBattleFigures(void) {
    int i, turn, who;
    if (!pcPhotoDrawing()) return;
    turn = battleRenderCount == 1 ? pcBattleCameraPhotoTurn() : 0;
    if (turn || updateTargetSelectionMarkerSub0_var0 || characterBlinkTask) {
        for (i = 0; i < 11; i++) {
            SpriteActorCore* actor = battleBssBlock.m8C8C_spriteActorCores[i];
            /* A Gear's sprite core only tracks its position. */
            if (!isBattleSlotFilled.m0_isBattleSlotFilled[i] || !actor || !actor->m48_defaultAnimationBundle) continue;
            if (turn && actor->m58_startOfCurrentAnimation) {
                setSpriteActorAngle(actor, (s16)(actor->m80_angle + turn));
            }
            /* Drop only the menu's colour pulse, without deleting its tasks. */
            if ((updateTargetSelectionMarkerSub0_var0 & (1 << i)) ||
                (characterBlinkTask && characterBlinkTask->m1C_actor == actor)) {
                spriteActorSetRawTexture(actor);
            }
        }
        updateTargetSelectionMarkerSub0_var0 = 0; /* Gear selection lighting */
    }
    if (battleRenderCount == 1) {
        for (i = 0; i < 11; i++)
            if (isBattleSlotFilled.m0_isBattleSlotFilled[i])
                figureStand(battleBssBlock.m8C8C_spriteActorCores[i], i, pcBattleCameraMirrored());
    }
    who = photoHide();
    if (who == PHOTO_HIDE_NONE) return;
    for (i = 0; i < BATTLE_MECHA_COUNT; i++) {
        int gear = owner(i);
        if (battleMechas[i] && i != 31 && gear < 11 && hidden(gear, who)) battleMechas[i]->m34_visible = 0;
    }
}

/* As battleSpriteRender and renderMechasBattle draw them. */
void pcPhotoBattleShown(void) {
    int i, who, flipped;
    if (!pcPhotoDrawing() || battleRenderCount != 1) return;
    who = photoHide();
    flipped = pcBattleCameraMirrored();
    figuresBegin(224);
    for (i = 0; i < 11; i++) {
        SpriteActorCore* actor = battleBssBlock.m8C8C_spriteActorCores[i];
        const sLoadedMechas* gear = battleMechas[i];
        if (!isBattleSlotFilled.m0_isBattleSlotFilled[i] || !actor || hidden(i, who)) continue;
        if (actor->m48_defaultAnimationBundle) {
            if (!battleSpritesDisabled && !battlePreviewHide(actor) && actor->m2E_otIndex - 1U < 0xFFF)
                figureShown(actor, i, flipped);
        } else if (battleMechaVar5 && gear && gear->m34_visible) {
            gearShown(gear, i, &battleCameraBlock.m20_renderingMatrix, initMechaForBattleSub0_battle(i));
        }
    }
}

void pcPhotoBattleTrim(void) {
    /* The table runs backwards. Keep the fade or flash in 2, stop before
     * the windows in 1 and the damage numbers in 0, even from other tasks. */
    if (pcPhotoDrawing()) TermPrim(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[1]);
}
