/* Who acts next in battle (port/src/game/main/turnorder.c) against the game's own clock. Some thousand made-up
 * battles are written into the game's variables and read by port/src/game/battle/turnclock.h; then the game's
 * battleTimeProgress() and updateTicksEndOfTurn() play them on, one step at a time, with the pick of
 * battleTickGameplay() after each. With the middle die the whole list has to come up in order; with random dice
 * what the game had fixed already. Then the wait after a turn against battleGetSlotStatusSub() over all eight
 * dice, the log's line, and the switch. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_turnorder.h"
#include "test/env.h"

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
u8 makeBattleTimeProgress;
u8 bBattleTickMode1;
static sBattleVar2 vars;
sBattleVar2* battleVar2 = &vars;
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattle800CDD40Sub* currentEntityBattleStats;
u16 partySavedCommandEnabledBF[16];
void battleTimeProgress(void);
void updateTicksEndOfTurn(void);

/* ---- the platform's answers ---- */

int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity; (void)gear; return NULL; }
void pcVersusSpeedLog(int entity, int wait) { (void)entity; (void)wait; }
static int online;
int netplayActive(void) { return online; }
static int inWorld;
int hwInWorld(void) { return inWorld; }

static char logged[128];
static int lines;
void pcArenaLog(const char* fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(logged, sizeof logged, fmt, ap);
    va_end(ap);
    lines++;
}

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
    u8 forced;
} Game;

static void keep(Game* g) {
    memcpy(&g->entities, &battleEntities, sizeof battleEntities);
    memcpy(&g->slots, &isBattleSlotFilled, sizeof isBattleSlotFilled);
    memcpy(&g->ticks, &battleSlotStatusVar0, sizeof battleSlotStatusVar0);
    memcpy(&g->vars, &vars, sizeof vars);
    memcpy(g->ready, isEntityReadyForBattle, sizeof g->ready);
    g->progress = makeBattleTimeProgress;
    g->forced = bBattleTickMode1;
}

static void restore(const Game* g) {
    memcpy(&battleEntities, &g->entities, sizeof battleEntities);
    memcpy(&isBattleSlotFilled, &g->slots, sizeof isBattleSlotFilled);
    memcpy(&battleSlotStatusVar0, &g->ticks, sizeof battleSlotStatusVar0);
    memcpy(&vars, &g->vars, sizeof vars);
    memcpy(isEntityReadyForBattle, g->ready, sizeof g->ready);
    makeBattleTimeProgress = g->progress;
    bBattleTickMode1 = g->forced;
}

static int unchanged(const Game* g) {
    return memcmp(&g->entities, &battleEntities, sizeof battleEntities) == 0 &&
           memcmp(&g->slots, &isBattleSlotFilled, sizeof isBattleSlotFilled) == 0 &&
           memcmp(&g->ticks, &battleSlotStatusVar0, sizeof battleSlotStatusVar0) == 0 &&
           memcmp(&g->vars, &vars, sizeof vars) == 0 && memcmp(g->ready, isEntityReadyForBattle, sizeof g->ready) == 0 &&
           g->progress == makeBattleTimeProgress && g->forced == bBattleTickMode1;
}

