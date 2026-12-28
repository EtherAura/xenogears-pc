/* A match's end, Rematch / Leave (port/src/game/main/arena.c): who decides,
 * what a press does, and the prompt's lines as the game's text, for the
 * windows that print them (the narrow font's codes; this release's words). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

#define CONFIRM 0x20
#define CANCEL 0x40
#define RIGHT 0x2000

static int matchOn = 1;   /* a local match */
static int solo;
static int pad2 = 0;      /* a second controller */
static int held[2];

int pcArenaMatchOn(void) { return matchOn; }
int pcArenaMatchSolo(void) { return solo; }
s32 isControllerConnected(s32 port) { return port == 0 || pad2; }
s32 pcPadHeldRemappedPort(s32 port) { return held[port]; }
unsigned int hwVSyncCount(void) { return 0; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }

/* The text's codes back as characters (US: the narrow font's order; a new line as '\n'). */
static const char* plain(const unsigned char* text) {
#if VERSION_JP
    static const char narrow[] = " ()+,-./0123456789=ACDEFGILMNOPRSTUVXYZ[]\1abcdefgiklmnoprstuwxy";
#else
    static const char narrow[] = " +,-./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ[]=abcdefghijklmnopqrstuvwxyz!\"#%&'():?";
#endif
    static char out[256];
    int n = 0;
    for (; *text != 0 && n < 255; text++) {
        out[n++] = *text == 1 ? '\n' : *text >= 0x10 && *text - 0x10 < (int)sizeof(narrow) - 1 ? narrow[*text - 0x10] : '?';
    }
    out[n] = 0;
    return out;
}

/* One frame with these buttons held; the frames before a press counts are stepped past by the caller. */
static int step(int p1, int p2) {
    int sound;
    held[0] = p1;
    held[1] = p2;
    return pcArenaPromptStep(&sound);
}

static void wait(void) {
    for (int i = 0; i < 40; i++) CHECK(step(0, 0) == PC_PROMPT_WAIT);
}

/* No line is wider than the prompt says, on any state. */
static void widths(const unsigned char* text) {
    int line = 0;
    for (; *text != 0; text++) {
        if (*text == 1) {
            line = 0;
        } else {
            line++;
        }
        CHECK(line <= pcArenaPromptChars());
    }
}

static void ending(int result, const char* expected) {
    unsigned char line[PC_PROMPT_CHARS + 1] = {0};
    unsigned char cut[] = "-----";
    memset(line, 0xFF, PC_PROMPT_CHARS);
    CHECK(pcArenaFightEnding(line, sizeof line, result) == (int)strlen(expected));
    CHECK(strcmp(plain(line), expected) == 0);
    widths(line);
    CHECK(pcArenaFightEnding(cut, 4, result) == 3 && cut[3] == 0 && cut[4] == '-');
    CHECK(strncmp(plain(cut), expected, 3) == 0);
}

static void fightEndings(void) {
    solo = 1;
#if VERSION_JP
    ending(0x01, "CLEAR");
    ending(0x21, "CLEAR");
    ending(0x81, "GAME OVER");
    ending(0x40, "ESCAPE");
    ending(0x41, "ESCAPE");
#else
    ending(0x01, "You win");
    ending(0x21, "You win");
    ending(0x81, "You lose");
    ending(0x40, "You escaped");
    ending(0x41, "You escaped");
#endif
    solo = 0;
}

int main(void) {
    unsigned char text[128];
    unsigned char word[8];
    unsigned char line[] = "unchanged";
    int pick[2], ready[2], players;

    CHECK(pcArenaPromptChars() <= PC_PROMPT_CHARS);
    /* A word: the font's codes from 0x10, characters the font lacks left out, cut to the room given. */
#if VERSION_JP
    CHECK(pcArenaPromptWord(word, sizeof word, "1 2") == 3 && word[0] == 0x19 && word[1] == 0x10 && word[3] == 0);
#else
    CHECK(pcArenaPromptWord(word, sizeof word, "1 2") == 3 && word[0] == 0x17 && word[1] == 0x10 && word[3] == 0);
#endif
    CHECK(pcArenaPromptWord(word, sizeof word, "~") == 0 && word[0] == 0);
    CHECK(pcArenaPromptWord(word, 3, "1111") == 2 && word[2] == 0);
    fightEndings();

    /* Player 1 alone (no second pad): one line; a direction changes the pick, confirm decides. */
    CHECK(!pcArenaPromptActive());
    pcArenaPromptBegin(0);
    CHECK(pcArenaPromptActive());
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && players == 1 && pick[0] == 0 && !ready[0]);
    pcArenaPromptLines(text, sizeof text);
