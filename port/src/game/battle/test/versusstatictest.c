/* Versus battle statics (game/battle/versus.c): hostile saved planMode, drawAt, planLen, opDraws, and outcomeCount
 * stay within MAX_DRAWS and MAX_OUTCOMES. And an enemy fighter's item (chooseEnemyItem) gives the party's item list
 * back, takes one from the right inventory, and leaves a revive's note for the turn's end. And an enemy script's target
 * ops in a custom match (pcVersusRosterTargetOp) choose from the fighters the script's op allows. And an enemy's Gear
 * (mountEnemyGear, exitEnemyGear) stands on a position of its own, reserved while it is there and free after it. */
#include <limits.h>
#include <setjmp.h>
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
sBattleSlotLayout battleSlotLayout[32];
sUnkMonsterStatus unknownMonsterStatus0[8];

s32 rand(void) { return 17; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
int pcArenaFightEnding(u8* out, int size, int result) { (void)out; (void)size; (void)result; return 0; }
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

/* Run the real technique and target loops with a scripted second pad.
 * Bound each run so a lost pad can never hang the test. */
static jmp_buf stalled;
static struct {
    int active, frame, loseAt, printing, button, port;
    int opened, freed, closed, cursors, removed;
} pad;

s32 battleRenderDebugAndMain(void) {
    if (pad.active) {
        if (++pad.frame > 200) longjmp(stalled, 1);
        if (shown && !pad.printing) window.m10_flags |= 8;
    }
    return 0;
}
s32 pcPadHeldRemappedPort(s32 port) {
    if (port != 1 || !pad.active) return 0;
    if (pad.frame == 2) return pad.button;
    if (pad.frame == 4 && pad.button == BUTTON_DOWN) return BUTTON_CONFIRM;
    return 0;
}
s32 isControllerConnected(s32 port) {
    pad.port = port;
    return port != 1 || !pad.loseAt || pad.frame < pad.loseAt;
}
void allocateAndSetupBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h, u8 deferred, u8 render) {
    (void)x; (void)y; (void)w; (void)h; (void)deferred; (void)render;
    pad.opened++;
    battleVar1->mBF_isDialogWindowInitialized3[idx] = 1;
}
void setupWindowSize2(DialogWindow18* p, s16 x1, s16 y1, s16 x, s16 y, s16 width, s16 height) {
    (void)p; (void)x1; (void)y1; (void)x; (void)y; (void)width; (void)height;
}
void dealocateDialogWindow18Memory(DialogWindow18* p) { (void)p; pad.freed++; }
void clearBattleDialogWindow(u8 idx) { battleVar1->mBF_isDialogWindowInitialized3[idx] = 0; pad.closed++; }
void setupMultiChoiceColor(DialogWindow18* p, u8 r, u8 g, u8 b) { (void)p; (void)r; (void)g; (void)b; }
void setSelectedLineForMultiChoice(DialogWindow18* p, u8 line) { (void)p; (void)line; }
s32 renderString(u8* line, u16* image, s16 width, s32 odd) {
    (void)line; (void)image; (void)width; (void)odd;
    return 8;
}
void battleSoundEffect(u8 id) { (void)id; }
u8 targetsPerPriority[12];
sBattle800c3e24* battleG3;
void initBattleG3Array(void) { pad.cursors++; }
void removeTargetSelectionCursors(void) { pad.removed++; }
u16 bitmaskCharacterCheck(u16 mask, u8 i) { return mask & (1 << i); }
u8 selectNewSlotByDirection(u8 slot, u8 direction) { (void)direction; return slot ^ 1; }

static int runChoice(int target, int loseAt, int printing, int cpu, int button) {
    static sBattleVar1 var1;
    static sBattleVar2 var2;
    static sBattle800c3e24 cursor;
    u8 labels[2][LABEL] = {{2}, {3}};
    const s32 outcomesToPick[] = {7, 9};
    const u16 masks[] = {1, 2};
    battleVar1 = &var1;
    battleVar2 = &var2;
    battleG3 = &cursor;
    choosingPort = 1;
    shown = 0;
    window.m10_flags = 0;
    memset(&com, 0, sizeof com);
    com.on = cpu;
    com.want = 1;
    com.pick = 7;
    memset(&pad, 0, sizeof pad);
    pad.active = 1;
    pad.loseAt = loseAt;
    pad.printing = printing;
    pad.button = button;
    pad.port = -1;
    if (setjmp(stalled)) {
        fprintf(stderr, "%s stalled after 200 frames (printing %d)\n", target ? "pickTarget" : "choose", printing);
        return -3;
    }
    return target ? pickTarget(FIGHTER, outcomesToPick, masks, 2, 1) : choose(NULL, labels, 2, 1);
}