static void makeBattle(void) {
    s32 stopped = roll(20) == 0; /* everyone's wait stands still */
    s32 slot;
    s32 i;

    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(&battleSlotStatusVar0, 0, sizeof battleSlotStatusVar0);
    memset(&vars, 0, sizeof vars);
    memset(isEntityReadyForBattle, 0, sizeof isEntityReadyForBattle);
    bBattleTickMode1 = 0;
    for (i = 0; i < SLOTS; i++) {
        sBattleEntity* e = &battleEntities.m0_entities[i];
        u16* status = e->m0_base.m7C_statusFlags;

        /* An empty slot keeps the statuses of whoever was there. */
        e->m0_base.m5A_agility = roll(24);
        e->mA4_gear.m98_agility = roll(24);
        if (roll(3) == 0) e->m15A_flags = 0x80;
        if (roll(4) == 0) e->m0_base.m84_statusFlags2[roll(2)] = 0x8000;
        if (roll(4) == 0) status[0] |= 0x1000;
        if (roll(6) == 0) status[0] |= 0x2000;
        if (roll(12) == 0 || stopped) status[roll(2) * 2] |= 0x1080;
        e->m15C_statusTimers[0] = roll(2) ? roll(12) : roll(256);
        battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i] = roll(2);
        battleSlotStatusVar0.m16_numTicksBeforeReady[i] = 1 + (roll(2) ? roll(8) : roll(200));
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
    for (i = 0; i < SLOTS; i++) {
        s32 other = roll(i + 1);
        isBattleSlotFilled.mC_randomTurnOrder[i] = isBattleSlotFilled.mC_randomTurnOrder[other];
        isBattleSlotFilled.mC_randomTurnOrder[other] = i;
    }
    isBattleSlotFilled.mB_currentEntryInRandomTurnOrder = roll(SLOTS);

    /* Between turns any slot stands there, or a turn is going on. */
    makeBattleTimeProgress = 1;
    vars.m2D3_currentEntityTurn = roll(SLOTS + 1);
    slot = roll(SLOTS);
    if (roll(2) && isBattleSlotFilled.m0_isBattleSlotFilled[slot] && isEntityReadyForBattle[slot] != 0xFF) {
        makeBattleTimeProgress = 0;
        vars.m2D3_currentEntityTurn = slot;
        isEntityReadyForBattle[slot] = 1;
        battleSlotStatusVar0.m16_numTicksBeforeReady[slot] = 0;
    }
    slot = roll(SLOTS);
    if (roll(5) == 0 && isBattleSlotFilled.m0_isBattleSlotFilled[slot] && isEntityReadyForBattle[slot] != 0xFF) {
        bBattleTickMode1 = slot + 1;
    }
}

/* ---- the game ---- */

/* From a picture on to the next turn: the clock's step, then battleTickGameplay()'s pick (b_80070E2C.c). Whose
 * turn it is, or -1 when the clock brings nobody up. */
static s32 gameNext(void) {
    BattleBss_800D2DCC* b = &isBattleSlotFilled;
    s32 step;

    for (step = 0; step < STEPS; step++) {
        s32 i = b->mB_currentEntryInRandomTurnOrder;

        battleTimeProgress();
        if (bBattleTickMode1 != 0) {
            s32 slot = bBattleTickMode1 - 1;
            isEntityReadyForBattle[slot] = 1;
            battleSlotStatusVar0.m16_numTicksBeforeReady[slot] = 0;
            bBattleTickMode1 = 0;
            return slot;
        }
        do {
            s32 slot = b->mC_randomTurnOrder[i];
            i = i == SLOTS - 1 ? 0 : i + 1;
            if (isEntityReadyForBattle[slot] == 1) {
                b->mB_currentEntryInRandomTurnOrder = i;
                return slot;
            }
        } while (i != b->mB_currentEntryInRandomTurnOrder);
    }
    return -1;
}

/* A turn without its deeds: the clock stands, the game sets the next wait, the clock goes on (battleTickMain). */
static void gameTurn(s32 slot) {
    makeBattleTimeProgress = 0;
    vars.m2D3_currentEntityTurn = slot;
    updateTicksEndOfTurn();
    makeBattleTimeProgress = 1;
}

/* ---- the checks ---- */

static struct {
    int acting, forced, tied, ended, later, kept;
} seen;

/* The whole list, estimates too: each turn's wait is the middle one, as the forecast has it. */
static int wholeList(const Game* start, const u8* slots, const u8* sure, s32 count) {
    u32 had = 0;
    s32 at;

    die = MIDDLE;
    for (at = 0; at < count; at++) {
        s32 slot = at == 0 && !start->progress ? start->vars.m2D3_currentEntityTurn : gameNext();

        CHECK(slots[at] == slot);
        CHECK(sure[at] == !(had >> slot & 1));
        if (at == !start->progress && start->forced) CHECK(slot == start->forced - 1);
        had |= 1u << slot;
        gameTurn(slot);
    }
    if (count < TURNS) {
        CHECK(gameNext() < 0);
        seen.ended++;
    }
    return 0;
}

