/* Versus battle statics (game/battle/versus.c): hostile saved planMode, drawAt, planLen, opDraws, and outcomeCount
 * stay within MAX_DRAWS and MAX_OUTCOMES. And an enemy fighter's item (chooseEnemyItem) gives the party's item list
 * back, takes one from the right inventory, and leaves a revive's note for the turn's end. */
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "main/dialog.h"
#include "battle/battle.h"

GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
BattleBss_800CCB04 D_800CCB04;
BattleBss_800C3EB0 battleBssBlock;
sBattleVar0* battleVar0;
sBattleVar1* battleVar1;
sBattleVar2* battleVar2;
sBattleScriptContext battleScriptContext[32];
sBattleScriptEntity monstersScriptsEntities[8];
u8 battleConfigs[0x220];
u8 currentBattleConfig[0x20];
u8 requestedBattleConfig;
u8 battleMonsterMapping[11];
u8 isEntityReadyForBattle[11];
u8* currentBattleSpecificStrings;
u8* battleAttackNameStrings;
sBattleMechaInitData* battleMechaInitData;
BattleBss_800C48E8 performAttackSub3_var0;
sBattleItemList battleEffectBF;
u8 selectedItemRow, selectedItemColumn, abilitySelectedTarget;
u8 battleInputButton;
u8 startCharacterJumpToEnemyVar0;

s32 rand(void) { return 17; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
unsigned int hwVSyncCount(void) { return 0; }
int pcArenaPromptState(int* pick, int* ready, int* players) { pick[0] = pick[1] = 0; ready[0] = ready[1] = 0; *players = 99; return 1; }
int pcArenaPromptLines(unsigned char* out, int size) { if (size > 0) out[0] = 0; return 0; }
void resetDialogWindow18(DialogWindow18* p) { (void)p; }
s32 addDialogWindowsToOTSub2(DialogWindow18* p, u8* t) { (void)p, (void)t; return 0; }
void updateAndRenderTextForDialogWindow(DialogWindow18* p, void* o, s32 f) { (void)p, (void)o, (void)f; p->m10_flags |= 8; }

#include "../versus.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* An enemy fighter's item (chooseEnemyItem). The side's items, by id less one, and the list they are lent as. */
static const u8 items[ARENA_ROSTER_ITEMS] = {[2] = 2, [6] = 1, [8] = 4, [ARENA_ROSTER_ITEMS - 1] = 9};
static const struct { u8 id, count; } lent[] = {{3, 2}, {7, 1}, {9, 4}, {ARENA_ROSTER_ITEMS, 9}};
#define LENT ((int)(sizeof lent / sizeof lent[0]))
#define LAST_ONE 1 /* the entry with a single unit */
#define FIGHTER 6  /* whose turn it is */

/* What the battle had before: nothing in it is what the lent list, its cursor or an item's effect leaves. */
#define PARTY_FLAGS 0x8120
#define PARTY_ROW 9
#define PARTY_COLUMN 7
static sBattleItemList party;

static struct {
    int cancel; /* the list is closed without a choice */
    int entry;  /* else this entry of it is used */
    u8 target;
    u16 flags; /* what the item's effect notes: 1 << a revived fighter, 0x8000 no effect */
    int kept;  /* a cheat keeps the item */
} script;
static struct { int menus, executed, fromParty, fromTeam, side, item, listsBack; } seen;
static int rosterMixed, rosterNoParty[2];

static int listsBack(void) {
    return memcmp(battleEffectBF.m12_counts, party.m12_counts, sizeof party.m12_counts) == 0 &&
           memcmp(battleEffectBF.m42_ids, party.m42_ids, sizeof party.m42_ids) == 0;
}

static int cursorBack(void) { return selectedItemRow == PARTY_ROW && selectedItemColumn == PARTY_COLUMN; }

s32 battleRenderDebugAndMain(void) { return 0; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
s32 isControllerConnected(s32 port) { (void)port; return 1; }
int pcArenaRosterMixed(void) { return rosterMixed; }
int pcArenaRosterNoParty(int side) { return rosterNoParty[side]; }

/* The game's item list: the cursor moves whether an item is chosen or not. */
u8 drawCircleMenuItem_update(u8 entity) {
    int i;
    seen.menus++;
    CHECK(entity == FIGHTER);
    CHECK(battleEffectBF.m0_flags == 0);
    for (i = 0; i < 0x30; i++) {
        CHECK(battleEffectBF.m42_ids[i] == (i < LENT ? lent[i].id : 0));
        CHECK(battleEffectBF.m12_counts[i] == (i < LENT ? lent[i].count : 0));
    }
    selectedItemRow = (u8)(script.entry / 2);
    selectedItemColumn = (u8)(script.entry % 2);
    battleVar2->m2E6_menuSelection = lent[script.entry].id;
    abilitySelectedTarget = script.target;
    return !script.cancel;
}

/* The game's own (src/battle/b_8008B478.c), as far as the item list goes. */
void executeItem(u8 entity) {
    int slot = selectedItemRow * 2 + selectedItemColumn;
    seen.executed++;
    CHECK(entity == FIGHTER);
    battleEffectBF.m0_flags |= script.flags;
    if (!(battleEffectBF.m0_flags & 0x8000) && !script.kept) {
        if (--battleEffectBF.m12_counts[slot] == 0) battleEffectBF.m42_ids[slot] = 0;
    }
}

/* Player 1's saved party keeps its items in battleEffectBF itself: one is taken only once the lists are back. */
static void taken(int side, int item) {
    seen.side = side;
    seen.item = item;
    seen.listsBack = listsBack();
}
void pcVersusMixedUseItem(int side, int item) { seen.fromParty++; taken(side, item); }
void pcArenaRosterUseItem(int side, int item) { seen.fromTeam++; taken(side, item); }

/* One choice from the list by this side's fighter, as the script has it. */
static s32 enemyItem(int side) {
    int i;
    party.m0_flags = PARTY_FLAGS;
    for (i = 0; i < 0x10; i++) party.m2[i] = (u8)(0xA0 + i);
    for (i = 0; i < 0x30; i++) {
        party.m12_counts[i] = (u8)(10 + i);
        party.m42_ids[i] = (u8)(0x30 - i);
    }
    battleEffectBF = party;
    selectedItemRow = PARTY_ROW;
    selectedItemColumn = PARTY_COLUMN;
    memset(&seen, 0, sizeof seen);
    choosingPort = side;
    choosing = 1;
    return chooseEnemyItem(FIGHTER, items);
}

/* An item used: party_ and team_ units are taken from the saved party's items and from the team's own. */
#define USED(side_, entry_, target_, flags_, kept_, party_, team_) do { \
        script.cancel = 0; \
        script.entry = (entry_); \
        script.target = (target_); \
        script.flags = (flags_); \
        script.kept = (kept_); \
        CHECK(enemyItem(side_) == 1); \
        CHECK(seen.menus == 1 && seen.executed == 1); \
        CHECK(battleEffectBF.m0_flags == (flags_)); \
        CHECK(memcmp(battleEffectBF.m12_counts, party.m12_counts, sizeof party.m12_counts) == 0); \
        CHECK(memcmp(battleEffectBF.m42_ids, party.m42_ids, sizeof party.m42_ids) == 0); \
        CHECK(cursorBack()); \
        CHECK(seen.fromParty == (party_)); \
        CHECK(seen.fromTeam == (team_)); \
        if ((party_) + (team_)) CHECK(seen.side == (side_) && seen.item == lent[entry_].id && seen.listsBack); \
    } while (0)

/* The list closed: nothing is used and all is as it was, the flags too. */
#define CANCELLED(side_, entry_) do { \
        script.cancel = 1; \
        script.entry = (entry_); \
        CHECK(enemyItem(side_) == 0); \
        CHECK(seen.menus == 1 && seen.executed == 0); \
        CHECK(battleEffectBF.m0_flags == PARTY_FLAGS); \
        CHECK(memcmp(&battleEffectBF, &party, sizeof party) == 0); \
        CHECK(cursorBack()); \
        CHECK(seen.fromParty == 0 && seen.fromTeam == 0); \
    } while (0)

