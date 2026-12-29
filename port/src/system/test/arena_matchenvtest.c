/* The harness's match request, XG_ARENA_MATCH=<vblank>:<request> (system/arena.c envMatch, asked every vblank by
 * pcArenaVBlank): the whole request is read, up to 1023 characters, and a longer one is refused; a versus, practice or mirror
 * request's party is wholly current, new or one to three ids, anything else is refused, and so is a match that
 * cannot be; each refusal is one line on stderr and starts nothing; a request is made at its vblank, or when a match
 * can next start, and never again. The switch is read once per process, so each request is a child run of this
 * program: the child counts what was asked for, the parent reads the child's stderr (the refusals, and with
 * XG_ARENA_LOG the match's own lines). The game's restart, the settings and the roster's start are stand-ins: no
 * match is played, and there is no card, disc or socket. Each accepted fight is asked for again in a fresh child
 * with the word from the log. Both children check the formation and the running game's party.
 * A side's <save> is a save's word, which goes to the cards (one made-up save), or ready-made heroes,
 * hero.<level>.<id>[.<id>[.<id>]], which never do: the maker is the real one (card/heroes.c), on made-up tables. */
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"

#include "../arena.h"
#include "../arena_roster.h"
#include "../gametext.h"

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
static int gameMode = 1; /* a field past the title */
static int starts;  /* a match's restarts */
static int rosters; /* the roster's starts, and the last one's review */
static ArenaLoadoutReview review;

uint32_t hwVSyncCount(void) { return vblank; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return gameMode; }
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

/* The cards hold one save, card 2's No.12 with Fei, Citan and Billy; how often they were read. Its party's record has
 * the members alone (their levels are 0, as no hero's is). */
static int cardReads;
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) {
    (void)region;
    cardReads++;
    if (max < 1) return 0;
    memset(out, 0, sizeof *out);
    out->card = 1;
    out->number = 12;
    out->joined = 1 << 0 | 1 << 2 | 1 << 4;
    out->party[0] = 0;
    out->party[1] = 2;
    out->party[2] = 4;
    return 1;
}
const uint8_t* cardGameSaveBlock(const CardGameSave* save) {
    static const uint8_t block[1];
    (void)save;
    return block;
}
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
static int gamePacks;
int xgPartyPackGame(XgPartyRecord* out, const GameState* state, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                    XgPartyWhy* why) {
    if (state == &gameState) gamePacks++;
    if (codes == NULL) {
        if (why) *why = (XgPartyWhy){XG_PARTY_NO_CODES, -1, "no codes for the party"};
        return XG_PARTY_NO_CODES;
    }
    return xgPartyPack(out, NULL, members, codes, why);
}
int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                XgPartyWhy* why) {
    (void)block; (void)codes; (void)why;
    memset(out, 0, sizeof *out);
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        out->m4_members[k] = (uint8_t)members[k];
        out->m3_count += members[k] != XG_PARTY_NONE;
    }
    return XG_PARTY_OK;
}

/* What the disc gives in a case: the names' codes and the heroes' tables (made up: all zeros), or not. */
enum { DISC, NO_CODES, NO_TABLES };
static int disc;
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    memset(codes, 0, XG_PARTY_CODE_TABLE);
    return disc != NO_CODES;
}
int xgPartyDecodeName(const uint8_t src[XG_PARTY_NAME], const uint8_t* codes, uint8_t out[XG_PARTY_NAME]) {
    (void)src; (void)codes;
    memset(out, 0, XG_PARTY_NAME);
    return 1;
}
static XgHeroTables tables;
static int gameTables;         /* how often the running game's were asked for */
static const char* imageAsked; /* the image they were asked from, NULL none */
const XgHeroTables* xgHeroGameTables(void) {
    gameTables++;
    tables.ready = disc != NO_TABLES;
    return &tables;
}
const XgHeroTables* xgHeroImageTables(const char* path) {
    imageAsked = path;
    tables.ready = 1;
    return &tables;
}
uint8_t* gtLzss(const uint8_t* src, int size, int* outSize) { /* (for xgHeroTablesInit, which nothing here calls) */
    (void)src; (void)size;
    *outSize = 0;
    return NULL;
}

