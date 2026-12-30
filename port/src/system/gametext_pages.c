/* A line of the second language laid out for the game's own window
 * (gametext_pages.h; xg-htn.63.8.2): places and pixels only, nothing read
 * from the game, a disc or a setting.
 *
 * The text's own line breaks stay where its lines fit. Where one does not,
 * the words up to the next wait are set anew: the breaks between two letters
 * go, also with the one blank that sets a row in under an opening quote. A
 * break stays before several blanks (a choice's lines, whose further rows
 * stand as far in) and before an opening quote (what follows a speaker's
 * name). */
#include "gametext_pages.h"

#include <string.h>

#include "gametext.h"

enum { MAX_PLACES = 4096, JOINT = 0xFFFF }; /* JOINT: a line break between two words, now their blank */

static SecondPlace places[MAX_PLACES];
static SecondPage pages[MAX_PLACES];

/* The letters of one line that is set, before it is broken. */
typedef struct {
    uint16_t item;
    uint8_t width, blank;
    uint16_t outline; /* pixel plus one for a tucked-in closing sign */
} Letter;
static Letter letters[MAX_PLACES];

typedef struct {
    const SecondItem* items;
    int width, rows, count;
    int repair; /* full-size output (including TV filters) also gets marks */
    int keepFrom;  /* item index from which line breaks stay (choice answers) */
    int placed, pages, waits;
    int open;      /* a page is being filled */
    int continued; /* it goes on from a full one */
    int ink;       /* letters with ink on it */
    int gapLatin, gapJapanese; /* blanks since the last ink: counted once more ink follows */
    int cut;       /* rows with no normal break */
    int split;     /* breaks between letters of a word */
    int small;     /* retry at two thirds, with hyphens if still too long */
} Setter;

static int blank(const SecondItem* it) {
    int first, last;
    return !gtGlyphInk(it->rows, &first, &last);
}

static int words; /* the line's letters are of a writing with blanks between its words */

/* A translated disc can have letters of its own, and nobody knows which: the
 * blanks between them tell. */
static int wordsOf(const SecondLine* line) {
    int unknown = 0, gaps = 0, gap = 0, before = 0;
    for (int i = 0; i < line->count; i++) {
        const SecondItem* it = &line->items[i];
        if (it->kind != SECOND_LETTER) {
            before = gap = 0;
        } else if (blank(it)) {
            gap = before;
        } else {
            unknown += it->character == 0;
            gaps += gap;
            gap = 0;
            before = 1;
        }
    }
    return gaps * 12 >= unknown;
}

static int japanese(const SecondItem* it) {
    if (it->character >= 0x2E80) return 1;               /* kana, ideographs, wide forms */
    if (it->character != 0 && it->character < 0x2000) return 0; /* Latin, Greek, Cyrillic */
    if (it->character == 0 && words) return 0;
    return it->width >= 3; /* signs both sorts of text use, and letters nobody knows */
}

static int among(uint32_t c, const uint16_t* set) {
    if (c == 0) return 0;
    for (; *set != 0; set++) {
        if (*set == c) return 1;
    }
    return 0;
}

/* Closing brackets and quotes, full stops, commas, ! and ?: never first on a
 * line. Opening ones: never last. */
static int closes(uint32_t c) {
    static const uint16_t set[] = {')', ']', '}', ',', '.', '!', '?', 0x00BB, 0x2019, 0x201D, 0x3001, 0x3002, 0x3009,
                                   0x300B, 0x300D, 0x300F, 0x3011, 0x3015, 0xFF01, 0xFF09, 0xFF0C, 0xFF0E, 0xFF1F,
                                   0xFF3D, 0xFF5D, 0xFF61, 0xFF63, 0xFF64, 0};
    return among(c, set);
}
static int opens(uint32_t c) {
    static const uint16_t set[] = {'(', '[', '{', 0x00AB, 0x2018, 0x201C, 0x3008, 0x300A, 0x300C, 0x300E, 0x3010,
                                   0x3014, 0xFF08, 0xFF3B, 0xFF5B, 0xFF62, 0};
    return among(c, set);
}

/* May a line end before letters[i]? */
static int breaks(const Setter* s, int i) {
    if (letters[i - 1].blank || letters[i].blank) return 1;
    const SecondItem *a = &s->items[letters[i - 1].item], *b = &s->items[letters[i].item];
    return (japanese(a) || japanese(b)) && !opens(a->character) && !closes(b->character);
}

/* ---- pages ---- */

static void endPage(Setter* s) {
    if (s->open && s->ink == 0) s->placed = pages[s->pages].first; /* nothing on it: left out */
    else if (s->open) s->pages++;
    s->open = 0;
}

