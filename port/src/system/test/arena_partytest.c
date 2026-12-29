/* The party a match starts with (system/arena.c): the kept game's members as that game has them, a new game's, or a
 * save's record with its items, rounds and Gears; the story's flags that go with it; and the requests that are
 * refused. The test makes the calls the platform and the game make, in their order: the ask, the new game the restart
 * leaves, the match's start and, for a record, what the battle asks before it loads its party. The games and the
 * records are made up, no byte of one the same as the new game's, and each case compares the whole GameState with a
 * copy built here, so that a stray write is seen. The restart, the settings, the roster's answers, the record's check
 * and the parts of its Gears are stand-ins: no card, disc or game data is read, no game restarts and no battle runs. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_wide.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"
#include "cd/cd.h"

#include "../arena.h"
#include "../arena_roster.h"
#include "../savestate.h"
#include "../stateimage.h"

static const char* caseName = "";
static char detail[96]; /* which of the case's matches */
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "arena_partytest: '%s', %s: ", caseName, detail)
#include "test/check.h"
#define DETAIL(...) snprintf(detail, sizeof detail, __VA_ARGS__)
#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

#define NOBODY 255
#define ON_FOOT 0xFF /* the Gear number of a character without one */
#define CHARACTERS 11
#define GEARS 20
#define TABLE 3 /* the formation asked for, where the case is not about it */
#define CONFIG 4
#define FIELD 100       /* a field past the title */
#define TITLE_FIELD 490 /* the title's */
#define START_FIELD 22  /* a versus battle's start */

int pcArenaStartState(void); /* system/arena.c: options.c's portStartState asks it */

/* ---- the stand-ins ---- */

GameState gameState;
int pcWideView;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;

/* What a case sets: the two settings that allow Gears, and the roster's answers. */
static struct {
    int callGear, gears;
    int rosterCallGear, rosterStartInGear;
} allow;
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) {
    if (strcmp(key, "arena_versus_call_gear") == 0) return allow.callGear;
    if (strcmp(key, "arena_versus_gears") == 0) return allow.gears;
    return def;
}
int pcArenaRosterCallGear(void) { return allow.rosterCallGear; }
int pcArenaRosterStartInGear(void) { return allow.rosterStartInGear; }

/* The saved Gears' parts: the calls, and the record of the last one. */
static int gearCalls;
static XgPartyRecord gearRecord;
void pcVersusApplySavedGears(const XgPartyRecord* party) {
    gearCalls++;
    gearRecord = *party;
}

/* Every record passes its check. */
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    memset(codes, 0, XG_PARTY_CODE_TABLE);
    codes[1] = 0x41;
    return 1;
}
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)r; (void)codes; (void)why;
    return XG_PARTY_OK;
}

/* Echo the ids handed to the packer. In this game member 5 has not joined. */
int xgPartyPackGame(XgPartyRecord* out, const GameState* state, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                    XgPartyWhy* why) {
    EXPECT(pcArenaGameLoaded());
    EXPECT(state == &gameState);
    EXPECT(codes != NULL && codes[1] == 0x41);
    memset(out, 0, sizeof *out);
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = members[k];
        if (id == 5 || (id >= CHARACTERS && id != NOBODY)) {
            int reason = id == 5 ? XG_PARTY_NOT_JOINED : XG_PARTY_BAD_MEMBERS;
            if (why != NULL) *why = (XgPartyWhy){reason, k, "packer refused this member"};
            return reason;
        }
        out->m4_members[k] = (u8)id;
        out->m3_count += id != NOBODY;
    }
    return XG_PARTY_OK;
}

/* The restart is only counted; the cases put the new game in place. */
static int restarts, stateIsKept;
int stateBusy(void) { return 0; }
int stateKept(void) { return stateIsKept; }
int stateRestartAvailable(const char** why) { (void)why; return !stateIsKept; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; restarts++; }
void stateRequestReturn(void) {}

