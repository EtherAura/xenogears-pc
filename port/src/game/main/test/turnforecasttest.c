/* The forecast of who acts next in battle (port/src/game/main/turnforecast.c) against the game's own clock. Some
 * thousand made-up battles are written into the game's variables and read by port/src/game/battle/turnclock.h; then
 * the game's battleTimeProgress(), updateBattleEntityStatus() and updateTicksEndOfTurn() play them on, with the pick
 * of battleTickGameplay() after each picture. With the middle die and each member's last command again the whole list
 * has to come up in order, estimates too; with any dice, any commands and any pictures every sure place has to. Then
 * where "sure" ends, the wait after a turn against battleGetSlotStatusSub() over all eight dice, what a member can
 * leave behind, and the order held still while a turn runs. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "battle/battle.h"
#include "pc_turnorder.h"

static int checks;
#ifndef _WIN32
static void sayBattle(void); /* a failed check names its battle */
#define CHECK_CONTEXT sayBattle()
#endif
#include "test/check.h"

#ifndef _WIN32
#include "game/battle/turnclock.h"

enum {
    SLOTS = PC_TURN_SLOTS,
    BATTLES = 4000,
    PLAYS = 8,    /* of each battle, with other dice */
    TURNS = 24,   /* of a forecast */
    STEPS = 2000, /* more than any clock here needs to bring someone up */
    MIDDLE = 4    /* the die that adds nothing: rand() % 8 - 4 */
};

/* ---- the game's variables ---- */

BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
BattleSlotTicks battleSlotStatusVar0;
u8 isEntityReadyForBattle[11];
u8 battleMonsterMapping[11];
u8 makeBattleTimeProgress;
u8 bBattleTickMode1;
u8 battleTickMain_var2;
s16 spriteCallback2Var4;
s32 g_playTimeInVsync;
u16 party1C_InitialValues[16] = {[5] = 0x400, [7] = 0x100};
static sBattleVar2 vars;
sBattleVar2* battleVar2 = &vars;
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattle800CDD40Sub* currentEntityBattleStats;
u16 partySavedCommandEnabledBF[16];
GameState gameState;
void battleTimeProgress(void);
void updateTicksEndOfTurn(void);
u16 updateBattleEntityStatus(u8 idx);
void callGearClearStatus(u8 idx);

/* ---- the platform's answers ---- */

int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
u8 pcBattleCharacter(u32 entity) { return (u8)(9 - entity); } /* not the slot's own number */
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity; (void)gear; return NULL; }
void pcVersusSpeedLog(int entity, int wait) { (void)entity; (void)wait; }
static int slowRate; /* the PS1 frame rate is active */
static int suspended;
int ps1timeFrameRateOn(void) { return slowRate || suspended; }
int ps1timeFrameRateActive(void) { return slowRate; }

/* The test's own numbers: rand() is the game's. */
static u32 seed = 0x2545F491;
static s32 roll(s32 n) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (s32)((seed >> 8) % (u32)n);
}

static s32 die = MIDDLE; /* rand()'s next result, -1 any */
static int draws;
int __wrap_rand(void) {
    draws++;
    return die < 0 ? roll(0x8000) : die;
}

static int battle = -1;
static void sayBattle(void) {
    if (battle >= 0) fprintf(stderr, "battle %d: ", battle);
}

/* ---- a made-up battle ---- */

typedef struct {
    BattleBss_800CCCE8 entities;
    BattleBss_800D2DCC slots;
    BattleSlotTicks ticks;
    sBattleVar2 vars;
    u8 ready[11];
    u8 progress;
    u8 acting;
    u8 forced;
} Game;

static void keep(Game* g) {
    memcpy(&g->entities, &battleEntities, sizeof battleEntities);
    memcpy(&g->slots, &isBattleSlotFilled, sizeof isBattleSlotFilled);
    memcpy(&g->ticks, &battleSlotStatusVar0, sizeof battleSlotStatusVar0);
    memcpy(&g->vars, &vars, sizeof vars);
    memcpy(g->ready, isEntityReadyForBattle, sizeof g->ready);
    g->progress = makeBattleTimeProgress;
    g->acting = battleTickMain_var2;
    g->forced = bBattleTickMode1;
}

