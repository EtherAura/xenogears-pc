/* A local match's life (system/arena.c, "matches from anywhere"): asked, given up or on, started again by a soft reset,
 * ended by itself or left, and the kept game back; Battling's entry bytes over a rematch; the swap to disc 1 at a
 * match's soft reset; and the loaded game, which a soft reset without a match forgets. The test makes the calls the
 * platform and the game make, in their order, and looks at every vblank's answer. The game's restart and return, the
 * screens' modes, the versus session and the drive are stand-ins that the cases set and that count what they are asked:
 * no game restarts, no disc is read and no battle runs. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_minigame.h"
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
static const char* matchName = "";
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "arena_matchtest: '%s', %s: ", caseName, matchName)
#include "test/check.h"

#define WAIT 5 /* the vblanks watched where nothing may change */

/* system/arena.c: reset.c's portSoftReset and options.c's boot mode and start ask these */
void pcArenaSoftReset(void);
int pcArenaBootMode(void);
int pcArenaStartState(void);

/* ---- the stand-ins ---- */

GameState gameState;
int pcWideView;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;

/* What the module asked for since the case began. */
static struct {
    int restarts, returns; /* the game's restart into a match, and the return to the kept game */
    int rosterClears;
    int savedGears;
    int swaps, reloads; /* cdSwapForReset (also where it fails), and the file tables read again */
} did;

static uint32_t vblank;
uint32_t hwVSyncCount(void) { return vblank; }
static int drawing;
int pcPhotoDrawing(void) { return drawing; }

/* The save-state dispatcher: a request waits (busy), then a game is kept. */
static int busy, kept;
int stateBusy(void) { return busy; }
int stateKept(void) { return kept; }
int stateRestartAvailable(const char** why) { (void)why; return !busy && !kept; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) {
    EXPECT(keep == 1 && entry == softReboot);
    did.restarts++;
}
void stateRequestReturn(void) { did.returns++; }

/* The mode bootGame started last and the screen shown (PC_WIDE_*, the kernel's numbers), and the versus session. */
static int gameMode, wideMode, versus;
int portGameMode(void) { return gameMode; }
int pcWideGetMode(void) { return wideMode; }
int pcVersusSession(void) { return versus; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
static int online, keyboardPort, com2;
int netplayActive(void) { return online; }
void padSetKeyboardPort(int port) { keyboardPort = port; }
int pcGauntletState(void) { return 0; }
int pcGauntletAutoSetting(void) { return 0; }
int pcArenaRosterCallGear(void) { return 0; }
int pcArenaRosterStartInGear(void) { return 0; }
int pcArenaRosterStage(void) { return 0; }
void pcVersusApplySavedGears(const XgPartyRecord* party) { (void)party; did.savedGears++; }

/* The drive: the disc in it, the other one (each a disc's number, 0 no Xenogears disc), and whether a swap works. */
static int discIn, discOther, swapWorks;
int cdBootDiscNumber(void) { return discIn; }
int cdSwapOtherNumber(void) { return discOther; }
const char* cdSwapPath(int which) { (void)which; return "image"; }
int cdSwapForReset(void) {
    int in = discIn;
    did.swaps++;
    if (!swapWorks) return 0;
    discIn = discOther;
    discOther = in;
    return 1;
}
void cdBootTablesReload(void) { did.reloads++; }

void pcArenaRosterClear(void) { did.rosterClears++; }

int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
void portStartKeepMusic(int music) { (void)music; }
void ClearImage(RECT* rect, s32 r, s32 g, s32 b) { (void)rect; (void)r; (void)g; (void)b; }
static int versusOptions;
enum { SONG = 17, THEME = 29 };
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) {
    if (versusOptions && !strcmp(key, "arena_music")) return SONG + 1;
    if (versusOptions && !strcmp(key, "arena_stage")) return pcArenaStageId(0) + 1;
    if (versusOptions && !strcmp(key, "arena_com_level")) return 2;
    return def;
}
int settingsBool(const char* key, int def) {
    if (!strcmp(key, "arena_p1_com") || !strcmp(key, "arena_player2_keyboard")) return 1;
    if (!strcmp(key, "arena_p2_com")) return com2;
    if (versusOptions && (!strcmp(key, "arena_com_show") || !strcmp(key, "arena_opponent_hp") ||
                          !strcmp(key, "arena_versus_gears") || !strcmp(key, "arena_versus_call_gear") ||
                          !strcmp(key, "arena_versus_exit_gear"))) return 1;
    return def;
}