uint32_t hwVSyncCount(void) { return 1; }
int portGameMode(void) { return PC_WIDE_FIELD; }
int pcPhotoDrawing(void) { return 0; }
int netplayActive(void) { return 0; }
int pcWideGetMode(void) { return PC_WIDE_FIELD; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
void portStartKeepMusic(int music) { (void)music; }
void ClearImage(RECT* rect, s32 r, s32 g, s32 b) { (void)rect; (void)r; (void)g; (void)b; }
int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }

/* What a match asked for by XG_ARENA_MATCH would need: none is asked here. */
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) { (void)out; (void)max; (void)region; return 0; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { (void)save; return NULL; }
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                XgPartyWhy* why) {
    (void)out; (void)block; (void)members; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
const XgHeroTables* xgHeroGameTables(void) { return NULL; }
const XgHeroTables* xgHeroImageTables(const char* path) { (void)path; return NULL; }
int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why) {
    (void)out; (void)t; (void)ask; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
int pcArenaLoadoutApprove(ArenaLoadoutReview* r, int player, int approve) {
    (void)r; (void)player; (void)approve;
    return 0;
}
int pcArenaRosterStart(const ArenaLoadoutReview* r, const char** why) { (void)r; (void)why; return 0; }
void pcArenaRosterClear(void) {}

/* ---- the made-up games and records ---- */

static GameState keptGame;  /* the one the match is asked in */
static GameState freshGame; /* the new one after the restart */
static GameState savedGame; /* the one a record is packed from */
static GameState expected;

/* Bytes from base to base + 79: each game has a range of its own, with neither 0 nor 255 in it, and one character's
 * or Gear's bytes are not another's. HP, EP and fuel are below their maximum. */
static void fill(GameState* game, int base) {
    u8* bytes = (u8*)game;
    for (size_t i = 0; i < sizeof *game; i++) bytes[i] = (u8)(base + (int)(i % 79));
    for (int c = 0; c < CHARACTERS; c++) {
        GameStateCharacter* m = &game->m26C_party[c];
        m->m4E_MaxHP = (u16)(m->m4C_HP + 0x0101);
        m->m52_MaxMP = (u16)(m->m50_MP + 0x0101);
    }
    for (int i = 0; i < GEARS; i++) {
        GameStateGear* g = &game->m978_gears[i];
        g->m64_maxHp = (s32)((uint32_t)g->m60_hp + 0x01010101u);
        g->m3A_maxFuel = (u16)(g->m38_fuel + 0x0101);
    }
}

/* Each match of a case: new games, nothing asked yet and no Gears allowed. */
static void begin(void) {
    fill(&keptGame, 1);
    fill(&freshGame, 84);
    fill(&savedGame, 167);
    freshGame.m1D30_partyMemberBitField = 0x2000; /* bits of no character: they stay */
    freshGame.m1D32_partyFrameMask = 0x4000;
    for (int c = 0; c < CHARACTERS; c++) savedGame.m26C_party[c].mA0_gearNum = (u8)(GEARS - 1 - c);
    memset(&allow, 0, sizeof allow);
    restarts = gearCalls = 0;
}

/* A record's lists, entry i: no id is its own count, and none of these is a byte of the new game. */
static u8 itemId(int i) { return (u8)(1 + i); }
static u8 itemCount(int i) { return (u8)(48 - i); }
static u8 ammoId(int i) { return (u8)(167 + i); }
static u8 ammoCount(int i) { return (u8)(250 - i); }

/* The saved game's members as a save's record, with the first `items` items and `ammo` rounds. */
static void makeRecord(XgPartyRecord* r, const int party[3], int items, int ammo) {
    memset(r, 0, sizeof *r);
    r->m0_format = XG_PARTY_FORMAT;
    r->m1_region = 'U';
    r->m8_size[0] = XG_PARTY_BYTES & 0xFF;
    r->m8_size[1] = XG_PARTY_BYTES >> 8;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int c = party[k];
        r->m4_members[k] = (u8)c;
        if (c == NOBODY) continue;
        r->m3_count++;
        memcpy(r->m10_characters[k], &savedGame.m26C_party[c], sizeof r->m10_characters[k]);
        memcpy(r->m1FC_abilities[k], &savedGame.m16C0_abilities[c], sizeof r->m1FC_abilities[k]);
        memcpy(r->m25C_names[k], savedGame.m0_names[c], sizeof r->m25C_names[k]);
        memset(r->m3B8_gearEquip[k], 1 + k, sizeof r->m3B8_gearEquip[k]);
    }
    for (int i = 0; i < items; i++) {
        r->m298_itemIds[i] = itemId(i);
        r->m2C8_itemCounts[i] = itemCount(i);
    }
    for (int i = 0; i < ammo; i++) {
        r->m2F8_ammoIds[i] = ammoId(i);
        r->m328_ammoCounts[i] = ammoCount(i);
    }
    memcpy(r->m358_ammoTable, savedGame.m22B8_ammoCounts, sizeof r->m358_ammoTable);
}

