/* The metronome for two players (field/minigame_field.c, included whole): the counts in the notice under the bank's
 * question and in the result, with all their digits; whose turn the next stop is; whose confirm answers the question,
 * from which frame on and with which line; and the script's three counters at the turn's change. The game's functions
 * are stand-ins; the script's part of a stop (its counters, its question) is stop()'s. The texts are read back from
 * the font's codes (main/arena.c writes them), in this release's words. */
#include <stdio.h>
#include <string.h>

#include "../minigame_field.c"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

#define ALONE 0          /* the match's terms: one player, */
#define TWO_PLAYERS 0x10 /* or two */
#define CONFIRM 0x20
#define OTHER_BUTTON 0x40
#define QUESTION 0 /* the bank's window */

/* ---- the game's data and functions ---- */

DialogWindow gDialogWindows[4];
FieldBss_800AF880 fieldSceneState;
s16 fieldVars[0x400];
u16 padButtonForScripts, padButtonForDialogs, padButtonForDialogs2, g_padButtonForField;
s32 g_playerControlledActor, g_totalActors, fieldMapNumber, currentFieldActorId;
sFieldScriptEntity* pCurrentFieldScriptActor;
u8 g_menuDisabled[2];
s16 fieldRandomBattleVar;

static int match;      /* the minigame and its terms */
static int matchTerms;
static int talks;      /* the bank's talk runs */
static struct {
    s32 x, units, wide, lines; /* the port's window as last opened */
} opened;
static const DialogWindow18* goesOn; /* the text the last answer let go on */