/* What a match asked for by XG_ARENA_MATCH would need: none is asked here. */
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) { (void)out; (void)max; (void)region; return 0; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { (void)save; return NULL; }
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) { (void)codes; return 1; }
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)codes; (void)why;
    return r->m3_count == 1 ? XG_PARTY_OK : XG_PARTY_NO_CODES;
}
int xgPartyPackGame(XgPartyRecord* out, const GameState* state, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                    XgPartyWhy* why) {
    (void)state;
    return xgPartyPack(out, NULL, members, codes, why);
}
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

/* ---- the matches ---- */

typedef struct {
    const char* name;
    int kind, table, config;
    int mode;  /* the kernel mode it boots into */
    int disc1; /* it is played from disc 1 where that disc is at hand */
} Match;

enum { BATTLING, VERSUS, MIRROR, ROSTER, CARDS, RPS, MATCHES };
static const Match matches[MATCHES] = {
    [BATTLING] = {"Battling", ARENA_MATCH_BATTLING, 2, 1, 4, 0},
    [VERSUS] = {"a versus battle", ARENA_MATCH_VERSUS, 3, 4, 1, 1},
    [MIRROR] = {"a mirror match", ARENA_MATCH_MIRROR, 0, 0, 1, 1},
    [ROSTER] = {"an enemy roster", ARENA_MATCH_ROSTER, 2, 13, 1, 1},
    /* the minigames' terms 0: opponent 0, one player */
    [CARDS] = {"the card game", ARENA_MATCH_MINIGAME, MINIGAME_CARDS, 0, 1, 0},
    [RPS] = {"rock-paper-scissors", ARENA_MATCH_MINIGAME, MINIGAME_RPS, 0, 1, 1},
};
static const int versusBattles[] = {VERSUS, MIRROR, ROSTER};
static const int minigames[] = {CARDS, RPS};
#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

static const Match* match; /* the case's */

/* ---- the steps ---- */

static void vblanks(int n) {
    for (int i = 0; i < n; i++) {
        vblank++;
        pcArenaVBlank();
    }
}

static void show(int mode) { gameMode = wideMode = mode; }

static int phaseIs(int phase) {
    int kind = 0;
    return pcArenaMatchPhase(&kind) == phase && (phase == ARENA_PHASE_IDLE || kind == match->kind);
}

/* Nothing changes over some vblanks: the match is on, and no return is asked for. */
static void staysOn(void) {
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_IN));
    EXPECT(did.returns == 0);
}

/* A case starts in a field with no match, also where the checks of the one before failed; disc 1 is in the drive. */
static void begin(const char* name, const Match* m) {
    caseName = name;
    matchName = m != NULL ? m->name : "no match";
    match = m;
    busy = kept = 0;
    versus = PC_VERSUS_IDLE;
    show(PC_WIDE_FIELD);
    pcArenaMatchQuit();
    pcVersusCancel();
    vblanks(1);
    EXPECT(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE);
    discIn = 1;
    discOther = 2;
    swapWorks = 1;
    memset(&gameState, 0, sizeof gameState);
    memset(&did, 0, sizeof did);
}

static void ask(void) {
    static const int party[3] = {0, 2, 255};
    int before = did.restarts;
    EXPECT(pcArenaMatchStart(match->kind, match->table, match->config, party, 0) == 1);
    EXPECT(phaseIs(ARENA_PHASE_PENDING));
    EXPECT(did.restarts == before + 1);
}

/* The kernel after a soft reset: the mode to boot, and the start written into the fresh game. A versus battle's start
 * asks for its formation, which the field takes to start the battle (game/field/arena_field.c); no match can be asked
 * while one waits. */
