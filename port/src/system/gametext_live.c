#include "gametext_live.h"
#include <stdlib.h>

static int blank(const SecondItem* it) {
    int a, b;
    return it->kind == SECOND_LETTER && !gtGlyphInk(it->rows, &a, &b);
}

/* Translated discs retain some Japanese labels. Kana or an
 * ideographic stop identify the unmapped full-width signs there.
 * Keep the normal word boundary test for any Latin text beside them. */
int gtLiveWordBreak(const SecondItem* s, int n, int i) {
    if (!gtWordBreak(s, n, i)) return 0;
    if ((!s[i - 1].character && s[i - 1].width == 3) || (!s[i].character && s[i].width == 3)) {
        for (int j = 0; j < n; j++) {
            uint32_t c = s[j].character;
            if (c >= 0x3001 && c <= 0x30FF) return 0;
        }
    }
    return 1;
}

static int advance(GtPen* p, const SecondItem* it, const GtLayout* layout) {
    int a, b;
    if (layout->proportional)
        return gtPenGlyph(p, it->rows, it->width, layout->spacing, layout->space, &a, &b);
    int x = p->px;
    p->px = p->end = x + it->width * 4;
    if (!blank(it)) p->ink = 1;
    return x;
}

static int wordEnd(const SecondItem* s, int i, int n) {
    while (i < n && s[i].kind == SECOND_LETTER && !blank(&s[i])) i++;
    return i;
}

/* The grow printer skips a separator only if the following word fits
 * on an empty row. Leave all authored newlines and leading blanks. */
static int original(const SecondItem* s, int n, int pixels, const GtLayout* layout, GtLivePlace* at) {
    int row = 0, split = 0;
    GtPen pen = {0};
    for (int i = 0; i < n; i++) {
        if (s[i].kind == SECOND_NEWLINE) {
            if (at) at[i] = (GtLivePlace){row, 100, row, -1, 0, 0};
            row++;
            pen = (GtPen){0};
            continue;
        }
        if (layout->windows == GT_WINDOWS_GROW && pen.ink && blank(&s[i])) {
            GtPen here = pen, alone = {0};
            int j = i;
            while (j < n && blank(&s[j])) advance(&here, &s[j++], layout);
            int end = wordEnd(s, j, n);
            for (int k = j; k < end && alone.end <= pixels; k++) {
                advance(&alone, &s[k], layout);
                advance(&here, &s[k], layout);
            }
            if (end > j && alone.end <= pixels && here.end > pixels) {
                while (i < j) {
                    if (at) at[i] = (GtLivePlace){row, 100, row, -1, 0, 0};
                    i++;
                }
                pen = (GtPen){0};
                row++;
            }
        }
        int x = advance(&pen, &s[i], layout);
        if (pen.end > pixels) {
            if (gtLiveWordBreak(s, n, i)) split = 1;
            pen = (GtPen){0};
            x = advance(&pen, &s[i], layout);
            row++;
        }
        if (at) at[i] = (GtLivePlace){row, (pen.end + 3) / 4, row, x, pen.end, 0};
    }
    return split;
}

/* Keep a whole word together, including the marks that flank it if
 * possible. Only take space for a dash between two actual letters. */
static int wrap(const SecondItem* s, int n, int pixels, const GtLayout* layout, GtLivePlace* at) {
    GtPen pen = {0};
    int row = 0;
    for (int i = 0; i < n;) {
        GtLivePlace* p = &at[i];
        p->row = row;
        p->x = -1;
        p->end = 0;
        if (s[i].kind == SECOND_NEWLINE) {
            pen = (GtPen){0};
            row++;
            i++;
            continue;
        }
        if (blank(&s[i])) {
            advance(&pen, &s[i], layout);
            p->end = pen.end > pixels ? pixels : pen.end;
            i++;
            continue;
        }
        int end = wordEnd(s, i, n);
        while (i < end) {
            int afterWord = pen.ink, inset = pen.px;
            int j = i;
            for (; j < end; j++) {
                int x = advance(&pen, &s[j], layout);
                if (pen.end > pixels) break;
                at[j].row = row;
                at[j].x = x;
                at[j].end = pen.end;
            }
            if (j == end) {
                i = j;
                break;
            }
            /* A long run used to centre a label can leave just one
             * letter at the right edge. Give back excess padding, keeping
             * 32 pixels for the hand (14 from the text origin, then 16).
             * A single leading space is just an alignment blank. */
            if (!afterWord && (inset > 32 || (inset > 0 && inset < 16))) {
                pen.px = pen.end = inset > 32 ? 32 : 0;
                pen.ink = 0;
                continue;
            }
            if (afterWord || (inset && j == i)) {
                /* The separator stays on the previous row. Leading blanks
                 * (a choice's hand) are part of the first word's inset. */
                pen = (GtPen){0};
                row++;
                continue;
            }
            if (j == i) return 0;
            if (gtLiveWordBreak(s, n, j)) {
                int k = j;
                while (k > i && gtLiveWordBreak(s, n, k)) k--;
                if (k > i + 1) {
                    j = k; /* prefer an existing hyphen or punctuation */
                } else {
                    /* Leave at least one letter with the mark. Some stored
                     * windows are just twelve pixels wide. In those use a
                     * shorter stroke with the same one-pixel outline. */
                    while (j > i && (!gtWordMark(s, n, j) || at[j - 1].end + 4 > pixels)) j--;
                    if (j == i) {
                        if (!inset) return 0;
                    } else {
                        int room = pixels - at[j - 1].end;
                        at[j - 1].hyphen = room < GT_LIVE_DASH ? room : GT_LIVE_DASH;
                        at[j - 1].end += at[j - 1].hyphen;
                    }
                }
            }
            i = j;
            row++;
            pen = (GtPen){0};
        }
    }
    return 1;
}