/* The sure ones with any dice. When each of them becomes ready is fixed; a fighter who is ready waits at most for
 * the ten others and a forced one, a step each. So who is ready twelve steps before another goes first. Closer
 * together, another's estimated turn between them can swap the two: counted, not held against the forecast. */
static int sureOnes(const Game* start, const u8* slots, const u8* sure, s32 count) {
    s32 ready[SLOTS];
    s32 place[SLOTS];
    s32 first = !start->progress;
    s32 left = 0;
    s32 kept = 1;
    s32 at;
    s32 i;

    die = -1;
    if (first) gameTurn(slots[0]);
    bBattleTickMode1 = 0;
    for (i = 0; i < SLOTS; i++) {
        ready[i] = isEntityReadyForBattle[i] == 1 ? 0 : -1;
        place[i] = -1;
    }
    for (at = 1; at <= STEPS; at++) {
        battleTimeProgress();
        for (i = 0; i < SLOTS; i++) {
            if (ready[i] < 0 && isEntityReadyForBattle[i] == 1) ready[i] = at;
        }
    }

    restore(start);
    if (first) gameTurn(slots[0]);
    for (at = first; at < count; at++) left += sure[at];
    for (at = 0; left > 0; at++) {
        s32 slot = gameNext();
        CHECK(slot >= 0);
        if (place[slot] < 0) {
            place[slot] = at;
            for (i = first; i < count; i++) left -= sure[i] && slots[i] == slot;
        }
        gameTurn(slot);
    }
    for (at = first; at < count; at++) {
        if (!sure[at] || slots[at] == start->forced - 1) continue;
        CHECK(ready[slots[at]] >= 0);
        for (i = at + 1; i < count; i++) {
            if (!sure[i]) continue;
            CHECK(ready[slots[i]] > ready[slots[at]] - 12);
            if (ready[slots[i]] >= ready[slots[at]] + 12) CHECK(place[slots[at]] < place[slots[i]]);
            if (ready[slots[i]] == ready[slots[at]]) seen.tied++;
            kept &= place[slots[at]] < place[slots[i]];
        }
    }
    seen.kept += kept;
    return 0;
}

