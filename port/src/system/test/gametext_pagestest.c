/* The second language's pages (system/gametext_pages.c) on made-up letters.
 * A line is written with one sign per letter, its pages are read back the
 * same way: '/' between two rows, '|' between two pages. */
#include "system/gametext_pages.h"

#include <string.h>

#include "system/gametext.h"

static int checks, failures;
#include "test/check.h"

static SecondItem items[4096];
static char signs[4096];

/* a-z, A-Z, '(', ')', '.', ',', '-', '"' and ' ' as they are, two units wide. Three: '@'
 * hiragana, '<' and '>' its brackets, '*' its full stop, '_' its blank.
 * '2' and '3': a letter nobody knows, so wide. '\n', '|' a wait, '#' a close. */
static SecondLine* text(const char* s) {
    static SecondLine line;
    int n = 0;
    for (; *s != '\0'; s++, n++) {
        SecondItem* it = &items[n];
        *it = (SecondItem){.width = 2, .kind = SECOND_LETTER, .character = (uint8_t)*s};
        signs[n] = *s;
        for (int r = 0; r < 11; r++) it->rows[r] = (uint16_t)((unsigned)*s * 0x0101u >> (r & 3));
        switch (*s) {
        case '\n': it->kind = SECOND_NEWLINE; break;
        case '|': it->kind = SECOND_WAIT; break;
        case '#': it->kind = SECOND_CLOSE; break;
        case '@': it->character = 0x3042; break;
        case '<': it->character = 0x300C; break;
        case '>': it->character = 0x300D; break;
        case '*': it->character = 0x3002; break;
        case '_': it->character = 0x3000; break;
        case '2': case '3': it->character = 0; break;
        default: break;
        }
        if (strchr("@<>*_3", *s)) it->width = 3;
        for (int r = 0; r < 11 && it->width == 2; r++) it->rows[r] &= 0xFF; /* eight columns */
        if (*s == ' ' || *s == '_') memset(it->rows, 0, sizeof it->rows);
        if (it->kind != SECOND_LETTER) *it = (SecondItem){.kind = it->kind};
    }
    line = (SecondLine){.items = items, .count = n};
    return &line;
}

static SecondPages made;

static const char* read(void) {
    static char out[8192];
    int n = 0;
    for (int p = 0; p < made.count; p++) {
        const SecondPage* page = &made.pages[p];
        int row = 0, x = 0;
        if (p > 0) out[n++] = '|';
        for (int i = 0; i < page->count; i++) {
            const SecondPlace* at = &made.places[page->first + i];
            for (; row < at->row; row++, x = 0) out[n++] = '/';
            if (at->x == x + 2) out[n++] = ' '; /* a line break that became a blank */
            else if (x == 0 && at->x == 4) out[n++] = '>'; /* a choice's further row */
            else if (at->x != x) out[n++] = '?';
            out[n++] = signs[at->item];
            x = at->x + items[at->item].width;
            if (at->hyphen) {
                out[n++] = '-';
                x += 2;
            }
            if (x > made.width || at->row >= page->rows) out[n++] = '!';
        }
        for (; row + 1 < page->rows; row++) out[n++] = '/';
    }
    out[n] = '\0';
    return out;
}

static int choicePagesAre(const char* s, int width, int rows, int keepLines, const char* want) {
    int count = gtPagesMakeChoices(text(s), width, rows, keepLines, &made);
    if (count == made.count && strcmp(read(), want) == 0) return 1;
    fprintf(stderr, "\"%s\" in %d x %d (keep %d): \"%s\", not \"%s\"\n", s, width, rows, keepLines, read(), want);
    return 0;
}

static int pagesAre(const char* s, int width, int rows, const char* want) {
    return choicePagesAre(s, width, rows, 0, want);
}

