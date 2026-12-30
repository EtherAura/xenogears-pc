/*
 * The battle's clock as the forecast of who acts next takes it
 * (include/pc_turnorder.h), read from the battle's own values: the tests of
 * battleTimeProgress() and battleTickGameplay() (b_80070E2C.c), the statuses
 * updateBattleEntityStatus() ends and the wait battleGetSlotStatusSub() sets
 * (b_800941A4.c). Right between turns and in a turn's first picture, before
 * the turn does anything: only then it is shown (pcTurnHold). It only reads.
 * A header, so a test can call it
 * (port/src/game/main/test/turnforecasttest.c).
 */
#ifndef PC_TURNCLOCK_H
#define PC_TURNCLOCK_H

#include "common.h"
#include "battle/battle.h"
#include "enemyinfo.h"
#include "pc_perfectworks.h"
#include "pc_pwbattle.h"
#include "pc_turnorder.h"

extern u8 isEntityReadyForBattle[11];
extern u8 battleMonsterMapping[11];
extern u8 makeBattleTimeProgress; /* 0 from a turn's start to its end */
extern u8 bBattleTickMode1;       /* who a script has made next: slot + 1, 0 nobody */
extern u8 battleTickMain_var2;    /* whose turn it is; m2D3_currentEntityTurn names a monster while it answers */
extern u16 party1C_InitialValues[16]; /* a member's commands' bits: 7 calls the Gear */
extern s16 spriteCallback2Var4;       /* the clock's steps in this picture beside the first, up to 4 */
int ps1timeFrameRateActive(void);         /* the pictures come as slowly as the PS1's (system/ps1time.c) */

/* Whether a member can use a row's command: an empty row only holds leftovers, and an Ether has to be learned. */
static inline s32 pcTurnUsable(s32 slot, s32 gear, const sBattle800CDD40Sub* rows, s32 row) {
    const u16* learned = gameState.m16C0_abilities[BATTLE_CHARACTER(slot)].m0_unlockedAbilitiesBitField;
    s32 ether = row - (gear ? 21 : 22); /* 16 rows, their bits from the top down */

    return rows[row].m0_flags != 0 && (ether < 0 || ether > 15 || (learned[gear ? 3 : 1] & 0x8000 >> ether));
}

/* A member can use this command: the waits it can leave behind, by the penalty in its row. The estimate is that of the
 * command used last, which the full wait set after it still shows. */
static inline void pcTurnCommand(PcTurnClock* clock, s32 slot, s32 agility, const sBattle800CDD40Sub* row) {
    s32 wait = pcTurnNextWait(agility, (s8)row->m27_agilityPenalty, 1);
    s32 rolled = battleSlotStatusVar0.m0_battleSlotStatusVar0[slot] - wait;

    if (wait + PC_TURN_ROLL_LOW < clock->low[slot]) {
        clock->low[slot] = wait + PC_TURN_ROLL_LOW;
    }
    if (wait + PC_TURN_ROLL_HIGH > clock->high[slot]) {
        clock->high[slot] = wait + PC_TURN_ROLL_HIGH;
    }
    if (rolled >= PC_TURN_ROLL_LOW && rolled <= PC_TURN_ROLL_HIGH) {
        clock->after[slot] = wait;
    }
}

/* The wait after a fighter's next turn. */
static inline void pcTurnAfter(PcTurnClock* clock, s32 slot) {
    const sBattleEntity* e = &battleEntities.m0_entities[slot];
    s32 party = slot < 3;
    s32 gear = party && (e->m15A_flags & 0x80);
    s32 agility = gear ? e->mA4_gear.m98_agility : e->m0_base.m5A_agility;
    s32 wait = pcTurnNextWait(agility, 0, party);
    s32 i;

    clock->after[slot] = wait;
    clock->low[slot] = wait + PC_TURN_ROLL_LOW;
    clock->high[slot] = wait + PC_TURN_ROLL_HIGH;
    if (party && isBattleSlotFilled.m0_isBattleSlotFilled[slot]) {
        const sBattle800CDD40Sub* gearRows = battleEntities.m2228_mechaBattleStats[slot];
        const sBattle800CDD40Sub* rows = gear ? gearRows : battleEntities.m1058_partyBattleStats[slot];

        for (i = 0; i < 42 && !gear && !(e->m0_base.m7A_commandEnabledBF & party1C_InitialValues[7]); i++) {
            if (pcTurnUsable(slot, 1, gearRows, i)) { /* the Gear can be called */
                pcTurnCommand(clock, slot, e->mA4_gear.m98_agility, &gearRows[i]);
            }
        }
        /* An item leaves the index as it was, whoever's: past the member's own rows the game reads on. What an attack
         * before that turn makes of it nobody knows. */
        pcTurnCommand(clock, slot, agility, &rows[battleEntities.m5FC2_battleGetSlotStatusSub_current28Index]);
        for (i = 0; i < (gear ? 42 : 38); i++) {
            if (pcTurnUsable(slot, gear, rows, i)) {
                pcTurnCommand(clock, slot, agility, &rows[i]);
            }
        }
    }
}