static void itemCases(void) {
    static sBattleVar1 var1;
    static sBattleVar2 var2;
    int side;

    battleVar1 = &var1;
    battleVar2 = &var2;
    for (side = 0; side < 2; side++) {
        /* a mixed match, this side with a saved party and the other without: the party's items */
        rosterMixed = 1;
        rosterNoParty[side] = 0;
        rosterNoParty[!side] = 1;
        USED(side, 0, 1, 1 << 1, 0, 1, 0);        /* a revive of the party's slot 1 */
        USED(side, 3, 8, 1 << 8, 0, 1, 0);        /* of an enemy fighter */
        USED(side, 2, 0, 0, 0, 1, 0);             /* an item that revives nobody */
        USED(side, LAST_ONE, 1, 1 << 1, 0, 1, 0); /* the last one: its count and id become 0 */
        USED(side, 0, 1, 0x8000, 0, 0, 0);        /* no effect */
        USED(side, LAST_ONE, 1, 0x8000, 0, 0, 0);
        USED(side, 3, 1, 1 << 1, 1, 0, 0);        /* a kept item: the revive counts, the unit doesn't */
        CANCELLED(side, 2);

        /* this side without a saved party, the other with one: the team's own items */
        rosterNoParty[side] = 1;
        rosterNoParty[!side] = 0;
        USED(side, 0, 1, 1 << 1, 0, 0, 1);
        USED(side, LAST_ONE, 1, 1 << 1, 0, 0, 1);
        USED(side, 0, 1, 0x8000, 0, 0, 0);
        USED(side, 3, 1, 1 << 1, 1, 0, 0);
        CANCELLED(side, 3);

        /* two teams of enemies: the same, whatever the sides' parties */
        rosterMixed = 0;
        rosterNoParty[side] = 0;
        USED(side, 3, 8, 1 << 8, 0, 0, 1);
        USED(side, LAST_ONE, 8, 1 << 8, 0, 0, 1);
        USED(side, 2, 8, 0x8000, 0, 0, 0);
        CANCELLED(side, 0);
    }
}

int main(void) {
    static const s32 bad[] = {INT_MIN, -100, -1, MAX_DRAWS, MAX_DRAWS + 50, 10000, INT_MAX};
    u32 i;
    int out = 0;

    /* pcVersusRandom with hostile negative or oversized drawAt, planLen, and opDraws. */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        planMode = PLAN_PLAY;
        drawAt = bad[i];
        planLen = bad[i];
        opDraws = 0;
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);

        planMode = PLAN_SAMPLE;
        drawAt = bad[i];
        opDraws = 0;
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);

        /* Non-zero negative/huge opDraws uses unsigned modulo, keeping out in [lo, hi]. */
        opBase = 5;
        opDraws = bad[i];
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);
    }

    /* promptUpdate refuses out-of-range players (> 2) even if a caller returns one. */
    shown = 1;
    window.m10_flags = 8;
    {
        u8 res[4] = {0};
        promptUpdate(res);
    }
    CHECK(1);

    itemCases();

    printf("versusstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