static void latin(void) {
    EXPECT(pagesAre("one two", 14, 3, "one two"));
    EXPECT(pagesAre("one two", 15, 3, "one two"));
    EXPECT(pagesAre("one two", 13, 3, "one/two")); /* the blank at the break goes */
    EXPECT(pagesAre("one two   ", 14, 3, "one two")); /* blanks at the end need no room */
    EXPECT(pagesAre("one\ntwo", 14, 3, "one/two"));
    EXPECT(pagesAre("one\ntwo six", 13, 3, "one/two/six")); /* two lines fit, the third does not: set anew... */
    EXPECT(pagesAre("one\ntwo six", 14, 3, "one/two six"));
    EXPECT(pagesAre("one two\nsix ten", 13, 4, "one/two/six/ten"));
    EXPECT(pagesAre("a b c d\ne f g h", 10, 4, "a b c/d e f/g h")); /* ...with its breaks as blanks */
    EXPECT(pagesAre("a b c d\n\ne f", 10, 4, "a b c/d//e f")); /* an empty line stays */
    EXPECT(pagesAre("abcdefghij", 8, 4, "abc-/def-/ghij")); /* a word longer than the line is cut */
    EXPECT(pagesAre("a bcdefghij", 8, 4, "a/bcd-/efg-/hij"));
    EXPECT(pagesAre("  abcdefghij", 8, 4, "abc-/def-/ghij"));
    EXPECT(pagesAre("a\nb\nc\nd\ne\nf", 8, 3, "a/b/c|d/e/f")); /* six rows in a window of three */
    EXPECT(pagesAre("a b c d e f g", 4, 3, "a/b/c|d/e/f|g"));
    EXPECT(pagesAre("a\nb\nc\n\nd", 8, 3, "a/b/c|d")); /* the empty line is the page turn */
    /* a choice: its lines begin with blanks */
    EXPECT(pagesAre("Go?\n  Yes\n  No", 10, 3, "Go?/  Yes/  No"));
    EXPECT(pagesAre("Go on now?\n  Yes\n  No", 10, 4, "Go on/now?/  Yes/  No"));
    EXPECT(pagesAre("Go?\n  Yes sir\n  No", 12, 4, "Go?/  Yes/>sir/  No")); /* a row that goes on stands as far in */
    EXPECT(pagesAre("  one two six", 12, 4, "  one/>two/>six"));
    EXPECT(pagesAre(" one two", 12, 4, " one/two") && pagesAre("  one two", 10, 4, "  one/two"));
    EXPECT(pagesAre("22 22", 8, 3, "22/22")); /* unknown and narrow: Latin */
    /* set anew: one blank only sets a row in, more are a choice's; a quote begins its own row; a word goes on behind
     * its hyphen, but not behind a dash */
    EXPECT(pagesAre("a b c d\n e", 10, 4, "a b c/d e"));
    EXPECT(pagesAre("a b c d\n  e", 10, 4, "a b c/d/  e"));
    EXPECT(pagesAre("a b c d \ne", 10, 4, "a b c/d e"));
    EXPECT(pagesAre("abc\n\"d e f g", 10, 4, "abc/\"d e/f g"));
    EXPECT(pagesAre("ab\n(d e f g", 10, 4, "ab/(d e/f g"));
    EXPECT(pagesAre("a b c d\n (e", 10, 4, "a b c/d/ (e"));
    EXPECT(pagesAre("a b c de-\nfg", 12, 4, "a b c/de-fg"));
    EXPECT(pagesAre("a b c d -\nf", 12, 4, "a b c/d - f"));
    EXPECT(pagesAre("a b c d--\nf", 12, 4, "a b c/d-- f"));
    EXPECT(pagesAre("a b c -\nf", 9, 4, "a b/c -/f"));
}