static void restore(const Game* g) {
    memcpy(&battleEntities, &g->entities, sizeof battleEntities);
    memcpy(&isBattleSlotFilled, &g->slots, sizeof isBattleSlotFilled);
    memcpy(&battleSlotStatusVar0, &g->ticks, sizeof battleSlotStatusVar0);
    memcpy(&vars, &g->vars, sizeof vars);
    memcpy(isEntityReadyForBattle, g->ready, sizeof g->ready);
    makeBattleTimeProgress = g->progress;
    battleTickMain_var2 = g->acting;
    bBattleTickMode1 = g->forced;
}

static int unchanged(const Game* g) {
    return memcmp(&g->entities, &battleEntities, sizeof battleEntities) == 0 &&
           memcmp(&g->slots, &isBattleSlotFilled, sizeof isBattleSlotFilled) == 0 &&
           memcmp(&g->ticks, &battleSlotStatusVar0, sizeof battleSlotStatusVar0) == 0 &&
           memcmp(&g->vars, &vars, sizeof vars) == 0 &&
           memcmp(g->ready, isEntityReadyForBattle, sizeof g->ready) == 0 &&
           g->progress == makeBattleTimeProgress && g->acting == battleTickMain_var2 && g->forced == bBattleTickMode1;
}

static u8 usual[3]; /* the row of each member's last command */
static u8 start28;  /* the row in use when the forecast was made */

static sBattle800CDD40Sub* rowOf(s32 slot, s32 gear, s32 row) {
    return gear ? &battleEntities.m2228_mechaBattleStats[slot][row] : &battleEntities.m1058_partyBattleStats[slot][row];
}

/* Whether the menus offer this row's command: 16 of the rows are Ethers, and they have to be learned. */
static s32 offered(s32 slot, s32 gear, s32 row) {
    s32 first = gear ? 21 : 22;

    if (rowOf(slot, gear, row)->m0_flags == 0) return 0;
    if (row < first || row >= first + 16) return 1;
    return gameState.m16C0_abilities[9 - slot].m0_unlockedAbilitiesBitField[gear ? 3 : 1] >> (first + 15 - row) & 1;
}

static s32 anyCommand(s32 slot, s32 gear) {
    s32 row;

    do {
        row = roll(gear ? 42 : 38);
    } while (!offered(slot, gear, row));
    return row;
}