static void boot(void) {
    int table = -1, config = -1;
    int battle = match->kind != ARENA_MATCH_BATTLING && match->kind != ARENA_MATCH_MINIGAME;
    EXPECT(pcArenaBootMode() == match->mode);
    EXPECT(pcArenaStartState() == 1);
    EXPECT(phaseIs(ARENA_PHASE_IN));
    EXPECT(pcVersusPending(&table, &config) == battle);
    if (match->kind == ARENA_MATCH_VERSUS) {
        EXPECT(table == match->table && config == match->config && !pcVersusMirrorAsked());
    }
    pcVersusTaken();
}

/* From the menu's ask to the match on: the request waits, the game is kept, and the soft reset boots the match. */
static void startMatch(void) {
    ask();
    busy = 1;
    vblanks(1);
    busy = 0;
    kept = 1;
    pcArenaSoftReset();
    EXPECT(phaseIs(ARENA_PHASE_PENDING));
    boot();
}

/* The match is over: one return is asked for, however long the game stays kept, and then the match is idle. */
static void comeBack(void) {
    EXPECT(phaseIs(ARENA_PHASE_LEAVING));
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_LEAVING));
    EXPECT(did.returns == 1);
    kept = 0;
    vblanks(1);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(did.returns == 1 && did.restarts == 1);
}

static void leaveMatch(void) {
    EXPECT(did.returns == 0);
    pcArenaMatchLeave();
    comeBack();
}

/* ---- the cases ---- */

static void asked(const Match* m) {
    begin("asked", m);
    ask();
    busy = 1;
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_PENDING));
    busy = 0;
    kept = 1;
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_PENDING));
    EXPECT(pcArenaBootMode() == m->mode);
    /* neither: the game could not be kept */
    kept = 0;
    vblanks(1);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(pcArenaBootMode() == -1);
    EXPECT(pcArenaStartState() == 0);
    EXPECT(did.returns == 0);
    ask(); /* a new one can be asked, and is given up the same way */
    vblanks(1);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(pcArenaBootMode() == -1);
    EXPECT(did.restarts == 2 && did.returns == 0);
}

static void on(const Match* m) {
    begin("on", m);
    EXPECT(pcArenaBootMode() == -1);
    EXPECT(pcArenaStartState() == 0);
    startMatch();
    EXPECT(pcArenaBootMode() == m->mode);
    staysOn();
    leaveMatch();
}

static void battlingEnds(void) {
    static const int others[] = {PC_WIDE_KERNEL, PC_WIDE_FIELD, PC_WIDE_BATTLE, PC_WIDE_WORLDMAP, PC_WIDE_MENU,
                                 PC_WIDE_MOVIE};
    begin("Battling's end", &matches[BATTLING]);
    startMatch();
    for (int i = 0; i < COUNT(others); i++) {
        show(others[i]);
        staysOn();
    }
    show(PC_WIDE_BATTLING);
    staysOn();
    show(PC_WIDE_FIELD);
    vblanks(1);
    EXPECT(did.returns == 1);
    comeBack();
}

static void versusEnds(const Match* m) {
    begin("a versus battle's end", m);
    startMatch();
    staysOn(); /* the staging field: no session yet */
    versus = PC_VERSUS_LEAVING;
    staysOn();
    versus = PC_VERSUS_IDLE;
    staysOn();
    versus = PC_VERSUS_IN;
    show(PC_WIDE_BATTLE);
    staysOn();
    versus = PC_VERSUS_IDLE;
    vblanks(1);
    EXPECT(did.returns == 1);
    comeBack();
}

static void minigameStays(const Match* m) {
    static const int sessions[] = {PC_VERSUS_IDLE, PC_VERSUS_LEAVING, PC_VERSUS_IN, PC_VERSUS_IDLE};
    begin("a minigame's end", m);
    startMatch();
    for (int mode = 0; mode < PC_WIDE_KINDS; mode++) {
        show(mode);
        for (int i = 0; i < COUNT(sessions); i++) {
            versus = sessions[i];
            staysOn();
        }
    }
    leaveMatch(); /* its own prompt's, or the menu's */
}