static void japanese(void) {
    EXPECT(pagesAre("@@@@@", 9, 3, "@@@/@@"));
    EXPECT(pagesAre("@@@\n@@", 9, 3, "@@@/@@"));
    EXPECT(pagesAre("@@@@\n@@", 9, 3, "@@@/@@@")); /* no blank where two lines become one */
    EXPECT(pagesAre("@@@*@", 9, 3, "@@/@*@")); /* no full stop at a line's start */
    EXPECT(pagesAre("@@@>*@", 9, 3, "@@/@>*/@")); /* nor two such signs */
    EXPECT(pagesAre("@@<@>", 9, 3, "@@/<@>")); /* no opening bracket at its end */
    EXPECT(pagesAre("@<<@@", 9, 3, "@/<<@/@"));
    EXPECT(pagesAre("@**>", 9, 3, "@**/>")); /* no other place: cut */
    EXPECT(pagesAre("@@@_@", 9, 3, "@@@/@"));
    EXPECT(pagesAre("_@@@@", 9, 3, "_@@/@@"));
    EXPECT(pagesAre("@@ab", 9, 3, "@@/ab")); /* between the two sorts of letters */
    EXPECT(pagesAre("ab@@", 9, 3, "ab@/@"));
    SecondLine* jp = text("33333"); /* Japanese, even where the font has no map */
    jp->unspaced = 1;
    EXPECT(gtPagesMake(jp, 9, 3, &made) && !strcmp(read(), "333/33"));
    EXPECT(pagesAre("33 23 3", 11, 3, "33/23 3")); /* but for blanks between them */
    EXPECT(pagesAre("@@@", 8, 3, "@@/@"));
    EXPECT(pagesAre("<@@@@\n_@@", 12, 3, "<@@@/@@@")); /* a row set in under the bracket */
    EXPECT(pagesAre("<@@@@\n__@", 12, 3, "<@@@/@/__@"));
    EXPECT(pagesAre("@@\n<@@@@", 12, 3, "@@/<@@@/@")); /* the speaker's name keeps its row */
}

static int lineIs(int fromEnd, int page, int first, int last) {
    int at[3] = {-1, -1, -1};
    return gtPagesLine(&made, fromEnd, &at[0], &at[1], &at[2]) && at[0] == page && at[1] == first && at[2] == last;
}

static void wordEdges(void) {
    /* The TV filters only have the native-size path. */
    EXPECT(choicePagesAre("abcde-fghijk", 8, 2, 0, "abc-/de-|fgh-/ijk"));
    EXPECT(made.places[2].hyphen && !made.places[5].hyphen && !made.pages[0].small);
    EXPECT(choicePagesAre("abc-defgh", 8, 2, 0, "abc-/def-|gh"));

    /* A disc with a modified font need not supply a character map. */
    SecondLine* line = text("abcde...");
    for (int i = 5; i < 8; i++) {
        items[i].character = 0;
        memset(items[i].rows, 0, sizeof items[i].rows);
        items[i].rows[9] = 0x30; /* full stop */
    }
    EXPECT(gtPagesFit(line, 10, 2, 0, &made) && !made.pages[0].small && !strcmp(read(), "abcde/..."));
    line = text("PressXbutt");
    items[5].character = 0xD7;
    EXPECT(gtPagesFit(line, 10, 2, 0, &made) && !made.pages[0].small && !strcmp(read(), "Press/Xbutt"));
    line = text("abcde^fghij");
    items[5].character = 0x301;
    EXPECT(gtPagesFit(line, 8, 2, 0, &made) && made.places[4].row == made.places[5].row && !made.places[4].hyphen);

    EXPECT(gtPagesFit(text("abcdef-ghij"), 8, 2, 0, &made) && !strcmp(read(), "abcde-/f-ghij"));
    EXPECT(gtPagesFit(text("-abcdefghij"), 8, 2, 0, &made) && !strcmp(read(), "-abcd-/efghij"));
    EXPECT(gtPagesFit(text("doesn't,"), 10, 2, 0, &made) && made.pages[0].small);
    /* At four units even a quote, a letter and a dash need their
     * actual ink widths. The apostrophe joins the t and the s. */
    line = text("\"Let's");
    for (int i = 0; i < 6; i++) for (int y = 0; y < 11; y++)
        items[i].rows[y] = i == 0 ? 0x78 : i == 4 ? 0x40 : 0x7C;
    EXPECT(gtPagesMake(line, 4, 1, &made) == 3 && made.places[1].hyphen && made.places[2].hyphen &&
           made.pages[2].count == 3);
    BacklogEntry narrow;
    EXPECT(gtPagesDraw(&made, 0, &narrow) && narrow.width == 16 && (narrow.pixels[6 * narrow.stride + 14] & 1));
    EXPECT(gtPagesDraw(&made, 2, &narrow) && narrow.width <= 16);
    line = text("Professor!!");
    for (int i = 0; i < 9; i++) for (int y = 0; y < 11; y++) items[i].rows[y] = 0x7C;
    memset(items[9].rows, 0, sizeof items[9].rows);
    for (int row = 1; row < 10; row++) if (row != 7) items[9].rows[row] = 0x40;
    items[10] = items[9];
    EXPECT(gtPagesFit(line, 13, 1, 0, &made) == 1 && made.pages[0].count == 11);
    EXPECT(made.places[10].outline && made.places[10].x < 20);
    EXPECT(gtPagesFit(text("ab3cd"), 7, 2, 0, &made) && made.pages[0].small && !strcmp(read(), "ab3cd"));
}

