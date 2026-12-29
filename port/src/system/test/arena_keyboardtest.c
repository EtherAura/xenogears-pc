/* Player 2's keyboard (system/arena.c pcArenaKeyboard, pcArenaSetPlayer2Keyboard; the setting
 * arena_player2_keyboard): the port the keyboard plays on, through a minigame match, which is played in a field
 * whose every frame calls pcArenaKeyboard(0), through a Battling match, a field's Battling session and a versus
 * battle; and the menu's checkbox, which moves it at once while one of them runs and never otherwise. The pads,
 * the settings' file and the game's restart are stand-ins: no key is read and no match is played. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_minigame.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"

#include "../arena.h"
#include "../arena_roster.h"
#include "../minigame.h"
#include "../savestate.h"

static const char* caseName = "";
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "arena_keyboardtest: '%s': ", caseName)
#include "test/check.h"

#define FRAMES 10 /* a field's frames watched */

int pcArenaStartState(void); /* system/arena.c: options.c's portStartState asks it */

/* ---- the stand-ins ---- */

GameState gameState;
int pcWideView;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;

/* pad.c: 0 the keyboard plays on port 1, 1 on port 2; and how often it was told. */
static int port, moves;
void padSetKeyboardPort(int p) {
    port = p;
    moves++;
}

/* The one setting that is held; the others are their defaults. */
static int keyboard2, saves;
static int isKeyboard2(const char* key) { return strcmp(key, "arena_player2_keyboard") == 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { return isKeyboard2(key) ? keyboard2 : def; }
void settingsSetInt(const char* key, int value) {
    if (isKeyboard2(key)) keyboard2 = value;
}
int settingsSave(void) { return ++saves; }

static int session = PC_ARENA_IDLE, versus = PC_VERSUS_IDLE, online;
int pcArenaSession(void) { return session; }
int pcVersusSession(void) { return versus; }
int pcPhotoDrawing(void) { return 0; }
int netplayActive(void) { return online; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
void portStartKeepMusic(int music) { (void)music; }
int portGameMode(void) { return 1; }
int pcWideGetMode(void) { return 1; }
uint32_t hwVSyncCount(void) { return 0; }
void ClearImage(RECT* rect, s32 r, s32 g, s32 b) { (void)rect; (void)r; (void)g; (void)b; }

/* The restart and the return are the real save-state dispatcher's; the game kept is back at the next vblank. */
int stateBusy(void) { return 0; }
int stateKept(void) { return 0; }
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; }
void stateRequestReturn(void) {}

/* A save state's load, which puts back the values the module has. */
int xgStateLoading(const XgState* s) { (void)s; return 1; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) { (void)s; (void)tag; (void)p; (void)n; }

int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }

/* What a match asked for by XG_ARENA_MATCH would need: none is asked here. */
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) { (void)out; (void)max; (void)region; return 0; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { (void)save; return NULL; }
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) { (void)codes; return 0; }
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)r; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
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
void pcArenaRosterClear(void) {}

/* ---- the steps ---- */

/* A case starts with nothing running, the keyboard on port 1 and the setting as given. */
static void begin(const char* name, int setting) {
    caseName = name;
    EXPECT(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE && session == PC_ARENA_IDLE && versus == PC_VERSUS_IDLE &&
           !online);
    EXPECT(port == 0);
    keyboard2 = setting;
    moves = 0;
}

/* A field's frames without a session (arena_field.c pcArenaFieldTick). */
static void fieldFrames(void) {
    for (int i = 0; i < FRAMES; i++) pcArenaKeyboard(0);
}

/* The checkbox, off and on, with nothing that has a place for the keyboard: only the setting changes (it stays on). */
static void checkboxMovesNothing(void) {
    int before = moves;
    for (int on = 0; on < 2; on++) {
        pcArenaSetPlayer2Keyboard(on);
        EXPECT(keyboard2 == on && moves == before);
    }
}

/* The checkbox while the keyboard has a place: off and on, each at once (it stays on). */
static void checkboxMoves(void) {
    int before = saves;
    pcArenaSetPlayer2Keyboard(0);
    EXPECT(keyboard2 == 0 && port == 0);
    pcArenaSetPlayer2Keyboard(1);
    EXPECT(keyboard2 == 1 && port == 1);
    EXPECT(saves == before + 2);
}

static void startMinigame(int game, int terms) {
    EXPECT(pcArenaMatchStart(ARENA_MATCH_MINIGAME, game, terms, NULL, 0));
    fieldFrames(); /* the kept game's last frames, before its restart */
    EXPECT(moves == 0);
    EXPECT(pcArenaStartState() == 1);
    EXPECT(pcArenaMatchPhase(NULL) == ARENA_PHASE_IN);
}

/* The match left, its last frames, and the kept game back. */
static void leaveMatch(void) {
    pcArenaMatchQuit();
    EXPECT(pcArenaMatchPhase(NULL) == ARENA_PHASE_LEAVING);
    EXPECT(port == 0);
    fieldFrames();
    EXPECT(port == 0);
    checkboxMovesNothing();
    pcArenaVBlank();
    EXPECT(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE);
    fieldFrames();
    EXPECT(port == 0);
    checkboxMovesNothing();
}

/* ---- the cases ---- */

static void nothingRuns(void) {
    begin("nothing runs", 1);
    fieldFrames();
    checkboxMovesNothing();
    fieldFrames();
    EXPECT(moves == 0);
}

static void twoPlayers(void) {
    begin("a minigame for two players", 1);
    startMinigame(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2));
    EXPECT(port == 1);
    fieldFrames();
    EXPECT(port == 1 && moves == 1); /* told once, not every frame */
    checkboxMoves();
    fieldFrames();
    EXPECT(port == 1);
    /* a rematch: the start written again, as after its soft reset */
    EXPECT(pcArenaStartState() == 1);
    fieldFrames();
    EXPECT(port == 1);
    leaveMatch();
}