int gtLivePlan(const SecondItem* s, int n, int unspaced, int width, int available,
               const GtLayout* layout, GtLivePlace* at) {
    if (n <= 0 || n > GT_LIVE_MAX || width <= 0 || width > 256) return 0;
    int split = original(s, n, width * 4, layout, at);
    if (unspaced || available <= 0 || available > 256) return 0;
    if (!split && available < width) split = original(s, n, available * 4, layout, NULL);
    return split && wrap(s, n, available * 4, layout, at);
}

/* A language swap always needs a replacement image, including pages
 * which fit without reflow and Japanese pages without word spaces. */
int gtLiveSwapPlan(const SecondItem* s, int n, int unspaced, int width, int available,
                   const GtLayout* layout, GtLivePlace* at) {
    if (n <= 0 || n > GT_LIVE_MAX || width <= 0 || width > 256 || available < 3 || available > 256) return 0;
    original(s, n, width * 4, layout, at);
    if (!unspaced && wrap(s, n, available * 4, layout, at)) return 1;
    original(s, n, available * 4, layout, at);
    return 1;
}

/* Measure before the opening animation. A page which fits its existing
 * box never asks for extra space, even for a long string of punctuation. */
int gtLiveNeed(const SecondLine* text, int width, const GtLayout* layout) {
    int need = width;
    if (text->unspaced || width < 1) return width;
    for (int first = 0; first < text->count;) {
        const SecondItem* s = text->items + first;
        int n = 0;
        while (first + n < text->count && s[n].kind < SECOND_WAIT) n++;
        if (n <= GT_LIVE_MAX && original(s, n, width * 4, layout, NULL)) {
            GtPen pen = {0};
            int leading = 1;
            for (int i = 0; i < n; i++) {
                if (s[i].kind == SECOND_NEWLINE) {
                    pen = (GtPen){0};
                    leading = 1;
                } else if (blank(s + i)) {
                    if (leading && pen.px < 32) advance(&pen, s + i, layout);
                    else if (!leading) pen = (GtPen){0};
                } else {
                    leading = 0;
                    advance(&pen, s + i, layout);
                    if (pen.end > need * 4) need = (pen.end + 3) / 4;
                }
            }
        }
        if (first + n == text->count || s[n].kind != SECOND_WAIT) break;
        first += n + 1;
    }
    return need;
}

/* Unlike room tables, battle tables have no sizes. Read the paired
 * event only for a word that outgrew the box. Accept a literal size
 * followed directly by this line (possibly with a portrait change). */
static int little16(const uint8_t* p) { return p[0] | p[1] << 8; }

int gtLiveBattlePair(GtImage* image, int member, int line) {
    if (!image || member < 1) return 0;
    int bytes, size;
    uint8_t* packed = gtImageMember(image, 0x20, 2, member - 1, &bytes);
    if (!packed) return 0;
    uint8_t* code = gtLzss(packed, bytes + GT_MEMBER_SLACK, &size);
    free(packed);
    if (!code) return 0;
    int width = 0;
    for (int j = size >= 0x44 ? 0x44 + little16(code + 0x40) * 16 : size; j + 15 <= size; j++) {
        const uint8_t* op = code + j;
        if (*op != 0x1A) continue;
        int w = little16(op + 5) - 0x8000, h = little16(op + 7) - 0x8000;
        if (w < 1 || w > 24 || h < 0 || h > 8) continue;
        op += 11;
        if (*op == 0x1B) op += 2;
        if (op + 4 <= code + size && ((*op == 0x18 && little16(op + 1) == line) ||
            (*op == 0x19 && little16(op + 2) == line)) && (!width || w * 3 < width)) width = w * 3;
    }
    free(code);
    return width;
}