static void longWords(void) {
    BacklogEntry drawn;
    /* The next letter after a printed dash may come from the next source row. */
    EXPECT(pagesAre("xx abcde-\nfghijk", 16, 4, "xx/abcde-/fghijk"));
    EXPECT(pagesAre("xx abcdef-\n ghi", 12, 4, "xx/abcde-/f-ghi"));
    EXPECT(pagesAre("personality-\nchanging", 21, 4, "personali-/ty-/changing"));
    EXPECT(gtPagesFit(text("personality-\nchanging"), 15, 4, 0, &made) && made.pages[0].small &&
           !strcmp(read(), "personalit-/y-changing"));
    SecondLine* accented = text("abcde");
    for (int c = 0x483; c <= 0x489; c++) {
        items[1].character = c;
        EXPECT(gtPagesMake(accented, 6, 3, &made) && made.places[1].hyphen && !made.places[0].hyphen);
    }
    EXPECT(gtPagesFit(text("ok|abcdefghijk|end"), 8, 2, 0, &made) == 3);
    EXPECT(!strcmp(read(), "ok|abcde-/fghijk|end"));
    EXPECT(!made.pages[0].small && made.pages[1].small && !made.pages[2].small);
    EXPECT(made.pages[1].latin == 11 && made.pages[1].count == 11);
    EXPECT(gtPagesDraw(&made, 1, &drawn) && drawn.width <= 50);
    EXPECT(drawn.pixels[6 * drawn.stride + 44] & 1); /* the mark at the end of the first row */
    EXPECT(gtPagesFit(text("\"Something...smells"), 22, 3, 0, &made) == 1);
    EXPECT(!strcmp(read(), "\"Something./..smells") && !made.pages[0].small);
    EXPECT(gtPagesFit(text("abcde-fghijk"), 8, 2, 0, &made) == 1);
    EXPECT(!strcmp(read(), "abcde-/fghijk") && !made.places[5].hyphen);
    EXPECT(gtPagesFit(text("abcd-efghi"), 8, 2, 0, &made) == 1);
    EXPECT(!strcmp(read(), "abcd-/efghi") && !made.places[4].hyphen);
    EXPECT(gtPagesFit(text("    abcdef"), 8, 2, 0, &made) == 1);
    EXPECT(!strcmp(read(), "abcdef") && !made.cut);
    EXPECT(gtPagesFit(text("Go?\n  abcdefghij\n  no"), 8, 3, 2, &made) == 2);
    EXPECT(!strcmp(read(), "Go?/  abc-/>def-/>ghij|  no"));
    EXPECT(lineIs(0, 1, 0, 0) && lineIs(1, 0, 1, 3));

    SecondLine* line = text("abcdefghijk");
    line->unspaced = 1; /* even Latin letters in a Japanese line */
    EXPECT(gtPagesFit(line, 8, 2, 0, &made) == 2);
    EXPECT(!strcmp(read(), "abcd/efgh|ijk") && !made.pages[0].small);
    static char full[4097];
    memset(full, 'a', 4096);
    EXPECT(gtPagesFit(text(full), 3, 1, 0, &made) == 4095);
    EXPECT(made.pages[4094].count == 2 && made.places[4095].item == 4095 && !made.places[4095].hyphen);
}