static void makeBattle(void) {
    s32 stopped = roll(20) == 0; /* everyone's wait stands still */
    s32 slot;
    s32 i;
    s32 k;

    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(&battleSlotStatusVar0, 0, sizeof battleSlotStatusVar0);
    memset(&vars, 0, sizeof vars);
    memset(isEntityReadyForBattle, 0, sizeof isEntityReadyForBattle);
    bBattleTickMode1 = 0;
    slowRate = roll(4) == 0;
    spriteCallback2Var4 = roll(5); /* a late picture means something only at the PS1 frame rate */
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = start28 = roll(42);
    for (i = 0; i < SLOTS; i++) {
        sBattleEntity* e = &battleEntities.m0_entities[i];
        u16* status = e->m0_base.m7C_statusFlags;

        /* An empty slot keeps the statuses of whoever was there. */
        e->m0_base.m5A_agility = roll(24);
        e->mA4_gear.m98_agility = roll(24);
        if (roll(3) == 0) e->m15A_flags = 0x80;
        if (roll(4) == 0) e->m0_base.m84_statusFlags2[roll(2)] = 0x8000;
        if (roll(4) == 0) status[0] |= 0x1000;
        if (roll(4) == 0) e->mA4_gear.m7C_statusFlags = 0x20;
        if (roll(6) == 0) status[0] |= 0x2000;
        if (roll(12) == 0 || stopped) status[roll(2) * 2] |= 0x1080;
        e->m15C_statusTimers[0] = roll(2) ? roll(12) : roll(256);
        e->m15C_statusTimers[1] = roll(5);
        e->m15C_statusTimers[4] = roll(5);
        battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i] = roll(2);
        battleSlotStatusVar0.m16_numTicksBeforeReady[i] = 1 + (roll(2) ? roll(8) : roll(200));
        if (roll(4)) e->m0_base.m7A_commandEnabledBF = 0x100; /* set: no Gear to call */
        if (roll(8) == 0) continue;
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = 1;
        if (roll(8) == 0) {
            status[0] |= 0x8000;
            isEntityReadyForBattle[i] = 0xFF;
        } else if (roll(6) == 0) {
            isEntityReadyForBattle[i] = 1;
            battleSlotStatusVar0.m16_numTicksBeforeReady[i] = 0;
        }
    }
    /* What each command costs. From 19 on a fighter's agility gives one wait, and the costs' waits run together. What
     * no menu offers holds what the disc has there: 59. */
    for (i = 0; i < 3; i++) {
        sBattleEntity* e = &battleEntities.m0_entities[i];
        s32 inGear = (e->m15A_flags & 0x80) != 0;
        s32 most = roll(3) ? 3 : 1;
        s32 gear;

        for (gear = 0; gear < 2; gear++) {
            s32 costly = (gear ? e->mA4_gear.m98_agility : e->m0_base.m5A_agility) < 19;

            gameState.m16C0_abilities[9 - i].m0_unlockedAbilitiesBitField[gear ? 3 : 1] = roll(0x10000);
            for (k = 0; k < (gear ? 42 : 38); k++) {
                sBattle800CDD40Sub* row = rowOf(i, gear, k);
                row->m0_flags = k == 0 || roll(4) ? 0x100 : 0;
                row->m27_agilityPenalty = !offered(i, gear, k) ? 59 : costly ? roll(most) : 0;
            }
        }
        usual[i] = anyCommand(i, inGear);
        battleSlotStatusVar0.m0_battleSlotStatusVar0[i] =
            pcTurnNextWait(inGear ? e->mA4_gear.m98_agility : e->m0_base.m5A_agility,
                           rowOf(i, inGear, usual[i])->m27_agilityPenalty, 1) + roll(8) - 3;
    }
    for (i = 0; i < SLOTS; i++) {
        s32 other = roll(i + 1);
        isBattleSlotFilled.mC_randomTurnOrder[i] = isBattleSlotFilled.mC_randomTurnOrder[other];
        isBattleSlotFilled.mC_randomTurnOrder[other] = i;
    }
    isBattleSlotFilled.mB_currentEntryInRandomTurnOrder = roll(SLOTS);

    /* Between turns the last one still stands there, or a turn has begun. */
    makeBattleTimeProgress = 1;
    vars.m2D3_currentEntityTurn = roll(SLOTS + 1);
    battleTickMain_var2 = roll(SLOTS);
    slot = roll(SLOTS);
    if (roll(2) && isBattleSlotFilled.m0_isBattleSlotFilled[slot] && isEntityReadyForBattle[slot] != 0xFF) {
        makeBattleTimeProgress = 0;
        battleTickMain_var2 = vars.m2D3_currentEntityTurn = slot;
        isEntityReadyForBattle[slot] = 1;
        battleSlotStatusVar0.m16_numTicksBeforeReady[slot] = 0;
    }
    slot = roll(SLOTS);
    if (!slowRate && roll(5) == 0 && isBattleSlotFilled.m0_isBattleSlotFilled[slot] &&
        isEntityReadyForBattle[slot] != 0xFF) {
        bBattleTickMode1 = slot + 1;
    }
}

/* ---- the game ---- */

static struct {
    int acting, forced, ended, later, sure, slow, called, items, wornOff;
} seen;

/* From a picture on to the next turn: the clock's steps, then battleTickGameplay()'s pick (b_80070E2C.c), and what
 * ends as a turn begins (battleTickMain). Whose turn it is, or -1 when the clock brings nobody up. */
static s32 gameNext(void) {
    BattleBss_800D2DCC* b = &isBattleSlotFilled;
    s32 step;

    for (step = 0; step < STEPS; step++) {
        s32 i = b->mB_currentEntryInRandomTurnOrder;
        s32 late = !slowRate ? 0 : die < 0 ? roll(5) : spriteCallback2Var4;

        do {
            battleTimeProgress();
        } while (late--);
        if (bBattleTickMode1 != 0) {
            s32 slot = bBattleTickMode1 - 1;
            isEntityReadyForBattle[slot] = 1;
            battleSlotStatusVar0.m16_numTicksBeforeReady[slot] = 0;
            bBattleTickMode1 = 0;
            updateBattleEntityStatus(slot);
            return slot;
        }
        do {
            s32 slot = b->mC_randomTurnOrder[i];
            i = i == SLOTS - 1 ? 0 : i + 1;
            if (isEntityReadyForBattle[slot] == 1) {
                u16 slowed = battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] & 0x1000;
                b->mB_currentEntryInRandomTurnOrder = i;
                updateBattleEntityStatus(slot);
                seen.wornOff += slowed && !(battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] & 0x1000);
                return slot;
            }
        } while (i != b->mB_currentEntryInRandomTurnOrder);
    }
    return -1;
}

