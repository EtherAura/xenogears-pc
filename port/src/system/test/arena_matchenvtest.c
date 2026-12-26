/* The harness's match request, XG_ARENA_MATCH=<vblank>:<request> (system/arena.c envMatch, asked every vblank by
 * pcArenaVBlank): the whole request is read, up to 1023 characters, and a longer one is refused; a versus, practice or mirror
 * request's party is wholly current, new or one to three ids, anything else is refused, and so is a match that
 * cannot be; each refusal is one line on stderr and starts nothing; a request is made at its vblank, or when a match
 * can next start, and never again. The switch is read once per process, so each request is a child run of this
 * program: the child counts what was asked for, the parent reads the child's stderr (the refusals, and with
 * XG_ARENA_LOG the match's own lines). The game's restart, the settings and the roster's start are stand-ins: no
 * match is played, and there is no card, disc or socket. */
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "card/party.h"
#include "card/saves.h"

#include "../arena.h"
#include "../arena_roster.h"

static const char* caseName = "";
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "arena_matchenvtest: '%s': ", caseName)
#include "test/check.h"

#define AT 5            /* the vblank asked for */
#define AFTER 10        /* the vblanks watched after the request, and those it waits in a waiting case */
#define REQUEST_MAX 1100
#define BUFFER_MAX 1023 /* the longest request read */

/* ---- the stand-ins ---- */

GameState gameState;
int pcWideView;
static uint32_t vblank;
static int canStart = 1;
static int starts;  /* a match's restarts */
static int rosters; /* the roster's starts, and the last one's review */
static ArenaLoadoutReview review;

uint32_t hwVSyncCount(void) { return vblank; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; } /* a field, not the title's: a game is loaded */
int pcPhotoDrawing(void) { return 0; }
int netplayActive(void) { return 0; }
int pcWideGetMode(void) { return 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }

/* The restart is only counted: with the state neither busy nor kept, the match asked for is idle again at the next
 * vblank, and a request still there would be made again at the one after. */
int stateBusy(void) { return 0; }
int stateKept(void) { return 0; }
int stateRestartAvailable(const char** why) { (void)why; return canStart; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; starts++; }
void stateRequestReturn(void) {}

int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }

/* No cards, and no disc to read the names' codes from. */
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) { (void)out; (void)max; (void)region; return 0; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { (void)save; return NULL; }
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) { (void)codes; return 0; }
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)r; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                XgPartyWhy* why) {
    (void)out; (void)block; (void)members; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}

int pcArenaLoadoutApprove(ArenaLoadoutReview* r, int player, int approve) {
    (void)approve;
    r->ready |= 1 << player;
    return 1;
}
int pcArenaRosterStart(const ArenaLoadoutReview* r, const char** why) {
    (void)why;
    rosters++;
    review = *r;
    return 1;
}
void pcArenaRosterClear(void) {}

/* ---- the long requests, and the reviews they must give ---- */

static void add(char* text, const char* fmt, ...) {
    size_t n = strlen(text);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text + n, REQUEST_MAX - n, fmt, ap);
    va_end(ap);
}

/* Every enemy has a set, a Gear and six percentages of its own (101..196), each as long as it can be. */
static int bankOf(int side, int slot) { return 200 + side * ARENA_ROSTER_SLOTS + slot; }
static int gearOf(int side, int slot) { return 100 + side * ARENA_ROSTER_SLOTS + slot; }
static int statOf(int side, int slot, int stat) {
    return 101 + (side * ARENA_ROSTER_SLOTS + slot) * ARENA_ROSTER_STATS + stat;
}

static void addTeam(char* text, int side, int gears) {
    for (int slot = 0; slot < ARENA_ROSTER_SLOTS; slot++) {
        add(text, "%s%d.%d", slot == 0 ? "" : "+", bankOf(side, slot), slot);
        for (int i = 0; i < ARENA_ROSTER_STATS; i++) add(text, "%c%d", i == 0 ? '*' : '.', statOf(side, slot, i));
        if (gears) add(text, "@%d.%d", gearOf(side, slot), 7 - slot);
    }
}

static int checkTeam(int side, int gears) {
    const ArenaEnemyTeam* team = &review.current.loadout.side[side];
    CHECK(team->count == ARENA_ROSTER_SLOTS);
    CHECK(team->gearSlots == (gears ? (1 << ARENA_ROSTER_SLOTS) - 1 : 0));
    for (int slot = 0; slot < ARENA_ROSTER_SLOTS; slot++) {
        CHECK(team->enemy[slot].bank == bankOf(side, slot) && team->enemy[slot].type == slot);
        if (gears) CHECK(team->gear[slot].bank == gearOf(side, slot) && team->gear[slot].type == 7 - slot);
        for (int i = 0; i < ARENA_ROSTER_STATS; i++) CHECK(team->multiplier[slot][i] == statOf(side, slot, i));
    }
    return 0;
}

