/* How a session that has begun ends (system/netplay.c stop, then leaveMenuSession or toTitle): the end both players
 * are told, and where the game goes after it.
 *
 *   a  the peer's end   its BYE's code told as that end, and sent back
 *   b  no such end      a BYE with no code or one past the last: the other player left, in the protocol's words
 *   c  other reasons    what the BYE's code would say is left out
 *   d  silence          before both games were ready, and after
 *   e  Leave            chosen here: the one end whose notice may pass by itself
 *   f  no start before  a menu session with nothing to put back but the environment's start and the other clock
 *   g  no way back      the title cannot be reached: the program quits
 *   h  no end           the session goes on
 *   i  rematch          the soft reset of a session: its line, and what was seen forgotten
 *
 * Every end is checked whole: what is told, where the game goes, and that a second one finds nothing left to do.
 *
 * netplay.c is included whole and driven through netplayIdle, netplayLeave and netplaySoftReset. npIdle, npBye,
 * npClose and stdout are the test's own in it: no socket, no thread, no clock. The settings are the real ones
 * (settings.c), with one pinned as a session holds it. The link drops what the ends do not reach (GC). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "../netplay_core.h"

static void peerHeard(NpSession* s);
static void byeSent(NpSession* s, int end);
static void sessionClosed(NpSession* s);
static FILE* statusOut; /* netplay.c's stdout: the status lines of a session started with XG_NETPLAY_STATUS */

#define npIdle peerHeard
#define npBye byeSent
#define npClose sessionClosed
#undef stdout
#define stdout statusOut
#include "../netplay.c"
#undef npIdle
#undef npBye
#undef npClose
#undef stdout

static int checks, failures;
static char caseName[160];
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))
#define WHY "the protocol's own words"
#define NOW 12.5 /* the game's clock as the session ends */
#define HELD "card1" /* a setting the session holds */

/* How the session was started. */
enum { WAY_PLAIN, WAY_STATUS, WAY_MENU, WAYS };
static const char* const wayNames[WAYS] = {"command line", "command line with status lines", "menu"};
static int way;

/* What the case did: the calls in their order, and what the last of each was given. */
enum {
    DID_HEAR,    /* npIdle */
    DID_LINE,    /* a status line to the menu */
    DID_BYE,
    DID_SHOW,    /* the window shows the game again, had it waited for the match's first picture (matchwait.h) */
    DID_VIEW,    /* the side shown in a mirror match */
    DID_NOTICE,
    DID_START,   /* the boot's start set */
    DID_CARDS,   /* the memory cards read again */
    DID_CLOCK,
    DID_CLOSE,   /* npClose */
    DID_ROSTER,
    DID_PARTIES,
    DID_RETURN,  /* the kept game asked for */
    DID_RESTART, /* a restart asked for */
    DID_QUIT,
};
static struct {
    int count;
    int calls[64];
    char line[64];
    int end;             /* the BYE's code, -1 none */
    char text[128];      /* the notice, and whether it waits for the player (-1 none) */
    int wait;
    int hasStart;        /* 0: NULL, the environment's */
    PortSessionStart start;
    int clock;
    double now;
    int keep;            /* the restart's */
    void (*entry)(void);
    int heldAtQuit, afterAtQuit; /* as the program first quits: the setting still held, N.after */
} did;

static struct {
    int reason, peerEnd; /* what npIdle finds: NP_END_NONE, no end */
} peer;
static int canRestart;                     /* stateRestartAvailable's answer */
static const PortSessionStart* startBefore; /* a menu session's: the start before it (NULL none) and the clock's kind */
static int clockBefore;
static long statusFrom; /* where the case's own lines start in statusOut */

static void happened(int what) {
    if (did.count < COUNT(did.calls)) did.calls[did.count] = what;
    did.count++;
}

static int times(int what) {
    int n = 0;
    for (int i = 0; i < did.count && i < COUNT(did.calls); i++) n += did.calls[i] == what;
    return n;
}

/* Both happened, `first` before `then`. */
static int before(int first, int then) {
    for (int i = 0; i < did.count && i < COUNT(did.calls); i++) {
        if (did.calls[i] == then) return 0;
        if (did.calls[i] == first) return times(then) > 0;
    }
    return 0;
}