/* A member's command, as far as their next wait goes by it: with the middle die the last one again, else any. */
static void command(s32 slot) {
    sBattleEntity* e = &battleEntities.m0_entities[slot];
    s32 gear = (e->m15A_flags & 0x80) != 0;
    u8* index = &battleEntities.m5FC2_battleGetSlotStatusSub_current28Index;

    if (die >= 0) {
        *index = usual[slot];
    } else if (roll(6) == 0 && (*index == start28 || (*index < (gear ? 42 : 38) && offered(slot, gear, *index)))) {
        seen.items++; /* leaves the index as it is; what another's later attack sets it to, no forecast knows */
    } else if (!gear && !(e->m0_base.m7A_commandEnabledBF & 0x100) && roll(2) &&
               !(e->m0_base.m7C_statusFlags[0] & 0x3080) && !(e->m0_base.m7C_statusFlags[2] & 0x1000) &&
               !(e->m0_base.m84_statusFlags2[0] & 0x8000)) {
        callGearClearStatus(slot); /* it ends these too, and no forecast knows that */
        e->m15A_flags |= 0x80;
        seen.called++;
    } else {
        *index = anyCommand(slot, gear);
    }
}

/* A turn that has begun: the clock stands, the game sets the next wait, the clock goes on (battleTickMain). */
static void gameTurn(s32 slot) {
    makeBattleTimeProgress = 0;
    vars.m2D3_currentEntityTurn = slot;
    if (slot < 3) command(slot);
    updateTicksEndOfTurn();
    makeBattleTimeProgress = 1;
}

/* ---- the checks ---- */

/* The turns played from the start on, at most max. */
static s32 play(const Game* start, u8* slots, s32 max) {
    s32 count = 0;
    s32 slot;

    restore(start);
    slot = start->progress ? gameNext() : start->acting;
    while (slot >= 0 && count < max) {
        slots[count++] = slot;
        gameTurn(slot);
        if (count < max) slot = gameNext();
    }
    return count;
}

static int battles(void) {
    static Game start;

    for (battle = 0; battle < BATTLES; battle++) {
        PcTurnClock clock;
        PcTurnClock before;
        u8 slots[TURNS + 1];
        u8 sure[TURNS + 1];
        u8 few[TURNS];
        u8 fewSure[TURNS];
        s32 certain;
        s32 count;
        s32 i;

        makeBattle();
        keep(&start);
        battleGetSlotStatusSub_currentBattleEntity = NULL;
        draws = 0;
        memset(&clock, 0, sizeof clock);
        pcTurnClockRead(&clock);
        memcpy(&before, &clock, sizeof clock);
        slots[TURNS] = sure[TURNS] = 0xEE;
        count = pcTurnForecast(&clock, slots, sure, TURNS);
        CHECK(count >= 0 && count <= TURNS && slots[TURNS] == 0xEE && sure[TURNS] == 0xEE);
        CHECK(memcmp(&before, &clock, sizeof clock) == 0);
        CHECK(clock.acting == (start.progress ? -1 : start.acting) && clock.forced == start.forced - 1);
        /* nothing of the game's has changed, and nothing was rolled */
        CHECK(unchanged(&start));
        CHECK(draws == 0 && battleGetSlotStatusSub_currentBattleEntity == NULL);

        /* a shorter list is the same list's beginning */
        CHECK(pcTurnForecast(&clock, few, fewSure, 0) == 0);
        i = pcTurnForecast(&clock, few, fewSure, 3);
        CHECK(i == (count < 3 ? count : 3));
        CHECK(memcmp(few, slots, i) == 0 && memcmp(fewSure, sure, i) == 0);

        /* sure from the top down; who acts and who a script has called always are */
        for (certain = 0; certain < count && sure[certain]; certain++) {
        }
        for (i = certain; i < count; i++) CHECK(!sure[i]);
        CHECK(certain >= !start.progress + (start.forced != 0));
        if (start.forced) CHECK(slots[!start.progress] == start.forced - 1);

        die = MIDDLE;
        CHECK(play(&start, few, TURNS) == count && memcmp(few, slots, count) == 0);
        die = -1;
        for (i = 0; i < PLAYS; i++) {
            CHECK(play(&start, few, certain) == certain && memcmp(few, slots, certain) == 0);
        }

        seen.acting += !start.progress;
        seen.forced += start.forced != 0;
        seen.slow += slowRate;
        seen.ended += count < TURNS;
        seen.sure += certain;
        seen.later += count - certain;
    }
    battle = -1;
    die = MIDDLE;
    slowRate = 0;
    CHECK(seen.acting > 500 && seen.forced > 200 && seen.slow > 500 && seen.ended > 100 && seen.called > 500);
    CHECK(seen.items > 500 && seen.wornOff > 500 && seen.later > 10000 && seen.sure > 10000);
    return 0;
}

