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
} Letter;
static Letter letters[MAX_PLACES];

typedef struct {
    const SecondItem* items;
    int width, rows;
    int keepFrom;  /* item index from which line breaks stay (choice answers) */
    int placed, pages, waits;
    int open;      /* a page is being filled */
    int continued; /* it goes on from a full one */
    int ink;       /* letters with ink on it */
    int gapLatin, gapJapanese; /* blanks since the last ink: counted once more ink follows */
    int cut;       /* words */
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
        if (it != NULL && x + l->width <= s->width) {
            places[s->placed++] = (SecondPlace){l->item, (uint8_t)(page->rows - 1), (uint8_t)x};
            page->count++;
        }
        x += l->width;
    }
}

/* letters[0..count): one line of the text, broken where it is too long. */
static void setLine(Setter* s, int count) {
    int start = 0, in = 0, blanks = 0;
    for (; blanks < count && letters[blanks].blank; blanks++) in += letters[blanks].width;
    if (blanks < 2 || in > s->width / 3) in = 0;
    do {
        const int from = start > 0 ? in : 0;
        int x = from, end = start, inked = 0;
        while (end < count && x + letters[end].width <= s->width) x += letters[end++].width;
        if (end < count && !letters[end].blank) {
            int cut = end;
            while (cut > start && !breaks(s, cut)) cut--;
            for (int i = start; i < cut; i++) inked |= !letters[i].blank;
            if (inked) end = cut;
            else s->cut++; /* one word fills the line */
        }
        int shown = end;
        if (end < count) { /* the blanks at the break go */
            while (shown > start && letters[shown - 1].blank) shown--;
            while (end < count && letters[end].blank) end++;
        }
        placeRow(s, start, shown, from);
        start = end;
    } while (start < count);
}

static int gather(const Setter* s, int from, int to, int count) {
    for (int i = from; i < to; i++) {
        letters[count++] = (Letter){(uint16_t)i, s->items[i].width, (uint8_t)blank(&s->items[i])};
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
            letters[count++] = (Letter){JOINT, 2, 1};
        }
        i = next ? next - 1 : end;
    }
    endPage(s);
}

int gtPagesMakeChoices(const SecondLine* line, int width, int rows, int keepLines, SecondPages* out) {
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
    Setter s = {.items = line->items, .width = width, .rows = rows, .keepFrom = keepFrom};
    words = wordsOf(line);
    int from = 0;
    for (int i = 0; i <= line->count; i++) {
        if (i < line->count && line->items[i].kind != SECOND_WAIT && line->items[i].kind != SECOND_CLOSE) continue;
        setParagraph(&s, from, i);
        s.waits += i < line->count;
        from = i + 1;
    }
    out->count = s.pages;
    out->waits = s.waits;
    out->width = width;
    out->cut = s.cut;
    return s.pages;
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
            gtClearColumns(image, STRIDE / 4, 0, x, x + 11);
            if (!gtGlyphInk(it->rows, &first, &last)) continue;
            gtDrawGlyph(image, STRIDE / 4, 0, x + first, it->rows, first, last, NULL);
            if (x + last + 3 > out->width) out->width = x + last + 3;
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