/* ---- the steps ---- */

/* The whole game state is the expected one. */
static int sameState(void) {
    const u8* is = (const u8*)&gameState;
    const u8* should = (const u8*)&expected;
    size_t at = 0;
    while (at < sizeof gameState && is[at] == should[at]) at++;
    if (at == sizeof gameState) return 1;
    fprintf(stderr, "arena_partytest: gameState + 0x%04X is 0x%02X, not 0x%02X\n", (unsigned)at, is[at], should[at]);
    return 0;
}

static int phaseIs(int phase) { return pcArenaMatchPhase(NULL) == phase; }

/* The kept game is played in a field for a vblank. */
static void play(int field) {
    keptGame.m231A_fieldID = (u16)field;
    gameState = keptGame;
    pcArenaVBlank();
}

/* The match was asked for: one restart, which keeps the game and leaves a new one. */
static void restart(void) {
    EXPECT(phaseIs(ARENA_PHASE_PENDING));
    EXPECT(restarts == 1);
    stateIsKept = 1;
    gameState = freshGame;
    expected = freshGame;
}

/* The match is on, in its field at the story's start. */
static void start(void) {
    EXPECT(pcArenaStartState() == 1);
    EXPECT(phaseIs(ARENA_PHASE_IN));
    expected.m1930_fieldVarsBackup[0] = 0;
    expected.m231A_fieldID = START_FIELD;
}

/* Back at an idle match, also where a check failed: its formation given up, the match left and the game back. */
static void finish(void) {
    pcVersusCancel();
    pcArenaMatchQuit();
    stateIsKept = 0;
    if (!phaseIs(ARENA_PHASE_IDLE)) pcArenaVBlank();
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
}

static void expectIds(const int party[3]) {
    for (int k = 0; k < 3; k++) {
        expected.m1D34_currentParty[k] = (u8)party[k];
        if (party[k] != NOBODY) expected.m1D30_partyMemberBitField |= (u16)(1 << party[k]);
    }
}

#define STORY_FLAGS 0x3000 /* the second forms' */

static void expectFlags(int flags) {
    expected.m22B6_gameFlags = (u16)((expected.m22B6_gameFlags & ~STORY_FLAGS) | (flags & STORY_FLAGS));
}

static void expectKeptMember(int c) {
    GameStateCharacter* m = &expected.m26C_party[c];
    *m = keptGame.m26C_party[c];
    m->m4C_HP = m->m4E_MaxHP;
    m->m50_MP = m->m52_MaxMP;
    expected.m16C0_abilities[c] = keptGame.m16C0_abilities[c];
    memcpy(expected.m0_names[c], keptGame.m0_names[c], sizeof expected.m0_names[c]);
    int gear = m->mA0_gearNum;
    if (gear >= GEARS) return;
    GameStateGear* g = &expected.m978_gears[gear];
    *g = keptGame.m978_gears[gear];
    g->m60_hp = g->m64_maxHp;
    g->m38_fuel = g->m3A_maxFuel;
    memcpy(expected.m0_names[CHARACTERS + gear], keptGame.m0_names[CHARACTERS + gear], sizeof expected.m0_names[0]);
}