/* What a match's end goes by: Battling's mode, or the battle's session. */
static void reach(int there) {
    if (match->kind == ARENA_MATCH_BATTLING) {
        show(there ? PC_WIDE_BATTLING : PC_WIDE_FIELD);
    } else {
        versus = there ? PC_VERSUS_IN : PC_VERSUS_IDLE;
    }
}

static void resetForgets(const Match* m) {
    begin("a soft reset while on", m);
    startMatch();
    reach(1);
    staysOn();
    pcArenaSoftReset();
    EXPECT(phaseIs(ARENA_PHASE_IN));
    reach(0);
    staysOn(); /* the kernel boots */
    boot();
    staysOn();
    reach(1);
    staysOn();
    reach(0);
    vblanks(1);
    EXPECT(did.returns == 1);
    comeBack();
}

typedef struct { u8 b[6]; } Entry;

static void setEntry(Entry e) {
    battlingEntryParams = e.b[0];
    battlingEntryMatchType = e.b[1];
    battlingEntryGear1 = e.b[2];
    battlingEntryGear2 = e.b[3];
    battlingEntryWinsNeeded = e.b[4];
    battlingEntryComLevel = e.b[5];
}

static int entryIs(Entry e) {
    return battlingEntryParams == e.b[0] && battlingEntryMatchType == e.b[1] && battlingEntryGear1 == e.b[2] &&
           battlingEntryGear2 == e.b[3] && battlingEntryWinsNeeded == e.b[4] && battlingEntryComLevel == e.b[5];
}

static void battlingRematch(void) {
    static const Entry mainMenu = {{1, 0, 0, 0, 0, 0}};
    static const Entry left = {{2, 3, 4, 5, 6, 7}}; /* the game's, as it leaves them */
    begin("Battling's entry bytes", &matches[BATTLING]);
    setEntry(left);
    startMatch();
    EXPECT(entryIs(mainMenu));
    setEntry(left);
    drawing = 1;
    pcArenaMatchRematch();
    drawing = 0;
    pcArenaSoftReset();
    boot();
    EXPECT(entryIs(mainMenu)); /* the player's own reset */
    for (int i = 0; i < 2; i++) {
        setEntry(left);
        pcArenaMatchRematch();
        pcArenaSoftReset();
        boot();
        EXPECT(entryIs(left));
    }
    pcArenaSoftReset(); /* a rematch is for its own reset only */
    boot();
    EXPECT(entryIs(mainMenu));
    leaveMatch();
}

static void practiceMatch(void) {
    const Match* m = &matches[VERSUS];
    XgPartyRecord record = {.m4_members = {4, 255, 255}};
    begin("practice", m);
    EXPECT(!pcArenaMatchStartPractice(m->table, m->config, NULL));
    EXPECT(!pcArenaMatchStartPractice(m->table, m->config, &record));
    record.m3_count = 1;
    EXPECT(pcArenaMatchStartPractice(m->table, m->config, &record));
    EXPECT(phaseIs(ARENA_PHASE_PENDING) && !pcArenaPractice());
    versus = PC_VERSUS_IN;
    pcArenaKeyboard(1);
    EXPECT(keyboardPort == 0 && !pcArenaPad2Playing());
    com2 = 1;
    EXPECT(!pcComSide(0) && !pcComSide(1));
    com2 = 0;
    versus = PC_VERSUS_IDLE;
    kept = 1;
    for (int i = 0; i < 2; i++) {
        if (i) pcArenaMatchRematch();
        pcArenaSoftReset();
        boot();
        EXPECT(pcArenaPractice() && pcArenaMatchOn() == 1);
        EXPECT(pcArenaApplyMatchParty() && gameState.m1D34_currentParty[0] == 4);
        EXPECT(!pcArenaMatchStartSaved(m->kind, m->table, m->config, &record));
        EXPECT(pcArenaPractice());
        reach(1);
        staysOn();
        pcArenaKeyboard(1);
        EXPECT(keyboardPort == 0 && !pcArenaPad2Playing());
        com2 = 1;
        EXPECT(!pcComSide(0) && !pcComSide(1));
        com2 = 0;
        online = 1;
        EXPECT(!pcArenaPractice() && pcArenaMatchOn() == 2);
        online = 0;
        reach(0);
    }
    leaveMatch();
    EXPECT(!pcArenaPractice() && !pcArenaMatchOn() && keyboardPort == 0);

    begin("versus after practice", m);
    startMatch();
    EXPECT(!pcArenaMatchStartPractice(m->table, m->config, &record));
    EXPECT(!pcArenaPractice());
    reach(1);
    pcArenaKeyboard(1);
    EXPECT(keyboardPort == 1 && pcArenaPad2Playing());
    com2 = 1;
    EXPECT(pcComSide(0) && pcComSide(1));
    com2 = 0;
    reach(0);
    leaveMatch();
    EXPECT(keyboardPort == 0);
}