/* Where the text's own lines are, and which pages the window's size made. */
static void places(void) {
    EXPECT(pagesAre("Go on now?\n  Yes\n  No\n \n", 10, 4, "Go on/now?/  Yes/  No"));
    EXPECT(lineIs(0, 0, 3, 3) && lineIs(1, 0, 2, 2) && lineIs(2, 0, 0, 1) && !lineIs(3, 0, 0, 0));
    EXPECT(gtPagesTurned(&made) == 0);
    EXPECT(pagesAre("Go?\n  Yes sir\n  No", 10, 2, "Go?/  Yes|sir/  No")); /* goes over to the next page */
    EXPECT(lineIs(1, 0, 1, 1) && lineIs(0, 1, 1, 1) && gtPagesTurned(&made) == 1);
    EXPECT(pagesAre("a|b\nc", 8, 1, "a|b|c"));
    EXPECT(lineIs(2, 0, 0, 0) && lineIs(1, 1, 0, 0) && lineIs(0, 2, 0, 0) && gtPagesTurned(&made) == 1);
    EXPECT(pagesAre("a|b|c", 8, 1, "a|b|c") && gtPagesTurned(&made) == 0);
    EXPECT(pagesAre("one two", 6, 3, "one/two") && made.cut == 0);
    EXPECT(pagesAre("on together", 8, 3, "on/tog-/eth-|er") && made.cut == 2);
    EXPECT(pagesAre("", 8, 1, "") && !lineIs(0, 0, 0, 0) && gtPagesTurned(&made) == 0);
    EXPECT(gtPagesMake(NULL, 8, 1, &made) == 0 && !lineIs(0, 0, 0, 0));

    /* Unindented answers stay on their own rows even when the question wraps (US room 14 line 4, 35x3). */
    EXPECT(pagesAre("Would you like to rest?\nYes\nNo", 35, 3, "Would you like to/rest? Yes No"));
    EXPECT(choicePagesAre("Would you like to rest?\nYes\nNo", 35, 3, 2, "Would you like to/rest?/Yes|No"));
    EXPECT(lineIs(1, 0, 2, 2) && lineIs(0, 1, 0, 0) && gtPagesTurned(&made) == 1);
    EXPECT(choicePagesAre("Would you like to rest?\nYes\nNo\n \n", 35, 3, 2, "Would you like to/rest?/Yes|No/ /"));
    EXPECT(lineIs(1, 0, 2, 2) && lineIs(0, 1, 0, 0));
    EXPECT(choicePagesAre("Would you like to rest?\n Yes\n No", 35, 3, 2, "Would you like to/rest?/ Yes| No"));
    EXPECT(choicePagesAre("Would you like to rest?\nYes\nNo\nMore", 35, 4, 3, "Would you like to/rest?/Yes/No|More"));
    EXPECT(choicePagesAre("Would you like to\nrest right now?\nYes\nNo", 35, 4, 2,
                          "Would you like to/rest right now?/Yes/No"));
    EXPECT(choicePagesAre("A very long line\nYes", 12, 3, 5, "A very/long/line|Yes"));
    EXPECT(lineIs(0, 1, 0, 0));
}