static void expectRecord(const int party[3], int items, int ammo, int gears) {
    int flags = 0;
    for (int k = 0; k < 3; k++) {
        int c = party[k];
        expected.m1D34_currentParty[k] = (u8)c;
        if (c == NOBODY) continue;
        GameStateCharacter* m = &expected.m26C_party[c];
        *m = savedGame.m26C_party[c];
        m->m4C_HP = m->m4E_MaxHP;
        m->m50_MP = m->m52_MaxMP;
        m->m56_battleCommandLoadout = (u8)c;
        if (!gears) m->mA0_gearNum = ON_FOOT;
        expected.m16C0_abilities[c] = savedGame.m16C0_abilities[c];
        memcpy(expected.m0_names[c], savedGame.m0_names[c], sizeof expected.m0_names[c]);
        expected.m1D30_partyMemberBitField |= (u16)(1 << c);
        expected.m1D32_partyFrameMask |= (u16)(1 << c);
        flags |= c == 9 ? 0x2000 : c == 10 ? 0x1000 : 0;
    }
    expectFlags(flags);
    for (int k = 0; k < 3; k++) expected.m22B1_isOnGear[k] = 0;
    for (int i = 0; i < COUNT(expected.m2026_inventory0Ids); i++) {
        expected.m2026_inventory0Ids[i] = i < items ? itemId(i) : 0;
        expected.m1F90_inventory0Counts[i] = i < items ? itemCount(i) : 0;
    }
    for (int i = 0; i < COUNT(expected.m1D9C_inventory1Ids); i++) {
        expected.m1D9C_inventory1Ids[i] = i < ammo ? ammoId(i) : 0;
        expected.m1D38_inventory1Counts[i] = i < ammo ? ammoCount(i) : 0;
    }
    memcpy(expected.m22B8_ammoCounts, savedGame.m22B8_ammoCounts, sizeof expected.m22B8_ammoCounts);
}

/* ---- the cases ---- */

static const int kinds[] = {ARENA_MATCH_VERSUS, ARENA_MATCH_MIRROR, ARENA_MATCH_ROSTER};
static const char* kindName(int kind) {
    return kind == ARENA_MATCH_VERSUS ? "versus" : kind == ARENA_MATCH_MIRROR ? "mirror" : "roster";
}

/* The games are as the cases need them. */
static void madeUp(void) {
    int same = 0, full = 0;
    caseName = "the made-up games";
    DETAIL("all three");
    begin();
    for (size_t i = 0; i < sizeof(GameState); i++) {
        u8 fresh = ((const u8*)&freshGame)[i];
        same += ((const u8*)&keptGame)[i] == fresh || ((const u8*)&savedGame)[i] == fresh;
    }
    for (int c = 0; c < CHARACTERS; c++) {
        const GameStateCharacter* kept = &keptGame.m26C_party[c];
        const GameStateCharacter* saved = &savedGame.m26C_party[c];
        full += kept->m4C_HP >= kept->m4E_MaxHP || kept->m50_MP >= kept->m52_MaxMP;
        full += saved->m4C_HP >= saved->m4E_MaxHP || saved->m50_MP >= saved->m52_MaxMP;
    }
    for (int i = 0; i < GEARS; i++) {
        const GameStateGear* g = &keptGame.m978_gears[i];
        full += g->m60_hp >= g->m64_maxHp || g->m38_fuel >= g->m3A_maxFuel;
    }
    EXPECTF(same == 0, "%d bytes", same);
    EXPECTF(full == 0, "%d", full);
}

/* Of the party only its ids and member bits are written. */
static void idsOnly(int kind, int fromSave, int loaded) {
    static const int parties[][3] = {{0, 2, NOBODY}, {10, 5, 3}, {7, NOBODY, 1}};
    for (int i = 0; i < COUNT(parties); i++) {
        DETAIL("%s, party %d", kindName(kind), i);
        gameState = keptGame;
        EXPECT(pcArenaGameLoaded() == loaded);
        restarts = 0;
        EXPECT(pcArenaMatchStart(kind, TABLE, CONFIG, parties[i], fromSave) == 1);
        restart();
        start();
        expectIds(parties[i]);
        EXPECT(sameState());
        finish();
    }
}