/* The player's options stay set even when a fight overrides them. */
static void checkSettings(void) {
    EXPECT(pcVersusComSetting(0) && pcVersusComSetting(1) && pcArenaComShowSetting());
    EXPECT(pcArenaComLevelSetting() == 2 && pcArenaPlayer2Keyboard() && pcVersusOpponentHpSetting());
    EXPECT(pcVersusGearsSetting() && pcVersusCallGearSetting() && pcVersusExitGearSetting());
    EXPECT(pcArenaMusicSetting() == SONG + 1 && pcArenaStageSetting() == pcArenaStageId(0) + 1);
}

static void noFight(void) {
    PcArenaFight copy;
    u8 party[3], places[3];
    checkSettings();
    EXPECT(!pcArenaMatchSolo() && !pcArenaMatchFight(&copy));
    EXPECT(pcComShow() && pcArenaMusic(THEME) == SONG);
    EXPECT(pcVersusStage(party, places) == pcArenaStageId(0));
    EXPECT(pcArenaMatchGear(PC_GEAR_RIDE) && pcArenaMatchGear(PC_GEAR_CALL) && pcArenaMatchGear(PC_GEAR_EXIT));
    EXPECT(!pcArenaMatchGear(0));
    if (versus == PC_VERSUS_IN) EXPECT(pcVersusGears());
}

static void fightTerms(const PcArenaFight* expected) {
    PcArenaFight copy = {0};
    u8 party[3] = {7, 7, 7}, places[3] = {8, 8, 8};
    checkSettings();
    EXPECT(pcArenaMatchSolo() && !pcArenaPractice());
    EXPECT(pcArenaMatchFight(&copy));
    EXPECT(memcmp(copy.config, expected->config, sizeof copy.config) == 0);
    EXPECT(copy.gears == expected->gears && copy.music == expected->music);
    EXPECT(!pcComSide(0) && pcComSide(1) && !pcComShow());
    EXPECT(pcArenaMusic(THEME) == (expected->music == -1 ? THEME : expected->music));
    EXPECT(pcVersusStage(party, places) == -1 && party[0] == 7 && places[0] == 8);
    EXPECT(pcArenaMatchGear(PC_GEAR_RIDE) == expected->gears);
    EXPECT(pcArenaMatchGear(PC_GEAR_CALL | PC_GEAR_RIDE) == expected->gears);
    EXPECT(!pcArenaMatchGear(PC_GEAR_CALL) && !pcArenaMatchGear(PC_GEAR_EXIT));
    if (versus == PC_VERSUS_IN) EXPECT(pcVersusGears() == expected->gears);
    pcArenaKeyboard(1);
    EXPECT(keyboardPort == 0 && !pcArenaPad2Playing());
    com2 = 0; /* even with a second human player selected */
    EXPECT(pcComSide(1) && !pcArenaPad2Playing());
    com2 = 1;
}