/* ---- the protocol's part and the game's, for netplay.c ---- */

static void peerHeard(NpSession* s) {
    EXPECT(s == &N.np);
    happened(DID_HEAR);
    if (peer.reason == NP_END_NONE) return;
    s->over = 1;
    s->reason = peer.reason;
    s->peerEnd = peer.peerEnd;
    s->endFrame = 1234;
    SDL_strlcpy(s->why, WHY, sizeof s->why);
}

static void byeSent(NpSession* s, int end) {
    EXPECT(s == &N.np);
    happened(DID_BYE);
    did.end = end;
}

static void sessionClosed(NpSession* s) {
    EXPECT(s == &N.np);
    happened(DID_CLOSE);
}

void matchWaitEnd(void) { happened(DID_SHOW); }

void netplayMenuStatus(const char* line) {
    happened(DID_LINE);
    SDL_strlcpy(did.line, line, sizeof did.line);
}

void uiNetplayNotice(const char* text, int wait) {
    happened(DID_NOTICE);
    SDL_strlcpy(did.text, text != NULL ? text : "(none)", sizeof did.text);
    did.wait = wait != 0;
}

void portSetSessionStart(const PortSessionStart* start) {
    happened(DID_START);
    did.hasStart = start != NULL;
    if (start != NULL) did.start = *start;
}

void cardImagesReload(void) {
    EXPECT(!settingsPinned(HELD)); /* the cards are read as the player's own settings have them */
    happened(DID_CARDS);
}

int hwSetSteppedClock(int on, double now) {
    happened(DID_CLOCK);
    did.clock = on;
    did.now = now;
    return 0;
}

void stateRequestRestart(int keep, void (*entry)(void)) {
    happened(DID_RESTART);
    did.keep = keep;
    did.entry = entry;
}

/* Only its place among the calls is kept. The game's does not return: what follows it here does not happen there. */
void quitNow(void) {
    if (times(DID_QUIT) == 0) {
        did.heldAtQuit = settingsPinned(HELD);
        did.afterAtQuit = N.after;
    }
    happened(DID_QUIT);
}

int stateRestartAvailable(const char** why) {
    if (!canRestart) *why = "the test's reason";
    return canRestart;
}

void pcArenaSessionParties(const XgPartyRecord* player1, const XgPartyRecord* player2) {
    EXPECT(player1 == NULL && player2 == NULL);
    happened(DID_PARTIES);
}

void stateRequestReturn(void) { happened(DID_RETURN); }
void pcArenaRosterClear(void) { happened(DID_ROSTER); }
int pcArenaMatchKind(void) { return 0; } /* no local match */
void pcVersusSetPerspective(int player) { EXPECT(player == 0); happened(DID_VIEW); }
double hwNow(void) { return NOW; }
uint32_t hwVSyncCount(void) { return 1234; }
void softReboot(void) {}

/* ---- the cases ---- */

/* A case's start: a session both games are in, started that way; a menu's with a start and a stepped clock before
 * it. Nothing has ended it yet. */
static void begin(int how, const char* name) {
    static const PortSessionStart kept = {4, 100, {1, 2, 255}, 321, 5, 6};
    way = how;
    SDL_snprintf(caseName, sizeof caseName, "%s, %s", name, wayNames[way]);
    memset(&did, 0, sizeof did);
    did.end = did.wait = -1;
    peer.reason = NP_END_NONE;
    peer.peerEnd = 0;
    canRestart = 1;
    fseek(statusOut, 0, SEEK_END);
    statusFrom = ftell(statusOut);

    memset(&N, 0, sizeof N);
    N.active = 1;
    N.synchronized = 1;
    N.status = way == WAY_STATUS;
    fromMenu = way == WAY_MENU;
    startingMenuBattle = leaveRequested = returningToGame = 0;
    previousStart = kept;
    hadPreviousStart = 1;
    startBefore = &kept;
    originalClock = clockBefore = 1;
    settingsPin(HELD, "none");
}

