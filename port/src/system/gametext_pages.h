#ifndef PORT_SYSTEM_GAMETEXT_PAGES_H
#define PORT_SYSTEM_GAMETEXT_PAGES_H

#include "backlog.h" /* BacklogEntry: the form a page's pixels have */
#include "gametext_second.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A line of the second language as pages for the window the game shows:
 * `width` units of four pixels and `rows` rows (DialogWindow18 mA_width1,
 * mC_height). gtPagesMake keeps one line's pages; they are valid until its
 * next call, and as long as the line is. */
#define SECOND_PAGE_WIDTH 120 /* units: one and a half screens, for letters at two thirds of their size */
#define SECOND_PAGE_ROWS 26

typedef struct {
    uint16_t item; /* of the line */
    uint8_t row, x; /* x in units */
    uint8_t hyphen; /* continuation after this letter: 1 regular, 2 short */
    uint8_t outline; /* 1..4: pixel within x, plus one. Zero keeps the original bearing. */
} SecondPlace;

typedef struct {
    uint16_t first, count;    /* its places */
    uint16_t latin, japanese; /* letters to read, the blanks between them too */
    uint16_t waits;           /* the text's waits and closes before it */
    uint8_t rows, small; /* small: draw at two thirds of the usual size */
} SecondPage;

typedef struct {
    const SecondLine* line;
    const SecondPlace* places;
    const SecondPage* pages;
    int count; /* pages; 0: nothing to show */
    int waits; /* the text's waits and closes */
    int width; /* units */
    int split; /* a break inside a word, even at a wide unmapped glyph */
    int cut;   /* words longer than a row, which go on in the next */
} SecondPages;

int gtPagesMake(const SecondLine* line, int width, int rows, SecondPages* out); /* out->count */
/* As gtPagesMake, keeping the line breaks before the last `keepLines` inked lines (a choice's answers). */
int gtPagesMakeChoices(const SecondLine* line, int width, int rows, int keepLines, SecondPages* out);

/* Choose the size for a dialogue window. Keep already fitting pages as they were. */
int gtPagesFit(const SecondLine* line, int width, int rows, int keepLines, SecondPages* out);

/* How many pages only go on from the one before: the window had no more room. */
int gtPagesTurned(const SecondPages* pages);

/* The page and the rows on it where one of the text's own lines stands, counted from its last (0), blank ones left out.
 * 0: there is none. */
int gtPagesLine(const SecondPages* pages, int fromEnd, int* page, int* first, int* last);

/* A page's pixels, as the printer draws them: rows, width, stride and pixels
 * of `out`, which are valid until the next call. The colours are the caller's. */
int gtPagesDraw(const SecondPages* pages, int page, BacklogEntry* out);

/* The page to begin with, where the game's own line has `waits` waits and
 * closes and its printer is behind `waitsBefore` of them. */
int gtPagesFirst(const SecondPages* pages, int waitsBefore, int waits);
double gtPagesSeconds(const SecondPages* pages, int page);           /* how long it stays */
int gtPagesAt(const SecondPages* pages, int first, double seconds);  /* the page shown after so long */

#ifdef __cplusplus
}
#endif

#endif