static void writeEight(char* text) {
    add(text, "roster,3.1,");
    addTeam(text, 1, 0);
}

static int checkEight(void) {
    CHECK(review.current.loadout.side[0].count == 1 && review.current.loadout.side[0].enemy[0].bank == 3);
    CHECK(review.current.loadout.side[1].multiplier[7][5] == 196); /* the request's last number */
    CHECK(review.current.loadout.stage == 1); /* the setting's */
    return checkTeam(1, 0);
}

static void writeLongest(char* text) {
    add(text, "roster,");
    addTeam(text, 0, 1);
    add(text, ",");
    addTeam(text, 1, 1);
    add(text, ",arena=71");
}

static int checkLongest(void) {
    CHECK(review.current.loadout.stage == 71 && review.current.loadout.callGear == 1);
    return checkTeam(0, 1) || checkTeam(1, 1);
}

/* 160 characters, cut one short a match on stage 7, which is in the list too. */
#define ROSTER_160                                                                                                     \
    "roster,45.1*101.102.103.104.105.106+45.2*111.112.113.114.115.116,47.0*121.122.123.124.125.126"                    \
    "+47.1*131.132.133.134.135.136+46.3*141.142.143.144.145.146,arena=71"

static int check160(void) {
    CHECK(review.current.loadout.stage == 71);
    CHECK(review.current.loadout.side[0].count == 2 && review.current.loadout.side[1].count == 3);
    CHECK(review.current.loadout.side[1].multiplier[2][5] == 146);
    return 0;
}

/* A good roster of `length` characters (a percentage with that many zeros before it): cut by one, still a good one,
 * on stage 7. */
static void writeFilled(char* text, size_t length) {
    static const char tail[] = "146,2.0,arena=71";
    add(text, "roster,3.1*101.102.103.104.105.");
    while (strlen(text) + strlen(tail) < length) add(text, "0");
    add(text, "%s", tail);
}

static void writeFull(char* text) { writeFilled(text, BUFFER_MAX); }
static void writeOver(char* text) { writeFilled(text, BUFFER_MAX + 1); }

static int checkFull(void) {
    CHECK(review.current.loadout.stage == 71);
    CHECK(review.current.loadout.side[0].count == 1 && review.current.loadout.side[0].multiplier[0][5] == 146);
    CHECK(review.current.loadout.side[1].count == 1 && review.current.loadout.side[1].enemy[0].bank == 2);
    return 0;
}

/* A word whose first 63 characters are a good id's. */
static void writeLongWord(char* text) {
    add(text, "versus,3,4,");
    for (int i = 0; i < 62; i++) add(text, "0");
    add(text, "3x");
}

/* ---- the cases ---- */

typedef struct {
    const char* name;
    const char* request;      /* after the vblank's colon; NULL: write makes it */
    void (*write)(char* text);
    size_t length;            /* the request's, where the case is about it */
    int kind;                 /* the match asked for (ARENA_MATCH_*), 0 none */
    const char* asked;        /* what the log says of it */
    int stage;                /* its stage in the log, 0 no such line */
    int (*roster)(void);      /* checks the review pcArenaRosterStart is given; NULL: it is not called */
    const char* refused;      /* the one line on stderr; NULL none */
    int waits;                /* no match can start when the vblank comes, nor for AFTER more */
} Case;

#define STR_(x) #x
#define STR(x) STR_(x)
#define VERSUS(party) .kind = ARENA_MATCH_VERSUS, .asked = ": versus battle table 3 config 4, party " party
#define PRACTICE(party) .kind = ARENA_MATCH_VERSUS, .asked = ": practice table 3 config 4, party " party
#define MIRROR(party, n)                                                                                               \
    .kind = ARENA_MATCH_MIRROR, .stage = n,                                                                            \
    .asked = ": mirror match table " STR(VERSUS_MIRROR_TABLE) " config " STR(VERSUS_MIRROR_CONFIG) ", party " party
#define CURRENT "5,3,255 (from a save)" /* the stand-in game's party */
#define NEW "0,2,255 (a new game's)"
#define BAD_WORD(word) .refused = "arena: XG_ARENA_MATCH: the party '" word "' is not current, new or one to three"
#define BAD_MATCH .refused = "arena: XG_ARENA_MATCH: no such match: "