/* Every record passes its check where there are codes. The last two are kept: a party's start checks player 1's,
 * then player 2's. */
static XgPartyRecord checked[2];
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    if (codes == NULL) {
        if (why != NULL) snprintf(why->text, sizeof why->text, "no codes");
        return XG_PARTY_NO_CODES;
    }
    checked[0] = checked[1];
    checked[1] = *r;
    return XG_PARTY_OK;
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

/* ---- the sides of a party vs party, and of mixed teams ---- */

typedef struct {
    int level; /* the heroes'; 0 a save's party */
    int ids[XG_PARTY_MEMBERS];
} Side;
static const Side* sides; /* the case's two */

/* The record is the side's: those members in that order, each at that level, and nobody else. */
static int checkSide(const XgPartyRecord* r, const Side* side) {
    int members = 0;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        CHECK(r->m4_members[k] == side->ids[k]);
        if (side->ids[k] == XG_PARTY_NONE) continue;
        CHECK(r->m10_characters[k][offsetof(GameStateCharacter, m62_Level)] == side->level);
        members++;
    }
    CHECK(r->m3_count == members);
    return 0;
}

static int checkMixed(void) {
    CHECK(review.current.loadout.mixed == 1);
    CHECK(review.current.loadout.side[0].count == 1 && review.current.loadout.side[1].count == 2);
    return checkSide(&review.current.record, &sides[0]) || checkSide(&review.current.secondRecord, &sides[1]);
}

/* ---- the cases ---- */

enum { ON_FOOT = 1, IN_GEARS };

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
    /* where a side is a <save> or heroes */
    Side sides[2];            /* a party's (ARENA_MATCH_PARTY, checkMixed) */
    const char* made[2];      /* what the log says of the heroes made, NULL none */
    int cards;                /* how often the cards are read */
    int disc;                 /* what the disc gives */
    const char* noSide;       /* the one line on stderr when a side's word is refused, but for `made`; NULL none */
    int fight;                /* ON_FOOT or IN_GEARS for a fight that starts */
    int noGame;
} Case;

#define STR_(x) #x
#define STR(x) STR_(x)
#define VERSUS(party) .kind = ARENA_MATCH_VERSUS, .asked = ": versus battle table 3 config 4, party " party
#define PRACTICE(party) .kind = ARENA_MATCH_VERSUS, .asked = ": practice table 3 config 4, party " party
#define MIRROR(party, n)                                                                                               \
    .kind = ARENA_MATCH_MIRROR, .stage = n,                                                                            \
    .asked = ": mirror match table " STR(VERSUS_MIRROR_TABLE) " config " STR(VERSUS_MIRROR_CONFIG) ", party " party
#define CURRENT "5,3,255 (from a save)" /* the stand-in game's party */
#define PACKED "5,3,255 (its record)"   /* the same as a fight takes it */
#define NEW "0,2,255 (a new game's)"
#define BAD_WORD(word) .refused = "arena: XG_ARENA_MATCH: the party '" word "' is not current, new or one to three"
#define BAD_MATCH .refused = "arena: XG_ARENA_MATCH: no such match: "
/* Made-up config bytes, byte i is i * 7. */
#define FORMATION "00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d9"
#define FIGHT(mode, suffix)                                                                                           \
    .kind = ARENA_MATCH_VERSUS, .fight = mode, .asked = " (a game loaded): fight," FORMATION suffix ", party " PACKED "\n"