static void chosenLater(void) {
    begin("a minigame for two players, the setting off", 0);
    startMinigame(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2));
    fieldFrames();
    EXPECT(port == 0 && moves == 0);
    pcArenaSetPlayer2Keyboard(1); /* no field frame between: its place is known with the setting off too */
    EXPECT(port == 1);
    fieldFrames();
    EXPECT(port == 1);
    pcArenaSetPlayer2Keyboard(0);
    EXPECT(port == 0);
    fieldFrames();
    EXPECT(port == 0);
    leaveMatch();
}

/* No player on the second side: the game's own COM, the port's, or nobody. */
static void noSecondPlayer(const char* name, int game, int seat) {
    int terms = pcMinigameTermsSeats(game, 0, MINIGAME_SEAT_PLAYER, seat);
    begin(name, 1);
    EXPECT(pcMinigameSeat(game, terms, 1) == seat);
    startMinigame(game, terms);
    fieldFrames();
    checkboxMovesNothing();
    fieldFrames();
    leaveMatch();
    EXPECT(moves == 0);
}

static void battlingMatch(void) {
    begin("a Battling match", 1);
    EXPECT(pcArenaMatchStart(ARENA_MATCH_BATTLING, ARENA_BATTLING_PVP, 1, NULL, 0));
    EXPECT(pcArenaStartState() == 1);
    checkboxMovesNothing(); /* Battling still loads */
    pcArenaKeyboard(1); /* main/arena.c pcArenaBattlingStart */
    EXPECT(port == 1);
    checkboxMoves();
    leaveMatch();
}

static void battlingSession(void) {
    begin("Battling from a field", 1);
    session = PC_ARENA_IN;
    pcArenaKeyboard(1);
    EXPECT(port == 1);
    checkboxMoves();
    /* a soft reset ends the session (main's memory is cleared), and a field runs */
    session = PC_ARENA_IDLE;
    fieldFrames();
    EXPECT(port == 0);
    checkboxMovesNothing();
}

static void versusBattle(void) {
    begin("a versus battle", 1);
    versus = PC_VERSUS_IN;
    pcArenaKeyboard(1); /* main/arena.c pcVersusCheckpoint */
    EXPECT(port == 1);
    int before = moves;
    for (int i = 0; i < 3; i++) arenaStateIo(NULL); /* Photo mode: enter, redraw, leave */
    EXPECT(port == 1 && moves == before);
    checkboxMoves();
    versus = PC_VERSUS_IDLE;
    pcArenaKeyboard(0); /* ... and pcVersusRestore */
    EXPECT(port == 0);
    checkboxMovesNothing();
}

static void settingOff(void) {
    begin("the setting off", 0);
    startMinigame(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2));
    fieldFrames();
    pcArenaMatchQuit();
    pcArenaVBlank();
    pcArenaKeyboard(1); /* Battling, a versus battle */
    pcArenaKeyboard(0);
    fieldFrames();
    EXPECT(moves == 0);
}

/* A session's minigame is the other machine's player 2: the keyboard stays. An online versus battle places it at its
 * start as a local one does, and the checkbox is the next one's. */
static void onlineSession(void) {
    begin("an online session", 1);
    online = 1;
    pcArenaSessionMinigame(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2));
    EXPECT(pcArenaStartState() == 1);
    EXPECT(pcMinigameMatch(NULL) == MINIGAME_CARDS);
    fieldFrames();
    checkboxMovesNothing();
    EXPECT(moves == 0);
    pcArenaSessionParties(NULL, NULL);

    versus = PC_VERSUS_IN;
    pcArenaKeyboard(1);
    EXPECT(port == 1);
    checkboxMovesNothing();
    versus = PC_VERSUS_IDLE;
    pcArenaKeyboard(0);
    EXPECT(port == 0);
    online = 0;

    /* only a local match keeps it in a field: with a session on, a frame puts it on port 1 as ever */
    moves = 0;
    startMinigame(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2));
    EXPECT(port == 1);
    online = 1;
    fieldFrames();
    EXPECT(port == 0);
    online = 0;
    leaveMatch();
}

/* A state's load gives the keyboard to the session it brings back. */
static void stateLoaded(void) {
    begin("a save state's load", 1);
    session = PC_ARENA_IN;
    arenaStateIo(NULL);
    EXPECT(port == 1);
    checkboxMoves();
    session = PC_ARENA_IDLE;
    arenaStateIo(NULL);
    EXPECT(port == 0);
    checkboxMovesNothing();
    versus = PC_VERSUS_LEAVING;
    arenaStateIo(NULL);
    EXPECT(port == 0);
    versus = PC_VERSUS_IN;
    arenaStateIo(NULL);
    EXPECT(port == 1);
    versus = PC_VERSUS_IDLE;
    arenaStateIo(NULL);
    EXPECT(port == 0);
}

int main(void) {
    nothingRuns();
    twoPlayers();
    chosenLater();
    noSecondPlayer("the card game against its COM", MINIGAME_CARDS, MINIGAME_SEAT_COM);
    noSecondPlayer("the metronome against the port's COM", MINIGAME_METRONOME, MINIGAME_SEAT_COM);
    noSecondPlayer("the metronome alone", MINIGAME_METRONOME, MINIGAME_SEAT_NOBODY);
    battlingMatch();
    battlingSession();
    versusBattle();
    settingOff();
    onlineSession();
    stateLoaded();
    printf("arena_keyboardtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