static SecondPage* newRow(Setter* s, int inked) {
    if (s->open && pages[s->pages].rows == s->rows) {
        endPage(s);
        s->continued = 1;
    }
    if (!s->open) {
        if (s->continued && !inked) return NULL; /* the gap between two lines is the page turn's */
        pages[s->pages] = (SecondPage){.first = (uint16_t)s->placed, .waits = (uint16_t)s->waits};
        pages[s->pages].small = (uint8_t)s->small;
        s->open = 1;
        s->ink = s->gapLatin = s->gapJapanese = 0;
    }
    pages[s->pages].rows++;
    return &pages[s->pages];
}

static void placeRow(Setter* s, int from, int to, int x) {
    int inked = 0;
    for (int i = from; i < to; i++) inked |= !letters[i].blank;
    SecondPage* page = newRow(s, inked);
    if (page == NULL) return;
    for (int i = from; i < to; i++) {
        const Letter* l = &letters[i];
        const SecondItem* it = l->item != JOINT ? &s->items[l->item] : NULL;
        int wide = it != NULL && japanese(it);
        if (l->blank) {
            if (s->ink > 0) *(wide ? &s->gapJapanese : &s->gapLatin) += 1;
        } else {
            page->latin = (uint16_t)(page->latin + s->gapLatin + !wide);
            page->japanese = (uint16_t)(page->japanese + s->gapJapanese + wide);
            s->gapLatin = s->gapJapanese = 0;
            s->ink++;
        }
        if (it != NULL && (l->outline || x + l->width <= s->width)) {
            int at = l->outline ? (l->outline - 1) / 4 : x;
            places[s->placed++] = (SecondPlace){l->item, (uint8_t)(page->rows - 1), (uint8_t)at, 0,
                                                l->outline ? l->outline - at * 4 : 0};
            page->count++;
        }
        x += l->width;
    }
}

/* Reflow can join "word-\nnext" across a newline and one alignment
 * blank. Check the neighbours on the joined line, never beyond it. */
static int wordDash(const Setter* s, int i, int count) {
    return i > 0 && i + 1 < count && !letters[i - 1].blank && !letters[i].blank && !letters[i + 1].blank &&
           gtWordKind(&s->items[letters[i].item]) == GT_DASH &&
           gtWordPart(s->items, s->count, letters[i - 1].item) &&
           gtWordPart(s->items, s->count, letters[i + 1].item);
}

static int brokenAt(const Setter* s, int i, int count) {
    if (wordDash(s, i, count)) return 1;
    return !letters[i - 1].blank && !letters[i].blank && letters[i - 1].item + 1 == letters[i].item &&
           gtWordBreak(s->items, s->count, letters[i].item);
}

/* Use only the empty space around the glyphs. The outer outlines
 * can touch as in the proportional printer. No stroke is cut. */
static int tuck(const Setter* s, int first, int to, int x, int reserve) {
    int letter = 0;
    if (to - first > SECOND_PAGE_WIDTH) return 0;
    int positions[SECOND_PAGE_WIDTH], right = s->width * 4 - 1 - reserve;
    for (int i = to; i-- > first;) {
        const SecondItem* it = &s->items[letters[i].item];
        int a, b;
        if (!gtGlyphInk(it->rows, &a, &b)) return 0;
        letter |= gtWordKind(it) == GT_LETTER;
        x -= letters[i].width;
        right -= b - a + 2;
        if (right > x * 4 + a) right = x * 4 + a;
        positions[i - first] = right;
    }
    if (!letter || right < x * 4) return 0;
    for (int i = first; i < to; i++) letters[i].outline = positions[i - first] + 1;
    return to;
}

/* On a page already being set smaller, a word can now fit but leave
 * just its closing signs for a row of their own. */
static int withClosingSigns(const Setter* s, int first, int end, int count, int x) {
    int to = end;
    while (to < count && !letters[to].blank) {
        int kind = gtWordKind(&s->items[letters[to].item]);
        if (kind != GT_SIGN && kind != GT_JOIN) return 0;
        x += letters[to++].width;
    }
    return tuck(s, first, to, x, 0);
}

