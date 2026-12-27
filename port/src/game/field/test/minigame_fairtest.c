/* The fair's games for two players (field/minigame_field.c, included whole): whose points a balloon popped in Merry Go
 * Pop is, whose variables a routine in Whose Balloons runs with and whose balloon a child took back, and the result
 * read from both. The game's functions are stand-ins, the script's variables an array; what a script would write in an
 * actor's turn, the cases write. The numbers are the fields' own, spelled out here. */
#include <stdio.h>
#include <string.h>

#include "../minigame_field.c"

static int failures;
static int onActor, byActor; /* the case's, for a failure's line */
#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL line %d (actor %d, by %d): %s\n", __LINE__, onActor, byActor, #c); failures++; } } while (0)

#define ALONE 0          /* the match's terms: one player, */
#define TWO_PLAYERS 0x10 /* or two */
#define PLAYER1 38       /* their actors, after the games' own */
#define PLAYER2 39
#define ACTORS 40
#define VARS 0x400
#define HELD 0x400     /* Whose Balloons: the balloon held, */
#define FOLLOW 0x4D2   /* the seven words of its way to its holder, */
#define PLACE 0x1E     /* the leader's place (x, z, y) */
#define RETURNED 0x404 /* and the balloons given back */

/* ---- the game's data and functions ---- */

FieldBss_800AF880 fieldSceneState;
s32 g_totalActors, fieldMapNumber;
s32 partyFieldActorIds[3];
static s16 vars[VARS];
static sFieldEntity actors[ACTORS];
static sFieldScriptEntity entities[ACTORS];
static int match, matchTerms;

int pcMinigameMatch(int* terms) {
    if (terms != NULL) *terms = matchTerms;
    return match;
}
void minigameMarkClear(void) {}
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
unsigned int hwVSyncCount(void) { return 0; }
s32 getVariable(s32 index) { return vars[index >> 1]; }
void setVar(s32 index, s32 value) { vars[index >> 1] = (s16)value; }
u16 getScriptEntryPoint(s32 actor, s32 routine) { (void)actor; (void)routine; return 0; }

/* ---- a match, a touch and a turn ---- */

/* A match from its start: no actor runs a routine but its update (1), and every variable but the count of balloons
 * given back holds a number of its own, none of them 0. Of the file's data, all that the hooks here read or write. */
static void begin(int game, int terms) {
    int i, j;

    match = game;
    matchTerms = terms;
    fieldMapNumber = game == MINIGAME_POP ? 127 : 128;
    over = result = fairBingos = fairSwapped = fairReturned = cardsNear = cardsWalkOwn = 0;
    memset(fairPoints, 0, sizeof fairPoints);
    memset(fairBy, 0, sizeof fairBy);
    memset(fairOwn, 0, sizeof fairOwn);
    memset(fairKept, 0, sizeof fairKept);
    memset(fairPlace, 0, sizeof fairPlace);
    memset(fairHolding, 0, sizeof fairHolding);
    memset(&fieldSceneState, 0, sizeof fieldSceneState);
    memset(actors, 0, sizeof actors);
    memset(entities, 0, sizeof entities);
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = ACTORS;
    partyFieldActorIds[0] = PLAYER1;
    partyFieldActorIds[1] = PLAYER2;
    partyFieldActorIds[2] = 0xFF;
    for (i = 0; i < ACTORS; i++) {
        actors[i].m4C_scriptEntity = &entities[i];
        for (j = 0; j < 8; j++) entities[i].m8C_scriptSlots[j].m3_scriptIndex = j == 0 ? 1 : 0xFF;
    }
    for (i = 0; i < VARS; i++) vars[i] = (s16)(-1 - i * 37);
    setVar(RETURNED, 0);
}

/* An actor touched (3) or talked to (2): the hook's answer. */
static int touch(int by, int actor, int routine) {
    onActor = actor;
    byActor = by;
    return pcMinigameTouched(by, actor, routine);
}

/* The same, and the routine starts, as the engine starts it: in the actor's third place, the one it runs next. */
static void start(int by, int actor, int routine) {
    CHECK(touch(by, actor, routine) == 1);
    entities[actor].m8C_scriptSlots[2].m3_scriptIndex = (u8)routine;
    entities[actor].mCE_currentScriptSlot = 2;
}

static void stand(int actor, int x, int z, int y) {
    entities[actor].m20_position.vx = x * 0x10000 + 0x8000; /* (16.16) */
    entities[actor].m20_position.vz = z * 0x10000 + 0x4000;
    entities[actor].m20_position.vy = y * 0x10000;
}