static void noGameParty(void) {
    XgPartyRecord record;
    XgPartyWhy why = {0};
    DETAIL("no current party");
    expected = gameState;
    EXPECT(pcArenaGameParty(&record, &why) == 0);
    EXPECT(why.reason == XG_PARTY_BAD_SAVE && why.member == -1 && why.text[0]);
    EXPECT(pcArenaGameParty(&record, NULL) == 0);
    EXPECT(sameState());
}

static void noGameLoaded(void) {
    caseName = "no game loaded yet"; /* no vblank in a field so far: it runs first */
    begin();
    keptGame.m231A_fieldID = FIELD;
    gameState = keptGame;
    noGameParty();
    for (int i = 0; i < COUNT(kinds); i++) idsOnly(kinds[i], 1, 0);
}

static void atTheTitle(void) {
    caseName = "at the title after a game";
    begin();
    play(FIELD);
    EXPECT(pcArenaGameLoaded() == 1);
    play(TITLE_FIELD);
    noGameParty();
    for (int i = 0; i < COUNT(kinds); i++) idsOnly(kinds[i], 1, 0);
}

static void runningParty(void) {
    const struct {
        u8 slots[3], packed[3];
    } parties[] = {
        {{10, 0, 2}, {10, 0, 2}},
        {{NOBODY, 10, 0}, {10, 0, NOBODY}},
        {{10, NOBODY, 0}, {10, 0, NOBODY}},
        {{10, 0, NOBODY}, {10, 0, NOBODY}},
        {{NOBODY, 0, NOBODY}, {0, NOBODY, NOBODY}},
    };
    XgPartyRecord record;
    caseName = "pack the running party";
    begin();
    play(FIELD);
    for (int i = 0; i < COUNT(parties); i++) {
        DETAIL("party %d", i);
        memcpy(gameState.m1D34_currentParty, parties[i].slots, sizeof parties[i].slots);
        expected = gameState;
        EXPECT(pcArenaGameParty(&record, NULL) == 1);
        EXPECT(!memcmp(record.m4_members, parties[i].packed, sizeof record.m4_members));
        EXPECT(sameState());
    }
    const int refusedIds[] = {5, 11, 254};
    for (int i = 0; i < COUNT(refusedIds); i++) {
        XgPartyWhy why = {0};
        DETAIL("id %d after an empty place", refusedIds[i]);
        memcpy(gameState.m1D34_currentParty, (u8[3]){10, NOBODY, (u8)refusedIds[i]}, 3);
        expected = gameState;
        EXPECT(pcArenaGameParty(&record, &why) == 0);
        EXPECT(why.reason == (refusedIds[i] == 5 ? XG_PARTY_NOT_JOINED : XG_PARTY_BAD_MEMBERS));
        EXPECT(why.member == 1 && !strcmp(why.text, "packer refused this member"));
        EXPECT(sameState());
    }
}

static void newGamesParty(void) {
    caseName = "a new game's party";
    begin();
    play(FIELD);
    for (int i = 0; i < COUNT(kinds); i++) idsOnly(kinds[i], 0, 1);
}

static void keptMatch(int kind, const int party[3], const int gears[3]) {
    DETAIL("%s, members %d,%d,%d with Gears %d,%d,%d", kindName(kind), party[0], party[1], party[2], gears[0], gears[1],
           gears[2]);
    begin();
    for (int k = 0; k < 3; k++) {
        if (party[k] != NOBODY) keptGame.m26C_party[party[k]].mA0_gearNum = (u8)gears[k];
    }
    play(FIELD);
    EXPECT(pcArenaGameLoaded() == 1);
    EXPECT(pcArenaMatchStart(kind, TABLE, CONFIG, party, 1) == 1);
    restart();
    start();
    expectIds(party);
    for (int k = 0; k < 3; k++) {
        if (party[k] != NOBODY) expectKeptMember(party[k]);
    }
    EXPECT(sameState());
    finish();
}

