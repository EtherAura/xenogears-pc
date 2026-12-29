/* How the handshake of a session started from the menu ends (system/netplay.c netplayMenuPoll, netplayMenuCancel
 * and sessionAgreed): the line this player reads, the BYE the other side gets, and the thread, the socket and the
 * custom loadout let go, each once.
 *
 *   a  waiting   no handshake, or one with no result yet: nothing done
 *   b  left      cancelled once connected: the other side is told
 *   c            cancelled and never connected: nobody to tell
 *   d  failed    not cancelled: the handshake wrote its own line, the poll adds none
 *   e  refused   connected on terms this side cannot play, each beside the same terms with that one fault put right
 *   f  agreed    the battle asked for, once
 *   g  cancel    what netplayMenuCancel asks for in each state
 *   h  parked    connected while this side's game is parked for a local match, or a restart or a return is pending:
 *                refused, no restart asked for; a cancel still comes first
 *   i  return    the session over and the game kept for it on its way back: 1 until it is there
 *   j  local     each end beside a local match: a custom teams match keeps its loadout, another kind has none to keep
 *   k  held      the battle's start: the page it was asked for from stays on the window (matchwait.h)
 *
 * netplay.c is included whole, so that each case sets its statics itself. npBye, npClose and SDL_WaitThread are the
 * test's own in it: no thread, no socket, no clock. The link drops what the poll does not reach (GC). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "../netplay_core.h"

static void byeSent(NpSession* s, int end);
static void sessionClosed(NpSession* s);
static void threadJoined(SDL_Thread* thread, int* result);

#define npBye byeSent
#define npClose sessionClosed
#define SDL_WaitThread threadJoined
#include "../netplay.c"
#undef npBye
#undef npClose
#undef SDL_WaitThread

static int checks, failures;
static const char* caseName = "";
static int polls; /* which of a case's two polls (ends, agreed) */
#define CHECK_CONTEXT fprintf(stderr, "%s%s: ", caseName, polls == 2 ? ", second poll" : "")
#include "test/check.h"

static char threadMarker; /* stands for the handshake's thread: its address alone is used */
#define THREAD ((SDL_Thread*)&threadMarker)

/* What the case did. */
static struct {
    int joins, byes, closes, lines, restarts;
    int rosterClears;    /* the custom loadout let go */
    int end;             /* the last BYE's code, -1 none */
    char line[320];      /* the last line, as in status */
    int keep;            /* the last restart asked for */
    void (*entry)(void);
    int discAsked;       /* the minigame whose disc was asked for, -1 none */
} did;

static int discReady; /* pcArenaMinigameReady's answer */
static int gameKept, restartPending; /* stateKept's and stateRestartPending's */
static int localMatch; /* pcArenaMatchKind's: ARENA_MATCH_*, 0 no local match */
static const int stages[2] = {4, 9}; /* this game's list of stages: the settings 5 and 10 */

static void threadJoined(SDL_Thread* thread, int* result) {
    EXPECT(thread == THREAD && result == NULL);
    did.joins++;
}

static void byeSent(NpSession* s, int end) {
    EXPECT(s == &N.np && did.joins == 1 && did.closes == 0); /* the thread done with the socket, the socket open */
    did.byes++;
    did.end = end;
}

static void sessionClosed(NpSession* s) {
    EXPECT(s == &N.np && did.joins == 1);
    did.closes++;
}

void netplayMenuStatus(const char* line) {
    did.lines++;
    SDL_strlcpy(did.line, line, sizeof did.line);
}

void stateRequestRestart(int keep, void (*entry)(void)) {
    did.restarts++;
    did.keep = keep;
    did.entry = entry;
}

int pcArenaMinigameReady(int game) {
    did.discAsked = game;
    return discReady;
}

int stateKept(void) { return gameKept; }
int stateRestartPending(void) { return restartPending; }
int pcArenaStageCount(void) { return (int)(sizeof stages / sizeof stages[0]); }
int pcArenaStageId(int i) { return stages[i]; }
int pcArenaMatchKind(void) { return localMatch; }
void pcArenaRosterClear(void) { did.rosterClears++; }
void pcArenaSessionParties(const XgPartyRecord* player1, const XgPartyRecord* player2) { (void)player1, (void)player2; }

static int pageHeld; /* 1 asked for (matchwait.h), 2 with the battle's boot begun */
void matchWaitBegin(void) { pageHeld = 1; }
void matchWaitBooted(void) { pageHeld += pageHeld == 1; }