/* All the variables are `script`'s, but for player 2's eight and place where `own` is given. */
static int variablesAre(const s16* script, const s16* own, int x, int z, int y) {
    s16 want[VARS];
    int i;

    memcpy(want, script, sizeof want);
    if (own != NULL) {
        want[HELD / 2] = own[0];
        for (i = 0; i < 7; i++) want[FOLLOW / 2 + i] = own[1 + i];
        want[PLACE / 2] = (s16)x;
        want[PLACE / 2 + 1] = (s16)z;
        want[PLACE / 2 + 2] = (s16)y;
    }
    return memcmp(want, vars, sizeof want) == 0;
}

/* ---- the cases ---- */

/* Merry Go Pop: a balloon's points, or its minus 100 where its own word is 0, go to the player who touched it. */
static void popPoints(void) {
    static const struct { int actor, points; } groups[] = {
        {7, 10}, {22, 10}, {23, 20}, {29, 20}, {30, 40}, {33, 40}, {34, 80}, {35, 80},
    };
    unsigned g;
    int player, word, i;

    for (g = 0; g < sizeof groups / sizeof groups[0]; g++) {
        for (player = 0; player < 2; player++) {
            for (word = 0; word < 2; word++) {
                begin(MINIGAME_POP, TWO_PLAYERS);
                for (i = 0; i < 29; i++) setVar(0x426 + 2 * i, !word); /* the others' words: the other way */
                setVar(0x426 + 2 * (groups[g].actor - 7), word);
                fairPoints[0] = 1000;
                fairPoints[1] = 2000;
                CHECK(touch(player ? PLAYER2 : PLAYER1, groups[g].actor, 2 + word) == 1);
                CHECK(fairPoints[player] == 1000 * (player + 1) + (word ? groups[g].points : -100));
                CHECK(fairPoints[!player] == 1000 * (!player + 1));
            }
        }
    }
}

/* Merry Go Pop: a balloon that is popped already, another actor, and a match for one count nothing. */
static void popNothing(void) {
    static const int others[] = {3, 6, 36};
    int player, i;

    for (player = 0; player < 2; player++) {
        int by = player ? PLAYER2 : PLAYER1;

        for (i = 0; i < 16; i++) {
            begin(MINIGAME_POP, TWO_PLAYERS);
            entities[7].m8C_scriptSlots[i / 2].m3_scriptIndex = 2 + i % 2;
            CHECK(touch(by, 7, 2) == 0);
            CHECK(fairPoints[0] == 0 && fairPoints[1] == 0);
        }
        for (i = 0; i < 3; i++) {
            begin(MINIGAME_POP, TWO_PLAYERS);
            CHECK(touch(by, others[i], 3) == 1);
            CHECK(fairPoints[0] == 0 && fairPoints[1] == 0);
        }
        begin(MINIGAME_POP, ALONE);
        CHECK(touch(by, 7, 3) == 1);
        CHECK(fairPoints[0] == 0 && fairPoints[1] == 0);
    }
}

/* Whose Balloons: two turns of a routine player 2 started. */
static void ownVariables(int actor, int routine) {
    static const s16 none[8];
    static const s16 written[8] = {5, -300, 40, -1, 6, 32767, -32768, 9};
    s16 script[VARS];
    int i;

    begin(MINIGAME_BALLOONS, TWO_PLAYERS);
    start(PLAYER2, actor, routine);
    stand(PLAYER1, 7, 8, 9);
    stand(PLAYER2, 120, -45, -8);
    memcpy(script, vars, sizeof script);
    pcMinigameScriptRun(actor, 1);
    CHECK(variablesAre(script, none, 120, -45, -8));
    setVar(HELD, written[0]);
    for (i = 0; i < 7; i++) setVar(FOLLOW + 2 * i, written[1 + i]);
    pcMinigameScriptRun(actor, 0);
    CHECK(variablesAre(script, NULL, 0, 0, 0));

    /* by the next both have moved on, and in it the routine ends: its place is free */
    setVar(HELD, 3);
    for (i = 0; i < 7; i++) setVar(FOLLOW + 2 * i, 100 + i);
    for (i = 0; i < 3; i++) setVar(PLACE + 2 * i, 200 + i);
    stand(PLAYER2, -200, 310, 64);
    memcpy(script, vars, sizeof script);
    pcMinigameScriptRun(actor, 1);
    CHECK(variablesAre(script, written, -200, 310, 64));
    entities[actor].m8C_scriptSlots[2].m3_scriptIndex = 0xFF;
    entities[actor].mCE_currentScriptSlot = 0;
    pcMinigameScriptRun(actor, 0);
    CHECK(variablesAre(script, NULL, 0, 0, 0));
}