/* What the case wrote where a plain program's stdout is. */
static const char* written(void) {
    static char text[256];
    fseek(statusOut, statusFrom, SEEK_SET);
    size_t n = fread(text, 1, sizeof text - 1, statusOut);
    text[n] = '\0';
    fseek(statusOut, 0, SEEK_END);
    return text;
}

/* The case's one status line (NULL: none), where that session's go: the menu, stdout, or nowhere. */
static void lineIs(const char* line) {
    char want[80] = "";
    if (line != NULL && way == WAY_STATUS) SDL_snprintf(want, sizeof want, "XGNP %s\n", line);
    EXPECTF(strcmp(written(), want) == 0, "\"%s\", not \"%s\"", written(), want);
    const char* menus = line != NULL && way == WAY_MENU ? line : "";
    EXPECTF(strcmp(did.line, menus) == 0, "\"%s\", not \"%s\"", did.line, menus);
    EXPECT(times(DID_LINE) == (line != NULL && way == WAY_MENU));
}

static void told(const char* line, const char* text, int bye, int wait) {
    lineIs(line);
    EXPECT(times(DID_NOTICE) == 1);
    EXPECTF(strcmp(did.text, text) == 0, "\"%s\", not \"%s\"", did.text, text);
    EXPECTF(did.wait == wait, "%d", did.wait);
    EXPECT(times(DID_BYE) == 1);
    EXPECTF(did.end == bye, "%d, not %d", did.end, bye);
    EXPECT(before(DID_BYE, DID_NOTICE)); /* the other side does not wait for this player to read it */
}

/* Back to the game the menu was opened in. */
static void toKeptGame(void) {
    EXPECT(did.hasStart == (startBefore != NULL));
    if (startBefore != NULL) EXPECT(memcmp(&did.start, startBefore, sizeof did.start) == 0);
    EXPECT(times(DID_CLOCK) == 1);
    EXPECT(did.clock == clockBefore && did.now == NOW);
    EXPECT(times(DID_CLOSE) == 1);
    EXPECT(before(DID_BYE, DID_CLOSE)); /* the socket still open for it */
    EXPECT(times(DID_ROSTER) == 1);
    EXPECT(times(DID_RETURN) == 1);
    EXPECT(times(DID_QUIT) == 0);
    EXPECT(times(DID_RESTART) == 0);
    EXPECT(N.after == 0);
    EXPECT(fromMenu == 0 && returningToGame == 1);
}

/* On from the title screen; the stepped clock stays. */
static void toTitleScreen(void) {
    EXPECT(did.hasStart); /* NULL would be the environment's start again */
    EXPECT(did.start.mode == -1 && did.start.field == -1 && did.start.party[0] == -1);
    EXPECT(did.start.progress == -1 && did.start.table == -1);
    EXPECT(N.after == 1);
    EXPECT(times(DID_RESTART) == 1);
    EXPECT(did.keep == 0 && did.entry == softReboot);
    EXPECT(times(DID_RETURN) == 0);
    EXPECT(times(DID_CLOCK) == 0);
    EXPECT(times(DID_QUIT) == (way == WAY_STATUS || !canRestart));
    if (way == WAY_STATUS) { /* the program ends here, nothing of the title's begun */
        EXPECT(before(DID_NOTICE, DID_QUIT));
        EXPECT(before(DID_QUIT, DID_START));
        EXPECT(before(DID_QUIT, DID_CARDS));
        EXPECT(before(DID_QUIT, DID_PARTIES));
        EXPECT(before(DID_QUIT, DID_RESTART));
        EXPECT(did.heldAtQuit == 1 && did.afterAtQuit == 0);
    } else if (!canRestart) {
        EXPECT(before(DID_QUIT, DID_RESTART));
    }
}

/* The session has ended: `line` the status line's, `text` the notice's, `bye` the code sent, `wait` whether the
 * notice waits for the player. */