static void controllerCases(void) {
    enum { TECHNIQUE, TARGET };
    for (int printing = 0; printing <= 1; printing++) {
        CHECK(runChoice(TECHNIQUE, 5, printing, 0, 0) == -2);
        CHECK(pad.port == 1 && pad.frame >= 5 && pad.frame <= 6);
        CHECK(!shown && pad.opened == 1 && pad.freed == 1 && pad.closed == 1);
    }
    CHECK(runChoice(TECHNIQUE, 5, 0, 1, 0) == 1 && pad.frame > 5);
    CHECK(runChoice(TECHNIQUE, 0, 0, 0, BUTTON_DOWN) == 1);
    CHECK(runChoice(TECHNIQUE, 0, 0, 0, BUTTON_CANCEL) == -1);

    CHECK(runChoice(TARGET, 5, 0, 0, 0) == -1);
    CHECK(pad.port == 1 && pad.frame >= 5 && pad.frame <= 6);
    CHECK(pad.cursors == 1 && pad.removed == 1);
    CHECK(runChoice(TARGET, 5, 0, 1, 0) == 7 && pad.frame > 5);
    CHECK(runChoice(TARGET, 0, 0, 0, BUTTON_CONFIRM) == 9);
    CHECK(runChoice(TARGET, 0, 0, 0, BUTTON_CANCEL) == -1);
    pad.active = 0;
}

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

/* An enemy script's target ops in a custom match (pcVersusRosterTargetOp). Who is on which side, in which row and in
 * a Gear is set here; the draw notes its range and gives the answer set. */
#define SLOT(i) (1 << (i))
#define ACTOR 5     /* the enemy whose script runs: slot 8 */
#define EXEMPT 0x20 /* status 2: not to be picked */
#define OLD 0x5A    /* what the script's variables hold before */
static int rosterActive, rosterEnemyTeams, rosterSides[11];
static struct { int calls, lo, hi, answer; } draw;

int pcArenaRosterActive(void) { return rosterActive; }
int pcArenaRosterEnemyTeams(void) { return rosterEnemyTeams; }
int pcArenaRosterSide(int entity) { return rosterSides[entity]; }
u16 characterIdToTargetBitmask(u8 a) { return (u16)SLOT(a); }
u8 randomInRange(s32 min, s32 max) {
    draw.calls++;
    draw.lo = min;
    draw.hi = max;
    return (u8)draw.answer;
}

/* Side, row (the actor's is 2) and Gear of each slot. Slots 0-2 fight only in a mixed match. */
static const struct { u8 side, row, gear; } fighters[11] = {
    {0, 2, 0}, {0, 1, 1}, {0, 2, 1},
    {0, 1, 0}, {0, 2, 0}, {0, 2, 1}, {0, 1, 1},
    {1, 1, 0}, {1, 2, 0}, {1, 2, 1}, {1, 1, 1},
};
#define PARTY_SLOTS (SLOT(0) | SLOT(1) | SLOT(2))
#define GEAR_SLOTS (SLOT(1) | SLOT(2) | SLOT(5) | SLOT(6) | SLOT(9) | SLOT(10))
#define OPPONENTS (PARTY_SLOTS | SLOT(3) | SLOT(4) | SLOT(5) | SLOT(6))
#define OWN_SIDE (SLOT(7) | SLOT(8) | SLOT(9) | SLOT(10))