/* Whose Balloons: the turns that run with the script's own variables, and leave there what they write. */
static void scriptsVariables(void) {
    static const struct { int by, actor, started, runs; } turns[] = {
        {PLAYER1, 4, 2, 2}, {PLAYER1, 5, 2, 2},  {PLAYER1, 5, 3, 3},  {PLAYER1, 34, 2, 2}, {PLAYER1, 35, 3, 3},
        {PLAYER2, 4, 2, 1}, {PLAYER2, 4, 2, 3},  {PLAYER2, 5, 2, 1},  {PLAYER2, 5, 3, 1}, /* another routine's turn */
        {PLAYER2, 6, 2, 2}, {PLAYER2, 36, 3, 3}, /* a shadow */
    };
    s16 script[VARS];
    unsigned t;

    for (t = 0; t < sizeof turns / sizeof turns[0]; t++) {
        int actor = turns[t].actor;

        begin(MINIGAME_BALLOONS, TWO_PLAYERS);
        start(turns[t].by, actor, turns[t].started);
        if (turns[t].runs != turns[t].started) {
            entities[actor].m8C_scriptSlots[5].m3_scriptIndex = (u8)turns[t].runs;
            entities[actor].mCE_currentScriptSlot = 5;
        }
        memcpy(script, vars, sizeof script);
        pcMinigameScriptRun(actor, 1);
        CHECK(variablesAre(script, NULL, 0, 0, 0));
        setVar(HELD, 9);
        setVar(FOLLOW, 90);
        memcpy(script, vars, sizeof script);
        pcMinigameScriptRun(actor, 0);
        CHECK(variablesAre(script, NULL, 0, 0, 0));
    }

    /* a child player 2 talked to is player 1's at player 1's talk */
    begin(MINIGAME_BALLOONS, TWO_PLAYERS);
    start(PLAYER2, 4, 2);
    start(PLAYER1, 4, 2);
    memcpy(script, vars, sizeof script);
    pcMinigameScriptRun(4, 1);
    CHECK(variablesAre(script, NULL, 0, 0, 0));
}

/* A child's talk in which the script counts a balloon given back; the points after it. */
static void giveBack(int by, int child, int points1, int points2) {
    onActor = child;
    byActor = by;
    pcMinigameScriptRun(child, 1);
    setVar(RETURNED, getVariable(RETURNED) + 1);
    pcMinigameScriptRun(child, 0);
    CHECK(fairPoints[0] == points1 && fairPoints[1] == points2);
    pcMinigameScriptRun(child, 1); /* and a turn that counts none */
    pcMinigameScriptRun(child, 0);
    CHECK(fairPoints[0] == points1 && fairPoints[1] == points2);
}

/* Whose Balloons: a balloon given back is the player's whose turn it was. */
static void returned(void) {
    begin(MINIGAME_BALLOONS, TWO_PLAYERS);
    start(PLAYER1, 4, 2);
    start(PLAYER2, 7, 2);
    giveBack(PLAYER2, 7, 0, 1);
    giveBack(PLAYER1, 4, 1, 1);
    giveBack(PLAYER1, 4, 2, 1);
    giveBack(PLAYER2, 7, 2, 2);
    giveBack(PLAYER2, 7, 2, 3);
}

/* The script leaves the field: the result, read once. */
static void results(void) {
    static const struct { int terms, points1, points2, result; } ends[] = {
        {TWO_PLAYERS, 30, 20, 1}, {TWO_PLAYERS, 0, -100, 1}, {TWO_PLAYERS, 3, 4, 2}, {TWO_PLAYERS, -200, -100, 2},
        {TWO_PLAYERS, 0, 0, 3},   {TWO_PLAYERS, 7, 7, 3},    {ALONE, 0, 0, 1},
    };
    unsigned e;
    int game;

    onActor = byActor = -1;
    for (game = MINIGAME_POP; game <= MINIGAME_BALLOONS; game++) {
        for (e = 0; e < sizeof ends / sizeof ends[0]; e++) {
            begin(game, ends[e].terms);
            fairPoints[0] = ends[e].points1;
            fairPoints[1] = ends[e].points2;
            CHECK(pcMinigameHoldsFieldChange() == 1);
            CHECK(over == 1 && result == ends[e].result);
            fairPoints[ends[e].result == 1] += 1000; /* another winner now */
            CHECK(pcMinigameHoldsFieldChange() == 1);
            CHECK(over == 1 && result == ends[e].result);
        }
    }
    begin(-1, TWO_PLAYERS); /* no minigame match */
    fairPoints[0] = 5;
    CHECK(pcMinigameHoldsFieldChange() == 0);
    CHECK(over == 0 && result == 0);
}

int main(void) {
    popPoints();
    popNothing();
    ownVariables(4, 2); /* the first three's child and balloon, and the last's */
    ownVariables(5, 2);
    ownVariables(5, 3);
    ownVariables(34, 2);
    ownVariables(35, 3);
    scriptsVariables();
    returned();
    results();
    if (failures) {
        fprintf(stderr, "minigame_fairtest: %d failure(s)\n", failures);
        return 1;
    }
    printf("minigame_fairtest: ok\n");
    return 0;
}