static void ended(const char* line, const char* text, int bye, int wait) {
    told(line, text, bye, wait);
    EXPECT(!settingsPinned(HELD));
    EXPECT(times(DID_START) == 1);
    EXPECT(times(DID_CARDS) == 1);
    EXPECT(times(DID_PARTIES) == 1);
    EXPECT(times(DID_VIEW) == 1);
    EXPECT(times(DID_SHOW) == 1);
    EXPECT(before(DID_SHOW, DID_NOTICE)); /* the player reads that over it */
    if (way == WAY_MENU) toKeptGame();
    else toTitleScreen();

    /* once: neither way in finds a session any more */
    EXPECT(!netplayActive());
    int calls = did.count;
    size_t length = strlen(written());
    netplayLeave();
    EXPECTF(did.count == calls, "a second end by netplayLeave: %d calls more", did.count - calls);
    calls = did.count;
    netplayIdle();
    EXPECTF(did.count == calls, "a second end by netplayIdle: %d calls more", did.count - calls);
    EXPECT(strlen(written()) == length);
}

/* The next idle finds the session over. */
static void peerEnds(int reason, int peerEnd) {
    peer.reason = reason;
    peer.peerEnd = peerEnd;
    netplayIdle();
    EXPECT(times(DID_HEAR) == 1);
}

#define LEAVE_TEXT "a player chose Leave: the session is over"

static void peersEnd(void) {
    static const struct {
        const char* name;
        int end;
        const char *line, *text;
    } ends[] = {
        {"a: Battling left", END_BATTLING, "over battling", "Battling ended: the session is over"},
        {"a: player 1 won", END_VERSUS_P1, "over versus p1", "the versus battle is over: player 1 won"},
        {"a: player 2 won", END_VERSUS_P2, "over versus p2", "the versus battle is over: player 2 won"},
        {"a: escaped", END_VERSUS_ESCAPED, "over versus escaped", "the versus battle is over: player 1 escaped"},
        {"a: Leave", END_LEAVE, "over leave", LEAVE_TEXT},
    };
    _Static_assert(sizeof ends / sizeof ends[0] == END_COUNT - 1, "every end a BYE can carry");
    for (int how = 0; how < WAYS; how++) {
        for (int i = 0; i < COUNT(ends); i++) {
            begin(how, ends[i].name);
            peerEnds(NP_END_LEFT, ends[i].end);
            ended(ends[i].line, ends[i].text, ends[i].end, how != WAY_PLAIN || ends[i].end != END_LEAVE);
        }
    }
}

static void noSuchEnd(void) {
    static const struct {
        const char* name;
        int end;
    } codes[] = {{"b: no code", 0}, {"b: the code past the last", END_COUNT}, {"b: the byte's last", 255}};
    for (int how = 0; how < WAYS; how++) {
        for (int i = 0; i < COUNT(codes); i++) {
            begin(how, codes[i].name);
            peerEnds(NP_END_LEFT, codes[i].end);
            ended("over left", WHY, END_NONE, 1);
        }
    }
}

/* Each with the code of a Leave beside it. */
static void otherReasons(void) {
    static const struct {
        int reason;
        const char* line;
    } reasons[] = {
        {NP_END_ERROR, "over error"},
        {NP_END_NOBODY, "over nobody"},
        {NP_END_NO_ANSWER, "over noanswer"},
        {NP_END_REFUSED_BUILD, "over build"},
        {NP_END_REFUSED_REGION, "over region"},
        {NP_END_BUSY, "over busy"},
        {NP_END_PICK, "over pick"},
        {NP_END_DESYNC, "over desync 1234"},
        {NP_END_DISC, "over disc"},
        {NP_END_SILENT, "over silent"},
        {NP_END_NO_PARTY, "over noparty"},
        {NP_END_PARTY_REFUSED, "over partyrefused 0 0"},
        {NP_END_PEER_PARTY, "over peerparty 0 0"},
        {NP_END_REFUSED_MODE, "over minigame"},
        {NP_END_SEND_FAILED, "over start " WHY},
    };
    _Static_assert(sizeof reasons / sizeof reasons[0] == NP_END_SEND_FAILED - 1, "every reason but NP_END_LEFT");
    for (int how = 0; how < WAYS; how++) {
        for (int i = 0; i < COUNT(reasons); i++) {
            char name[64];
            SDL_snprintf(name, sizeof name, "c: %s", reasons[i].line);
            begin(how, name);
            peerEnds(reasons[i].reason, END_LEAVE);
            ended(reasons[i].line, WHY, END_NONE, 1);
        }
    }
}

