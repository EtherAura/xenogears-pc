#ifndef PORT_SYSTEM_SECONDTEXT_H
#define PORT_SYSTEM_SECONDTEXT_H

/*
 * Two languages at once (secondtext.c; xg-htn.63.8): while a button is held,
 * the windows on the screen show their lines in a second language.
 *
 * This file decides: which windows, which lines they hold, whether a
 * press counts, and what stands in the second language there. It reads the
 * game's windows and writes nothing. ui/menu.cpp stops the game for as long as
 * the button is held (uiRequestSecondText), ui/secondtext.cpp draws, and
 * ui/secondtext_layout.h has the sums for where.
 */

#include "gametext_pages.h"

#ifdef __cplusplus
extern "C" {
#endif

#include "battlespeed.h" /* GameControl */

enum { SECOND_MARKS = 4 };

/* A window whose line is swapped. Places are pixels of the game's picture,
 * 0,0 its top left (gpu.h presentDisplayToWindow); a wide picture has more to
 * either side. */
typedef struct {
    int table; /* SECOND_ROOM...: where the line stands (gametext.h gameTextLineAt) */
    int line;  /* its number there */
    SecondValues values;
    int x, y;                     /* the text's first letter */
    int units, rows, lineHeight;  /* the text's room: units of four pixels, rows, pixels from row to row */
    int left, top, right, bottom; /* what may be covered: the frame's inside, without the portrait */
    int choice;                   /* the player chooses among its last lines, so many: 0 none */
    int chosen;                   /* the one the hand is at, from 0 */
    int under;                    /* lines that stand under the choices */
    struct {
        int x, w, h, page[2], clut[2]; /* its left edge, its size, its picture's corner (4 bits a texel) and palette */
    } hand;
    int waits, waitsBefore;       /* gtPagesFirst's */
    int boxless;                  /* a place's name: letters alone, on what lies behind them */
    const void* text;             /* the game's DialogWindow18, for its letters (secondtext_ground.h) */
    int moved;                    /* a wide picture shows it so far to the right of the game's own place */
    struct {
        int left, top, right, bottom;
    } mark[SECOND_MARKS];         /* the game's pictures among the letters: "go on", the hand at a choice */
} SecondWindow;

/* The windows that are whole, hold a line of the game's text and have no other over them, the one in front first;
 * how many. */
enum { SECOND_WINDOWS = 4 };
int secondTextFind(SecondWindow out[SECOND_WINDOWS]);

/* The source in use: "" none, "disc", "other", "image" or "pack:<id>".
 * The setting itself stays put when its files are missing or the game's
 * dialogue is in that language. F1 checks again when it reads the list. */
void secondTextRefresh(void);
int secondTextImageFree(void);
const char* secondTextSource(void);

/* A press would swap a line now: a second language is chosen, a line is on the
 * screen, and it is neither an online match nor a minigame match, a sandbox of the Extras
 * or photo mode. Whether the line has a counterpart is not asked. */
int secondTextReady(void);

/* pad.c, each vblank, before a press is looked at: whether the windows are still what they were. */
void secondTextWatch(void);

/* 1: the screen has the windows as the game has them, which draws up to three pictures ahead of it. Asked each vblank
 * while a press waits for that; it doesn't wait for long. */
int secondTextSettled(void);

/* Their lines as pages, how many: good until the next call. Those without a line in the second language are left out;
 * 0 when that leaves none (said once a room). */
typedef struct {
    SecondWindow window;
    SecondPages pages;
    int first; /* the page to begin with */
    int small; /* its letters are drawn at two thirds of their size, which spares it a page turn or a cut word */
    uint16_t body, outline; /* the printer's colours (15-bit) */
    int chosenPage, chosenRow, chosenEnd; /* where the chosen line stands (its last row too), in these colours; page -1: none */
    uint16_t chosenBody, chosenOutline;
} SecondView;
int secondTextOpen(SecondView out[SECOND_WINDOWS], int small); /* small 0: never smaller letters */

/* pad.c: each vblank's buttons of port 1, and a key pressed, 1 when it was
 * taken. A press while a line is on the screen asks for it (uihooks.h
 * uiRequestSecondText); the first gives back the buttons it took, which are
 * not the game's until one is let go. */
const GameControl* secondTextControl(void);
unsigned secondTextPad(unsigned buttons, unsigned stepped);
int secondTextHoldsSelect(void); /* selectchord.h: Select is one of its buttons */
int secondTextKey(int scancode, int mod);

/* Exchange the game's text language and the second language, even between
 * lines. The configured button while available, and the part of a live
 * press to keep from the other controls and the game until released. */
unsigned secondTextSwapButton(void);
unsigned secondTextSwapPad(unsigned buttons);

#ifdef __cplusplus
}
#endif

#endif