static inline void pcTurnClockRead(PcTurnClock* clock) {
    s32 paced = ps1timeFrameRateActive();
    s32 i;

    clock->entry = isBattleSlotFilled.mB_currentEntryInRandomTurnOrder;
    /* A picture that is late for once is none of the rule: the PS1 frame rate makes them so, or a slow device
     * (pcTurnHold). */
    clock->extra = spriteCallback2Var4 > 0 ? spriteCallback2Var4 : 0;
    clock->late = paced ? clock->extra : 0;
    clock->mostLate = paced ? PC_TURN_MOST_LATE : 0;
    clock->acting = makeBattleTimeProgress ? -1 : battleTickMain_var2;
    if (clock->acting >= PC_TURN_SLOTS) {
        clock->acting = -1;
    }
    clock->forced = bBattleTickMode1 - 1;
    if (clock->forced >= PC_TURN_SLOTS) {
        clock->forced = -1;
    }
    for (i = 0; i < PC_TURN_SLOTS; i++) {
        const sBattleEntity* e = &battleEntities.m0_entities[i];
        const u16* status = e->m0_base.m7C_statusFlags;
        const u16* status2 = e->m0_base.m84_statusFlags2;
        s32 filled = isBattleSlotFilled.m0_isBattleSlotFilled[i] != 0;
        s32 gear = e->m15A_flags & 0x80;
        s32 booster = pcPerfectWorks(PW_BOOSTER);
        s32 hasted = booster ? pwbAtbHasted(i) : (status2[0] | status2[1]) & 0x8000;

        clock->ready[i] = isEntityReadyForBattle[i];
        clock->wait[i] = battleSlotStatusVar0.m16_numTicksBeforeReady[i];
        clock->speed[i] = hasted ? 2 : 1;
        clock->slowed[i] = (status[0] & 0x1000) != 0;
        clock->toggle[i] = battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i];
        clock->still[i] = !filled || (status[0] & 0x80) || (status[2] & 0x1000);
        clock->held[i] = filled && (status[0] & 0x2000);
        clock->timer[i] = e->m15C_statusTimers[0];
        clock->slowTurns[i] = clock->hasteTurns[i] = 0;
        if (clock->slowed[i] && !gear) {
            clock->slowTurns[i] = e->m15C_statusTimers[1];
        } else if (clock->slowed[i] && (e->mA4_gear.m7C_statusFlags & 0x20)) {
            clock->slowTurns[i] = e->m15C_statusTimers[4];
        }
        if (hasted && !gear && !(status2[1] & 0x8000) && (!booster || pcPerfectWorksFixes())) {
            clock->hasteTurns[i] = e->m15C_statusTimers[4];
        }
        clock->who[i] = battleMonsterMapping[i];
        clock->order[i] = isBattleSlotFilled.mC_randomTurnOrder[i];
        pcTurnAfter(clock, i);
    }
}

#define PC_TURN_FLOWN 0x400 /* a model this high above its ground has flown off; in the fight it is within 0x10 of it */

/* Whether a fighter can be seen. m3_hidden 0x80: still to come on. 1: nobody can aim at them, but most stand there and
 * take their turns; a 3D model can have gone, no longer drawn or flown off. */
static inline s32 pcTurnSeen(s32 slot) {
    const sLoadedMechas* model = battleMechas[slot];
    u8 hidden = battleVisualEntities[slot].m3_hidden;

    if (hidden == 1 && model != NULL) {
        return model->m34_visible && model->m60_groundY - model->m4_bones->m5C_translation[1] < PC_TURN_FLOWN;
    }
    return !(hidden & 0x80);
}

/* Who is shown in the order, a bit per slot: whoever takes turns and can be seen, also an enemy the game gives no name
 * (the Enemy info window leaves it out). Not a fighter whose clock stands, an enemy that has left with its HP (never
 * ready again: 0xFF), the fallen, or a boss's helper without HP; but whoever acts now, even an enemy that gives up its
 * HP as its turn begins. The forecast still counts the turns of those not shown. */
static inline u16 pcTurnShown(const PcTurnClock* clock) {
    u16 shown = 0;
    s32 i;

    for (i = 0; i < PC_TURN_SLOTS; i++) {
        if (!clock->still[i] && clock->ready[i] != 0xFF && pcTurnSeen(i) &&
            (i == clock->acting || !pcEnemyInfoDefeated(&battleEntities.m0_entities[i]))) {
            shown |= 1 << i;
        }
    }
    return shown;
}

#endif