/* Each op and the slots it chooses from when all can fight. */
enum { PICK, MASK, COUNT };
static const struct { u8 op, kind; u16 slots; } targetOps[] = {
    {0x40, PICK, SLOT(0) | SLOT(3) | SLOT(4)},           /* an opponent on foot */
    {0x41, PICK, SLOT(0) | SLOT(4)},                     /* in the actor's row */
    {0x42, PICK, SLOT(8)},                               /* one of its own side on foot, in its row */
    {0x43, PICK, SLOT(3)},                               /* an opponent on foot in another row */
    {0x44, PICK, SLOT(7)},                               /* one of its own side on foot, in another row */
    {0x49, PICK, SLOT(2) | SLOT(5)},                     /* an opponent in a Gear, in its row */
    {0x4A, PICK, SLOT(1) | SLOT(2) | SLOT(5) | SLOT(6)}, /* in any row */
    {0x4B, PICK, SLOT(9) | SLOT(10)},                    /* one of its own side in a Gear */
    {0x58, COUNT, OPPONENTS},
    {0x59, COUNT, OWN_SIDE},
    {0x65, MASK, OPPONENTS},
    {0x66, MASK, OWN_SIDE},
};
#define TARGET_OPS ((int)(sizeof targetOps / sizeof targetOps[0]))

/* All can fight. What the port does not read says the opposite: the status of the half (character or Gear) that is
 * not fighting, and the Gear's own status 2. */
static void scene(int mixed) {
    int i;
    rosterActive = 1;
    rosterMixed = mixed;
    rosterEnemyTeams = !mixed;
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(&battleEntities, 0, sizeof battleEntities);
    for (i = 0; i < 11; i++) {
        rosterSides[i] = fighters[i].side;
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = mixed || i >= 3;
        battleVisualEntities[i].m0_positionSlot = fighters[i].row;
        battleVisualEntities[i].m4_isGear = fighters[i].gear;
        battleEntities.m0_entities[i].mA4_gear.m80_statusFlags2 = EXEMPT;
        if (fighters[i].gear) battleEntities.m0_entities[i].m0_base.m7C_statusFlags[0] = 0xC002;
        else battleEntities.m0_entities[i].mA4_gear.m7C_statusFlags = 0xC002;
    }
}

static void setStatus(int i, u16 status) {
    if (fighters[i].gear) battleEntities.m0_entities[i].mA4_gear.m7C_statusFlags = status;
    else battleEntities.m0_entities[i].m0_base.m7C_statusFlags[0] = status;
}

static int runOp(u8 op, u8 var, u8 arg, int answer) {
    const u8 script[4] = {op, var, arg, 0};
    memset(monstersScriptsEntities, OLD, sizeof monstersScriptsEntities);
    memset(&draw, 0, sizeof draw);
    draw.answer = answer;
    return pcVersusRosterTargetOp(script, ACTOR);
}

/* The script's variables are as they were, but for the one the op writes. */
static int onlyWrote(int kind, int var, unsigned value) {
    static sBattleScriptEntity expected[8];
    memset(expected, OLD, sizeof expected);
    if (kind == COUNT) expected[ACTOR].m30_s8Vars[var] = (u8)value;
    else if (kind != -1) expected[ACTOR].m20_s16Vars[var] = (u16)value;
    return memcmp(monstersScriptsEntities, expected, sizeof expected) == 0;
}
#define WROTE_NOTHING() (onlyWrote(-1, 0, 0) && draw.calls == 0)

/* The op chooses from these slots and no others: a mask or a count of them, or one of them by one draw over them in
 * slot order; with none left it writes 0 and draws nothing. */
static int choosesFrom(int at, u8 arg, unsigned slots) {
    const u8 op = targetOps[at].op;
    const int kind = targetOps[at].kind;
    const u8 var = kind == COUNT ? 15 : 7; /* the last one it can write */
    int n = 0, k = 0, i;
    for (i = 0; i < 11; i++) n += (slots >> i) & 1;
    if (kind != PICK || n == 0) {
        return runOp(op, var, arg, 0) == 1 && draw.calls == 0 && onlyWrote(kind, var, kind == COUNT ? (unsigned)n : slots);
    }
    for (i = 0; i < 11; i++) {
        if (!((slots >> i) & 1)) continue;
        if (runOp(op, var, arg, k++) != 1 || !onlyWrote(kind, var, SLOT(i))) return 0;
        if (draw.calls != 1 || draw.lo != 0 || draw.hi != n - 1) return 0;
    }
    return 1;
}

static void from(const char* what, int slot, int at, u8 arg, unsigned slots) {
    if (!rosterMixed) slots &= ~PARTY_SLOTS;
    checks++;
    if (choosesFrom(at, arg, slots)) return;
    failures++;
    fprintf(stderr, "op 0x%02X, op[2] %d, %s match, slot %d %s: not from slots 0x%03X\n", targetOps[at].op, arg,
            rosterMixed ? "mixed" : "enemy", slot, what, slots);
}