/* Fighters with these waits; the others take no turn. */
static void quiet(PcTurnClock* clock) {
    s32 i;

    memset(clock, 0, sizeof *clock);
    memset(clock->ready, 0xFF, sizeof clock->ready);
    memset(clock->speed, 1, sizeof clock->speed);
    for (i = 0; i < SLOTS; i++) clock->order[i] = i;
    clock->acting = clock->forced = -1;
}

static void waits(PcTurnClock* clock, s32 slot, s32 wait, s32 low, s32 after, s32 high) {
    clock->ready[slot] = 0;
    clock->wait[slot] = wait;
    clock->low[slot] = low;
    clock->after[slot] = after;
    clock->high[slot] = high;
}

static int listIs(const PcTurnClock* clock, const char* list, const char* marks) {
    u8 slots[TURNS];
    u8 sure[TURNS];
    s32 count = strlen(list);
    s32 i;

    if (pcTurnForecast(clock, slots, sure, count) != count) return 0;
    for (i = 0; i < count; i++) {
        if (slots[i] != list[i] - '0' || sure[i] != (marks[i] == '+')) return 0;
    }
    return 1;
}

/* Where "sure" ends, by hand. */
static int marks(void) {
    PcTurnClock clock;

    /* 0 comes back at 17 to 24, after 1 (16) but perhaps before 3 (18). What follows is a guess, even 4's place. */
    quiet(&clock);
    waits(&clock, 0, 0, 17, 20, 24);
    waits(&clock, 1, 16, 97, 100, 104);
    waits(&clock, 3, 18, 97, 100, 104);
    waits(&clock, 4, 62, 197, 200, 204);
    clock.ready[0] = 1;
    clock.acting = 0;
    CHECK(listIs(&clock, "0130004", "++-----"));
    /* At 20 to 27 it is sure to come after 3, and again at 40 to 54 before 4 (62), then perhaps: at 60 to 81. */
    waits(&clock, 0, 0, 20, 23, 27);
    clock.ready[0] = 1;
    CHECK(listIs(&clock, "0130040", "+++++--"));
    /* A command that costs more: 20 to 45, still between 3 and 4; the turn after that is a guess. */
    clock.high[0] = 45;
    CHECK(listIs(&clock, "0130040", "++++---"));
    /* Whoever comes up in the same step: the random order's next one is first, from the entry on. */
    waits(&clock, 3, 16, 97, 100, 104);
    CHECK(listIs(&clock, "013", "+++"));
    clock.entry = 2;
    CHECK(listIs(&clock, "031", "+++"));
    /* Two steps a picture: 15 and 16 come up together. With one or two nobody knows. */
    waits(&clock, 1, 15, 97, 100, 104);
    CHECK(listIs(&clock, "013", "+++"));
    clock.late = clock.mostLate = 1;
    CHECK(listIs(&clock, "031", "+--"));

    /* What ends with its second turn: slowed until then, 5 waits twice as long. */
    quiet(&clock);
    waits(&clock, 5, 10, 10, 10, 10);
    waits(&clock, 6, 25, 100, 100, 100);
    clock.slowed[5] = 1;
    clock.slowTurns[5] = 2; /* 20, 40, 50, 60 */
    CHECK(listIs(&clock, "56555", "+++++"));
    clock.slowTurns[5] = 1; /* 20, 30 */
    clock.wait[6] = 31;
    CHECK(listIs(&clock, "5565", "++++"));
    clock.slowTurns[5] = 0; /* for good: 20, 40 */
    CHECK(listIs(&clock, "565", "+++"));
    return 0;
}