/* What the battle's start (beginMenuBattle, enterSession) and a command-line session's disc check need. */
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)path, (void)info, (void)why, (void)size;
    return 0;
}
void pcArenaSessionVersus(int kind, int table, int config, const int members[3], const XgPartyRecord* party) {
    (void)kind, (void)table, (void)config, (void)members, (void)party;
}
void pcArenaSessionMinigame(int game, int terms) { (void)game, (void)terms; }
void pcVersusSetPerspective(int player) { (void)player; }
void stateRestoreBoot(void) {}
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}
int portSessionStart(PortSessionStart* out) { (void)out; return 0; }
void portSetSessionStart(const PortSessionStart* start) { (void)start; }
void cardImagesReload(void) {}
int hwSetSteppedClock(int on, double now) { (void)on, (void)now; return 0; }
void hwPausedFrame(void) {}
void quitPoll(int pump) { (void)pump; }
void uiNetplayNotice(const char* text, int wait) { (void)text, (void)wait; }
void gpuPresentMenu(const char* shot) { (void)shot; }
void kernelMain(void) {}

/* A case's start: a menu session for Gear Battling whose handshake has answered `result` (1 connected, -1 failed,
 * 0 still at it), cancelled by this player or not. */
static void menuSession(const char* name, int result, int left) {
    caseName = name;
    polls = 0;
    memset(&did, 0, sizeof did);
    did.end = did.discAsked = -1;
    discReady = 1;
    gameKept = restartPending = 0;
    localMatch = 0;

    memset(&N, 0, sizeof N);
    N.np.cancel = handshakeCancelled;
    memset(logic, 0, sizeof logic);
    logicCount = 0;
    fromMenu = 1;
    startingMenuBattle = leaveRequested = returningToGame = 0;
    handshake = THREAD;
    SDL_SetAtomicInt(&connected, result);
    SDL_SetAtomicInt(&cancelled, left);
}

static void nothingDone(void) {
    EXPECT(did.joins == 0);
    EXPECT(did.byes == 0);
    EXPECT(did.closes == 0);
    EXPECT(did.lines == 0);
    EXPECT(did.restarts == 0);
    EXPECT(did.rosterClears == 0);
}

/* The poll that ends the session, with a BYE of the code `end` (-1: none) and `line` (NULL: none), then one more
 * that finds nothing left to do. The loadout goes with the session, unless it is a local match's. */
static void ends(int end, const char* line) {
    for (polls = 1; polls <= 2; polls++) {
        EXPECT(netplayMenuPoll() == 0);
        EXPECT(did.joins == 1);
        EXPECT(did.byes == (end >= 0));
        EXPECT(did.end == end);
        EXPECT(did.closes == 1);
        EXPECT(did.lines == (line != NULL));
        EXPECT(strcmp(did.line, line != NULL ? line : "") == 0);
        EXPECT(did.restarts == 0);
        EXPECT(did.rosterClears == (localMatch != ARENA_MATCH_ROSTER));
        EXPECT(handshake == NULL);
        EXPECT(N.np.cancel == NULL);
        EXPECT(fromMenu == 0);
        EXPECT(!netplayBusy());
        EXPECT(startingMenuBattle == 0 && leaveRequested == 0);
    }
}

/* The poll that asks for the battle, then one more while the game has not parked yet. */
static void agreed(void) {
    for (polls = 1; polls <= 2; polls++) {
        EXPECT(netplayMenuPoll() == 1);
        EXPECT(did.joins == 1);
        EXPECT(did.byes == 0);
        EXPECT(did.closes == 0);
        EXPECT(did.lines == 0);
        EXPECT(did.restarts == 1);
        EXPECT(did.keep == 1 && did.entry == beginMenuBattle);
        EXPECT(did.rosterClears == 0);
        EXPECT(handshake == NULL);
        EXPECT(N.np.cancel == NULL);
        EXPECT(fromMenu == 1 && startingMenuBattle == 1 && leaveRequested == 0);
        EXPECT(netplayWaiting() && !netplayActive());
    }
}

static void waiting(void) {
    static const struct {
        const char* name;
        int thread, result, left;
    } cases[] = {
        {"a: no handshake", 0, 0, 0},
        {"a: no handshake, the last one's result", 0, 1, 0},
        {"a: no result yet", 1, 0, 0},
        {"a: no result yet, cancelled", 1, 0, 1}, /* the thread has yet to see it: no wait for it here */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        SDL_Thread* thread = cases[i].thread ? THREAD : NULL;
        menuSession(cases[i].name, cases[i].result, cases[i].left);
        handshake = thread;
        EXPECT(netplayWaiting() && !netplayActive());
        EXPECT(netplayMenuPoll() == 0);
        nothingDone();
        EXPECT(handshake == thread && N.np.cancel == handshakeCancelled && fromMenu == 1);
        EXPECT(startingMenuBattle == 0 && leaveRequested == 0);
        EXPECT(SDL_GetAtomicInt(&connected) == cases[i].result && SDL_GetAtomicInt(&cancelled) == cases[i].left);
    }
}