static void silence(void) {
    for (int how = 0; how < WAYS; how++) {
        begin(how, "d: silent before both games were ready");
        N.synchronized = 0;
        peerEnds(NP_END_SILENT, 0);
        ended("over startingtimeout", "The other player's game did not finish connecting.", END_NONE, 1);
        begin(how, "d: silent after it");
        peerEnds(NP_END_SILENT, 0);
        ended("over silent", WHY, END_NONE, 1);
        begin(how, "d: another end before both games were ready");
        N.synchronized = 0;
        peerEnds(NP_END_ERROR, 0);
        ended("over error", WHY, END_NONE, 1);
        begin(how, "d: the other player gone before both games were ready");
        N.synchronized = 0;
        peerEnds(NP_END_LEFT, END_NONE);
        ended("over left", WHY, END_NONE, 1);
    }
}

static void leaves(void) {
    for (int how = 0; how < WAYS; how++) {
        begin(how, "e: Leave chosen");
        netplayLeave();
        EXPECT(times(DID_HEAR) == 0);
        ended("over leave", LEAVE_TEXT, END_LEAVE, how != WAY_PLAIN);
    }
}

static void noStartBefore(void) {
    begin(WAY_MENU, "f: no start before it");
    hadPreviousStart = 0; /* previousStart keeps an older one: not to be used */
    startBefore = NULL;
    originalClock = clockBefore = 0;
    netplayLeave();
    ended("over leave", LEAVE_TEXT, END_LEAVE, 1);
}

static void noWayBack(void) {
    begin(WAY_PLAIN, "g: Leave, no restart");
    canRestart = 0;
    netplayLeave();
    ended("over leave", LEAVE_TEXT, END_LEAVE, 0);
    begin(WAY_PLAIN, "g: silent, no restart");
    canRestart = 0;
    peerEnds(NP_END_SILENT, 0);
    ended("over silent", WHY, END_NONE, 1);
}

static void noEnd(void) {
    for (int how = 0; how < WAYS; how++) {
        begin(how, "h: nothing ended");
        netplayIdle();
        EXPECT(did.count == 1 && times(DID_HEAR) == 1);
        lineIs(NULL);
        EXPECT(netplayActive());
        EXPECT(settingsPinned(HELD));
    }
}

static void rematches(void) {
    static const struct {
        const char* name;
        int battling, versus, minigame;
    } seen[] = {
        {"i: Battling seen", 1, 0, 0},
        {"i: the versus battle seen", 0, 1, 0},
        {"i: the minigame seen", 0, 0, 1},
        {"i: nothing seen", 0, 0, 0},
    };
    for (int how = 0; how < WAYS; how++) {
        for (int i = 0; i < COUNT(seen); i++) {
            int any = seen[i].battling || seen[i].versus || seen[i].minigame;
            begin(how, seen[i].name);
            N.seenBattling = seen[i].battling;
            N.seenVersus = seen[i].versus;
            N.seenMinigame = seen[i].minigame;
            netplaySoftReset();
            lineIs(any ? "rematch" : NULL);
            EXPECT(did.count == times(DID_LINE)); /* nothing else done */
            EXPECT(N.seenBattling == 0 && N.seenVersus == 0 && N.seenMinigame == 0);
            EXPECT(netplayActive());
            EXPECT(settingsPinned(HELD));
        }
        begin(how, "i: no session");
        N.active = 0;
        N.seenBattling = N.seenVersus = N.seenMinigame = 1;
        netplaySoftReset();
        lineIs(NULL);
        EXPECT(did.count == 0);
        EXPECT(N.seenBattling == 1 && N.seenVersus == 1 && N.seenMinigame == 1);
        EXPECT(!netplayActive());
    }
}

int main(void) {
    statusOut = tmpfile();
    if (statusOut == NULL) {
        perror("netplayendtest: tmpfile");
        return 1;
    }
    peersEnd();
    noSuchEnd();
    otherReasons();
    silence();
    leaves();
    noStartBefore();
    noWayBack();
    noEnd();
    rematches();
    fclose(statusOut);
    printf("netplayendtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