static const Case cases[] = {
    /* the whole request */
    {"eight enemies", NULL, writeEight, .length = 250, .roster = checkEight},
    {"the longest form", NULL, writeLongest, .length = 591, .roster = checkLongest},
    {"160 characters", ROSTER_160, .length = 160, .roster = check160},
    {"a full buffer", NULL, writeFull, .length = BUFFER_MAX, .roster = checkFull},
    {"over the buffer", NULL, writeOver, .length = BUFFER_MAX + 1,
     .refused = "arena: XG_ARENA_MATCH: the request is longer than 1023 characters"},
    /* a party that is none */
    {"mistyped", "versus,3,4,curent", BAD_WORD("curent")},
    {"mirror mistyped", "mirror,curent", BAD_WORD("curent")},
    {"mirror mistyped, a stage", "mirror,curent,arena=23", BAD_WORD("curent")},
    {"an id and more", "versus,3,4,3x", BAD_WORD("3x")},
    {"three ids and more", "mirror,0.2.4x", BAD_WORD("0.2.4x")},
    {"current and more", "versus,3,4,currently", BAD_WORD("currently")},
    {"new and more", "mirror,new,3", BAD_WORD("new,3")},
    {"a fourth id", "versus,3,4,0.2.4.5", BAD_WORD("0.2.4.5")},
    {"a dot at the end", "versus,3,4,0.2.", BAD_WORD("0.2.")},
    {"an id missing", "versus,3,4,0..4", BAD_WORD("0..4")},
    {"a sign", "versus,3,4,-1", BAD_WORD("-1")},
    {"an id past an int", "versus,3,4,4294967299", BAD_WORD("4294967299")},
    {"an empty word", "versus,3,4,", BAD_WORD("")},
    {"mirror, an empty word", "mirror,", BAD_WORD("")},
    {"a long word", NULL, writeLongWord, .refused = "arena: XG_ARENA_MATCH: the party '0000000000"},
    /* a match that cannot be */
    {"no such table", "versus,300,0", BAD_MATCH},
    {"no such table, new", "versus,300,0,new", BAD_MATCH},
    {"no such character", "versus,3,4,11", BAD_MATCH},
    {"mirror, no such character", "mirror,0.300", BAD_MATCH},
    {"mirror, one twice", "mirror,2.2", BAD_MATCH},
    {"no config", "versus,3", .refused = "arena: XG_ARENA_MATCH: expected <vblank>:battling, "},
    {"practice, no config", "practice,3", .refused = "<vblank>:practice,T,C[,party]"},
    {"practice, bad config", "practice,3,4x", .refused = "<vblank>:practice,T,C[,party]"},
    {"practice, no such table", "practice,253,4", BAD_MATCH},
    {"practice, no such config", "practice,3,16", BAD_MATCH},
    {"practice, extra field", "practice,3,4,new,arena=23", BAD_WORD("new,arena=23")},
    {"practice, duplicate", "practice,3,4,2.2", BAD_MATCH},
    {"practice, mistyped", "practice,3,4,curent", BAD_WORD("curent")},
    {"practice, empty party", "practice,3,4,", BAD_WORD("")},
    {"practice", "practice,3,4", PRACTICE(CURRENT)},
    {"practice, current", "practice,3,4,current", PRACTICE(CURRENT)},
    {"practice, new", "practice,3,4,new", PRACTICE(NEW)},
    {"practice, waiting", "practice,3,4,new", PRACTICE(NEW), .waits = 1},
    {"practice, ids", "practice,3,4,4.2.0", PRACTICE("4,2,0 (from a save)")},
    /* the parties */
    {"no word", "versus,3,4", VERSUS(CURRENT)},
    {"current", "versus,3,4,current", VERSUS(CURRENT)},
    {"new", "versus,3,4,new", VERSUS(NEW)},
    {"three ids", "versus,3,4,0.2.4", VERSUS("0,2,4 (from a save)")},
    {"two ids", "versus,3,4,10.1", VERSUS("10,1,255 (from a save)")},
    {"one id", "versus,3,4,3", VERSUS("3,255,255 (from a save)")},
    {"mirror", "mirror", MIRROR(CURRENT, 1)},
    {"mirror, current", "mirror,current", MIRROR(CURRENT, 1)},
    {"mirror, new", "mirror,new", MIRROR(NEW, 1)},
    {"mirror, three ids", "mirror,4.2.0", MIRROR("4,2,0 (from a save)", 1)},
    {"mirror, one id", "mirror,7", MIRROR("7,255,255 (from a save)", 1)},
    /* the stage */
    {"a stage at the end", "mirror,0.2.4,arena=23", MIRROR("0,2,4 (from a save)", 23)},
    {"a stage in the middle", "mirror,arena=71,new", MIRROR(NEW, 71)},
    {"a stage alone", "mirror,arena=59", MIRROR(CURRENT, 59)},
    {"a stage not listed", "mirror,new,arena=24",
     .refused = "arena: XG_ARENA_MATCH: arena=24 is not one of the stages listed"},
    /* the rest */
    {"white space ends it", "versus,3,4,new 0.2.4", VERSUS(NEW)},
    {"battling", "battling,1,2", .kind = ARENA_MATCH_BATTLING, .asked = ": Battling, story progress 0"},
    {"a wait", "versus,3,4,new", VERSUS(NEW), .waits = 1},
    {"a wait, mirror", "mirror,6.1,arena=30", MIRROR("6,1,255 (from a save)", 30), .waits = 1},
    {"a wait, refused", "versus,3,4,curent", BAD_WORD("curent"), .waits = 1},
};
#define CASES ((int)SDL_arraysize(cases))