static void soloMatch(int gears, int music) {
    static const Match solo = {"one enemy group", ARENA_MATCH_VERSUS, 0, 0, 1, 1};
    XgPartyRecord record = {.m3_count = 1, .m4_members = {4, 255, 255}};
    GameStateCharacter member = {.mA0_gearNum = 2};
    PcArenaFight fight = {.gears = gears, .music = music};
    memcpy(record.m10_characters[0], &member, sizeof member);
    for (int i = 0; i < 0x20; i++) fight.config[i] = (u8)(i + 1);
    memset(fight.config + 8, 0xFF, 8);
    fight.config[15] = 0x80; /* only the last slot has an enemy */
    PcArenaFight expected = fight;
    begin("solo fight", &solo);
    EXPECT(pcArenaMatchStartFight(&fight, &record));
    EXPECT(phaseIs(ARENA_PHASE_PENDING) && did.restarts == 1);
    /* Both inputs belong to the caller. Change them before the first boot. */
    fight.config[0]++;
    fight.gears = !gears;
    fight.music = SONG;
    record.m4_members[0] = 7;
    fightTerms(&expected);
    reach(1);
    fightTerms(&expected);
    reach(0);
    kept = 1;
    for (int i = 0; i < 2; i++) {
        if (i) pcArenaMatchRematch();
        pcArenaSoftReset();
        boot();
        reach(1);
        staysOn();
        EXPECT(pcArenaMatchOn() == 1);
        EXPECT(!pcArenaMatchStartFight(&fight, &record));
        EXPECT(!pcArenaMatchStartPractice(2, 3, &record));
        fightTerms(&expected);
        EXPECT(pcArenaApplyMatchParty() && gameState.m1D34_currentParty[0] == 4);
        EXPECT(gameState.m26C_party[4].mA0_gearNum == (gears ? 2 : 0xFF));
        EXPECT(did.savedGears == (i + 1) * gears);
        online = 1;
        noFight();
        EXPECT(pcArenaMatchOn() == 2 && pcComSide(0) && pcComSide(1));
        pcArenaKeyboard(1);
        EXPECT(keyboardPort == 1);
        online = 0;
        fightTerms(&expected);
        reach(0);
    }
    leaveMatch();
    EXPECT(!pcArenaMatchOn() && keyboardPort == 0);
    noFight();
}

static void afterFight(int practice) {
    const Match* m = &matches[VERSUS];
    XgPartyRecord record = {.m3_count = 1, .m4_members = {5, 255, 255}};
    begin(practice ? "practice after solo" : "versus after solo", m);
    EXPECT(practice ? pcArenaMatchStartPractice(m->table, m->config, &record)
                    : pcArenaMatchStartSaved(m->kind, m->table, m->config, &record));
    noFight();
    kept = 1;
    pcArenaSoftReset();
    boot();
    reach(1);
    noFight();
    EXPECT(pcArenaPractice() == practice);
    EXPECT(pcComSide(0) == !practice && pcComSide(1) == !practice);
    pcArenaKeyboard(1);
    EXPECT(keyboardPort == !practice);
    EXPECT(pcArenaApplyMatchParty() && gameState.m1D34_currentParty[0] == 5 && did.savedGears == 1);
    reach(0);
    leaveMatch();
}

static void soloCases(void) {
    XgPartyRecord record = {.m4_members = {4, 255, 255}};
    PcArenaFight fight = {0};
    versusOptions = com2 = 1;
    begin("refused solo fights", &matches[VERSUS]);
    EXPECT(!pcArenaMatchStartFight(&fight, &record)); /* xgPartyCheck refuses a zero count */
    record.m3_count = 1;
    EXPECT(!pcArenaMatchStartFight(NULL, &record));
    EXPECT(!pcArenaMatchStartFight(&fight, NULL));
    fight.config[1] = 0x20;
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    fight.config[1] = 0;
    fight.music = -2;
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    fight.music = ARENA_MUSIC_IDS;
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    fight.music = -1;
    online = 1;
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    online = 0;
    memset(fight.config + 8, 0x7F, 8);
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    memset(fight.config + 8, 0xFF, 8);
    EXPECT(!pcArenaMatchStartFight(&fight, &record));
    EXPECT(phaseIs(ARENA_PHASE_IDLE) && !did.restarts);
    noFight();

    soloMatch(0, -1);
    afterFight(0);
    soloMatch(1, 0);
    afterFight(1);
    soloMatch(1, ARENA_MUSIC_IDS - 1);
    versusOptions = com2 = 0;
}