/* Prefer a hyphen within the word. A leading dash is not one. */
static int splitWord(const Setter* s, int first, int end, int count, int x, int* mark) {
    for (int i = end; i > first + 1; i--) {
        if (wordDash(s, i - 1, count)) return i;
    }
    if (end <= first || !brokenAt(s, end, count)) return end;
    int used = x;
    for (int i = end; i > first; x -= letters[--i].width) {
        int j = letters[i].item;
        if (x + 2 <= s->width && gtWordMark(s->items, s->count, j)) {
            *mark = 1;
            return i;
        }
        if (!brokenAt(s, i, count) && i > first + 1) return i;
    }
    /* A quote and the first letter or an apostrophe and both of
     * its neighbours may fill a very narrow window. Try their ink
     * widths before giving up on a legal break. */
    for (int i = end; i <= count && i - first <= SECOND_PAGE_WIDTH; i++) {
        if (i == count || !brokenAt(s, i, count)) {
            if (tuck(s, first, i, used, 0)) return i;
            break;
        }
        if (gtWordMark(s->items, s->count, letters[i].item) && tuck(s, first, i, used, 4)) {
            *mark = 2;
            return i;
        }
        used += letters[i].width;
    }
    return end;
}

/* letters[0..count): one line of the text, broken where it is too long. */
static void setLine(Setter* s, int count) {
    int start = 0, in = 0, blanks = 0;
    for (; blanks < count && letters[blanks].blank; blanks++) in += letters[blanks].width;
    if (blanks < 2 || in > s->width / 3) in = 0;
    do {
        const int from = start > 0 ? in : 0;
        int x = from, end = start, inked = 0, mark = 0;
        while (end < count && x + letters[end].width <= s->width) x += letters[end++].width;
        if (end < count && !letters[end].blank) {
            int cut = end;
            while (cut > start && (!breaks(s, cut) || (s->repair && brokenAt(s, cut, count)))) cut--;
            for (int i = start; i < cut; i++) inked |= !letters[i].blank;
            if (inked) end = cut;
            else { /* one word fills the line */
                if (s->repair) {
                    /* Drop alignment blanks before splitting the first word.
                     * A choice needs its indent for the hand. */
                    if ((cut > start || from) && letters[cut].item < s->keepFrom) {
                        start = cut;
                        in = 0;
                        continue;
                    }
                    int to = s->small ? withClosingSigns(s, cut, end, count, x) : 0;
                    end = to ? to : splitWord(s, cut, end, count, x, &mark);
                }
                s->cut++;
            }
        }
        if (end > start && end < count && brokenAt(s, end, count)) s->split++;
        int shown = end;
        if (end < count) { /* the blanks at the break go */
            while (shown > start && letters[shown - 1].blank) shown--;
            while (end < count && letters[end].blank) end++;
        }
        placeRow(s, start, shown, from);
        if (mark) places[s->placed - 1].hyphen = (uint8_t)mark;
        start = end;
    } while (start < count);
}

static int gather(const Setter* s, int from, int to, int count) {
    for (int i = from; i < to; i++) {
        letters[count++] = (Letter){(uint16_t)i, s->items[i].width, (uint8_t)blank(&s->items[i]), 0};
    }
    return count;
}

static int lineEnd(const Setter* s, int from, int to) {
    while (from < to && s->items[from].kind != SECOND_NEWLINE) from++;
    return from;
}

/* Does the line fit? Blanks at its end need no room. */
static int fits(const Setter* s, int from, int to) {
    int x = 0, used = 0;
    for (int i = from; i < to; i++) {
        x += s->items[i].width;
        if (!blank(&s->items[i])) used = x;
    }
    return used <= s->width;
}

/* The next row, of the same sentence as the one before it? Then where its letters begin; else 0. */
static int goesOn(const Setter* s, int from, int to) {
    int set = from < to && s->items[from].kind == SECOND_LETTER && blank(&s->items[from]);
    if (from + set >= to || s->items[from + set].kind != SECOND_LETTER || blank(&s->items[from + set])) return 0;
    uint32_t c = s->items[from + set].character;
    return opens(c) || c == '"' ? 0 : from + set;
}

/* A word broken at the end of its row: its hyphen, with a letter before it. */
static int hyphen(const Setter* s, int from, int end) {
    const SecondItem* it = &s->items[end - 1];
    return end - from >= 2 && it->character == '-' && !blank(it - 1) && it[-1].character != '-';
}

/* items[from..to): what stands between two waits. */
static void setParagraph(Setter* s, int from, int to) {
    int keep = 1, count = 0;
    s->continued = 0;
    for (int i = from; i <= to && keep; i++) {
        int end = lineEnd(s, i, to);
        keep = fits(s, i, end);
        i = end;
    }
    for (int i = from; i <= to; i++) {
        int end = lineEnd(s, i, to);
        count = gather(s, i, end, count);
        int inked = 0;
        for (int k = i; k < end; k++) inked |= !blank(&s->items[k]);
        int next = !keep && inked && end + 1 < to && end + 1 < s->keepFrom ? goesOn(s, end + 1, to) : 0;
        if (!next) {
            if (keep) placeRow(s, 0, count, 0);
            else setLine(s, count);
            count = 0;
        } else if (!letters[count - 1].blank && !hyphen(s, i, end) && !japanese(&s->items[end - 1]) &&
                   !japanese(&s->items[next])) {
            letters[count++] = (Letter){JOINT, 2, 1, 0};
        }
        i = next ? next - 1 : end;
    }
    endPage(s);
}