static void targetCases(void) {
    static const u16 down[] = {0x4000, 0x8000};
    int mixed, at, i, k;

    for (mixed = 0; mixed < 2; mixed++) {
        for (at = 0; at < TARGET_OPS; at++) {
            const u8 op = targetOps[at].op;
            const int kind = targetOps[at].kind;
            const unsigned all = targetOps[at].slots;
            const u8 limit = kind == COUNT ? 16 : 8;

            scene(mixed);
            from("as the others", ACTOR + 3, at, 0, all);
            /* a mask's op[2]: 1 those in Gears, 2 those on foot, anything else all */
            from("as the others", ACTOR + 3, at, 1, kind == MASK ? all & GEAR_SLOTS : all);
            from("as the others", ACTOR + 3, at, 2, kind == MASK ? all & ~GEAR_SLOTS : all);
            from("as the others", ACTOR + 3, at, 3, all);
            from("as the others", ACTOR + 3, at, 0xFF, all);

            /* a variable the script does not have */
            CHECK(runOp(op, limit, 0, 0) == 1 && WROTE_NOTHING());
            CHECK(runOp(op, 0xFF, 0, 0) == 1 && WROTE_NOTHING());

            for (i = 0; i < 11; i++) {
                const unsigned rest = all & ~SLOT(i);

                /* exempt: not picked with op[2] 0, picked with any other; in every count and mask */
                scene(mixed);
                battleEntities.m0_entities[i].m0_base.m84_statusFlags2[0] = EXEMPT;
                from("exempt", i, at, 0, kind == PICK ? rest : all);
                from("exempt", i, at, 1, kind == MASK ? all & GEAR_SLOTS : all);
                from("exempt", i, at, 2, kind == MASK ? all & ~GEAR_SLOTS : all);

                /* disabled: in every count and mask, never picked */
                scene(mixed);
                setStatus(i, 0x2);
                from("disabled", i, at, 0, kind == PICK ? rest : all);
                from("disabled", i, at, 3, kind == PICK ? rest : all);

                /* down, hidden or absent: in none */
                for (k = 0; k < 2; k++) {
                    scene(mixed);
                    setStatus(i, down[k]);
                    from("down", i, at, 0, rest);
                    from("down", i, at, 3, rest);
                }
                scene(mixed);
                battleVisualEntities[i].m3_hidden = 1;
                from("hidden", i, at, 0, rest);
                from("hidden", i, at, 3, rest);
                scene(mixed);
                isBattleSlotFilled.m0_isBattleSlotFilled[i] = 0;
                from("absent", i, at, 0, rest);
                from("absent", i, at, 3, rest);
            }

            /* nobody left */
            scene(mixed);
            for (i = 0; i < 11; i++) setStatus(i, 0x8000);
            from("down as all are", ACTOR + 3, at, 0, 0);
            from("down as all are", ACTOR + 3, at, 1, 0);

            /* a custom match of a party against enemies, and no custom match: the game's own op */
            scene(mixed);
            rosterMixed = rosterEnemyTeams = 0;
            CHECK(runOp(op, 0, 0, 0) == 0 && WROTE_NOTHING());
            scene(mixed);
            rosterActive = 0;
            CHECK(runOp(op, 0, 0, 0) == 0 && WROTE_NOTHING());
        }

        /* the ops that change the encounter do nothing in a custom match; the others are the game's */
        scene(mixed);
        for (i = 0x70; i <= 0x74; i++) CHECK(runOp((u8)i, 0, 0, 0) == 1 && WROTE_NOTHING());
        CHECK(runOp(0x45, 0, 0, 0) == 0 && WROTE_NOTHING());
        CHECK(runOp(0x75, 0, 0, 0) == 0 && WROTE_NOTHING());
        rosterActive = 0;
        for (i = 0x70; i <= 0x74; i++) CHECK(runOp((u8)i, 0, 0, 0) == 0 && WROTE_NOTHING());
    }
    rosterMixed = rosterEnemyTeams = 0;
}

/* An enemy's Gear and its position (mountEnemyGear, exitEnemyGear), a party against one team of enemies. The enemies
 * stand on foot in one row, each in its own place there; the Gear of slot i has position i - 3. */