static int battles(void) {
    static Game start;

    for (battle = 0; battle < BATTLES; battle++) {
        PcTurnClock clock;
        PcTurnClock before;
        u8 slots[TURNS + 1];
        u8 sure[TURNS + 1];
        u8 few[3];
        u8 fewSure[3];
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
        CHECK(clock.acting == (start.progress ? -1 : start.vars.m2D3_currentEntityTurn));
        CHECK(clock.forced == start.forced - 1);
        /* nothing of the game's has changed, and nothing was rolled */
        CHECK(unchanged(&start));
        CHECK(draws == 0 && battleGetSlotStatusSub_currentBattleEntity == NULL);

        /* a shorter list is the same list's beginning */
        CHECK(pcTurnForecast(&clock, few, fewSure, 0) == 0);
        i = pcTurnForecast(&clock, few, fewSure, 3);
        CHECK(i == (count < 3 ? count : 3));
        CHECK(memcmp(few, slots, i) == 0 && memcmp(fewSure, sure, i) == 0);

        seen.acting += !start.progress;
        seen.forced += start.forced != 0;
        for (i = 0; i < count; i++) seen.later += !sure[i];
        if (wholeList(&start, slots, sure, count)) return 1;
        restore(&start);
        if (sureOnes(&start, slots, sure, count)) return 1;
    }
    battle = -1;
    CHECK(seen.acting > 500 && seen.forced > 200 && seen.tied > 500 && seen.ended > 100 && seen.later > 10000);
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

/* The wait after a turn: a member on foot, one in a Gear, an enemy, and an enemy that is a Gear. */
static int nextWaits(void) {
    static const struct {
        u8 slot, inGear;
    } who[] = {{1, 0}, {1, 0x80}, {5, 0}, {5, 0x80}};
    u32 w;

    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    for (w = 0; w < sizeof who / sizeof who[0]; w++) {
        s32 party = who[w].slot < 3;
        s32 agility;

        for (agility = 0; agility < 0x100; agility++) {
            sBattleEntity* e = &battleEntities.m0_entities[who[w].slot];
            s32 low = 0x100;
            s32 high = -1;
            s32 wait = pcTurnNextWait(agility, party);
            PcTurnClock clock;

            /* the other agility is one the rule must not take */
            e->m15A_flags = who[w].inGear;
            e->m0_base.m5A_agility = party && who[w].inGear ? (u8)(agility + 7) : agility;
            e->mA4_gear.m98_agility = party && who[w].inGear ? agility : (u8)(agility + 7);
            for (die = 0; die < 8; die++) {
                s32 set = battleGetSlotStatusSub(who[w].slot, 0);
                if (set < low) low = set;
                if (set > high) high = set;
            }
            CHECK(high == low + 7);
            CHECK(wait >= low && wait <= high);
            pcTurnClockRead(&clock);
            CHECK(clock.after[who[w].slot] == wait);
        }
    }
    die = MIDDLE;
    return 0;
}

/* One line in a turn's first picture. */
static int logLine(void) {
    PcTurnClock clock;
    s32 i;

    memset(&clock, 0, sizeof clock);
    memset(clock.ready, 0xFF, sizeof clock.ready);
    memset(clock.speed, 1, sizeof clock.speed);
    for (i = 0; i < SLOTS; i++) clock.order[i] = i;
    clock.forced = -1;
    clock.ready[0] = 1;
    clock.after[0] = 20;
    clock.ready[1] = 0;
    clock.wait[1] = 5;
    clock.after[1] = 30;
    clock.ready[10] = 0;
    clock.wait[10] = 12;
    clock.after[10] = 40;

    lines = 0;
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    CHECK(lines == 0);
    clock.acting = 0;
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    /* by hand: 1 at step 5, 10 at 12, 0 at 20, 1 at 35, 0 at 40, 10 at 52, 0 at 60 */
    CHECK(strcmp(logged, "turn order: slot 0 acts, then 1 10 (0) (1) (0) (10) (0)") == 0);
    pcTurnOrderLog(&clock); /* the same turn's next pictures */
    clock.acting = 10;      /* an enemy's answer at its end */
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    inWorld = 1; /* a preview over the paused battle, and back */
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    inWorld = 0;
    clock.acting = 0;
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    clock.acting = 0;
    clock.ready[1] = clock.ready[10] = 0xFF;
    clock.still[0] = 1;
    pcTurnOrderLog(&clock);
    CHECK(lines == 2 && strcmp(logged, "turn order: slot 0 acts, then nobody") == 0);
    return 0;
}

/* XG_TURN_ORDER is read once; online it is off. */
static int turnedOn(void) {
    testSetEnv("XG_TURN_ORDER", "1");
    CHECK(pcGameplayTurnOrder() == 1);
    online = 1;
    CHECK(pcGameplayTurnOrder() == 0);
    online = 0;
    testSetEnv("XG_TURN_ORDER", "0");
    CHECK(pcGameplayTurnOrder() == 1);
    return 0;
}

static int turnedOff(const char* value) {
    testSetEnv("XG_TURN_ORDER", value);
    CHECK(pcGameplayTurnOrder() == 0);
    return 0;
}
#endif

int main(int argc, char** argv) {
#ifndef _WIN32
    if (argc > 1) {
        if (turnedOff(argv[1])) return 1;
    } else {
        if (battles() || timers() || nextWaits() || logLine() || turnedOn()) return 1;
        printf("turnordertest: %d battles, %d with every sure turn in order whatever the dice\n", BATTLES, seen.kept);
    }
#else
    (void)argc;
    (void)argv;
#endif
    printf("turnordertest: %d checks passed\n", checks);
    return 0;
}