static void keptGamesParty(void) {
    static const struct {
        int party[3], gears[3];
    } parties[] = {
        {{0, 1, 2}, {0, 19, 7}},      {{3, 4, 5}, {18, 255, 1}},     {{6, 7, 8}, {255, 12, 0}},
        {{10, 9, NOBODY}, {19, 3, 0}}, {{2, NOBODY, 0}, {5, 0, 2}}, {{4, NOBODY, NOBODY}, {10, 0, 0}},
    };
    static const int alone[3] = {8, NOBODY, NOBODY};
    caseName = "the kept game's party";
    for (int i = 0; i < COUNT(kinds); i++) {
        for (int p = 0; p < COUNT(parties); p++) keptMatch(kinds[i], parties[p].party, parties[p].gears);
    }
    caseName = "the kept game's Gears"; /* every number: 0 to 19 are Gears, the others none */
    for (int gear = 0; gear < 256; gear++) keptMatch(ARENA_MATCH_VERSUS, alone, (const int[3]){gear, 0, 0});
}

/* A record's match from its ask to its party; begin() and what the case allows come before it. gears: the members keep
 * their Gears. Nothing of the record is written until the battle asks, and nothing at all before the match is on. */
static void recordMatch(int kind, const int party[3], int items, int ammo, int gears) {
    XgPartyRecord record;
    makeRecord(&record, party, items, ammo);
    play(FIELD);
    expected = keptGame;
    EXPECT(pcArenaApplyMatchParty() == 0);
    EXPECT(pcArenaMatchStartSaved(kind, TABLE, CONFIG, &record) == 1);
    EXPECT(pcArenaApplyMatchParty() == 0);
    EXPECT(sameState());
    restart();
    EXPECT(pcArenaApplyMatchParty() == 0);
    EXPECT(sameState());
    start();
    EXPECT(sameState());
    EXPECT(gearCalls == 0);
    EXPECT(pcArenaApplyMatchParty() == 1);
    expectRecord(party, items, ammo, gears);
    EXPECT(sameState());
    EXPECTF(gearCalls == gears, "%d", gearCalls);
    if (gears) EXPECT(memcmp(&gearRecord, &record, sizeof record) == 0);
    finish();
}

static void recordsParty(void) {
    static const int parties[][3] = {{4, 0, 10}, {1, 3, 5}, {8, 6, NOBODY}, {7, 2, NOBODY}, {9, NOBODY, NOBODY}};
    caseName = "a record's party";
    for (int i = 0; i < COUNT(kinds); i++) {
        for (int p = 0; p < COUNT(parties); p++) {
            DETAIL("%s, members %d,%d,%d", kindName(kinds[i]), parties[p][0], parties[p][1], parties[p][2]);
            begin();
            recordMatch(kinds[i], parties[p], 1, 1, 0);
        }
    }
}

static const int recordParty[3] = {2, 0, 7}; /* where the case is not about the members */

static void recordsLists(void) {
    static const int lengths[] = {1, XG_PARTY_ITEMS};
    caseName = "a record's lists";
    for (int i = 0; i < COUNT(lengths); i++) {
        for (int a = 0; a < COUNT(lengths); a++) {
            DETAIL("%d items, %d rounds", lengths[i], lengths[a]);
            begin();
            recordMatch(ARENA_MATCH_VERSUS, recordParty, lengths[i], lengths[a], 0);
        }
    }
}

/* Either of a kind's own two switches allows the Gears; the other pair, the roster's or the settings', is set the
 * other way round and has no say. */