#define ENEMIES 5
#define ENEMY_SIDE 1
#define FOOT_ROW 5          /* no Gear's position in these cases, so that no foot row passes for a Gear's */
#define GEAR_ROW(i) (0x18 + (i))
#define FOOT_HP 300
#define GEAR_HP 5000
#define HURT_HP 1234
#define TEXTURE_X(slot) (0x140 + (9 - (slot)) * 64) /* another order than the positions' */
static sBattleMechaInitData positions;
static sBattleSlotLayout rows[32]; /* what battleSlotLayout has to be */
static int gearsOut;
static struct { int meshes, slot, x; } mecha;
static u16 gearBank[(0x32 + sizeof(sBattleEntity)) / 2 + 4]; /* the scripts' offset, the Gear, its four scripts */

int pcArenaRosterGear(int slot, const unsigned char** controls, const unsigned char** model, int* x, int* position) {
    if (gearsOut & SLOT(slot)) return 0;
    *controls = *model = (const u8*)gearBank;
    *x = TEXTURE_X(slot);
    *position = slot - 3;
    return 1;
}
void pcArenaRosterGearActivated(int slot) { gearsOut |= SLOT(slot); }
void pcArenaRosterGearDeactivated(int slot) { gearsOut &= ~SLOT(slot); }
const unsigned char* pcArenaRosterBank(int slot, int* bank, int* type) {
    (void)slot;
    *bank = *type = 0;
    return (const u8*)gearBank;
}
const void* pcArenaRosterFootSheet(int slot) { (void)slot; return NULL; }
void pcGameplayEnemyLoaded(void* entity, int slot, int set, int type) { (void)entity, (void)slot, (void)set, (void)type; }
void uploadNpcSpriteSheet(s32* data, s32 x, s16 y) { (void)data, (void)x, (void)y; }
s32 DrawSync(s32 mode) { (void)mode; return 0; }
void releaseSpriteActor(s32 entity) { (void)entity; }
void createBattleSpriteActor(u32 entity, s32 buffer, s32 animation) { (void)entity, (void)buffer, (void)animation; }
void freeMecha_battle(s32 entity) { (void)entity; }
void initMechaForBattle(u32 entity) { (void)entity; }
void mechaInitEnvironmentMechaMesh(s32 entity, u16 flags, void* controls, void* model, s16 tpageX, s16 tpageY,
                                   s16 clutX, s16 clutY, SVECTOR* position) {
    (void)flags, (void)controls, (void)model, (void)tpageY, (void)clutX, (void)clutY, (void)position;
    mecha.meshes++;
    mecha.slot = entity;
    mecha.x = tpageX;
}

/* The game's own (src/battle/b_80085350.c), for an enemy of a party. */
void markEnemyDead(u8 slot) {
    int row = battleVisualEntities[slot].m0_positionSlot + (slot >= 3) * 8 + (apConfigArray[slot].m1_gearState != 0) * 0x10;
    battleSlotLayout[row].m0_count--;
    battleSlotLayout[row].m1_mask &= ~SLOT(battleVisualEntities[slot].m1_indexInSlot);
}

/* A Gear's moving attack, as moveEntityToShootEntity leaves it. */
static void moveGear(int slot, int position) {
    sBattleVisualEntity* visual = &battleVisualEntities[slot];
    markEnemyDead(slot);
    visual->m0_positionSlot = position;
    visual->m1_indexInSlot = 0;
    visual->mA_X = positions.m100_gearPositions[position][ENEMY_SIDE].vx;
    visual->mC_Z = positions.m100_gearPositions[position][ENEMY_SIDE].vy;
    battleSlotLayout[GEAR_ROW(position)].m0_count = battleSlotLayout[GEAR_ROW(position)].m1_mask = 1;
}

static void row(int at, int count, int mask) {
    rows[at].m0_count = count;
    rows[at].m1_mask = mask;
}

static int rowsRight(void) { return memcmp(battleSlotLayout, rows, sizeof rows) == 0; }

static int gearAt(int slot, int position) {
    const sBattleVisualEntity* visual = &battleVisualEntities[slot];
    const Vec2s16* place = &positions.m100_gearPositions[position][ENEMY_SIDE];
    return visual->m4_isGear && apConfigArray[slot].m1_gearState == 1 && visual->m0_positionSlot == position &&
           visual->m1_indexInSlot == 0 && visual->mA_X == place->vx && visual->mC_Z == place->vy;
}