int pcMinigameMatch(int* terms) {
    if (terms != NULL) *terms = matchTerms;
    return match;
}
int pcMinigameEndAsked(void) { return 0; }
void minigameMarkClear(void) {}
int pcArenaMatchOn(void) { return 1; }
int pcArenaMatchSolo(void) { return 0; }
s32 isControllerConnected(s32 port) { (void)port; return 1; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
unsigned int hwVSyncCount(void) { return 0; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void pcBacklogIgnore(const void* w) { (void)w; }

s32 getVariable(s32 index) { return fieldVars[index >> 1]; }
void setVar(s32 index, s32 value) { fieldVars[index >> 1] = (s16)value; }
s32 isScriptAlreadyRunning(sFieldScriptEntity* entity, s32 routine) { (void)entity; (void)routine; return talks ? -1 : 0; }
u16 getScriptEntryPoint(s32 actor, s32 routine) { (void)actor; (void)routine; return 0; }
void setCurrentActor2DPosition(s32 x, s32 z) { (void)x; (void)z; }
s32 ratan2(s32 y, s32 x) { (void)y; (void)x; return 0; }
void setupRGBFaderSlot0_fadeIn(s32 steps) { (void)steps; }

s32 findFreeDialogWindow(void) {
    int i;
    for (i = 0; i < 4; i++) {
        if (gDialogWindows[i].m410_priority == 0xFFFF) return 0;
    }
    return -1;
}
s32 allocateDialogWindow(void) {
    int i;
    for (i = 0; i < 3 && gDialogWindows[i].m410_priority != 0xFFFF; i++) {}
    gDialogWindows[i].m410_priority = 0;
    return i;
}
s32 createDialogWindow(s16 x, s16 y, s32 dialogIndex, s32 index, s32 width, s32 height, s32 fieldActorId, s32 actorId,
                       s32 mode, u32 flags, u32 flags2) {
    (void)y; (void)dialogIndex; (void)actorId; (void)mode; (void)flags; (void)flags2;
    opened.x = x;
    opened.units = width;
    opened.lines = height;
    gDialogWindows[index].m40E_state = 0;
    gDialogWindows[index].m416_fieldActorId = (s16)fieldActorId;
    gDialogWindows[index].m37C_cursor.m0_state = -1;
    return 0;
}
void flagWindowOpenBF(s32 index) { (void)index; }
void pcFieldDialogWide(s32 index, s32 ps1X, s32 wantX, s32 width) { (void)index; (void)ps1X; (void)wantX; opened.wide = width; }
s32 releaseDialogWindow(s16 index) { gDialogWindows[index].m410_priority = 0xFFFF; return 0; }
void addDialogWindowsToOTSub1(DialogWindow18* w) { goesOn = w; }

static sFieldEntity actors[METRO_BANK + 1];
static sFieldScriptEntity entities[METRO_BANK + 1];
static sFieldScriptEntity* const bank = &entities[METRO_BANK];

/* ---- this release's words ---- */

#if VERSION_JP
#define P1 "1P"
#define P2 "2P"
#define NEXT "\nNEXT "
#define WINS1 "PLAYER 1"
#define WINS2 "PLAYER 2"
#define COM_WINS "COM"
#define LONGEST "RECORD  "
#define POINTS "SCORE  "
#define RETURNED "returned "
#define BINGO "  bingo "
#define PROMPT1 "\n1P  [RETRY]  EXIT "
#define PROMPT2 PROMPT1 "\n2P  [RETRY]  EXIT "
#else
#define P1 "Player 1"
#define P2 "Player 2"
#define NEXT "\nNext: "
#define WINS1 "Player 1 wins"
#define WINS2 "Player 2 wins"
#define COM_WINS "COM wins"
#define LONGEST "Longest run  "
#define POINTS "Score  "
#define RETURNED "Returned "
#define BINGO "  Bingo "
#define PROMPT1 "\nPlayer 1  [Rematch]  Leave "
#define PROMPT2 PROMPT1 "\nPlayer 2  [Rematch]  Leave "
#endif

/* The text's codes back as characters (the narrow font's order; a new line as '\n', another code as '~'). */
static const char* plain(const u8* codes) {
#if VERSION_JP
    static const char narrow[] = " ()+,-./0123456789=ACDEFGILMNOPRSTUVXYZ[]\1abcdefgiklmnoprstuwxy";
#else
    static const char narrow[] = " +,-./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ[]=abcdefghijklmnopqrstuvwxyz!\"#%&'():?";
#endif
    static char out[sizeof text + 1];
    int n = 0;
    for (; *codes != 0 && n < (int)sizeof text; codes++) {
        out[n++] = *codes == 1 ? '\n' : *codes >= 0x10 && *codes - 0x10 < (int)sizeof(narrow) - 1 ? narrow[*codes - 0x10] : '~';
    }
    out[n] = 0;
    return out;
}

/* The port's window is open with this text: as many lines, wide enough for the longest, and on the screen. */
static void shows(int line, const char* expected) {
    const char* shown = plain(text);
    const char* c;
    int lines = 1, chars = 0, widest = 0;

    if (strcmp(shown, expected) != 0) {
        fprintf(stderr, "FAIL line %d: the window shows \"%s\", not \"%s\"\n", line, shown, expected);
        failures++;
    }
    for (c = expected; *c != 0; c++) {
        chars = *c == '\n' ? 0 : chars + 1;
        lines += *c == '\n';
        widest = chars > widest ? chars : widest;
    }
    if (opened.units < widest * 2 || opened.wide != opened.units || opened.lines != lines || opened.x < 0 ||
        opened.x + opened.units * 4 + 16 > 320) { /* (a character is two units of 4 pixels, the frame 16 pixels) */
        fprintf(stderr, "FAIL line %d: a window of %d units (wide %d) and %d lines at %d for %d lines of up to %d characters\n",
                line, opened.units, opened.wide, opened.lines, opened.x, lines, widest);
        failures++;
    }
    if (gDialogWindows[window].m410_priority == 0xFFFF || gDialogWindows[window].mA8_dialogPointer != text) {
        fprintf(stderr, "FAIL line %d: the window does not stand with the port's text\n", line);
        failures++;
    }
}
#define SHOWS(expected) shows(__LINE__, expected)

/* ---- the match, a stop and a frame ---- */

/* A match from its start, as the field's load leaves the file's data: the first talk started, no stop made. */
static void begin(int game, int terms) {
    int i;

    match = game;
    matchTerms = terms;
    talks = 1;
    over = result = window = notice = 0;
    score[0] = score[1] = 0;
    metro = 1;
    metroSwings = metroWaits = metroStops = metroStopped = metroLogged = 0;
    metroTurn = metroCounted = metroNext = metroAsks = 0;
    memset(metroTaken, 0, sizeof metroTaken);
    memset(metroKept, 0, sizeof metroKept);
    fairBingos = fairPoints[0] = fairPoints[1] = 0;
    memset(fieldVars, 0, sizeof fieldVars);
    memset(text, 0, sizeof text);
    memset(&opened, 0, sizeof opened);
    memset(gDialogWindows, 0, sizeof gDialogWindows);
    for (i = 0; i < 4; i++) {
        gDialogWindows[i].m410_priority = 0xFFFF;
        gDialogWindows[i].m40E_state = -1;
        gDialogWindows[i].m37C_cursor.m0_state = -1;
    }
    for (i = 0; i <= METRO_BANK; i++) {
        actors[i].m4C_scriptEntity = &entities[i];
    }
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = METRO_BANK + 1;
    fieldMapNumber = 237;
}

/* A frame with the bank's question up and these new confirm presses. 1 when it answered the question. */
static int frame(int press1, int press2) {
    s32 confirm[2];
    int answered;

    confirm[0] = press1 ? CONFIRM : 0;
    confirm[1] = press2 ? CONFIRM : 0;
    padButtonForDialogs = CONFIRM | OTHER_BUTTON;
    goesOn = NULL;
    metroTurns(bank, confirm);
    answered = gDialogWindows[QUESTION].m37C_cursor.m0_state != 0;
    /* an answer is a confirm's: the bank's text goes on, the port's window is gone and the press is used */
    CHECK(goesOn == (answered ? &gDialogWindows[QUESTION].m18_text : NULL));
    CHECK(notice == !answered);
    CHECK((gDialogWindows[window].m410_priority == 0xFFFF) == answered);
    CHECK(padButtonForDialogs == (answered ? OTHER_BUTTON : CONFIRM | OTHER_BUTTON));
    CHECK(answered || bank->m81_selectedMultichoiceLine == 0xFF);
    return answered;
}

/* The arm stopped, in the middle or not, by the player whose turn it is: the script counts the run (0x20A), the
 * longest (0x208) and the pay (0x206), and asks; a press in that very frame answers nothing. The notice is up. */
static void stop(int hit) {
    DialogWindow* question = &gDialogWindows[QUESTION];

    setVar(0x20A, hit ? getVariable(0x20A) + 1 : 0);
    if (getVariable(0x20A) > getVariable(0x208)) setVar(0x208, getVariable(0x20A));
    if (hit) setVar(0x206, getVariable(0x206) + 10);
    question->m410_priority = 0;
    question->m40E_state = 0;
    question->m416_fieldActorId = 23;
    question->m37C_cursor.m0_state = 0;
    question->m37C_cursor.m2_startOfMultiChoice = 0;
    question->m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    bank->m81_selectedMultichoiceLine = 0xFF;
    metroStops++;
    CHECK(!frame(1, 1));
}

/* The question answered by this player's confirm, once one counts; the line it takes. */
static int answer(int player) {
    int i;

    for (i = 0; i < 10; i++) CHECK(!frame(0, 0));
    CHECK(frame(player == 1, player == 2));
    return bank->m81_selectedMultichoiceLine;
}

/* That player's hits in a row, from `from` up to `to`, each question still up answered before the next stop; the last
 * one's notice stays up. */
static void hits(int player, int from, int to) {
    int i;

    for (i = from; i < to; i++) {
        if (gDialogWindows[QUESTION].m37C_cursor.m0_state == 0) CHECK(answer(player) == 1);
        stop(1);
    }
}

/* The bank's talk is over: the match's result is read and its prompt opens. */
static void end(int expected) {
    CHECK(over == 0);
    gDialogWindows[QUESTION].m410_priority = 0xFFFF;
    talks = 0;
    metronomeTick();
    CHECK(over == 1 && result == expected);
    CHECK(openPrompt());
}

/* A whole match with these hits before each player's miss. */
static void play(int hits1, int hits2, int expected) {
    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    hits(1, 0, hits1);
    if (hits1 != 0) CHECK(answer(1) == 1);
    stop(0);
    CHECK(answer(2) == 1);
    hits(2, 0, hits2);
    if (hits2 != 0) CHECK(answer(2) == 1);
    stop(0);
    CHECK(answer(1) == 0);
    CHECK(score[0] == hits1 && score[1] == hits2);
    end(expected);
}

/* ---- the cases ---- */

/* The notice's counts, for either player. */
static void notices(void) {
    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    stop(0);
    SHOWS(P1 "  0 - 0  " P2 NEXT P2);
    CHECK(answer(2) == 1);
    stop(0);
    SHOWS(P1 "  0 - 0  " P2);

    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    hits(1, 0, 9);
    SHOWS(P1 "  9 - 0  " P2 NEXT P1);
    hits(1, 9, 10);
    SHOWS(P1 "  10 - 0  " P2 NEXT P1);
    hits(1, 10, 11);
    SHOWS(P1 "  11 - 0  " P2 NEXT P1);
    hits(1, 11, 17);
    SHOWS(P1 "  17 - 0  " P2 NEXT P1);
    hits(1, 17, 100);
    SHOWS(P1 "  100 - 0  " P2 NEXT P1);
    CHECK(answer(1) == 1);
    stop(0);
    SHOWS(P1 "  100 - 0  " P2 NEXT P2);
    CHECK(answer(2) == 1);
    hits(2, 0, 9);
    SHOWS(P1 "  100 - 9  " P2 NEXT P2);
    hits(2, 9, 10);
    SHOWS(P1 "  100 - 10  " P2 NEXT P2);
    hits(2, 10, 11);
    SHOWS(P1 "  100 - 11  " P2 NEXT P2);
    hits(2, 11, 17);
    SHOWS(P1 "  100 - 17  " P2 NEXT P2);
    hits(2, 17, 100);
    SHOWS(P1 "  100 - 100  " P2 NEXT P2);
    CHECK(answer(2) == 1);
    stop(0);
    SHOWS(P1 "  100 - 100  " P2);
}

/* The result's counts, the winner's first. */
static void results(void) {
    play(9, 0, RESULT_PLAYER1);
    SHOWS(WINS1 "  9-0" PROMPT2);
    play(10, 4, RESULT_PLAYER1);
    SHOWS(WINS1 "  10-4" PROMPT2);
    play(12, 12, RESULT_DRAW);
    SHOWS("Draw  12-12" PROMPT2);
    play(3, 17, RESULT_OPPONENT);
    SHOWS(WINS2 "  17-3" PROMPT2);
    play(100, 11, RESULT_PLAYER1);
    SHOWS(WINS1 "  100-11" PROMPT2);
    play(0, 0, RESULT_DRAW); /* no hit: no counts */
    SHOWS("Draw" PROMPT2);
}

/* Whose stop is next, who may say so and with which line, and the script's counters. */
static void turns(void) {
    int i;

    /* a hit keeps the turn: that player's confirm alone answers, "Once more" */
    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    stop(1);
    CHECK(metroTurn == 0 && metroNext == 0);
    for (i = 0; i < 20; i++) CHECK(!frame(0, 1));
    CHECK(frame(1, 0) && bank->m81_selectedMultichoiceLine == 1);
    CHECK(metroTurn == 0);
    CHECK(getVariable(0x20A) == 1 && getVariable(0x208) == 1 && getVariable(0x206) == 10);
    hits(1, 1, 4);

    /* player 1's miss passes it: player 2's confirm alone answers, and the counters are player 2's, who has made no
     * stop yet */
    CHECK(answer(1) == 1);
    stop(0);
    CHECK(metroTurn == 0 && metroNext == 1);
    for (i = 0; i < 20; i++) CHECK(!frame(1, 0));
    CHECK(getVariable(0x20A) == 0 && getVariable(0x208) == 4 && getVariable(0x206) == 40);
    CHECK(frame(0, 1) && bank->m81_selectedMultichoiceLine == 1);
    CHECK(metroTurn == 1);
    CHECK(getVariable(0x20A) == 0 && getVariable(0x208) == 0 && getVariable(0x206) == 0);

    /* player 2's hit keeps it, player 2's miss ends the match: either's confirm answers, "Stop already!" */
    stop(1);
    CHECK(metroTurn == 1 && metroNext == 1);
    SHOWS(P1 "  4 - 1  " P2 NEXT P2);
    for (i = 0; i < 20; i++) CHECK(!frame(1, 0));
    CHECK(frame(0, 1) && bank->m81_selectedMultichoiceLine == 1);
    stop(0);
    CHECK(metroNext == 2);
    SHOWS(P1 "  4 - 1  " P2);
    CHECK(answer(1) == 0);
    end(RESULT_PLAYER1);
    SHOWS(WINS1 "  4-1" PROMPT2);

    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    stop(0);
    CHECK(answer(2) == 1);
    stop(0);
    CHECK(answer(2) == 0);
    end(RESULT_DRAW);

    /* each of the three counters is player 2's own, whatever it holds */
    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    metroKept[1][0] = 3;
    metroKept[1][1] = 5;
    metroKept[1][2] = 70;
    stop(1);
    CHECK(answer(1) == 1);
    CHECK(getVariable(0x20A) == 1 && getVariable(0x208) == 1 && getVariable(0x206) == 10);
    stop(0);
    CHECK(answer(2) == 1);
    CHECK(getVariable(0x20A) == 3 && getVariable(0x208) == 5 && getVariable(0x206) == 70);
}

/* No press answers in the notice's first 10 frames; one in the next does. */
static void firstFrames(void) {
    int i;

    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    stop(1);
    for (i = 0; i < 10; i++) CHECK(!frame(1, 1));
    CHECK(frame(1, 0));
    stop(0);
    for (i = 0; i < 10; i++) CHECK(!frame(1, 1));
    CHECK(frame(0, 1));
    stop(0);
    for (i = 0; i < 10; i++) CHECK(!frame(1, 1));
    CHECK(frame(1, 1));
}

/* The other lines with a count: rock-paper-scissors', one player's and the fair's. */
static void otherLines(void) {
    begin(MINIGAME_RPS, ALONE);
    score[0] = 2;
    score[1] = 1;
    CHECK(openScore());
    SHOWS(P1 "  2 - 1  COM");
    begin(MINIGAME_RPS, TWO_PLAYERS);
    score[1] = 4;
    CHECK(openScore());
    SHOWS(P1 "  0 - 4  " P2);
    begin(MINIGAME_RPS, TWO_PLAYERS);
    score[0] = 5;
    score[1] = 3;
    result = RESULT_PLAYER1;
    CHECK(openPrompt());
    SHOWS(WINS1 "  5-3" PROMPT2);
    begin(MINIGAME_RPS, ALONE);
    score[0] = 1;
    score[1] = 5;
    result = RESULT_OPPONENT;
    CHECK(openPrompt());
    SHOWS(COM_WINS "  5-1" PROMPT1);

    begin(MINIGAME_METRONOME, ALONE);
    setVar(0x208, 12);
    result = RESULT_PLAYER1;
    CHECK(openPrompt());
    SHOWS(LONGEST "12" PROMPT1);

    begin(MINIGAME_POP, ALONE);
    result = RESULT_PLAYER1;
    CHECK(openPrompt());
    SHOWS(POINTS "0" PROMPT1);
    begin(MINIGAME_POP, ALONE);
    setVar(0x400, -120);
    result = RESULT_PLAYER1;
    CHECK(openPrompt());
    SHOWS(POINTS "-120" PROMPT1);
    begin(MINIGAME_POP, TWO_PLAYERS);
    fairPoints[0] = -40;
    fairPoints[1] = 230;
    result = RESULT_OPPONENT;
    CHECK(openPrompt());
    SHOWS(WINS2 "  230 - -40" PROMPT2);

    begin(MINIGAME_BALLOONS, ALONE);
    setVar(0x404, 10);
    fairBingos = 3;
    result = RESULT_PLAYER1;
    CHECK(openPrompt());
    SHOWS(RETURNED "10" BINGO "3" PROMPT1);
}

/* The longest numbers an s32 has: scoreLine keeps to the room its callers give it. */
static void longest(void) {
    char line[SCORE_LINE + 1];

    begin(MINIGAME_METRONOME, TWO_PLAYERS);
    line[SCORE_LINE] = '#';
    score[0] = score[1] = 2147483647;
    CHECK(scoreLine(line) == (int)strlen(P1 "  2147483647 - 2147483647  " P2));
    CHECK(strcmp(line, P1 "  2147483647 - 2147483647  " P2) == 0);
    score[0] = score[1] = -2147483647 - 1;
    CHECK(scoreLine(line) == (int)strlen(P1 "  -2147483648 - -2147483648  " P2));
    CHECK(strcmp(line, P1 "  -2147483648 - -2147483648  " P2) == 0);
    CHECK(line[SCORE_LINE] == '#');
}

int main(void) {
    notices();
    results();
    turns();
    firstFrames();
    otherLines();
    longest();
    if (failures) {
        fprintf(stderr, "minigame_metrotest: %d failure(s)\n", failures);
        return 1;
    }
    printf("minigame_metrotest: ok\n");
    return 0;
}