/* A hasted fighter's odd timer passes 0 for ever; an even one ends, and so does an odd one without haste. */
static int timers(void) {
    static const struct {
        u8 hasted, timer;
        s32 turns;
    } cases[] = {{0, 7, 1}, {0, 8, 1}, {1, 8, 1}, {1, 7, 0}, {1, 0, 1}, {0, 0, 1}};
    u32 c;

    for (c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        PcTurnClock clock;
        u8 slot;
        u8 sure;

        memset(&battleEntities, 0, sizeof battleEntities);
        memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
        memset(isEntityReadyForBattle, 0, sizeof isEntityReadyForBattle);
        makeBattleTimeProgress = 1;
        bBattleTickMode1 = 0;
        isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
        isBattleSlotFilled.mC_randomTurnOrder[6] = 4;
        battleSlotStatusVar0.m16_numTicksBeforeReady[4] = 5;
        battleEntities.m0_entities[4].m0_base.m7C_statusFlags[0] = 0x2000;
        battleEntities.m0_entities[4].m0_base.m84_statusFlags2[1] = cases[c].hasted ? 0x8000 : 0;
        battleEntities.m0_entities[4].m15C_statusTimers[0] = cases[c].timer;
        pcTurnClockRead(&clock);
        CHECK(pcTurnForecast(&clock, &slot, &sure, 1) == cases[c].turns);
        CHECK(gameNext() == (cases[c].turns ? 4 : -1));
        if (cases[c].turns) CHECK(slot == 4 && sure == 1);
    }
    return 0;
}

/* The wait after a turn: a member on foot, one in a Gear, an enemy, and an enemy that is a Gear, with a command that
 * costs nothing and one that costs this much. */
static int nextWaits(void) {
    static const struct {
        u8 slot, inGear;
    } who[] = {{1, 0}, {1, 0x80}, {5, 0}, {5, 0x80}};
    enum { COSTS = 6 };
    static const s8 costs[COSTS] = {0, 1, 2, 9, 127, -1};
    u8* index = &battleEntities.m5FC2_battleGetSlotStatusSub_current28Index;
    u32 w;

    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    isBattleSlotFilled.m0_isBattleSlotFilled[1] = 1;
    battleEntities.m0_entities[1].m0_base.m7A_commandEnabledBF = 0x100;
    for (w = 0; w < sizeof who / sizeof who[0]; w++) {
        s32 slot = who[w].slot;
        s32 party = slot < 3;
        sBattleEntity* e = &battleEntities.m0_entities[slot];
        s16* last = &battleSlotStatusVar0.m0_battleSlotStatusVar0[slot];
        s32 agility;

        for (agility = 0; agility < 0x100 * COSTS; agility++) {
            s32 low = 0x100;
            s32 high = -1;
            s32 set[2][8]; /* free, and at this cost */
            PcTurnClock clock;
            s8 cost = costs[agility >> 8];
            s32 i;

            /* the other agility is one the rule must not take */
            e->m15A_flags = who[w].inGear;
            e->m0_base.m5A_agility = party && who[w].inGear ? agility + 7 : agility;
            e->mA4_gear.m98_agility = party && who[w].inGear ? agility : agility + 7;
            if (party) {
                rowOf(slot, 0, 19)->m0_flags = rowOf(slot, 1, 41)->m0_flags = 1;
                rowOf(slot, 0, 19)->m27_agilityPenalty = rowOf(slot, 1, 41)->m27_agilityPenalty = cost;
            }
            for (die = 0; die < 8; die++) {
                *index = 0;
                set[0][die] = battleGetSlotStatusSub(slot, 0);
                *index = who[w].inGear ? 41 : 19;
                set[1][die] = battleGetSlotStatusSub(slot, 0);
                for (i = 0; i < 2; i++) {
                    if (set[i][die] < low) low = set[i][die];
                    if (set[i][die] > high) high = set[i][die];
                }
            }
            for (die = 0; die < 8; die++) {
                s32 wait = pcTurnNextWait((u8)agility, party ? cost : 0, party);

                CHECK(set[1][die] == wait + MIDDLE - die);
                *last = set[1][die];
                pcTurnClockRead(&clock);
                CHECK(clock.low[slot] == low && clock.high[slot] == high);
                /* the last command's cost shows in its wait, unless the free one's could be the same */
                if (set[0][die] - set[1][die] > 7 || set[1][die] - set[0][die] > 7 || set[0][die] == set[1][die]) {
                    CHECK(clock.after[slot] == wait);
                }
            }
        }
    }
    die = MIDDLE;
    return 0;
}