static void waits(void) {
    EXPECT(pagesAre("a|b", 8, 3, "a|b"));
    EXPECT(made.waits == 1 && made.pages[0].waits == 0 && made.pages[1].waits == 1);
    EXPECT(pagesAre("a||b", 8, 3, "a|b")); /* no empty page */
    EXPECT(made.waits == 2 && made.pages[1].waits == 2);
    EXPECT(pagesAre("|a", 8, 3, "a"));
    EXPECT(made.pages[0].waits == 1);
    EXPECT(pagesAre("a|", 8, 3, "a"));
    EXPECT(made.waits == 1);
    EXPECT(pagesAre("a|\n \n#", 8, 3, "a")); /* nothing to read after it */
    EXPECT(made.waits == 2);
    EXPECT(pagesAre("one two|a\nb", 8, 3, "one/two|a/b")); /* each paragraph for itself */
    EXPECT(pagesAre("a b c|d e f#", 4, 2, "a/b|c|d/e|f"));
    EXPECT(made.waits == 2 && made.pages[1].waits == 0 && made.pages[2].waits == 1 && made.pages[3].waits == 1);

    EXPECT(gtPagesMake(NULL, 20, 3, &made) == 0 && made.count == 0);
    EXPECT(pagesAre("", 20, 3, ""));
    EXPECT(pagesAre("  |_\n#", 20, 3, ""));
    EXPECT(pagesAre("a", 20, 0, ""));
    EXPECT(pagesAre("a", 2, 3, ""));
    EXPECT(pagesAre("@a", 3, 3, "@/a"));
    /* wider and higher than the screen: as much as a page can hold */
    EXPECT(pagesAre("a", 1000, 1000, "a"));
    EXPECT(made.width == SECOND_PAGE_WIDTH);
    /* the longest line there can be, each letter a row of its own */
    static char full[4097];
    memset(full, '@', sizeof full - 1);
    EXPECT(gtPagesMake(text(full), 3, 1, &made) == 4096 && made.pages[4095].count == 1);
    EXPECT(gtPagesMake(text(full), 80, 17, &made) == 10); /* 26 letters a row, 442 a page */
}

/* The rows of a page as the letters of `rowText`, drawn one after the other. */
static int samePixels(const BacklogEntry* e, int row, const char* rowText) {
    static uint16_t image[13 * 83];
    const char* s = rowText;
    memset(image, 0, sizeof image);
    for (int x = 0; *s != '\0'; s++) {
        int i = 0, first, last;
        while (signs[i] != *s) i++;
        gtClearColumns(image, 83, 0, x * 4, x * 4 + 11); /* a blank too */
        if (gtGlyphInk(items[i].rows, &first, &last)) {
            gtDrawGlyph(image, 83, 0, x * 4 + first, items[i].rows, first, last, NULL);
        }
        x += items[i].width;
    }
    for (int y = 0; y < BACKLOG_LINE; y++) {
        for (int x = 0; x < 83 * 4; x++) {
            int want = image[y * 83 + x / 4] >> ((x & 3) * 4) & 3;
            int got = x < e->stride ? e->pixels[(row * BACKLOG_LINE + y) * e->stride + x] : 0;
            if (got != want || (got != 0 && x >= e->width)) {
                fprintf(stderr, "row %d, pixel %d,%d: %d, not %d (width %d)\n", row, x, y, got, want, e->width);
                return 0;
            }
        }
    }
    return 1;
}

static void pixels(void) {
    BacklogEntry e;
    EXPECT(pagesAre("ab @g\n  h", 11, 3, "ab @g/  h"));
    EXPECT(gtPagesDraw(&made, 0, &e) && e.rows == 2 && samePixels(&e, 0, "ab @g") && samePixels(&e, 1, "  h"));
    EXPECT(e.width > 9 * 4 && e.width <= 11 * 4 + 4);
    /* two pages, up to the right border of a line of 80 units */
    char wide[2 * 40 + 1];
    for (int i = 0; i < 80; i++) wide[i] = (char)('a' + i % 23);
    wide[39] = '-'; /* two exactly full rows with a natural break */
    wide[80] = '\0';
    char first[41], second[41];
    memcpy(first, wide, 40);
    memcpy(second, wide + 40, 40);
    first[40] = second[40] = '\0';
    EXPECT(gtPagesMake(text(wide), 80, 1, &made) == 2);
    EXPECT(gtPagesDraw(&made, 1, &e) && e.rows == 1 && samePixels(&e, 0, second));
    EXPECT(gtPagesDraw(&made, 0, &e) && samePixels(&e, 0, first)); /* nothing left of the other */
    EXPECT(!gtPagesDraw(&made, 2, &e) && e.rows == 0 && !gtPagesDraw(&made, -1, &e));
}