#define BAD_FIGHT .refused = "arena: XG_ARENA_MATCH: expected <vblank>:fight,<64 hex digits>[,gears]"
#define BAD_FORMATION .refused = "arena: XG_ARENA_MATCH: the fight needs an enemy and no story event"
#define PARTY(one, two, n)                                                                                             \
    .kind = ARENA_MATCH_PARTY, .stage = n,                                                                             \
    .asked = ": party vs party table " STR(VERSUS_MIRROR_TABLE) " config " STR(VERSUS_MIRROR_CONFIG)                   \
             ", player 1 " one ", player 2 " two " (their records)"
#define MADE(level, names, ids) "arena: party vs party: ready-made heroes at level " level ": " names " (" ids ")\n"
#define BAD_HERO(word)                                                                                                 \
    .noSide = "arena: ready-made heroes are hero.<level 1-99>.<id 0-10>[.<id>[.<id>]], not '" word "'\n"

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
    /* a fight with the running game's party */
    {"fight", "fight," FORMATION, FIGHT(ON_FOOT, "")},
    {"fight, gears", "fight," FORMATION ",gears", FIGHT(IN_GEARS, ",gears")},
    {"fight, upper case, waiting", "fight,00070E151C232A31383F464D545B626970777E858C939AA1A8AFB6BDC4CBD2D9,gears",
     FIGHT(IN_GEARS, ",gears"), .waits = 1},
    {"fight, 63 digits", "fight,00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d", BAD_FIGHT},
    {"fight, 65 digits", "fight," FORMATION "0", BAD_FIGHT},
    {"fight, not hex", "fight,00070e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2dg", BAD_FIGHT},
    {"fight, gear", "fight," FORMATION ",gear", BAD_FIGHT},
    {"fight, trailing comma", "fight," FORMATION ",", BAD_FIGHT},
    {"fight, more after gears", "fight," FORMATION ",gears,", BAD_FIGHT},
    {"fight, a stage", "fight," FORMATION ",arena=23", BAD_FIGHT},
    {"fight, stage before gears", "fight," FORMATION ",arena=23,gears", BAD_FIGHT},
    {"fight, another word", "fight," FORMATION " gears", .refused = "arena: XG_ARENA_MATCH: unexpected text"},
    {"fight, no enemy", "fight,00070e151c232a317fff7fff7fff7fff70777e858c939aa1a8afb6bdc4cbd2d9", BAD_FORMATION},
    {"fight, event", "fight,00270e151c232a31383f464d545b626970777e858c939aa1a8afb6bdc4cbd2d9", BAD_FORMATION},
    {"fight, no game", "fight," FORMATION, .noGame = 1, .refused = "arena: XG_ARENA_MATCH: no game loaded"},
    {"fight, party refused", "fight," FORMATION, .disc = NO_CODES, .refused = "arena: XG_ARENA_MATCH: no codes for the party"},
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
    /* ready-made heroes: that level and those ids for each side, and no card read */
    {"heroes, three ids", "party,hero.50.0.2.4,hero.50.1.6.8", PARTY("0,2,4", "1,6,8", 1),
     .sides = {{50, {0, 2, 4}}, {50, {1, 6, 8}}},
     .made = {MADE("50", "Fei, Citan, Billy", "0,2,4"), MADE("50", "Elly, Emeralda, Maria", "1,6,8")}},
    {"heroes, two ids", "party,hero.1.10.3,hero.99.9.7", PARTY("10,3,255", "9,7,255", 1),
     .sides = {{1, {10, 3, 255}}, {99, {9, 7, 255}}},
     .made = {MADE("1", "Emeralda (adult), Bart", "10,3"), MADE("99", "Citan (sword), Chu-Chu", "9,7")}},
    {"heroes, one id, a stage", "party,hero.7.5,hero.60.0,arena=23", PARTY("5,255,255", "0,255,255", 23),
     .sides = {{7, {5, 255, 255}}, {60, {0, 255, 255}}}, .made = {MADE("7", "Rico", "5"), MADE("60", "Fei", "0")}},
    {"heroes, a wait", "party,hero.50.0,hero.50.1", PARTY("0,255,255", "1,255,255", 1), .waits = 1,
     .sides = {{50, {0, 255, 255}}, {50, {1, 255, 255}}}, .made = {MADE("50", "Fei", "0"), MADE("50", "Elly", "1")}},
    {"heroes, mixed", "roster,mixed,hero.50.0.2.4+1.0,hero.99.10.9.8+1.1+1.1", .roster = checkMixed,
     .sides = {{50, {0, 2, 4}}, {99, {10, 9, 8}}},
     .made = {MADE("50", "Fei, Citan, Billy", "0,2,4"),
              MADE("99", "Emeralda (adult), Citan (sword), Maria", "10,9,8")}},
    /* a save's word still goes to the cards */
    {"saves", "party,2.12.4.0,2.12", PARTY("4,0,255", "0,2,4", 1), .cards = 2,
     .sides = {{0, {4, 0, 255}}, {0, {0, 2, 4}}}},
    {"heroes against a save", "party,hero.50.1.6.8,2.12.0.2.4", PARTY("1,6,8", "0,2,4", 1), .cards = 1,
     .sides = {{50, {1, 6, 8}}, {0, {0, 2, 4}}}, .made = {MADE("50", "Elly, Emeralda, Maria", "1,6,8")}},
    {"no such save", "party,1.2,hero.50.0", .cards = 1,
     .noSide = "arena: no save No.02 of this game on card 1\n"},
    {"no save's word", "party,curent,hero.50.0",
     .noSide = "arena: a save is <card>.<number>[.<id>...], not 'curent'\n"},
    /* heroes that are none */
    {"level 0", "party,hero.0.0,hero.50.1", BAD_HERO("hero.0.0")},
    {"level 100", "party,hero.100.0,hero.50.1", BAD_HERO("hero.100.0")},
    {"heroes, no such character", "party,hero.50.11,hero.50.1", BAD_HERO("hero.50.11")},
    {"heroes, nobody's id", "party,hero.50.0.255,hero.50.1", BAD_HERO("hero.50.0.255")},
    {"heroes, a fourth id", "party,hero.50.0.2.4.5,hero.50.1", BAD_HERO("hero.50.0.2.4.5")},
    {"heroes, a dot at the end", "party,hero.50.0.,hero.50.1", BAD_HERO("hero.50.0.")},
    {"heroes, a dot after three", "party,hero.50.0.2.4.,hero.50.1", BAD_HERO("hero.50.0.2.4.")},
    {"heroes, no id", "party,hero.50,hero.50.1", BAD_HERO("hero.50")},
    {"heroes, a dot and no id", "party,hero.50.,hero.50.1", BAD_HERO("hero.50.")},
    {"heroes, no level", "party,hero,hero.50.1", BAD_HERO("hero")},
    {"heroes, a level missing", "party,hero..0,hero.50.1", BAD_HERO("hero..0")},
    {"heroes, an id missing", "party,hero.50.0..4,hero.50.1", BAD_HERO("hero.50.0..4")},
    {"heroes, a sign", "party,hero.50.-1,hero.50.1", BAD_HERO("hero.50.-1")},
    {"heroes, a level's sign", "party,hero.+50.0,hero.50.1", BAD_HERO("hero.+50.0")},
    {"heroes, a level past an int", "party,hero.4294967346.0,hero.50.1", BAD_HERO("hero.4294967346.0")},
    {"heroes, an id past an int", "party,hero.50.4294967296,hero.50.1", BAD_HERO("hero.50.4294967296")},
    {"heroes and more", "party,hero.50.0x,hero.50.1", BAD_HERO("hero.50.0x")},
    {"heroes, another word", "party,heroes.50.0,hero.50.1", BAD_HERO("heroes.50.0")},
    {"heroes, a third side", "party,hero.50.0,hero.50.1,hero.50.2", BAD_HERO("hero.50.1,hero.50.2"),
     .made = {MADE("50", "Fei", "0")}},
    {"heroes, player 2's refused", "party,hero.50.0,hero.0.1", BAD_HERO("hero.0.1"),
     .made = {MADE("50", "Fei", "0")}},
    {"heroes, mixed, refused", "roster,mixed,hero.100.0+1.0,hero.50.1+1.1", BAD_HERO("hero.100.0")},
    /* a party that cannot be: the maker's own rule */
    {"both Citans", "party,hero.50.2.9,hero.50.1",
     .noSide = "arena: hero.50.2.9: members 2, 9, 255: both forms of Citan\n"},
    {"both Emeraldas", "party,hero.50.6.0.10,hero.50.1",
     .noSide = "arena: hero.50.6.0.10: members 6, 0, 10: both forms of Emeralda\n"},
    {"heroes, one twice", "party,hero.50.4.4,hero.50.1",
     .noSide = "arena: hero.50.4.4: members 4, 4, 255: somebody twice\n"},
    {"both Citans, mixed", "roster,mixed,hero.50.0+1.0,hero.50.9.2+1.1", .made = {MADE("50", "Fei", "0")},
     .noSide = "arena: hero.50.9.2: members 9, 2, 255: both forms of Citan\n"},
    /* a disc that cannot be read */
    {"heroes, no codes", "party,hero.50.0,hero.50.1", .disc = NO_CODES,
     .noSide = "arena: hero.50.0: no character-code table (the disc)\n"},
    {"heroes, no tables", "party,hero.50.0,hero.50.1", .disc = NO_TABLES,
     .noSide = "arena: hero.50.0: no new game's tables to make a hero from\n"},
};
#define CASES ((int)SDL_arraysize(cases))