/* The vblank a case's request is made at. */
static unsigned madeAt(const Case* c) { return AT + (c->waits ? AFTER : 0); }

static int child(const Case* c) {
    static char request[REQUEST_MAX], value[REQUEST_MAX + 16];
    if (c->write != NULL) {
        c->write(request);
    } else {
        add(request, "%s", c->request);
    }
    CHECK(c->length == 0 || strlen(request) == c->length);
    snprintf(value, sizeof value, "%d:%s", AT, request);
    CHECK(SDL_setenv_unsafe("XG_ARENA_MATCH", value, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_ARENA_LOG", "1", 1) == 0);
    gameState.m1D34_currentParty[0] = 5;
    gameState.m1D34_currentParty[1] = 3;
    gameState.m1D34_currentParty[2] = 255;

    canStart = !c->waits;
    for (vblank = 1; vblank < madeAt(c); vblank++) {
        pcArenaVBlank();
        CHECK(starts == 0 && rosters == 0);
    }
    canStart = 1;
    pcArenaVBlank();
    CHECK(starts == (c->kind != 0));
    CHECK(pcArenaMatchKind() == c->kind);
    CHECK(rosters == (c->roster != NULL));
    if (c->roster != NULL) {
        CHECK(review.ready == 3);
        CHECK(c->roster() == 0);
    }
    /* never again */
    for (int i = 0; i < AFTER; i++) {
        vblank++;
        pcArenaVBlank();
        CHECK(pcArenaMatchKind() == 0);
        CHECK(starts == (c->kind != 0) && rosters == (c->roster != NULL));
    }
    return 0;
}

/* ---- the parent ---- */

static int count(const char* text, const char* what) {
    int n = 0;
    for (const char* at = text; (at = strstr(at, what)) != NULL; at += strlen(what)) n++;
    return n;
}

/* The child's output (stdout and stderr together, SDL_free it) and its exit code, -1 when it did not run. */
static char* runChild(const char* self, int index, int* code) {
    char number[16];
    snprintf(number, sizeof number, "%d", index);
    const char* args[] = {self, number, NULL};
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    *code = -1;
    if (process == NULL) return NULL;
    char* output = SDL_ReadProcess(process, NULL, code);
    SDL_DestroyProcess(process);
    return output;
}

static void runCase(const char* self, int index) {
    const Case* c = &cases[index];
    int before = failures, code;
    char* output = runChild(self, index, &code);
    const char* text = output != NULL ? output : "";
    caseName = c->name;
    EXPECTF(output != NULL && code == 0, "exit %d (%s)", code, output != NULL ? "its checks" : SDL_GetError());

    /* one line for a refusal, none for a match */
    EXPECT(count(text, "arena: XG_ARENA_MATCH") == (c->refused != NULL));
    if (c->refused != NULL) EXPECT(count(text, c->refused) == 1);

    /* the match the real code asked for, and when */
    char at[64];
    snprintf(at, sizeof at, "arena: match asked at vblank %u in mode 1", madeAt(c));
    EXPECT(count(text, "arena: match asked at vblank ") == (c->kind != 0));
    if (c->kind != 0) EXPECT(count(text, at) == 1 && count(text, c->asked) == 1);
    const char* stage = strstr(text, "arena: match stage: ");
    EXPECT((stage != NULL ? atoi(stage + strlen("arena: match stage: ")) : 0) == c->stage);

    if (failures != before) fprintf(stderr, "arena_matchenvtest: '%s' printed:\n%s", c->name, text);
    SDL_free(output);
}

int main(int argc, char** argv) {
    if (argc == 2) {
        int index = atoi(argv[1]);
        CHECK(index >= 0 && index < CASES);
        caseName = cases[index].name;
        return child(&cases[index]);
    }
    CHECK(argc == 1);
    for (int i = 0; i < CASES; i++) runCase(argv[0], i);
    printf("arena_matchenvtest: %d requests, %d checks, %d failed\n", CASES, checks, failures);
    return failures != 0;
}