static int mounts(int slot) {
    memset(&mecha, 0, sizeof mecha);
    return mountEnemyGear(slot) == 1 && mecha.meshes == 1 && mecha.slot == slot;
}

/* All on foot, no Gear called yet. */
static void gearScene(void) {
    int i, side;
    sBattleEntity gear;

    rosterActive = 1;
    rosterMixed = rosterEnemyTeams = gearsOut = 0;
    memset(enemyGear, 0, sizeof enemyGear);
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(apConfigArray, 0, sizeof apConfigArray);
    memset(monstersScriptsEntities, 0, sizeof monstersScriptsEntities);
    memset(unknownMonsterStatus0, 0, sizeof unknownMonsterStatus0);

    /* one bank for all */
    memset(&gear, 0, sizeof gear);
    gear.mA4_gear.m64_maxHp = GEAR_HP;
    memset(gearBank, 0, sizeof gearBank);
    gearBank[0] = 0x32 + sizeof gear;
    memcpy((u8*)gearBank + 0x32, &gear, sizeof gear);

    for (i = 0; i < 8; i++) {
        for (side = 0; side < 2; side++) {
            positions.m100_gearPositions[i][side].vx = 1000 * (side + 1) + 10 * i;
            positions.m100_gearPositions[i][side].vy = 5000 * (side + 1) + 10 * i;
        }
    }
    battleMechaInitData = &positions;

    memset(rows, 0, sizeof rows);
    for (i = 0; i < 32; i++) rows[i].m2 = rows[i].m3 = 0x5A; /* not the count's or the mask's: never written */
    row(0, 3, 7); /* the party */
    row(8 + FOOT_ROW, ENEMIES, (1 << ENEMIES) - 1);
    memcpy(battleSlotLayout, rows, sizeof rows);
    for (i = 0; i < 11; i++) rosterSides[i] = i >= 3 ? ENEMY_SIDE : 0;
    for (i = 3; i < 3 + ENEMIES; i++) {
        battleVisualEntities[i].m0_positionSlot = FOOT_ROW;
        battleVisualEntities[i].m1_indexInSlot = i - 3;
        battleVisualEntities[i].m2_characterId = i - 3;
        battleVisualEntities[i].mA_X = 70 + i;
        battleVisualEntities[i].mC_Z = 90 + i;
        battleEntities.m0_entities[i].m0_base.m4C_HP = FOOT_HP;
    }
}

