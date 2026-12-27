/*
 * The battle's clock as the forecast of who acts next takes it
 * (include/pc_turnorder.h), read from the battle's own values: the tests of
 * battleTimeProgress() and battleTickGameplay() (b_80070E2C.c) and the agility
 * battleGetSlotStatusSub() (b_800941A4.c) goes by. It only reads. A header, so
 * a test can call it (port/src/game/main/test/turnordertest.c).
 */
#ifndef PC_TURNCLOCK_H
#define PC_TURNCLOCK_H

#include "common.h"
#include "battle/battle.h"
#include "pc_perfectworks.h"
#include "pc_pwbattle.h"
#include "pc_turnorder.h"

extern u8 isEntityReadyForBattle[11];
extern u8 makeBattleTimeProgress; /* 0 from a turn's start to its end */
extern u8 bBattleTickMode1;       /* who a script has made next: slot + 1, 0 nobody */

static inline void pcTurnClockRead(PcTurnClock* clock) {
    s32 i;

    for (i = 0; i < PC_TURN_SLOTS; i++) {
        const sBattleEntity* e = &battleEntities.m0_entities[i];
        const u16* status = e->m0_base.m7C_statusFlags;
        s32 filled = isBattleSlotFilled.m0_isBattleSlotFilled[i] != 0;
        s32 party = i < 3;
        s32 hasted = pcPerfectWorks(PW_BOOSTER) ? pwbAtbHasted(i)
                                                : (e->m0_base.m84_statusFlags2[0] | e->m0_base.m84_statusFlags2[1]) & 0x8000;

        clock->ready[i] = isEntityReadyForBattle[i];
        clock->speed[i] = hasted ? 2 : 1;
        clock->slowed[i] = (status[0] & 0x1000) != 0;
        clock->toggle[i] = battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i];
        clock->still[i] = !filled || (status[0] & 0x80) || (status[2] & 0x1000);
        clock->held[i] = filled && (status[0] & 0x2000);
        clock->timer[i] = e->m15C_statusTimers[0];
        clock->wait[i] = battleSlotStatusVar0.m16_numTicksBeforeReady[i];
        clock->after[i] =
            pcTurnNextWait(party && (e->m15A_flags & 0x80) ? e->mA4_gear.m98_agility : e->m0_base.m5A_agility, party);
        clock->order[i] = isBattleSlotFilled.mC_randomTurnOrder[i];
    }
    clock->entry = isBattleSlotFilled.mB_currentEntryInRandomTurnOrder;
    /* Between turns the slot of the last turn, 0 or slot + 1 stands there: nobody acts. */
    clock->acting = makeBattleTimeProgress ? -1 : battleVar2->m2D3_currentEntityTurn;
    if (clock->acting >= PC_TURN_SLOTS) {
        clock->acting = -1;
    }
    clock->forced = bBattleTickMode1 - 1;
    if (clock->forced >= PC_TURN_SLOTS) {
        clock->forced = -1;
    }
}

#endif