/* The vblank a case's request is made at. */
static unsigned madeAt(const Case* c) { return AT + (c->waits ? AFTER : 0); }

static int child(const Case* c, const char* replay) {
    static char request[REQUEST_MAX], value[REQUEST_MAX + 16];
    if (replay != NULL) {
        CHECK(c->fight);
        add(request, "%s", replay);
    } else if (c->write != NULL) {
        c->write(request);
    } else {
        add(request, "%s", c->request);
    }
    CHECK(c->length == 0 || strlen(request) == c->length);
    snprintf(value, sizeof value, "%d:%s", AT, request);
    CHECK(SDL_setenv_unsafe("XG_ARENA_MATCH", value, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_ARENA_LOG", "1", 1) == 0);
    if (c->noGame) gameMode = 0;
    gameState.m1D34_currentParty[0] = 5;
    gameState.m1D34_currentParty[1] = 3;
    gameState.m1D34_currentParty[2] = 255;
    disc = c->disc;
    sides = c->sides;

    canStart = !c->waits;
    for (vblank = 1; vblank < madeAt(c); vblank++) {
        pcArenaVBlank();
        CHECK(starts == 0 && rosters == 0);
        CHECK(gamePacks == 0);
    }
    canStart = 1;
    pcArenaVBlank();
    CHECK(starts == (c->kind != 0));
    CHECK(pcArenaMatchKind() == c->kind);
    if (c->fight) {
        PcArenaFight fight;
        CHECK(pcArenaMatchSolo() && pcArenaMatchFight(&fight));
        CHECK(fight.music == -1 && fight.gears == (c->fight == IN_GEARS));
        for (size_t i = 0; i < sizeof fight.config; i++) CHECK(fight.config[i] == i * 7);
        CHECK(gamePacks == 1 && checked[1].m3_count == 2);
        CHECK(memcmp(checked[1].m4_members, gameState.m1D34_currentParty, XG_PARTY_MEMBERS) == 0);
    }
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
    if (c->kind == ARENA_MATCH_PARTY) CHECK(checkSide(&checked[0], &sides[0]) == 0 && checkSide(&checked[1], &sides[1]) == 0);
    CHECK(cardReads == c->cards);
    CHECK(imageAsked == NULL); /* the running game's tables */
    return 0;
}

/* An online session's --save (netplay.c): the heroes' tables come from the image it names, not from the game's, which
 * may not have its disc yet. */
static void checkImage(void) {
    static const uint8_t codes[XG_PARTY_CODE_TABLE];
    static const char image[] = "session.cue";
    const Side side = {50, {0, 2, 4}};
    XgPartyRecord r;
    caseName = "a session's heroes";
    EXPECT(pcArenaPackSave("hero.50.0.2.4", codes, image, &r) == 1 && checkSide(&r, &side) == 0);
    EXPECT(imageAsked == image && gameTables == 0 && cardReads == 0);
}

/* ---- the parent ---- */

static int count(const char* text, const char* what) {
    int n = 0;
    for (const char* at = text; (at = strstr(at, what)) != NULL; at += strlen(what)) n++;
    return n;
}

/* The child's output (stdout and stderr together, SDL_free it) and its exit code, -1 when it did not run. */
static char* runChild(const char* self, int index, const char* replay, int* code) {
    char number[16];
    snprintf(number, sizeof number, "%d", index);
    const char* args[] = {self, number, replay, NULL};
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
    char* output = runChild(self, index, NULL, &code);
    const char* text = output != NULL ? output : "";
    caseName = c->name;
    EXPECTF(output != NULL && code == 0, "exit %d (%s)", code, output != NULL ? "its checks" : SDL_GetError());

    /* one line for a refusal, none for a match */
    EXPECT(count(text, "arena: XG_ARENA_MATCH") == (c->refused != NULL));
    if (c->refused != NULL) {
        EXPECT(count(text, c->refused) == 1);
        EXPECT(strstr(text, "arena: XG_ARENA_MATCH: ") == text && count(text, "\n") == 1);
    }

    /* the heroes made, and a side refused: its line, and nothing else but theirs */
    int made = 0;
    for (int side = 0; side < 2; side++) {
        if (c->made[side] == NULL) continue;
        made++;
        EXPECT(count(text, c->made[side]) == 1);
    }
    EXPECT(count(text, "ready-made heroes at level ") == made);
    if (c->noSide != NULL) EXPECT(count(text, c->noSide) == 1 && count(text, "\n") == made + 1);

    /* the match the real code asked for, and when */
    char at[64];
    snprintf(at, sizeof at, "arena: match asked at vblank %u in mode 1", madeAt(c));
    EXPECT(count(text, "arena: match asked at vblank ") == (c->kind != 0));
    if (c->kind != 0) EXPECT(count(text, at) == 1 && count(text, c->asked) == 1);
    const char* stage = strstr(text, "arena: match stage: ");
    EXPECT((stage != NULL ? atoi(stage + strlen("arena: match stage: ")) : 0) == c->stage);
    if (c->fight) {
        const char* word = strstr(text, "fight,");
        const char* end = word ? strstr(word, ", party ") : NULL;
        EXPECT(end != NULL && !strstr(text, "match music:"));
        if (end != NULL) {
            char request[REQUEST_MAX];
            snprintf(request, sizeof request, "%.*s", (int)(end - word), word);
            char* replay = runChild(self, index, request, &code);
            EXPECTF(replay && code == 0 && strcmp(replay, text) == 0, "replayed %s: %s", request,
                    replay ? replay : SDL_GetError());
            SDL_free(replay);
        }
    }

    if (failures != before) fprintf(stderr, "arena_matchenvtest: '%s' printed:\n%s", c->name, text);
    SDL_free(output);
}

int main(int argc, char** argv) {
    if (argc == 2 || argc == 3) {
        int index = atoi(argv[1]);
        CHECK(index >= 0 && index < CASES);
        caseName = cases[index].name;
        return child(&cases[index], argv[2]);
    }
    CHECK(argc == 1);
    for (int i = 0; i < CASES; i++) runCase(argv[0], i);
    checkImage();
    printf("arena_matchenvtest: %d requests, %d checks, %d failed\n", CASES, checks, failures);
    return failures != 0;
}