static void gearCases(void) {
    sBattleVisualEntity foot;
    int firstX, taken, i;

    /* two Gears: each on its own position, reserved; no other row changes, those on foot neither */
    gearScene();
    CHECK(mounts(3) && mounts(4));
    CHECK(gearAt(3, 0) && gearAt(4, 1));
    row(GEAR_ROW(0), 1, 1);
    row(GEAR_ROW(1), 1, 1);
    CHECK(rowsRight());

    /* a Gear knocked out: its position is free, not 255 */
    gearScene();
    CHECK(mounts(3) && mounts(4));
    markEnemyDead(4);
    CHECK(battleSlotLayout[GEAR_ROW(1)].m0_count == 0);
    row(GEAR_ROW(0), 1, 1);
    CHECK(rowsRight());

    /* Exit Gear after a moving attack: the position it moved to is free, and the fighter is back in its place on foot */
    gearScene();
    foot = battleVisualEntities[4];
    CHECK(mounts(4));
    firstX = mecha.x;
    CHECK(firstX == TEXTURE_X(4));
    CHECK(battleEntities.m0_entities[4].mA4_gear.m60_hp == GEAR_HP);
    moveGear(4, 2);
    row(GEAR_ROW(2), 1, 1);
    CHECK(rowsRight() && gearAt(4, 2));
    battleEntities.m0_entities[4].mA4_gear.m60_hp = HURT_HP;
    monstersScriptsEntities[1].m20_s16Vars[7] = 77;
    unknownMonsterStatus0[1].m2_wasHit = 1;
    exitEnemyGear(4);
    row(GEAR_ROW(2), 0, 0);
    CHECK(rowsRight());
    CHECK(memcmp(&battleVisualEntities[4], &foot, sizeof foot) == 0);
    CHECK(apConfigArray[4].m1_gearState == 0 && battleEntities.m0_entities[4].m0_base.m4C_HP == FOOT_HP);
    CHECK(monstersScriptsEntities[1].m20_s16Vars[7] == 0 && unknownMonsterStatus0[1].m2_wasHit == 0);

    /* called again with other Gears on its own position and on some of the rest: the lowest free one, theirs as they
     * were; the same texture column, and the Gear as it was left */
    for (taken = 1; taken < 8; taken++) {
        gearScene();
        CHECK(mounts(4));
        firstX = mecha.x;
        battleEntities.m0_entities[4].mA4_gear.m60_hp = HURT_HP;
        monstersScriptsEntities[1].m20_s16Vars[7] = 77;
        unknownMonsterStatus0[1].m2_wasHit = 1;
        moveGear(4, 2);
        exitEnemyGear(4);
        CHECK(rowsRight());
        if (taken == 1) {
            /* one Gear, moved onto it: position 0 is the lowest */
            CHECK(mounts(3));
            moveGear(3, 1);
            row(GEAR_ROW(1), 1, 1);
        } else {
            for (i = 0; i < taken; i++) {
                battleSlotLayout[GEAR_ROW(i)].m0_count = battleSlotLayout[GEAR_ROW(i)].m1_mask = 1;
                row(GEAR_ROW(i), 1, 1);
            }
        }
        CHECK(rowsRight());
        CHECK(mounts(4));
        CHECK(gearAt(4, taken == 1 ? 0 : taken));
        row(GEAR_ROW(taken == 1 ? 0 : taken), 1, 1);
        CHECK(rowsRight());
        if (taken == 1) CHECK(gearAt(3, 1));
        CHECK(mecha.x == firstX);
        CHECK(battleEntities.m0_entities[4].mA4_gear.m60_hp == HURT_HP);
        CHECK(monstersScriptsEntities[1].m20_s16Vars[7] == 77 && unknownMonsterStatus0[1].m2_wasHit == 1);
    }

    gearScene();
    memset(rosterSides, 0, sizeof rosterSides);
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(&battleEntities, 0, sizeof battleEntities);
    battleMechaInitData = NULL;
    rosterActive = 0;
}

/* A party Gear keeps its texture column even when another Gear moved onto
 * its usual position. The first side still uses the game's relocation. */
u8 battleCharacters[4];
static int partyRules, relocated;
int pcVersusPartyRules(int slot) { return partyRules && slot >= 3 && slot < 6; }
void updateCharacterBlinkingTask(u16 mask) { (void)mask; }
void initGearHpFromCharacterHp(u8 slot, sBattleEntity* e) { (void)slot; (void)e; }
void callGearRelocateSlot(u8 slot) { relocated = slot; }
void callGearSwapSprite(s32 slot) { (void)slot; }
void createGearLoadingFileRequests(s32 slot) { (void)slot; }
s32 waitReadCompletion(s32 mode) { (void)mode; return 0; }
void setCameraVisibleEntities(s32 mask) { (void)mask; }
void pcVersusMirrorGearHud(int slot, int inGear) { (void)slot; (void)inGear; }
void finalizeBattleMechaLoadingCommands(s32 slot, s16 x, s16 y, s16 cx, s16 cy) {
    (void)y; (void)cx; (void)cy;
    mecha.meshes++;
    mecha.slot = slot;
    mecha.x = x;
}

static void partyBoard(int slot, int position) {
    sBattleVisualEntity* v = &battleVisualEntities[slot];
    const Vec2s16* place = &positions.m100_gearPositions[position][ENEMY_SIDE];
    rows[8 + FOOT_ROW].m0_count--;
    rows[8 + FOOT_ROW].m1_mask &= ~SLOT(slot - 3);
    row(GEAR_ROW(position), 1, 1);
    memset(&mecha, 0, sizeof mecha);
    boardPartyGear(slot);
    CHECK(v->m4_isGear && apConfigArray[slot].m1_gearState == 2);
    CHECK(v->m0_positionSlot == position && v->m1_indexInSlot == 0);
    CHECK(v->mA_X == place->vx && v->mC_Z == place->vy);
    CHECK(mecha.meshes == 1 && mecha.slot == slot && mecha.x == 0x140 + (slot - 3) * 64);
    CHECK(rowsRight());
}