/* A member on foot who can call their Gear can wait as it does; and a monster that answers in a member's turn. */
static int gearAndAnswer(void) {
    sBattleEntity* e = &battleEntities.m0_entities[2];
    u16* learned = &gameState.m16C0_abilities[9 - 2].m0_unlockedAbilitiesBitField[3];
    PcTurnClock clock;

    memset(&battleEntities, 0, sizeof battleEntities);
    isBattleSlotFilled.m0_isBattleSlotFilled[2] = 1;
    e->m0_base.m5A_agility = 10;
    e->mA4_gear.m98_agility = 4;
    rowOf(2, 1, 0)->m0_flags = 1;
    rowOf(2, 1, 0)->m27_agilityPenalty = 1;
    /* Costs that don't count: an empty row's, and the last Ether's while only the others are learned. */
    rowOf(2, 1, 20)->m27_agilityPenalty = 3;
    rowOf(2, 1, 36)->m27_agilityPenalty = 3;
    rowOf(2, 1, 36)->m0_flags = 1;
    *learned = 0xFFFE;
    e->m0_base.m7A_commandEnabledBF = 0x400; /* only Combo is blocked */
    pcTurnClockRead(&clock);
    CHECK(clock.after[2] == 165 - 90 && clock.low[2] == 165 - 90 - 3 && clock.high[2] == 165 - 27 + 4);
    *learned = 1;
    pcTurnClockRead(&clock);
    CHECK(clock.after[2] == 165 - 90 && clock.low[2] == 165 - 90 - 3 && clock.high[2] == 165 - 9 + 4);
    e->m0_base.m7A_commandEnabledBF = 0x100; /* only Call Gear is blocked */
    pcTurnClockRead(&clock);
    CHECK(clock.after[2] == 165 - 90 && clock.low[2] == 165 - 90 - 3 && clock.high[2] == 165 - 90 + 4);

    /* An item after another's Gear command: the game reads on past the 38 rows, into the Gears' first ones. */
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = 38;
    battleEntities.m2228_mechaBattleStats[0][0].m27_agilityPenalty = 2;
    die = 0;
    CHECK(battleGetSlotStatusSub(2, 0) == 165 - 72 + 4);
    die = MIDDLE;
    pcTurnClockRead(&clock);
    CHECK(clock.high[2] == 165 - 72 + 4);

    makeBattleTimeProgress = 0;
    battleTickMain_var2 = 1;
    vars.m2D3_currentEntityTurn = 7;
    pcTurnClockRead(&clock);
    CHECK(clock.acting == 1);
    makeBattleTimeProgress = 1;
    pcTurnClockRead(&clock);
    CHECK(clock.acting == -1);
    return 0;
}

/* The order holds still while a turn runs. Each call is a picture. */
static PcTurnClock seenClock;
static u16 seenShown;
static void picture(const PcTurnClock* now, u16 shown, s32 vsyncs) {
    seenClock = *now;
    seenShown = shown;
    g_playTimeInVsync += vsyncs;
    pcTurnHold(&seenClock, &seenShown);
}
static int shows(const PcTurnClock* clock, u16 shown) {
    return memcmp(&seenClock, clock, sizeof *clock) == 0 && seenShown == shown;
}

static int holds(void) {
    PcTurnClock first; /* a turn's first picture */
    PcTurnClock now;
    s32 i;

    quiet(&now);
    for (i = 0; i < 6; i++) waits(&now, i, 20 + i, 97, 100, 104);
    g_playTimeInVsync = 5000;

    /* The first call ever in the middle of a turn (a state from before this, the order switched on): what is there. */
    now.acting = 4;
    now.ready[2] = 0xFF;
    picture(&now, 0x3B, 1);
    CHECK(shows(&now, 0x3B));
    first = now;
    now.ready[1] = 0xFF; /* from then on it holds */
    picture(&now, 0x39, 1);
    CHECK(shows(&first, 0x3B));
    now.acting = -1;
    picture(&now, 0x39, 1);
    CHECK(shows(&now, 0x39));
    now.wait[0]--; /* between turns it goes along */
    picture(&now, 0x39, 1);
    CHECK(shows(&now, 0x39));

    /* An enemy's turn: 0 falls, 5 is slowed, 1 is brought back, its own next wait is set, and it takes another form. */
    now.acting = 3;
    first = now;
    picture(&now, 0x39, 2);
    CHECK(shows(&first, 0x39));
    now.ready[0] = 0xFF;
    now.slowed[5] = 1;
    now.ready[1] = 0;
    now.wait[1] = 90;
    now.wait[3] = 70;
    now.who[3] = 9;
    now.forced = 3;
    picture(&now, 0x3A, 1);
    CHECK(shows(&first, 0x39));
    for (i = 0; i < 6; i++) now.wait[i] = 40 + i; /* a script rolls every wait anew */
    picture(&now, 0x3A, 30);
    CHECK(shows(&first, 0x39));
    now.acting = -1;
    picture(&now, 0x3A, 1);
    CHECK(shows(&now, 0x3A));

    /* The same fighter again, right after it. */
    now.acting = 3;
    now.forced = -1;
    now.wait[4]--;
    first = now;
    picture(&now, 0x3A, 1);
    CHECK(shows(&first, 0x3A));
    now.ready[4] = 0xFF;
    picture(&now, 0x2A, 1);
    CHECK(shows(&first, 0x3A));

    /* A long time without a picture: the others' waits stand still, so it is still that turn. */
    now.wait[3] = 55;
    picture(&now, 0x2A, 1000);
    CHECK(shows(&first, 0x3A));
    /* The order was off, and now the same fighter has another turn. */
    now.wait[5]--;
    picture(&now, 0x2A, 1000);
    CHECK(shows(&now, 0x2A));
    first = now;
    /* An earlier turn: a state from when the order was off. */
    now.wait[5] += 40;
    now.ready[4] = 0;
    picture(&now, 0x3A, -3000);
    CHECK(shows(&now, 0x3A));
    /* Another battle, by chance with the same waits. */
    now.order[0] = 1;
    now.order[1] = 0;
    picture(&now, 0x7FF, 2000);
    CHECK(shows(&now, 0x7FF));
    /* Another's turn without a picture between them. */
    now.acting = 5;
    now.wait[0]--;
    picture(&now, 0x2A, 1);
    CHECK(shows(&now, 0x2A));
    return 0;
}