static void leftOrFailed(void) {
    menuSession("b: cancelled, connected", 1, 1);
    ends(END_LEAVE, "over leave");
    menuSession("c: cancelled, not connected", -1, 1);
    ends(-1, "over leave");
    menuSession("d: failed", -1, 0);
    ends(-1, NULL);
    menuSession("d: no HELLO sent", -1, 0);
    N.np.reason = NP_END_SEND_FAILED;
    SDL_strlcpy(N.np.why, "This computer could not send to the host. Check your network connection.", sizeof N.np.why);
    statusEnd(&N.np);
    ends(-1, "over start This computer could not send to the host. Check your network connection.");
}

/* Connected in `mode`, this side's custom loadout being `code` ("": none). */
static void rosterSession(const char* name, int mode, const char* code) {
    menuSession(name, 1, 0);
    N.np.terms.mode = mode;
    SDL_strlcpy(N.roster, code, sizeof N.roster);
}

/* Connected for the host's minigame, its disc at hand on this side or not. */
static void minigameSession(const char* name, int game, int config, int ready) {
    menuSession(name, 1, 0);
    N.np.terms.mode = NP_MODE_MINIGAME;
    N.np.terms.table = game;
    N.np.terms.config = config;
    discReady = ready;
}

/* Connected with the host's stage setting, the one setting of the list. */
static void stageSession(const char* name, int value) {
    menuSession(name, 1, 0);
    logic[0].key = "arena_stage";
    logic[0].lo = 1;
    logic[0].hi = STAGE_VALUES;
    logic[0].kind = K_STAGE;
    logicCount = 1;
    N.np.terms.settings[0] = (uint16_t)value;
}

static void refused(void) {
    /* a custom loadout on one side only */
    rosterSession("e: loadout, the host's alone", NP_MODE_ROSTER, "");
    ends(END_NONE, "over loadout");
    rosterSession("e: loadout, both sides", NP_MODE_ROSTER, "R");
    agreed();
    rosterSession("e: loadout, this side's alone", NP_MODE_VERSUS, "R");
    ends(END_NONE, "over loadout");
    rosterSession("e: loadout, neither side", NP_MODE_VERSUS, "");
    agreed();

    /* a minigame match this game does not list: an opponent past the last, a minigame past the last, nobody on the
     * second side */
    int cards = pcMinigameTerms(MINIGAME_CARDS, MINIGAME_CARD_OPPONENTS - 1, 2);
    minigameSession("e: minigame, no such opponent", MINIGAME_CARDS, cards + 1, 1);
    ends(END_NONE, "over build");
    minigameSession("e: minigame, the last opponent", MINIGAME_CARDS, cards, 1);
    agreed();
    int balloons = pcMinigameTerms(MINIGAME_COUNT - 1, 0, 2);
    minigameSession("e: minigame, none of that number", MINIGAME_COUNT, balloons, 1);
    ends(END_NONE, "over build");
    minigameSession("e: minigame, the last number", MINIGAME_COUNT - 1, balloons, 1);
    agreed();
    minigameSession("e: minigame, one side", MINIGAME_METRONOME, pcMinigameTerms(MINIGAME_METRONOME, 0, 1), 1);
    ends(END_NONE, "over build");
    minigameSession("e: minigame, two sides", MINIGAME_METRONOME, pcMinigameTerms(MINIGAME_METRONOME, 0, 2), 1);
    agreed();

    /* a listed one, played from disc 1 */
    int rps = pcMinigameTerms(MINIGAME_RPS, 0, 2);
    minigameSession("e: disc 1, not at hand", MINIGAME_RPS, rps, 0);
    EXPECT(minigameListed(&N.np.terms) && pcMinigameDisc1(MINIGAME_RPS));
    ends(END_NONE, "over disc1");
    EXPECT(did.discAsked == MINIGAME_RPS);
    minigameSession("e: disc 1, at hand", MINIGAME_RPS, rps, 1);
    agreed();
    EXPECT(did.discAsked == MINIGAME_RPS);

    /* a stage's setting is its id plus one: the last id itself is no setting of the list */
    stageSession("e: stage, not in the list", stages[1]);
    ends(END_NONE, "over stage");
    stageSession("e: stage, the list's last", stages[1] + 1);
    agreed();
}

static void started(void) {
    menuSession("f: connected", 1, 0);
    agreed();
}

