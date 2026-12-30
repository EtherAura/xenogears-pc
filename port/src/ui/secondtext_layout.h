#ifndef PORT_UI_SECONDTEXT_LAYOUT_H
#define PORT_UI_SECONDTEXT_LAYOUT_H

/* Where the second language stands over the game's window (secondtext.cpp):
 * sums alone, in pixels of the game's picture (system/secondtext.h
 * SecondWindow), in plain C for the test. */

#include "system/secondtext.h"

typedef struct {
    int left, top, right, bottom;
} SecondRect;

enum {
    SECOND_AROUND = 4,        /* the panel goes this far past the text: the letters' outline, the game's cursor */
    SECOND_COUNT_HEIGHT = 10, /* the page number's box */
    SECOND_COUNT_LETTERS = 8, /* its letters, */
    SECOND_ARROW = 5,         /* the room for an arrow beside them, */
    SECOND_COUNT_ASIDE = 4    /* and how far it keeps from the portrait or the frame's corner */
};

/* The panel: over all the room the text has, so that nothing of the game's own
 * line looks out, but never over the frame or the portrait. */
static inline SecondRect secondTextPanel(const SecondWindow* w) {
    SecondRect r = {w->x - SECOND_AROUND, w->y - SECOND_AROUND, w->x + w->units * 4 + SECOND_AROUND,
                    w->y + w->rows * w->lineHeight + SECOND_AROUND};
    if (r.left < w->left) r.left = w->left;
    if (r.top < w->top) r.top = w->top;
    if (r.right > w->right) r.right = w->right;
    if (r.bottom > w->bottom) r.bottom = w->bottom;
    return r;
}

/* A half-unit rounded up on a retry can put the outline one or two
 * pixels into a room window's frame. Use that much of its left margin.
 * A battle window already has four pixels free on the right. */
static inline int secondTextLeft(const SecondWindow* w, int small, int pixels) {
    if (!small || !(w->units & 1) || pixels <= w->units * 6) return w->x;
    SecondRect panel = secondTextPanel(w);
    int start = panel.right - (pixels * 2 + 2) / 3;
    if (start >= w->x) return w->x;
    return start < panel.left ? panel.left : start;
}

/* The top of a row of the page. */
static inline int secondTextRow(const SecondWindow* w, int row) { return w->y + row * w->lineHeight; }

/* The same where the letters may be small (SecondView): two thirds of their size, half as many rows again, and where
 * the window has an odd number of rows, what is left of the last one goes above and below. */
static inline float secondTextRowTop(const SecondWindow* w, int small, int row) {
    if (!small) return (float)secondTextRow(w, row);
    return (float)w->y + (float)w->lineHeight * ((float)(w->rows % 2) / 6.0f + (float)row * 2.0f / 3.0f);
}
static inline float secondTextSize(int small) { return small ? 2.0f / 3.0f : 1.0f; }

/* "2/3" at the lower right: its box, `width` pixels of letters. It stands on
 * the frame's lower edge, below the last row: no letter is under it. */
static inline SecondRect secondTextCount(const SecondWindow* w, int width) {
    SecondRect panel = secondTextPanel(w);
    int top = secondTextRow(w, w->rows);
    if (top > w->bottom) top = w->bottom;
    SecondRect r = {panel.right - SECOND_COUNT_ASIDE - width - 4, top, panel.right - SECOND_COUNT_ASIDE, top + SECOND_COUNT_HEIGHT};
    if (r.left < panel.left) r.left = panel.left;
    return r;
}

#endif