/* The clock runs for so many pictures, one in every so many of them late. Then somebody has a turn, in which late ones
 * say nothing. mostLate stays what it was until that turn is over. */
static int runs(PcTurnClock* now, s32 pictures, s32 every, u8 before) {
    s32 i;

    now->acting = -1;
    for (i = 0; i < pictures; i++) {
        now->extra = every && i % every == 0;
        picture(now, 0x3F, 1);
        CHECK(seenClock.mostLate == before);
    }
    now->acting = 2;
    for (i = 0; i < 100; i++) {
        now->extra = 4;
        picture(now, 0x3F, 1);
        CHECK(seenClock.mostLate == before);
    }
    now->acting = -1;
    now->extra = 0;
    picture(now, 0x3F, 1);
    return 0;
}

static int slowDevice(void) {
    PcTurnClock now;

    /* 1 is ready a step before 0, whom the random order puts first: in a late picture 0 goes before 1. */
    quiet(&now);
    waits(&now, 0, 21, 97, 100, 104);
    waits(&now, 1, 20, 97, 100, 104);
    /* A saved preference on a fast device must not dim either turn while pacing is suspended. */
    for (int active = 0; active <= 1; active++) {
        PcTurnClock read;
        slowRate = active;
        suspended = !active;
        spriteCallback2Var4 = 2;
        pcTurnClockRead(&read);
        now.mostLate = read.mostLate;
        CHECK(ps1timeFrameRateOn() && listIs(&now, "10", active ? "--" : "++"));
        CHECK(read.late == (active ? 2 : 0));
    }
    slowRate = suspended = spriteCallback2Var4 = now.mostLate = 0;
    if (runs(&now, 59, 0, 0)) return 1;
    CHECK(seenClock.mostLate == 0);
    if (runs(&now, 59, 5, 0)) return 1; /* 12 of 60 */
    CHECK(seenClock.mostLate == 0 && listIs(&seenClock, "10", "++"));
    if (runs(&now, 59, 4, 0)) return 1; /* 15 */
    CHECK(seenClock.mostLate == 4 && listIs(&seenClock, "10", "--"));
    if (runs(&now, 59, 9, 4)) return 1; /* 7: not seldom enough */
    CHECK(seenClock.mostLate == 4);
    now.mostLate = 4; /* the PS1 frame rate for a while: its pictures say nothing about the device */
    if (runs(&now, 200, 1, 4)) return 1;
    now.mostLate = 0;
    if (runs(&now, 59, 12, 4)) return 1; /* 5 */
    CHECK(seenClock.mostLate == 0);
    return 0;
}
#endif

int main(void) {
#ifndef _WIN32
    if (holds() || slowDevice() || battles() || marks() || timers() || nextWaits() || gearAndAnswer()) return 1;
    printf("turnforecasttest: %d battles, %d sure turns, %d estimates\n", BATTLES, seen.sure, seen.later);
#endif
    printf("turnforecasttest: %d checks passed\n", checks);
    return 0;
}