static void cancels(void) {
    menuSession("g: during the handshake", 0, 0);
    netplayMenuCancel();
    EXPECT(SDL_GetAtomicInt(&cancelled) == 1);
    EXPECT(leaveRequested == 0);
    EXPECT(handshake == THREAD && N.np.cancel == handshakeCancelled && fromMenu == 1);
    nothingDone();

    menuSession("g: during the session", 1, 0);
    handshake = NULL;
    N.active = 1;
    EXPECT(netplayMenuPoll() == 0);
    netplayMenuCancel();
    EXPECT(leaveRequested == 1);
    EXPECT(SDL_GetAtomicInt(&cancelled) == 0);
    EXPECT(netplayMenuPoll() == 1);
    EXPECT(leaveRequested == 1 && N.active == 1 && fromMenu == 1); /* the session itself ends at a vblank */
    nothingDone();

    static const struct {
        const char* name;
        int menu, active;
    } idle[] = {
        {"g: no session", 0, 0},
        {"g: a menu session not active", 1, 0},
        {"g: a command-line session", 0, 1},
    };
    for (size_t i = 0; i < sizeof idle / sizeof idle[0]; i++) {
        menuSession(idle[i].name, 0, 0);
        handshake = NULL;
        fromMenu = idle[i].menu;
        N.active = idle[i].active;
        netplayMenuCancel();
        EXPECT(SDL_GetAtomicInt(&cancelled) == 0);
        EXPECT(leaveRequested == 0);
        EXPECT(fromMenu == idle[i].menu && N.active == idle[i].active);
        EXPECT(netplayMenuPoll() == 0);
        nothingDone();
    }
}

/* Connected on terms this side can play, its game not free to be parked for the session. */
static void parked(void) {
    menuSession("h: a game kept", 1, 0);
    gameKept = 1;
    ends(END_NONE, "over parked");
    menuSession("h: a restart or a return pending", 1, 0);
    restartPending = 1;
    ends(END_NONE, "over parked");
    menuSession("h: a game kept, cancelled", 1, 1);
    gameKept = 1;
    ends(END_LEAVE, "over leave");
}

/* As leaveMenuSession leaves it: no session, no handshake (the last one's result still there). */
static void returning(void) {
    menuSession("i: the kept game on its way back", 1, 0);
    handshake = NULL;
    fromMenu = 0;
    returningToGame = 1;
    gameKept = 1;
    EXPECT(netplayMenuPoll() == 1);
    EXPECT(returningToGame == 1);
    nothingDone();

    caseName = "i: the kept game back";
    gameKept = 0;
    EXPECT(netplayMenuPoll() == 0);
    EXPECT(returningToGame == 0);
    nothingDone();
}

/* The case's local match, this side's game parked for it. */
static void besideMatch(int kind) {
    localMatch = kind;
    gameKept = 1;
}

static void besideLocalMatch(void) {
    menuSession("j: custom teams, cancelled, connected", 1, 1);
    besideMatch(ARENA_MATCH_ROSTER);
    ends(END_LEAVE, "over leave");
    menuSession("j: custom teams, cancelled, not connected", -1, 1);
    besideMatch(ARENA_MATCH_ROSTER);
    ends(-1, "over leave");
    menuSession("j: custom teams, failed", -1, 0);
    besideMatch(ARENA_MATCH_ROSTER);
    ends(-1, NULL);
    rosterSession("j: custom teams, refused", NP_MODE_ROSTER, "");
    besideMatch(ARENA_MATCH_ROSTER);
    ends(END_NONE, "over loadout");
    menuSession("j: custom teams, its game kept", 1, 0);
    besideMatch(ARENA_MATCH_ROSTER);
    ends(END_NONE, "over parked");
    menuSession("j: a mirror match, its game kept", 1, 0);
    besideMatch(ARENA_MATCH_MIRROR);
    ends(END_NONE, "over parked");
}

/* The battle's start, once the game is parked. Battling's shows the logo first. */
static void held(void) {
    static const struct {
        const char* name;
        int mode, held;
    } cases[] = {
        {"k: a versus battle", NP_MODE_VERSUS, 2},
        {"k: a minigame", NP_MODE_MINIGAME, 2},
        {"k: Battling", NP_MODE_BATTLING, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        menuSession(cases[i].name, 1, 0);
        N.np.terms.mode = cases[i].mode;
        handshake = NULL;
        startingMenuBattle = 1;
        pageHeld = 0;
        beginMenuBattle();
        EXPECT(N.active && !startingMenuBattle && pageHeld == cases[i].held);
        N.active = 0;
    }
}

int main(void) {
    waiting();
    leftOrFailed();
    refused();
    started();
    cancels();
    parked();
    returning();
    besideLocalMatch();
    held();
    printf("netplaymenutest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