static void recordsGears(void) {
    for (int i = 0; i < COUNT(kinds); i++) {
        int roster = kinds[i] == ARENA_MATCH_ROSTER;
        caseName = roster ? "a record's Gears, a roster's" : "a record's Gears";
        for (int on = 0; on < 4; on++) {
            int call = on & 1, ready = on >> 1, others = on == 0;
            DETAIL("%s, call Gear %d, in Gears %d, the other pair %d", kindName(kinds[i]), call, ready, others);
            begin();
            allow.callGear = roster ? others : call;
            allow.gears = roster ? others : ready;
            allow.rosterCallGear = roster ? call : others;
            allow.rosterStartInGear = roster ? ready : others;
            recordMatch(kinds[i], recordParty, 1, 1, on != 0);
        }
    }
}

typedef struct {
    const char* what;
    int table, config, party[3];
    int accepted;
} Request;

static const Request requests[] = {
    {"nobody first", TABLE, CONFIG, {NOBODY, 0, 2}, 0},
    {"id 11 first", TABLE, CONFIG, {11, 0, 2}, 0},
    {"id 11 second", TABLE, CONFIG, {0, 11, 2}, 0},
    {"id 11 third", TABLE, CONFIG, {0, 2, 11}, 0},
    {"id -1 first", TABLE, CONFIG, {-1, 0, 2}, 0},
    {"id -1 second", TABLE, CONFIG, {0, -1, 2}, 0},
    {"id -1 third", TABLE, CONFIG, {0, 2, -1}, 0},
    {"first and second the same", TABLE, CONFIG, {2, 2, 0}, 0},
    {"first and third the same", TABLE, CONFIG, {2, 0, 2}, 0},
    {"second and third the same", TABLE, CONFIG, {0, 2, 2}, 0},
    {"table 253", 253, CONFIG, {0, 2, NOBODY}, 0},
    {"config 16", TABLE, 16, {0, 2, NOBODY}, 0},
    {"table 252", 252, CONFIG, {0, 2, NOBODY}, 1},
    {"config 15", TABLE, 15, {0, 2, NOBODY}, 1},
    {"id 10 first", TABLE, CONFIG, {10, 0, 2}, 1},
    {"id 10 second", TABLE, CONFIG, {0, 10, 2}, 1},
    {"id 10 third", TABLE, CONFIG, {0, 2, 10}, 1},
};

/* No match is on or asked for, and the game is as it was. */
static void refused(int answer) {
    EXPECT(answer == 0);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(pcArenaMatchKind() == 0 && pcArenaMatchOn() == 0);
    EXPECT(restarts == 0);
    expected = keptGame;
    EXPECT(sameState());
    finish();
}

static void refusals(void) {
    caseName = "refused or accepted";
    for (int i = 0; i < COUNT(requests); i++) {
        const Request* r = &requests[i];
        int table = -1, config = -1;
        DETAIL("%s", r->what);
        begin();
        play(FIELD);
        int answer = pcArenaMatchStart(ARENA_MATCH_VERSUS, r->table, r->config, r->party, 0);
        if (!r->accepted) {
            refused(answer);
            continue;
        }
        EXPECT(answer == 1);
        restart();
        start();
        expectIds(r->party);
        EXPECT(sameState());
        EXPECT(pcVersusPending(&table, &config) == 1);
        EXPECTF(table == r->table && config == r->config, "%d,%d", table, config);
        finish();
    }
    /* party vs party has a start of its own, with two records (pcArenaMatchStartParty) */
    XgPartyRecord record;
    begin();
    makeRecord(&record, recordParty, 1, 1);
    play(FIELD);
    for (int fromSave = 0; fromSave < 2; fromSave++) {
        DETAIL("party vs party, from the save %d", fromSave);
        refused(pcArenaMatchStart(ARENA_MATCH_PARTY, TABLE, CONFIG, recordParty, fromSave));
    }
    DETAIL("party vs party, one record");
    refused(pcArenaMatchStartSaved(ARENA_MATCH_PARTY, TABLE, CONFIG, &record));
}

int main(void) {
    madeUp();
    noGameLoaded();
    atTheTitle();
    runningParty();
    newGamesParty();
    keptGamesParty();
    recordsParty();
    recordsLists();
    recordsGears();
    refusals();
    printf("arena_partytest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