static void returned(const Match* m) {
    int clears = m->kind == ARENA_MATCH_ROSTER;
    begin("the return", m);
    startMatch();
    pcArenaMatchLeave();
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_LEAVING));
    EXPECT(did.rosterClears == 0); /* the game is still the match's */
    kept = 0;
    vblanks(1);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(did.rosterClears == clears);
    vblanks(WAIT);
    EXPECT(phaseIs(ARENA_PHASE_IDLE));
    EXPECT(did.rosterClears == clears);
    EXPECT(did.returns == 1);
}

/* A soft reset with these discs, and what it does with them: the swaps, the tables read again, the disc then in. */
static void resetSwaps(int in, int other, int swaps, int reloads, int then) {
    discIn = in;
    discOther = other;
    did.swaps = did.reloads = 0;
    pcArenaSoftReset();
    EXPECTF(did.swaps == swaps, "%d", did.swaps);
    EXPECTF(did.reloads == reloads, "%d", did.reloads);
    EXPECTF(discIn == then, "disc %d", discIn);
}

static void disc1(const Match* m) {
    begin("disc 1", m);
    discIn = 2;
    discOther = 1;
    ask();
    kept = 1;
    resetSwaps(2, 1, m->disc1, m->disc1, m->disc1 ? 1 : 2); /* the match's first start */
    boot();
    resetSwaps(2, 1, m->disc1, m->disc1, m->disc1 ? 1 : 2); /* a reset while it is on */
    boot();
    resetSwaps(1, 2, 0, 0, 1);
    boot();
    leaveMatch();
}

static void swapFails(const Match* m) {
    begin("a swap that brings no disc 1", m);
    discIn = 2;
    discOther = 1;
    ask();
    kept = 1;
    swapWorks = 0;
    resetSwaps(2, 1, 1, 0, 2);
    boot();
    swapWorks = 1;
    resetSwaps(2, 0, 2, 0, 2); /* the other image is no longer disc 1: the one before goes back in */
    boot();
    leaveMatch();
}

static void gameForgotten(void) {
    begin("a soft reset without a match", NULL);
    pcArenaSoftReset();
    EXPECT(pcArenaGameLoaded() == 0);
    vblanks(1); /* in a field */
    EXPECT(pcArenaGameLoaded() == 1);
    kept = 1;
    pcArenaSoftReset();
    EXPECT(pcArenaGameLoaded() == 1);
    kept = 0;
    pcArenaSoftReset();
    EXPECT(pcArenaGameLoaded() == 0);
    EXPECT(pcArenaBootMode() == -1 && pcArenaStartState() == 0);
    EXPECT(did.restarts == 0 && did.returns == 0);
}

int main(void) {
    for (int i = 0; i < MATCHES; i++) asked(&matches[i]);
    for (int i = 0; i < MATCHES; i++) on(&matches[i]);
    battlingEnds();
    for (int i = 0; i < COUNT(versusBattles); i++) versusEnds(&matches[versusBattles[i]]);
    for (int i = 0; i < COUNT(minigames); i++) minigameStays(&matches[minigames[i]]);
    resetForgets(&matches[BATTLING]);
    for (int i = 0; i < COUNT(versusBattles); i++) resetForgets(&matches[versusBattles[i]]);
    battlingRematch();
    practiceMatch();
    soloCases();
    for (int i = 0; i < MATCHES; i++) returned(&matches[i]);
    for (int i = 0; i < MATCHES; i++) disc1(&matches[i]);
    for (int i = 0; i < MATCHES; i++) {
        if (matches[i].disc1) swapFails(&matches[i]);
    }
    gameForgotten();
    printf("arena_matchtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