static void firstPage(void) {
    EXPECT(pagesAre("a|b|c", 8, 3, "a|b|c")); /* as many waits in both */
    EXPECT(gtPagesFirst(&made, 0, 2) == 0 && gtPagesFirst(&made, 1, 2) == 1 && gtPagesFirst(&made, 2, 2) == 2);
    EXPECT(gtPagesFirst(&made, 9, 2) == 2 && gtPagesFirst(&made, -1, 2) == 0);
    EXPECT(pagesAre("a b c|d||e#", 4, 2, "a/b|c|d|e")); /* a paragraph of two pages, two waits in a row, a close */
    EXPECT(gtPagesFirst(&made, 0, 4) == 0 && gtPagesFirst(&made, 1, 4) == 2 && gtPagesFirst(&made, 2, 4) == 3 &&
           gtPagesFirst(&made, 3, 4) == 3 && gtPagesFirst(&made, 4, 4) == 3);
    EXPECT(gtPagesFirst(&made, 0, 1) == 0 && gtPagesFirst(&made, 1, 1) == 2); /* two parts there, four pages here */
    EXPECT(gtPagesFirst(&made, 1, 2) == 1 && gtPagesFirst(&made, 2, 2) == 2);
    EXPECT(gtPagesFirst(&made, 7, 7) == 3 && gtPagesFirst(&made, 0, 0) == 0);
    EXPECT(pagesAre("a", 8, 3, "a"));
    EXPECT(gtPagesFirst(&made, 3, 5) == 0);
}

static int near(double a, double b) { return a - b < 1e-9 && b - a < 1e-9; }

static void times(void) {
    static char s[400];
    EXPECT(pagesAre("ab c", 8, 3, "ab c"));
    EXPECT(made.pages[0].latin == 4 && made.pages[0].japanese == 0); /* the blank between two words too */
    EXPECT(near(gtPagesSeconds(&made, 0), 2)); /* at least two seconds */
    EXPECT(gtPagesAt(&made, 0, 1000) == 0); /* one page never turns */
    memset(s, 'a', 180);
    EXPECT(gtPagesMake(text(s), 80, 5, &made) == 1 && near(gtPagesSeconds(&made, 0), 1.2 + 10));
    memset(s, '@', 90);
    s[90] = '\0';
    EXPECT(gtPagesMake(text(s), 80, 4, &made) == 1 && near(gtPagesSeconds(&made, 0), 1.2 + 10));
    EXPECT(pagesAre("@a", 8, 3, "@a") && made.pages[0].latin == 1 && made.pages[0].japanese == 1);
    EXPECT(gtPagesSeconds(&made, 1) == 0 && gtPagesSeconds(&made, -1) == 0);

    EXPECT(pagesAre("a|b|c", 8, 3, "a|b|c")); /* three pages of two seconds each */
    EXPECT(gtPagesAt(&made, 0, 0) == 0 && gtPagesAt(&made, 0, 1.9) == 0 && gtPagesAt(&made, 0, 2.1) == 1 &&
           gtPagesAt(&made, 0, 4.1) == 2 && gtPagesAt(&made, 0, 6.1) == 0); /* and round again */
    EXPECT(gtPagesAt(&made, 2, 0) == 2 && gtPagesAt(&made, 2, 2.1) == 0 && gtPagesAt(&made, 2, 4.1) == 1 &&
           gtPagesAt(&made, 2, 600.1) == 2);
    EXPECT(gtPagesAt(&made, 7, 0) == 0 && gtPagesAt(&made, 1, -3) == 1);
}

int main(void) {
    latin();
    longWords();
    wordEdges();
    japanese();
    waits();
    places();
    pixels();
    firstPage();
    times();
    printf("gametext_pagestest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