static int make(const SecondLine* line, int width, int rows, int keepLines, int retry, SecondPages* out) {
    *out = (SecondPages){.line = line, .places = places, .pages = pages};
    if (line == NULL || line->items == NULL || line->count <= 0 || line->count > MAX_PLACES || width < 3 || rows < 1) {
        return 0;
    }
    if (width > SECOND_PAGE_WIDTH) width = SECOND_PAGE_WIDTH;
    if (rows > SECOND_PAGE_ROWS) rows = SECOND_PAGE_ROWS;
    int keepFrom = line->count;
    if (keepLines > 0) {
        int left = keepLines;
        for (int end = line->count, begin; end > 0; end = begin - 1) {
            int inked = 0;
            for (begin = end; begin > 0 && line->items[begin - 1].kind == SECOND_LETTER; begin--) {
                inked |= !blank(&line->items[begin - 1]);
            }
            if (inked) {
                keepFrom = begin;
                if (--left == 0) break;
            }
        }
    }
    Setter s = {.items = line->items, .count = line->count, .width = width, .rows = rows, .keepFrom = keepFrom};
    words = wordsOf(line);
    out->width = width;
    int from = 0;
    for (int i = 0; i <= line->count; i++) {
        if (i < line->count && line->items[i].kind != SECOND_WAIT && line->items[i].kind != SECOND_CLOSE) continue;
        Setter before = s;
        setParagraph(&s, from, i);
        if (retry && !line->unspaced && s.split > before.split) {
            /* Only the text between these two waits needs resetting.
             * An odd window ends halfway through a small unit. The other
             * half and the outline fit in the window's margins. */
            s = before;
            s.repair = 1;
            s.small = retry == 2;
            s.width = s.small ? (width * 3 + 1) / 2 : width;
            s.rows = s.small ? rows * 3 / 2 : rows;
            if (s.width > SECOND_PAGE_WIDTH) s.width = SECOND_PAGE_WIDTH;
            if (s.rows > SECOND_PAGE_ROWS) s.rows = SECOND_PAGE_ROWS;
            out->width = s.width;
            setParagraph(&s, from, i);
            s.width = width;
            s.rows = rows;
            s.small = s.repair = 0;
        }
        s.waits += i < line->count;
        from = i + 1;
    }
    out->count = s.pages;
    out->waits = s.waits;
    out->cut = s.cut;
    out->split = !line->unspaced && s.split;
    return s.pages;
}

int gtPagesMakeChoices(const SecondLine* line, int width, int rows, int keepLines, SecondPages* out) {
    return make(line, width, rows, keepLines, 1, out);
}

/* Keep both successful layouts: the game's size, or the smaller one
 * when it saves every turn or every cut. Only if a word still breaks
 * do we retry each of the text's pages independently. */
int gtPagesFit(const SecondLine* line, int width, int rows, int keepLines, SecondPages* out) {
    if (!make(line, width, rows, keepLines, 0, out)) return 0;
    int cut = out->cut, split = out->split;
    width = out->width;
    if (rows > SECOND_PAGE_ROWS) rows = SECOND_PAGE_ROWS;
    if (!cut && !split && !gtPagesTurned(out)) return out->count;
    if (make(line, width * 3 / 2, rows * 3 / 2, keepLines, 0, out) && !out->cut && !out->split &&
        (cut || !gtPagesTurned(out))) {
        for (int i = 0; i < out->count; i++) pages[i].small = 1;
        return out->count;
    }
    return make(line, width, rows, keepLines, split ? 2 : 0, out);
}

int gtPagesMake(const SecondLine* line, int width, int rows, SecondPages* out) {
    return gtPagesMakeChoices(line, width, rows, 0, out);
}

int gtPagesTurned(const SecondPages* p) {
    int n = 0;
    for (int i = 1; i < p->count; i++) n += p->pages[i].waits == p->pages[i - 1].waits;
    return n;
}