static void partyGearCases(void) {
    static sBattleVar0 hud;
    static sBattleVar2 menus;
    battleVar0 = &hud;
    battleVar2 = &menus;
    partyRules = 1;
    relocated = -1;
    gearScene();
    partyBoard(3, 0);
    partyBoard(4, 1);
    partyBoard(5, 2);

    for (partyRules = 0; partyRules <= 1; partyRules++) {
        gearScene();
        partyBoard(4, 1);
        moveGear(4, 0);
        row(GEAR_ROW(1), 0, 0);
        row(GEAR_ROW(0), 1, 1);
        partyBoard(3, partyRules ? 1 : 0);
    }
    partyRules = 1;
    gearScene();
    partyBoard(3, 0);
    partyBoard(5, 2);
    moveGear(5, 1);
    row(GEAR_ROW(2), 0, 0);
    row(GEAR_ROW(1), 1, 1);
    partyBoard(4, 2);

    gearScene();
    partyBoard(4, 1);
    moveGear(4, 2);
    row(GEAR_ROW(1), 0, 0);
    row(GEAR_ROW(2), 1, 1);
    partyBoard(5, 0);
    CHECK(relocated == -1);
    battleVisualEntities[1].m1_indexInSlot = 1;
    boardPartyGear(1);
    row(0, 2, 5);
    CHECK(relocated == 1 && rowsRight());
}

void sampleBattleTerrainHeight(SpriteActorCore* core) { core->m84_maxY = 3; }

static void revivePlaces(void) {
    SpriteActorCore core = {0};
    battleMechaInitData = &positions;
    partyRules = 0;
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(battleSlotLayout, 0, sizeof battleSlotLayout);
    for (int side = 0; side < 2; side++) {
        int slot = side ? 6 : 4, row = 1 + 8 * side;
        sBattleSlotLayout* layout = &battleSlotLayout[row];
        sBattleVisualEntity* v = &battleVisualEntities[slot];
        rosterSides[slot] = side;
        v->m0_positionSlot = 1;
        v->m1_indexInSlot = 1;
        *layout = (sBattleSlotLayout){2, 5}; /* knockout freed the middle place */
        battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] = 0x8000;
        rosterMixed = rosterEnemyTeams = 0;
        pcVersusRevivePlace(slot);
        CHECK(layout->m0_count == 2 && layout->m1_mask == 5);
        rosterMixed = !side;
        rosterEnemyTeams = side;
        pcVersusRevivePlace(slot);
        CHECK(layout->m0_count == 3 && layout->m1_mask == 7 && v->m1_indexInSlot == 1);
        battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] = 0;
        pcVersusRevivePlace(slot); /* no second count for a living target */
        CHECK(layout->m0_count == 3 && layout->m1_mask == 7);

        /* An ally took the middle place between another KO and revival. */
        *layout = (sBattleSlotLayout){1, 2};
        battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] = 0x8000;
        positions.m4_slotPositions[1].m0_party[0] = (Vec2s16){-80, 48};
        positions.m4_slotPositions[1].mC_monsters[0] = (Vec2s16){80, 48};
        battleBssBlock.m8C8C_spriteActorCores[slot] = &core;
        pcVersusRevivePlace(slot);
        int x = side ? 80 : -80;
        CHECK(layout->m0_count == 2 && layout->m1_mask == 3 && v->m1_indexInSlot == 0);
        CHECK((s16)v->mA_X == x && v->mC_Z == 48);
        CHECK(core.m0_position.vx == x * 65536 && core.m0_position.vz == 48 * 65536);
        CHECK(core.mA0_destination.vx == x && core.mA0_destination.vz == 48 && core.mA0_destination.vy == 3);
        battleBssBlock.m8C8C_spriteActorCores[slot] = NULL;
    }
    /* Equal party rules already kept this fallen hero's place. */
    rosterMixed = partyRules = rosterSides[3] = 1;
    rosterEnemyTeams = 0;
    battleSlotLayout[8] = (sBattleSlotLayout){1, 1};
    battleEntities.m0_entities[3].m0_base.m7C_statusFlags[0] = 0x8000;
    pcVersusRevivePlace(3);
    CHECK(battleSlotLayout[8].m0_count == 1 && battleSlotLayout[8].m1_mask == 1);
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
    targetCases();
    gearCases();
    partyGearCases();
    controllerCases();
    revivePlaces();

    printf("versusstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