#if VERSION_JP
    CHECK(strcmp(plain(text), "\n1P  [RETRY]  EXIT ") == 0);
#else
    CHECK(strcmp(plain(text), "\nPlayer 1  [Rematch]  Leave ") == 0);
#endif
    widths(text);
    CHECK(step(RIGHT, 0) == PC_PROMPT_WAIT); /* too soon: the press that ended the match is let go first */
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && pick[0] == 0);
    wait();
    CHECK(step(RIGHT, 0) == PC_PROMPT_WAIT);
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && pick[0] == 1);
    pcArenaPromptLines(text, sizeof text);
#if VERSION_JP
    CHECK(strcmp(plain(text), "\n1P   RETRY  [EXIT]") == 0);
#else
    CHECK(strcmp(plain(text), "\nPlayer 1   Rematch  [Leave]") == 0);
#endif
    CHECK(step(RIGHT, 0) == PC_PROMPT_WAIT); /* held: no second press */
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && pick[0] == 1);
    CHECK(step(0, 0) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, 0) == PC_PROMPT_LEAVE);
    CHECK(pcArenaPromptState(pick, ready, &players) == 2);
    CHECK(step(0, 0) == PC_PROMPT_WAIT); /* decided: nothing more */

    /* Two players: a line each, OK once ready; Rematch only when both are, Leave when either is. */
    pad2 = 1;
    pcArenaPromptBegin(0);
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && players == 2);
    CHECK(pcArenaFightEnding(line, sizeof line, 0x01) == 0);
    CHECK(memcmp(line, "unchanged", sizeof line) == 0);
    wait();
    CHECK(step(CONFIRM, 0) == PC_PROMPT_WAIT);
    pcArenaPromptLines(text, sizeof text);
#if VERSION_JP
    CHECK(strcmp(plain(text), "\n1P  [RETRY]  EXIT   READY\n2P  [RETRY]  EXIT ") == 0);
#else
    CHECK(strcmp(plain(text), "\nPlayer 1  [Rematch]  Leave   OK\nPlayer 2  [Rematch]  Leave ") == 0);
#endif
    widths(text);
    CHECK(step(RIGHT, 0) == PC_PROMPT_WAIT); /* ready: the pick is kept */
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && pick[0] == 0 && ready[0]);
    CHECK(step(CANCEL, 0) == PC_PROMPT_WAIT); /* taken back */
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && !ready[0]);
    CHECK(step(0, 0) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, 0) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, CONFIRM) == PC_PROMPT_REMATCH);
    CHECK(pcArenaPromptState(pick, ready, &players) == 3);

    pcArenaPromptBegin(0);
    wait();
    CHECK(step(CONFIRM, RIGHT) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, 0) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, CONFIRM) == PC_PROMPT_LEAVE); /* player 2 leaves, whatever player 1 chose */

    /* Solo (a side was the computer's): one player decides, on either pad. */
    pcArenaPromptBegin(1);
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && players == 1);
    wait();
    CHECK(step(0, CONFIRM) == PC_PROMPT_REMATCH);

    /* Online: both players choose, even where one side was the computer's and no second pad is here. */
    matchOn = 2;
    pad2 = 0;
    pcArenaPromptBegin(1);
    CHECK(pcArenaPromptState(pick, ready, &players) == 1 && players == 2);
    wait();
    CHECK(step(CONFIRM, 0) == PC_PROMPT_WAIT);
    CHECK(step(CONFIRM, CONFIRM) == PC_PROMPT_REMATCH);

    if (failures) {
        fprintf(stderr, "arenaprompttest: %d failure(s)\n", failures);
        return 1;
    }
    printf("arenaprompttest: ok\n");
    return 0;
}