int gtPagesLine(const SecondPages* p, int fromEnd, int* page, int* first, int* last) {
    int end = p->line != NULL ? p->line->count : 0, begin = end;
    for (;; end = begin - 1) { /* back over the text's lines, those of blanks alone not counted */
        int inked = 0;
        if (end <= 0) return 0;
        for (begin = end; begin > 0 && p->line->items[begin - 1].kind == SECOND_LETTER; begin--) {
            inked |= !blank(&p->line->items[begin - 1]);
        }
        if (inked && fromEnd-- == 0) break;
    }
    int found = 0;
    for (int i = 0; i < p->count; i++) {
        for (int k = 0; k < p->pages[i].count; k++) {
            const SecondPlace* at = &p->places[p->pages[i].first + k];
            if (at->item < begin || at->item >= end || blank(&p->line->items[at->item])) continue;
            if (!found) *page = i, *first = at->row, found = 1;
            if (*page == i) *last = at->row;
        }
    }
    return found;
}

/* ---- pixels ---- */

/* The printer's line image is three units wider than its text: the last letter's outline. */
enum { STRIDE = (SECOND_PAGE_WIDTH + 3) * 4 };

int gtPagesDraw(const SecondPages* p, int page, BacklogEntry* out) {
    static uint8_t pixels[SECOND_PAGE_ROWS * BACKLOG_LINE * STRIDE];
    static uint16_t image[BACKLOG_LINE * STRIDE / 4];
    *out = (BacklogEntry){.story = -1, .room = -1, .portrait = -1};
    if (page < 0 || page >= p->count) return 0;
    const SecondPage* pg = &p->pages[page];
    out->rows = pg->rows;
    out->stride = STRIDE;
    out->pixels = pixels;
    const SecondPlace* at = p->places + pg->first;
    const SecondPlace* end = at + pg->count;
    for (int row = 0; row < pg->rows; row++) {
        memset(image, 0, sizeof image);
        for (; at < end && at->row == row; at++) {
            const SecondItem* it = &p->line->items[at->item];
            int x = at->x * 4, first, last;
            /* as the printer: a letter clears its three units, then or's its body and outline in */
            if (!at->outline) gtClearColumns(image, STRIDE / 4, 0, x, x + 11);
            if (!gtGlyphInk(it->rows, &first, &last)) continue;
            if (at->outline) x += at->outline - 1 - first;
            gtDrawGlyph(image, STRIDE / 4, 0, x + first, it->rows, first, last, NULL);
            if (x + last + 3 > out->width) out->width = x + last + 3;
            if (at->hyphen == 2) {
                static const uint16_t shortDash[11] = {[5] = 0x70};
                gtDrawGlyph(image, STRIDE / 4, 0, x + last + 2, shortDash, 1, 3, NULL);
                if (x + last + 7 > out->width) out->width = x + last + 7;
            } else if (at->hyphen) {
                static const uint16_t dash[11] = {[5] = 0x7C};
                x += it->width * 4;
                gtClearColumns(image, STRIDE / 4, 0, x, x + 11);
                gtDrawGlyph(image, STRIDE / 4, 0, x + 1, dash, 1, 5, NULL);
                if (x + 8 > out->width) out->width = x + 8;
            }
        }
        uint8_t* to = pixels + row * BACKLOG_LINE * STRIDE;
        for (int i = 0; i < BACKLOG_LINE * STRIDE; i++) to[i] = (uint8_t)(image[i / 4] >> ((i & 3) * 4) & 3);
    }
    return 1;
}

/* ---- which page, and for how long ---- */

int gtPagesFirst(const SecondPages* p, int waitsBefore, int waits) {
    if (p->count <= 1 || waitsBefore <= 0 || waits <= 0) return 0;
    if (waitsBefore > waits) waitsBefore = waits;
    if (p->waits != waits) return (int)((int64_t)p->count * waitsBefore / (waits + 1));
    for (int i = 0; i < p->count; i++) {
        if (p->pages[i].waits >= waitsBefore) return i;
    }
    return p->count - 1; /* nothing follows the text's last wait */
}

double gtPagesSeconds(const SecondPages* p, int page) {
    if (page < 0 || page >= p->count) return 0;
    double s = 1.2 + p->pages[page].latin / 18.0 + p->pages[page].japanese / 9.0;
    return s < 2 ? 2 : s;
}

int gtPagesAt(const SecondPages* p, int first, double seconds) {
    if (p->count <= 1 || first < 0 || first >= p->count) return 0;
    double round = 0;
    for (int i = 0; i < p->count; i++) round += gtPagesSeconds(p, i);
    if (!(seconds > 0)) return first;
    seconds -= (double)(int64_t)(seconds / round) * round;
    for (int i = first;; i = (i + 1) % p->count) {
        double stays = gtPagesSeconds(p, i);
        if (seconds < stays) return i;
        seconds -= stays;
    }
}
