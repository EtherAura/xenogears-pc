/*
 * The game's text from another source (system/gametext.h) without the game:
 * fonts, codes, the glyphs a source brings, text between two fonts, tables,
 * fingerprints, pack text (tags) and packs on disk; given the retail images
 * (bin/, as tools/port_tests.py passes them), a pack of the US discs' text
 * written and read back must give every text's bytes exactly; with both
 * releases' images, which tables they number alike. A translation's images,
 * when given (never in bin/): Atelier's French battle words, Helsionium's
 * German status labels on the US and the JP menu tables. A pack's picture
 * PNGs (gametext_picture.c drawPng, the file included whole): a valid one
 * drawn, a damaged one refused before SDL's loader sees it.
 *
 *   gametexttest DIR [US-DISC1 [JP-DISC1 [ATELIER-DISC1|- [HELSIONIUM-DISC1]]]]
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pc_gametext.h"
#include "system/gametext.h"

/* What cd/verify.c and cd/swap.c reach for (the drive is not here). */
int cdChangeDisc(const char* p) { (void)p; return 0; }
int cdInsertDisc(const char* p) { (void)p; return 0; }
double hwNow(void) { return 0; }
void hwScheduleAt(double when, void (*callback)(void*), void* arg) { (void)when; (void)callback; (void)arg; }
void hwEventHandler(void (*fn)(void*)) { (void)fn; } /* (swap.c's HW_EVENT_HANDLER) */

/* What gametext_picture.c reaches for in gametext.c: the running release's
 * images (set by pictureExport), no source, no game heap. */
static GtImage* retailImages[2];
GtImage* gtRetailImage(int d) { return d == 1 || d == 2 ? retailImages[d - 1] : NULL; }
int gtCurrentDisc(void) { return 1; }
unsigned gtGeneration(void) { return 0; }
int gameTextPictures(int category) { (void)category; return 0; }
GtImage* gtCategoryImage(int category, int disc) { (void)category; (void)disc; return NULL; }
GtPack* gtCategoryPack(int category) { (void)category; return NULL; }
void* allocateHeap(int size, int flags) { (void)flags; return malloc((size_t)size); }

/* gametext_picture.c whole (drawPng is static), its calls of SDL's PNG
 * loaders counted: a refused PNG must never reach them. */
static int pngLoads;
#if SDL_VERSION_ATLEAST(3, 4, 0)
static SDL_Surface* countedLoadPNG_IO(SDL_IOStream* io, bool closeio) {
    pngLoads++;
    return SDL_LoadPNG_IO(io, closeio);
}
static SDL_Surface* countedLoadPNG(const char* path) {
    pngLoads++;
    return SDL_LoadPNG(path);
}
#define SDL_LoadPNG_IO countedLoadPNG_IO
#define SDL_LoadPNG countedLoadPNG
#endif
#include "system/gametext_picture.c"
#undef SDL_LoadPNG_IO
#undef SDL_LoadPNG

static int checks, failed;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++checks;                                                             \
        if (!(c)) {                                                           \
            ++failed;                                                         \
            fprintf(stderr, "gametexttest: %s:%d: %s\n", __FILE__, __LINE__, #c); \
        }                                                                     \
    } while (0)

/* A font: glyph i's 11 rows are pattern(i) (0: blank). */
static uint8_t* makeFont(int first, int lead, int narrow, int narrow2, int count, const int* pattern, int* size) {
    int two = lead - first;
    *size = 14 + 22 * count;
    uint8_t* f = calloc(1, (size_t)*size);
    uint16_t h[7] = {(uint16_t)count, 14, (uint16_t)lead, (uint16_t)(two * 22), (uint16_t)narrow, (uint16_t)narrow2,
                     (uint16_t)first};
    memcpy(f, h, sizeof(h));
    for (int i = 0; i < count; i++) {
        for (int r = 0; r < 11; r++) {
            uint16_t v = pattern[i] ? (uint16_t)(pattern[i] * 31 + r * 7) : 0;
            memcpy(f + 14 + i * 22 + r * 2, &v, 2);
        }
    }
    return f;
}

/* Whether the first `length` bytes of a text come out as exactly these n (0: refused); when not, how many did. */
static int transcodesTo(const GtFont* from, const int16_t* equiv, const GtFont* to, const uint8_t* src, int length,
                        const uint8_t* want, int n) {
    uint8_t out[16];
    int got = gtTranscode(src, length, from, equiv, GT_BANK_OTHER, to, out, sizeof(out));
    if (got == n && !memcmp(out, want, (size_t)n)) return 1;
    fprintf(stderr, "gametexttest: %d bytes from %02X %02X: got %d, not %d, or other bytes\n", length, src[0], src[1],
            got, n);
    return 0;
}

/* Each escape takes the bytes updateDialogTextImage steps over. Its operands here are codes of B's (11, A's 12): one
 * taken for an operand stays 11, one taken for a character becomes 12. A cut text has the byte it lacks right after
 * it: a read past the end would let it through. */
static void escapes(const GtFont* a, const GtFont* b, const int16_t* eq) {
    /* 0B takes two: the byte after it is the next character, or the text's end */
    const uint8_t next[] = {0x0F, 0x0B, 0x11, 0x00}, nextWant[] = {0x0F, 0x0B, 0x12, 0x00};
    CHECK(transcodesTo(b, eq, a, next, 4, nextWant, 4));
    const uint8_t ended[] = {0x0F, 0x0B, 0x00, 0x11, 0x00};
    CHECK(transcodesTo(b, eq, a, ended, 5, ended, 3));
    CHECK(transcodesTo(b, eq, a, next, 2, ended, 3)); /* at the text's end, which gets its end code */
    for (int k = 0; k < 16; k++) {
        if (k == 0x0B) continue;
        const int n = k == 0x03 ? 4 : k == 0x04 ? 2 : 3;
        const uint8_t src[] = {0x0F, (uint8_t)k, 0x11, 0x11, 0x11, 0x00};
        uint8_t want[] = {0x0F, (uint8_t)k, 0x12, 0x12, 0x12, 0x00};
        memcpy(want, src, (size_t)n);
        CHECK(transcodesTo(b, eq, a, src, 6, want, 6));
        CHECK(transcodesTo(b, eq, a, src, n - 1, want, 0));
    }
    CHECK(transcodesTo(b, eq, a, next, 1, next, 0)); /* a lone 0F */
    const uint8_t unknown[] = {0x0F, 0x10, 0x11, 0x00};
    CHECK(transcodesTo(b, eq, a, unknown, 4, unknown, 0));
    const uint8_t twoByte[] = {0x12, 0x01, 0x00}, twoByteWant[] = {0x14, 0x00, 0x00};
    CHECK(transcodesTo(b, eq, a, twoByte, 3, twoByteWant, 3));
    CHECK(transcodesTo(b, eq, a, twoByte, 1, twoByte, 0)); /* cut after its first byte */
}

static void fonts(void) {
    /* A ("the running font"): 4 one-byte glyphs (2 narrow), lead 0x14, 6 two-byte. */
    const int pa[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    /* B ("the source's"): 2 one-byte (1 narrow), lead 0x12; shares A's 2 (narrow? no: wide), 5, 9, and a blank. */
    const int pb[7] = {11, 3, 0, 5, 12, 9, 13};
    int sa, sb;
    uint8_t* da = makeFont(0x10, 0x14, 2, 0, 10, pa, &sa);
    uint8_t* db = makeFont(0x10, 0x12, 1, 1, 7, pb, &sb);
    GtFont a, b;
    CHECK(gtFontParse(da, sa, &a) && a.count == 10 && a.two == 4);
    CHECK(gtFontParse(db, sb, &b) && b.count == 7 && b.two == 2);
    uint8_t code[2];
    for (int i = 0; i < a.count; i++) {
        int n = gtFontEncode(&a, i, code), len;
        CHECK(n > 0 && gtFontDecode(&a, code, &len) == i && len == n);
    }
    uint8_t box[2] = {0xFF, 0xFF};
    int len;
    CHECK(gtFontDecode(&a, box, &len) == -1);
    CHECK(gtFontWide(&a, 1) == 0 && gtFontWide(&a, 2) == 1 && gtFontWide(&b, 2) == 0 && gtFontWide(&b, 3) == 1);
    { /* a further narrow run on the first page (Megera's Russian sets one from its code); the lead pages keep theirs */
        GtFont r = a;
        r.narrowFrom = 3;
        r.narrowTo = 10;
        CHECK(gtFontWide(&r, 1) == 0 && gtFontWide(&r, 2) == 1 && gtFontWide(&r, 3) == 0 && gtFontWide(&r, 4) == 1);
    }

    /* B's glyphs in A: 1 (pattern 3, wide) = A 2 (wide); 3 (5) = A 4; 5 (9) = A 8; the blank (a narrow
     * space) has no blank of its width in A. */
    int16_t* eq = gtFontEquivalents(&b, &a);
    CHECK(eq != NULL && eq[1] == 2 && eq[3] == 4 && eq[5] == 8 && eq[0] == -1 && eq[2] == -1 && eq[4] == -1);

    /* A text of B's codes: controls copied, glyphs mapped or brought along. */
    gtBankSetFont(GT_BANK_OTHER, &b);
    const uint8_t src[] = {0x0F, 0x05, 0x00, 0x01, 0x11, 0x12, 0x01, 0x02, 0x01, 0x10, 0x0F, 0x03, 0x16, 0x07,
                           0xFF, 0xFF, 0x12, 0x03, 0x03, 0x00, 0xEE};
    uint8_t out[64];
    int n = gtTranscode(src, (int)sizeof(src), &b, eq, GT_BANK_OTHER, &a, out, sizeof(out));
    const uint8_t want[] = {0x0F, 0x05, 0x00, 0x01, 0x12, 0x14, 0x00, 0x02, 0x01, 0xFF, 0xC0, 0x10, 0x0F, 0x03,
                            0x16, 0x07, 0xFF, 0xFF, 0x14, 0x04, 0x03, 0x00};
    CHECK(n == (int)sizeof(want) && !memcmp(out, want, sizeof(want)));
    /* the brought glyph: B's glyph 0, narrow */
    u16 width = 0;
    const u16* g = pcGameTextGlyph(out + 9, &width);
    CHECK(g != NULL && !memcmp(g, b.bits, 22) && width == 2);
    uint8_t notBank[3] = {0xFF, 0x85, 0x20};
    CHECK(pcGameTextGlyph(notBank, &width) == NULL);
    CHECK(pcGameTextGlyph(box, &width) == NULL);
    /* what the printer would not take */
    const uint8_t bad1[] = {0x05, 0x00};
    const uint8_t bad2[] = {0x0F, 0x10, 0x00, 0x00};
    CHECK(gtTranscode(bad1, 2, &b, eq, GT_BANK_OTHER, &a, out, sizeof(out)) == 0);
    CHECK(gtTranscode(bad2, 4, &b, eq, GT_BANK_OTHER, &a, out, sizeof(out)) == 0);
    escapes(&a, &b, eq);

    /* Pack text: tags and characters (A's characters: 'x' 'y' at 0, 1; B brings 'z'). */
    uint16_t ua[10] = {'x', 'y', 0x3042, 0, 0x4E00, 0, 0, 0, 0, 0};
    uint16_t ub[7] = {'z', 0, 0, 0, 0, 0, 0};
    GtEncode enc = {&a, ua, 10, &b, ub, 7, GT_BANK_OTHER, 1};
    n = gtPackEncode("<name 0>\nxあ<wait>\ny<delay 20><str 22 7><ref><close>z<g:9><box><lt>", &enc, out, sizeof(out));
    const uint8_t want2[] = {0x0F, 0x05, 0x00, 0x01, 0x10, 0x12, 0x02, 0x01, 0x11, 0x0F, 0x00, 0x14, 0x0F,
                             0x03, 0x16, 0x07, 0x0F, 0x04, 0x03, 0xFF, 0xC0, 0x10, 0x14, 0x05, 0xFF, 0xFF};
    CHECK(n == 0); /* <lt>: A has no '<' */
    n = gtPackEncode("<name 0>\nxあ<wait>\ny<delay 20><str 22 7><ref><close>z<g:9><box>", &enc, out, sizeof(out));
    CHECK(n == (int)sizeof(want2) + 1 && !memcmp(out, want2, sizeof(want2)) && out[n - 1] == 0);
    CHECK(gtPackEncode("<nonsense 3>", &enc, out, sizeof(out)) == 0);
    CHECK(gtPackEncode("w", &enc, out, sizeof(out)) == 0); /* no font has it */
    free(eq);
    free(da);
    free(db);
    gtBankSetFont(GT_BANK_OTHER, NULL);
}

/* Encoded text may still be queued when the source bank changes or closes. */
static void fontSnapshots(void) {
    const int pa[6] = {31, 32, 33, 34, 35, 36};
    const int pb[6] = {41, 42, 43, 44, 45, 46};
    int sa, sb;
    uint8_t* da = makeFont(0x10, 0x12, 1, 0, 6, pa, &sa);
    uint8_t* db = makeFont(0x10, 0x12, 0, 0, 6, pb, &sb);
    GtFont a, b;
    CHECK(gtFontParse(da, sa, &a) && gtFontParse(db, sb, &b));
    int16_t missing[6] = {-1, -1, -1, -1, -1, -1};
    uint8_t src[] = {0x10, 0}, old[16], next[16], again[16];
    uint16_t oldPixels[11], newPixels[11], width = 0;
    memcpy(oldPixels, a.bits, sizeof(oldPixels));
    memcpy(newPixels, b.bits, sizeof(newPixels));
    int slot = GT_BANK_PACK + GT_DIALOGUE;
    gtBankSetFont(slot, &a);
    int n = gtTranscode(src, sizeof(src), &a, missing, slot, &a, old, sizeof(old));
    CHECK(n == 4);
    gtBankSetFont(slot, &b);
    CHECK(gtTranscode(src, sizeof(src), &b, missing, slot, &b, next, sizeof(next)) == n);
    CHECK(memcmp(old, next, (size_t)n) != 0);
    const u16* glyph = pcGameTextGlyph(old, &width);
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, oldPixels, sizeof(oldPixels)));
    glyph = pcGameTextGlyph(next, &width);
    CHECK(glyph != NULL && width == 3 && !memcmp(glyph, newPixels, sizeof(newPixels)));
    const uint16_t map[6] = {'x', 0, 0, 0, 0, 0};
    GtEncode enc = {&a, NULL, 0, &a, map, 6, slot, 0, 1, missing};
    CHECK(gtPackEncode("x", &enc, again, sizeof(again)) == n && !memcmp(old, again, (size_t)n));
    enc.bankFont = &b;
    CHECK(gtPackEncode("x", &enc, again, sizeof(again)) == n && !memcmp(next, again, (size_t)n));
    glyph = pcGameTextGlyph(old, &width);
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, oldPixels, sizeof(oldPixels)));
    GtFont wide = a;
    wide.narrow = 0; /* identical pixels with a different advance are distinct */
    CHECK(gtBankEncodeGlyph(slot, &wide, 0, again) == 3 && memcmp(old, again, 3));
    glyph = pcGameTextGlyph(again, &width);
    CHECK(glyph != NULL && width == 3 && !memcmp(glyph, oldPixels, sizeof(oldPixels)));
    CHECK(gtBankEncodeGlyph(GT_BANK_IMAGE, &a, 0, again) == 3 && !memcmp(old, again, 3));
    gtBankSetFont(GT_BANK_IMAGE, NULL);
    gtBankSetFont(slot, &a);
    CHECK(gtTranscode(src, sizeof(src), &a, missing, slot, &a, again, sizeof(again)) == n &&
          !memcmp(old, again, (size_t)n));
    gtBankSetFont(slot, NULL);
    free(da); free(db);
    glyph = pcGameTextGlyph(old, &width);
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, oldPixels, sizeof(oldPixels)));
    glyph = pcGameTextGlyph(next, &width);
    CHECK(glyph != NULL && width == 3 && !memcmp(glyph, newPixels, sizeof(newPixels)));
}

/* A running font whose lead is FF: its two-byte glyphs would be on page FF and have no code. A space whose match is
 * one of those is brought along, never dropped. */
static void blankWithoutCode(void) {
    enum { COUNT = 241, PAGE_FF = 239, SAME = 4, SPACE = 2 };
    static const uint16_t blank[11];
    const int pf[3] = {0, SAME + 1, 300}; /* a narrow space, a wide glyph `to` has as SAME, one it does not have */
    int pt[COUNT];
    for (int i = 0; i < COUNT; i++) pt[i] = i + 1;
    pt[PAGE_FF] = 0; /* its one space, narrow */
    int sf, st, sp;
    uint8_t* df = makeFont(0x10, 0x12, 1, 0, 3, pf, &sf);
    uint8_t* dt = makeFont(0x10, 0xFF, 0, 1, COUNT, pt, &st);
    pt[SPACE] = 0; /* and a font with a narrow space on its first page too */
    uint8_t* dp = makeFont(0x10, 0xFF, SPACE + 1, 1, COUNT, pt, &sp);
    GtFont from, to, paged;
    CHECK(gtFontParse(df, sf, &from) && gtFontParse(dt, st, &to) && gtFontParse(dp, sp, &paged));
    uint8_t code[2];
    CHECK(gtFontEncode(&to, PAGE_FF, code) == 0 && !gtFontWide(&to, PAGE_FF) && !gtFontWide(&from, 0));

    /* the space has no equivalent, the glyph both fonts have keeps its own */
    int16_t* eq = gtFontEquivalents(&from, &to);
    CHECK(eq != NULL && eq[0] == -1);
    CHECK(eq != NULL && eq[1] == SAME);

    /* glyph, space, glyph: with that table, then with one that names the space without a code */
    const int16_t named[3] = {PAGE_FF, SAME, -1};
    const uint8_t src[] = {0x11, 0x10, 0x11, 0};
    gtBankSetFont(GT_BANK_OTHER, &from);
    uint8_t out[16] = {0}, again[16] = {0};
    u16 width = 0;
    int n = gtTranscode(src, (int)sizeof(src), &from, eq, GT_BANK_OTHER, &to, out, sizeof(out));
    CHECK(n == 6 && out[0] == 0x10 + SAME && out[4] == 0x10 + SAME && out[5] == 0);
    const u16* glyph = n == 6 ? pcGameTextGlyph(out + 1, &width) : NULL;
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, blank, sizeof(blank)));
    n = gtTranscode(src, (int)sizeof(src), &from, named, GT_BANK_OTHER, &to, again, sizeof(again));
    CHECK(n == 6 && again[0] == 0x10 + SAME && again[4] == 0x10 + SAME && again[5] == 0);
    width = 0;
    glyph = n == 6 ? pcGameTextGlyph(again + 1, &width) : NULL;
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, blank, sizeof(blank)));
    free(eq);

    /* a space on the first page is that page's one-byte code */
    eq = gtFontEquivalents(&from, &paged);
    CHECK(eq != NULL && eq[0] == SPACE && eq[1] == SAME);
    const uint8_t want[] = {0x10 + SAME, 0x10 + SPACE, 0x10 + SAME, 0};
    n = gtTranscode(src, (int)sizeof(src), &from, eq, GT_BANK_OTHER, &paged, out, sizeof(out));
    CHECK(n == (int)sizeof(want) && !memcmp(out, want, sizeof(want)));
    free(eq);
    gtBankSetFont(GT_BANK_OTHER, NULL);
    free(df);
    free(dt);
    free(dp);
}

static void snapshotCapacity(void) {
    const int patterns[6] = {0, 0, 0, 0, 0, 0};
    int size;
    uint8_t* data = makeFont(0x10, 0x12, 1, 0, 6, patterns, &size);
    GtFont font;
    CHECK(gtFontParse(data, size, &font));
    uint16_t rows[11] = {0}, firstRows[11];
    uint8_t first[16], code[16];
    int i;
    for (i = 0; i < 16000; i++) {
        rows[0] = (uint16_t)i; rows[1] = (uint16_t)~i; rows[2] = 0x5AC0;
        memcpy(data + 14, rows, 22);
        if (!gtBankEncodeGlyph(GT_BANK_IMAGE, &font, 0, code)) break;
        if (!i) { memcpy(first, code, 3); memcpy(firstRows, rows, 22); }
    }
    CHECK(i > 10000 && i < 16000);
    const uint16_t map[6] = {'x', 0, 0, 0, 0, 0};
    GtEncode enc = {&font, NULL, 0, &font, map, 6, GT_BANK_IMAGE, 0, 1, NULL};
    CHECK(gtPackEncode("x", &enc, code, sizeof(code)) == 0);
    uint8_t src[2] = {0x10, 0};
    int16_t missing[6] = {-1, -1, -1, -1, -1, -1};
    CHECK(gtTranscode(src, sizeof(src), &font, missing, GT_BANK_IMAGE, &font, code, sizeof(code)) == 0);
    uint16_t width = 0;
    const u16* glyph = pcGameTextGlyph(first, &width);
    CHECK(glyph != NULL && width == 2 && !memcmp(glyph, firstRows, 22));
    memcpy(data + 14, firstRows, 22);
    CHECK(gtBankEncodeGlyph(GT_BANK_IMAGE, &font, 0, code) == 3 && !memcmp(code, first, 3));
    gtBankSetFont(GT_BANK_IMAGE, NULL);
    free(data);
}

/* 737's Chinese font (gtFontUnpackJ2c): 13-byte glyphs unpacked to the stock 22, and a glyph past 2048 in the
 * bank (the font has 2991). */
static void j2cFont(void) {
    const int first = 0x10, lead = 0x12, count = 2100;
    int size = 14 + 13 * count;
    uint8_t* packed = calloc(1, (size_t)size);
    uint16_t h[7] = {(uint16_t)count, 14, (uint16_t)lead, (uint16_t)((lead - first) * 13), 0, 0x44, (uint16_t)first};
    memcpy(packed, h, sizeof(h));
    for (int g = 0; g < count; g++)
        for (int k = 0; k < 13; k++) packed[14 + 13 * g + k] = (uint8_t)(g * 7 + k * 29 + 1);
    int n;
    uint8_t* font = gtFontUnpackJ2c(packed, size, &n);
    GtFont f;
    CHECK(font != NULL && n == 14 + 22 * count && gtFontParse(font, n, &f) && f.two == 2 && f.count == count);
    if (font != NULL) {
        /* rows 0-3 from bytes 1-4 under byte 0's bits, 4-7 from 6-9 under 5's, 8-9 from 11-12 under 10's */
        static const int at[10] = {1, 2, 3, 4, 6, 7, 8, 9, 11, 12}, hi[10] = {0, 0, 0, 0, 5, 5, 5, 5, 10, 10};
        for (int g = 0; g < count; g += 999) {
            const uint8_t* src = packed + 14 + 13 * g;
            const uint8_t* row = font + 14 + 22 * g;
            for (int r = 0; r < 10; r++)
                CHECK(row[2 * r] == src[at[r]] && row[2 * r + 1] == (uint8_t)(((src[hi[r]] >> (2 * (r % 4))) & 3) << 6));
            CHECK(row[20] == 0 && row[21] == 0);
        }
        uint8_t code[3];
        CHECK(gtBankEncodeGlyph(GT_BANK_IMAGE, &f, count - 1, code) == 3);
        uint16_t width = 0;
        const u16* glyph = pcGameTextGlyph(code, &width);
        CHECK(glyph != NULL && !memcmp(glyph, font + 14 + 22 * (count - 1), 22));
        gtBankSetFont(GT_BANK_IMAGE, NULL);
    }
    packed[6] = 0; /* not this format's header */
    CHECK(gtFontUnpackJ2c(packed, size, &n) == NULL && n == 0);
    free(font);
    free(packed);
}

static void tables(void) {
    /* count-1 = 3; offsets 12, 12 (an empty entry), 14, 17; texts */
    const uint8_t t[] = {3, 0, 0, 0, 12, 0, 12, 0, 14, 0, 17, 0, 0x20, 0, 0x21, 0x22, 0, 0x0F, 0x05, 0, 0};
    GtTable tab;
    CHECK(gtTableParse(t, (int)sizeof(t), &tab) && tab.count == 4);
    int len;
    const uint8_t* e = gtTableEntry(&tab, 2, &len);
    CHECK(e == t + 14 && len == (int)sizeof(t) - 14);
    CHECK(gtFingerprint(t, (int)sizeof(t)) == gtFingerprint(t, -1));
    const uint8_t back[] = {1, 0, 0, 0, 10, 0, 8, 0, 0, 0, 0x20, 0};
    CHECK(!gtTableParse(back, (int)sizeof(back), &tab)); /* an offset going back */
    CHECK(!gtImageTableParse(NULL, back, (int)sizeof(back), &tab));
    /* 737's Chinese images: any order, the lowest offset ending the offsets */
    CHECK(gtTableParseAnyOrder(back, (int)sizeof(back), &tab) && tab.count == 2);
    CHECK(gtTableEntry(&tab, 0, &len) == back + 10 && gtTableEntry(&tab, 1, &len) == back + 8);
    CHECK(gtTableParseAnyOrder(t, (int)sizeof(t), &tab) && tab.count == 4);
    const uint8_t outside[] = {1, 0, 0, 0, 10, 0, 4, 0, 0, 0, 0x20, 0};
    CHECK(!gtTableParseAnyOrder(outside, (int)sizeof(outside), &tab)); /* into the offsets */
    /* a field's table: 3 offsets (going back), then window sizes (8, 0 would read as offset 8), then texts */
    const uint8_t field[] = {2, 0, 0, 0, 18, 0, 16, 0, 20, 0, 8, 0, 20, 3, 20, 3, 0x20, 0, 0x21, 0, 0x22, 0};
    CHECK(gtTableParseAnyOrder(field, (int)sizeof(field), &tab) && tab.count == 3);
    CHECK(gtTableEntry(&tab, 1, &len) == field + 16 && gtTableEntry(&tab, 2, &len) == field + 20);
    /* a source's table fits a running one of as many entries; an empty or unread one never */
    CHECK(gtTableParse(t, (int)sizeof(t), &tab) && gtTableFits(4, &tab));
    CHECK(!gtTableFits(3, &tab) && !gtTableFits(5, &tab) && !gtTableFits(4, NULL));
    tab.count = 0;
    CHECK(!gtTableFits(0, &tab));
}

/* The two releases' text tables, disc 1: each key's entries in US and JP. */
typedef struct {
    GtKey key[512];
    int entries[512], count;
} ReleaseTables;

static void keepEntries(void* user, const GtKey* key, const uint8_t* table, int size) {
    ReleaseTables* r = user;
    GtTable t;
    if (r->count < 512 && gtTableParse(table, size, &t)) {
        r->key[r->count] = *key;
        r->entries[r->count++] = t.count;
    }
}

/* What the per-table check relies on (gtTableFits): on the retail images,
 * every text table of the US release has as many entries as the JP one but
 * battle set 152 (US 61, JP 64), which a source of the other release leaves
 * to the disc. */
static void releaseTables(const char* usPath, const char* jpPath) {
    char why[512];
    GtImage* us = gtImageOpen(usPath, why, sizeof(why));
    GtImage* jp = gtImageOpen(jpPath, why, sizeof(why));
    if (us == NULL || jp == NULL || strcmp(gtImageRegion(us), "US") || strcmp(gtImageRegion(jp), "JP")) {
        printf("gametexttest: no US and JP disc 1 images: the release tables are skipped\n");
        gtImageClose(us);
        gtImageClose(jp);
        return;
    }
    static ReleaseTables a, b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    gtImageTables(us, keepEntries, &a);
    gtImageTables(jp, keepEntries, &b);
    CHECK(a.count > 100 && a.count == b.count);
    int matched = 0, misfits = 0, set152 = 0;
    for (int i = 0; i < a.count; i++) {
        for (int j = 0; j < b.count; j++) {
            if (memcmp(&a.key[i], &b.key[j], sizeof(GtKey))) continue;
            matched++;
            GtTable source = {NULL, 0, a.entries[i]};
            if (!gtTableFits(b.entries[j], &source)) {
                misfits++;
                set152 += a.key[i].kind == GT_KIND_BATTLE_SET && a.key[i].file == 152 && a.entries[i] == 61 &&
                          b.entries[j] == 64;
            }
        }
    }
    CHECK(matched == a.count && misfits == 1 && set152 == 1);
    printf("gametexttest: %d tables in both releases, %d numbered otherwise (battle set 152: %d)\n", matched, misfits,
           set152);
    gtImageClose(us);
    gtImageClose(jp);
}

static void findTestPack(void* found, const char* id, const char* name) {
    if (!strcmp(id, "test") && !strcmp(name, "Test pack")) *(int*)found = 1;
}

static void packs(const char* dir) {
    char pdir[4096], path[4096];
    snprintf(pdir, sizeof(pdir), "%s/packs", dir);
    SDL_CreateDirectory(pdir);
    snprintf(path, sizeof(path), "%s/test", pdir);
    SDL_CreateDirectory(path);
    SDL_setenv_unsafe("XG_PACK_DIR", pdir, 1);
    snprintf(path, sizeof(path), "%s/test/pack.ini", pdir);
    FILE* f = fopen(path, "wb");
    fputs("name=Test pack\nlanguage=it\nrelease=US\nfont=us\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/test/field.txt", pdir);
    f = fopen(path, "wb");
    fputs("@@ field/1/14/1 w=30 h=3\nRiga uno\r\n<at>@ due<wait>\n@@ field/1/14/0 w=20 h=2\nZero\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/test/movies.txt", pdir);
    f = fopen(path, "wb");
    fputs("@@ movie/US/1/2/00010\nFirst cue\n@@ movie/US/1/2/00020\n"
          "@@ movie/JP/2/6/00030\nOther reel\n", f);
    fclose(f);
    char why[300];
    GtPack* p = gtPackLoad("test", why, sizeof(why));
    CHECK(p != NULL && !strcmp(gtPackName(p), "Test pack") && !strcmp(gtPackRegion(p), "US"));
    CHECK(gtPackHasMovies(p, 0) && gtPackHasMovies(p, 1));
    CHECK(gtPackMovieCaption(p, 0, 1, 2, 9) == NULL);
    CHECK(!strcmp(gtPackMovieCaption(p, 0, 1, 2, 10), "First cue"));
    CHECK(!strcmp(gtPackMovieCaption(p, 0, 1, 2, 19), "First cue"));
    CHECK(gtPackMovieCaption(p, 0, 1, 2, 20) == NULL);
    CHECK(gtPackMovieCaption(p, 1, 1, 2, 19) == NULL);
    CHECK(!strcmp(gtPackMovieCaption(p, 1, 2, 6, 30), "Other reel"));
    int w = 0, h = 0;
    const char* text = gtPackFind(p, "field/1/14/1", &w, &h);
    CHECK(text && !strcmp(text, "Riga uno\n<at>@ due<wait>") && w == 30 && h == 3);
    CHECK(gtPackFind(p, "field/1/14/0", NULL, NULL) && !strcmp(gtPackFind(p, "field/1/14/0", NULL, NULL), "Zero"));
    CHECK(gtPackFind(p, "field/1/14/2", NULL, NULL) == NULL);
    int found = 0;
    gtVisitPacks(findTestPack, &found);
    CHECK(found);
    char ids[1][64], names[1][128];
    CHECK(gtPackList(ids, names, 0) == 0);
    CHECK(gtPackList(ids, names, 1) == 1);
    CHECK(gtPackLoad("../etc", why, sizeof(why)) == NULL);
    GtLayout layout;
    gtPackLayout(p, &layout); /* no opt-in: the game's look */
    CHECK(!layout.proportional && layout.windows == GT_WINDOWS_NATIVE && layout.spacing == 2 && layout.space == 4);
    gtLayoutParse("print=proportional\nwindows=grow\nspacing=9\nspace=3\n", &layout);
    CHECK(layout.proportional && layout.windows == GT_WINDOWS_GROW && layout.spacing == 3 && layout.space == 3);
    gtLayoutParse("print=native\r\nwindows=pack\r\n", &layout);
    CHECK(!layout.proportional && layout.windows == GT_WINDOWS_PACK);

    /* An exported image pack's option lines as they are written: the commented ones do not count. */
#define OPT_INS "# Opt-ins (without them the text prints as the game does; remove a # to use one):\n"
    gtLayoutParse("windows=source\n" OPT_INS
                  "#print=proportional\n#spacing=2\n#space=4\n#windows=pack\n#windows=grow\n", &layout);
    CHECK(!layout.proportional && layout.windows == GT_WINDOWS_SOURCE && layout.spacing == 2 && layout.space == 4);
    /* One of them with its # removed wins over the line above it. */
    gtLayoutParse("windows=source\n" OPT_INS
                  "#print=proportional\n#spacing=2\n#space=4\nwindows=pack\n#windows=grow\n", &layout);
    CHECK(layout.windows == GT_WINDOWS_PACK);
    gtLayoutParse("windows=source\n" OPT_INS
                  "#print=proportional\n#spacing=2\n#space=4\n#windows=pack\nwindows=grow\n", &layout);
    CHECK(layout.windows == GT_WINDOWS_GROW);
    /* The French images' form. */
    gtLayoutParse("print=proportional\nwindows=grow\n" OPT_INS
                  "#print=proportional\n#spacing=2\n#space=4\nwindows=pack\n#windows=grow\n", &layout);
    CHECK(layout.proportional && layout.windows == GT_WINDOWS_PACK);
#undef OPT_INS
    gtLayoutParse("windows=grow\nwindows=pack\n", &layout);
    CHECK(layout.windows == GT_WINDOWS_PACK);
    gtLayoutParse("windows=pack\n#windows=grow\n", &layout);
    CHECK(layout.windows == GT_WINDOWS_PACK);
}

/* Whether a text encodes as exactly these n codes. */
static int encodesAs(const GtEncode* enc, const char* text, const uint8_t* want, int n) {
    uint8_t out[16];
    return n > 0 && gtPackEncode(text, enc, out, sizeof(out)) == n && !memcmp(out, want, (size_t)n);
}

/* A text image's font in a pack (font=pack): characters by the base font's
 * pictures, font.map, and text through the pack's own glyphs. */
static void ownFont(const char* dir) {
    const int pa[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    int sa;
    uint8_t* da = makeFont(0x10, 0x14, 2, 0, 10, pa, &sa);
    uint8_t* dp = malloc((size_t)sa);
    memcpy(dp, da, (size_t)sa);
    dp[14 + 1 * 22 + 4] ^= 0x01;                       /* glyph 1 redrawn a little */
    memset(dp + 14 + 3 * 22, 0xFF, 22);                 /* glyph 3 a new picture */
    GtFont a, p;
    CHECK(gtFontParse(da, sa, &a) && gtFontParse(dp, sa, &p));
    uint16_t ua[10] = {'a', 'b', 'c', 'd', 'e', 0, 0, 0, 0, 0};
    uint16_t* uni = gtDerivedUnicode(&p, &a, ua, 10);
    CHECK(uni != NULL && uni[0] == 'a' && uni[1] == 'b' && uni[2] == 'c' && uni[3] == 0 && uni[4] == 'e');
    free(uni);

    char pdir[4096], path[4096];
    snprintf(pdir, sizeof(pdir), "%s/packs/own", dir);
    SDL_CreateDirectory(pdir);
    snprintf(path, sizeof(path), "%s/pack.ini", pdir);
    FILE* f = fopen(path, "wb");
    fputs("name=Own font\nrelease=US\nfont=pack\n", f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/font.bin", pdir);
    f = fopen(path, "wb");
    fwrite(dp, 1, (size_t)sa, f);
    fclose(f);
    snprintf(path, sizeof(path), "%s/font.map", pdir);
    f = fopen(path, "wb");
    fputs("# glyphs\n0 a\n1 b\n2 U+0063\r\n3 \xC3\xA9\n# 4\n", f);
    fclose(f);
    char why[300];
    GtPack* pack = gtPackLoad("own", why, sizeof(why));
    const uint16_t* map = NULL;
    const GtFont* own = pack ? gtPackOwnFont(pack, &map) : NULL;
    CHECK(own != NULL && own->count == 10 && map[0] == 'a' && map[2] == 'c' && map[3] == 0xE9 && map[4] == 0);
    int w = 23, h = 4;
    CHECK(gtPackFind(pack, "field/1/14/0", &w, &h) == NULL && w == 23 && h == 4);
    if (own != NULL) {
        int16_t* eq = gtFontEquivalents(own, &a);
        GtEncode enc = {&a, ua, 10, own, map, own->count, GT_BANK_PACK, 0, 1, eq};
        uint8_t out[64];
        int n = gtPackEncode("ab\xC3\xA9<g:4>", &enc, out, sizeof(out));
        /* a: the same picture as the running font's; b and the new glyph from the pack's font; glyph 4 the running's */
        CHECK(n == 10 && out[0] == 0x10 && out[7] == 0x14 && out[8] == 0 && out[9] == 0);
        u16 width = 0;
        const u16* glyph = pcGameTextGlyph(out + 1, &width);
        CHECK(glyph != NULL && !memcmp(glyph, own->bits + 22, 22) && width == 2);
        glyph = pcGameTextGlyph(out + 4, &width);
        CHECK(glyph != NULL && !memcmp(glyph, own->bits + 3 * 22, 22) && width == 3);
        free(eq);
    }

    /* The next pack's map may lie where a freed one did: other contents or
     * another count at the same address are another map. */
    {
        const int without[3] = {9, 0, -1}; /* counts that leave the last glyph out */
        uint8_t g0[16], g1[16], g9[16], out[16];
        uint16_t bankMap[10] = {'a', 0, 0, 0, 0, 0, 0, 0, 0, 'z'};
        GtEncode enc = {&a, ua, 10, &p, bankMap, 10, GT_BANK_OTHER, 0, 1, NULL};
        int n0 = gtPackEncode("<g:0>", &enc, g0, sizeof(g0));
        int n1 = gtPackEncode("<g:1>", &enc, g1, sizeof(g1));
        int n9 = gtPackEncode("<g:9>", &enc, g9, sizeof(g9));
        CHECK(n0 == 4 && n1 == 4 && n9 == 4 && memcmp(g0, g1, 4) != 0);
        CHECK(encodesAs(&enc, "a", g0, n0));
        bankMap[0] = 0;
        bankMap[1] = 'a';
        CHECK(encodesAs(&enc, "a", g1, n1));
        bankMap[0] = 'a';
        bankMap[1] = 0;
        CHECK(encodesAs(&enc, "a", g0, n0));
        CHECK(encodesAs(&enc, "z", g9, n9)); /* only the bank font has it, at its last glyph */
        for (int i = 0; i < 3; i++) {
            enc.bankUniCount = without[i];
            CHECK(gtPackEncode("z", &enc, out, sizeof(out)) == 0);
        }
        enc.bankUniCount = 10;
        CHECK(encodesAs(&enc, "z", g9, n9));
        enc.bankUni = NULL;
        CHECK(gtPackEncode("z", &enc, out, sizeof(out)) == 0);
        enc.bankUni = bankMap;
        CHECK(encodesAs(&enc, "z", g9, n9));
        gtBankSetFont(GT_BANK_OTHER, NULL);

        /* the running font's map */
        uint16_t toMap[10] = {'a', 0, 0, 0, 0, 0, 0, 0, 0, 'z'};
        enc = (GtEncode){&a, toMap, 10, NULL, NULL, 0, 0, 1, 0, NULL};
        n0 = gtPackEncode("<g:0>", &enc, g0, sizeof(g0));
        n1 = gtPackEncode("<g:1>", &enc, g1, sizeof(g1));
        n9 = gtPackEncode("<g:9>", &enc, g9, sizeof(g9));
        CHECK(n0 == 2 && n1 == 2 && n9 == 3 && memcmp(g0, g1, 2) != 0);
        CHECK(encodesAs(&enc, "a", g0, n0));
        toMap[0] = 0;
        toMap[1] = 'a';
        CHECK(encodesAs(&enc, "a", g1, n1));
        toMap[0] = 'a';
        toMap[1] = 0;
        CHECK(encodesAs(&enc, "a", g0, n0));
        CHECK(encodesAs(&enc, "z", g9, n9));
        for (int i = 0; i < 3; i++) {
            enc.toUniCount = without[i];
            CHECK(gtPackEncode("z", &enc, out, sizeof(out)) == 0);
        }
        enc.toUniCount = 10;
        CHECK(encodesAs(&enc, "z", g9, n9));
        enc.toUni = NULL;
        CHECK(gtPackEncode("z", &enc, out, sizeof(out)) == 0);
        enc.toUni = toMap;
        CHECK(encodesAs(&enc, "z", g9, n9));
    }
    free(da);
    free(dp);
}

#define MARK "\xEF\xBB\xBF" /* the text after it is a literal of its own: a hex digit would join the last escape */

static void findMarkedPack(void* found, const char* id, const char* name) {
    if (!strcmp(id, "marked") && !strcmp(name, "Marked pack")) *(int*)found = 1;
}

static void packFile(const char* dir, const char* name, const void* data, size_t size) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL && fwrite(data, 1, size, f) == size);
    if (f != NULL) fclose(f);
}

/* A pack whose text files begin with the UTF-8 byte order mark some editors
 * write: their first lines count. Its font.bin begins with the same bytes and
 * is read as it is. */
static void markedPack(const char* dir) {
    static const char ini[] = MARK "name=Marked pack\nrelease=US\nfont=pack\n";
    static const char field[] = MARK "@@ field/1/14/1 w=30 h=3\nRiga uno\n@@ field/1/14/0 w=20 h=2\nZero";
    static const char movies[] = MARK "@@ movie/US/1/2/00010\nFirst cue\n@@ movie/US/1/2/00020\n";
    static const char map[] = MARK "0 \xC3\xA9\n1 b\n";
    static const char twice[] = MARK MARK "@@ battle/common/1/0/0\nLost\n@@ battle/common/1/0/1\nKept\n";
    static const char part[] = "\xEF\xBB" "@@ menu/1/0/0/0\nLost\n@@ menu/1/0/0/1\nKept\n";
    char pdir[4096];
    snprintf(pdir, sizeof(pdir), "%s/packs/marked", dir);
    SDL_CreateDirectory(pdir);
    packFile(pdir, "pack.ini", ini, sizeof(ini) - 1);
    packFile(pdir, "field.txt", field, sizeof(field) - 1);
    packFile(pdir, "movies.txt", movies, sizeof(movies) - 1);
    packFile(pdir, "font.map", map, sizeof(map) - 1);
    packFile(pdir, "battle.txt", twice, sizeof(twice) - 1);
    packFile(pdir, "menu.txt", part, sizeof(part) - 1);
    packFile(pdir, "kernel.txt", "", 0); /* (world.txt: none) */

    /* The font's first word is not read, the second is the glyphs' offset: 0xBBEF and 0x00BF. */
    const int pattern[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, at = 0xBF;
    int made;
    uint8_t* plain = makeFont(0x10, 0x14, 2, 0, 10, pattern, &made);
    int glyphs = made - 14, size = at + glyphs;
    uint8_t* bin = calloc(1, (size_t)size);
    memcpy(bin, plain, 14);
    memcpy(bin, MARK, 4); /* its closing 0 too: the offset's high byte */
    memcpy(bin + at, plain + 14, (size_t)glyphs);
    packFile(pdir, "font.bin", bin, (size_t)size);

    char why[300];
    GtPack* p = gtPackLoad("marked", why, sizeof(why));
    CHECK(p != NULL && !strcmp(gtPackName(p), "Marked pack"));
    int found = 0;
    gtVisitPacks(findMarkedPack, &found);
    CHECK(found);
    int w = 0, h = 0;
    const char* text = gtPackFind(p, "field/1/14/1", &w, &h);
    CHECK(text != NULL && !strcmp(text, "Riga uno") && w == 30 && h == 3);
    CHECK(gtPackHasMovies(p, 0));
    text = gtPackMovieCaption(p, 0, 1, 2, 10);
    CHECK(text != NULL && !strcmp(text, "First cue"));
    const uint16_t* chars = NULL;
    const GtFont* own = gtPackOwnFont(p, &chars);
    CHECK(chars != NULL && chars[0] == 0xE9);

    /* the lines after the first, to the end of a file without a last new line */
    text = gtPackFind(p, "field/1/14/0", &w, &h);
    CHECK(text != NULL && !strcmp(text, "Zero") && w == 20 && h == 2);
    CHECK(gtPackMovieCaption(p, 0, 1, 2, 20) == NULL);
    CHECK(chars != NULL && chars[1] == 'b');

    /* the binary file whole */
    CHECK(own != NULL && own->count == 10 && own->size == size && !memcmp(own->data, bin, 14));
    CHECK(own != NULL && own->bits == own->data + at && !memcmp(own->bits, plain + 14, (size_t)glyphs));

    /* one whole mark is skipped, not a second one and not a part of one */
    CHECK(gtPackFind(p, "battle/common/1/0/0", NULL, NULL) == NULL);
    text = gtPackFind(p, "battle/common/1/0/1", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "Kept"));
    CHECK(gtPackFind(p, "menu/1/0/0/0", NULL, NULL) == NULL);
    text = gtPackFind(p, "menu/1/0/0/1", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "Kept"));
    gtPackFree(p);
    free(plain);
    free(bin);
}

/* Bytes that are not valid UTF-8 (a pack saved in another encoding) are no
 * character: a font.map line gives its glyph none, a text with them is refused.
 * The maps hold what a decoder that lets them through would find. */
static void brokenUtf8(const char* dir) {
    static const char ini[] = "name=Broken UTF-8\nrelease=US\nfont=pack\n";
    static const char chars[] = "0 a\n1 \xC3\xA9\n2 \xE3\x81\x82\n3 \xE9\n4 U+0063\n5 \xE8\n6 U+FFFD\n"
                                "7 \xEF\xBF\xBD\n8 \xFC\n9 \xED\xA0\x80\n";
    const int pattern[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    int size;
    uint8_t* data = makeFont(0x10, 0x14, 2, 0, 10, pattern, &size);
    GtFont font;
    CHECK(gtFontParse(data, size, &font));
    char pdir[4096], why[300];
    snprintf(pdir, sizeof(pdir), "%s/packs/broken", dir);
    SDL_CreateDirectory(pdir);
    packFile(pdir, "pack.ini", ini, sizeof(ini) - 1);
    packFile(pdir, "font.bin", data, (size_t)size);
    packFile(pdir, "font.map", chars, sizeof(chars) - 1);
    GtPack* p = gtPackLoad("broken", why, sizeof(why));
    const uint16_t* map = NULL;
    CHECK(gtPackOwnFont(p, &map) != NULL && map != NULL);
    if (map != NULL) {
        CHECK(map[3] == 0);
        CHECK(map[5] == 0);
        CHECK(map[8] == 0);
        CHECK(map[9] == 0);
        CHECK(map[0] == 'a' && map[1] == 0xE9 && map[2] == 0x3042 && map[4] == 'c');
        CHECK(map[6] == 0xFFFD && map[7] == 0xFFFD); /* itself a character, by number or as UTF-8 */
    }
    gtPackFree(p);

    const uint16_t bankMap[10] = {0xFFFD, 'a', 0xFC, 0xD800, 0x81, 0xE9, 0x3042, 0, 0, 0};
    GtEncode enc = {&font, NULL, 0, &font, bankMap, 10, GT_BANK_OTHER, 0, 1, NULL};
    uint8_t out[64], want[16];
    CHECK(gtPackEncode("\xE9" "a", &enc, out, sizeof(out)) == 0);         /* cut by another character */
    CHECK(gtPackEncode("a\xE9", &enc, out, sizeof(out)) == 0);            /* cut by the text's end */
    CHECK(gtPackEncode("a\xE3\x81", &enc, out, sizeof(out)) == 0);        /* one byte short of it */
    CHECK(gtPackEncode("\x81", &enc, out, sizeof(out)) == 0);             /* a stray continuation */
    CHECK(gtPackEncode("\xFC", &enc, out, sizeof(out)) == 0);             /* no lead byte */
    CHECK(gtPackEncode("\xF5" "a", &enc, out, sizeof(out)) == 0);         /* a lead past the last character */
    CHECK(gtPackEncode("\xC1\xA1", &enc, out, sizeof(out)) == 0);         /* 'a' in two bytes */
    CHECK(gtPackEncode("\xE0\x81\xA1", &enc, out, sizeof(out)) == 0);     /* in three */
    CHECK(gtPackEncode("\xF0\x80\x81\xA1", &enc, out, sizeof(out)) == 0); /* in four */
    CHECK(gtPackEncode("\xED\xA0\x80", &enc, out, sizeof(out)) == 0);     /* a surrogate */

    /* valid ones, each its whole length */
    int n = gtPackEncode("<g:1><g:2><g:6><g:0>", &enc, want, sizeof(want));
    CHECK(n == 13 && encodesAs(&enc, "a\xC3\xBC\xE3\x81\x82\xEF\xBF\xBD", want, n));
    n = gtPackEncode("<g:5><g:1>", &enc, want, sizeof(want));
    CHECK(n == 7 && encodesAs(&enc, "\xC3\xA9" "a", want, n));
    gtBankSetFont(GT_BANK_OTHER, NULL);
    free(data);
}

/* A pack of these files (NULL: not there), loaded. */
static GtPack* textPack(const char* dir, const char* id, const char* field, const char* world, const char* movies) {
    static const char ini[] = "name=Repeated keys\nrelease=US\nfont=us\n";
    char pdir[4096], why[300];
    snprintf(pdir, sizeof(pdir), "%s/packs/%s", dir, id);
    SDL_CreateDirectory(pdir);
    packFile(pdir, "pack.ini", ini, sizeof(ini) - 1);
    if (field != NULL) packFile(pdir, "field.txt", field, strlen(field));
    if (world != NULL) packFile(pdir, "world.txt", world, strlen(world));
    if (movies != NULL) packFile(pdir, "movies.txt", movies, strlen(movies));
    GtPack* p = gtPackLoad(id, why, sizeof(why));
    CHECK(p != NULL);
    return p;
}

/* Whether a text is the one wanted (NULL: none); when not, which pack gave what. */
static int gives(const char* id, const char* text, const char* want) {
    if (text != NULL && want != NULL ? !strcmp(text, want) : text == want) return 1;
    fprintf(stderr, "gametexttest: pack %s: got \"%s\", not \"%s\"\n", id, text ? text : "(none)",
            want ? want : "(none)");
    return 0;
}

/* A key given twice takes its last entry, whatever sorts before it; a movie
 * key whose frame is not five digits hides no cue. */
static void repeatedKeys(const char* dir) {
    char id[32];
    int w, h;
    GtPack* p;
    for (int n = 0; n <= 5; n++) { /* unrelated smaller keys */
        char field[512], movies[512];
        size_t f = (size_t)snprintf(field, sizeof(field), "@@ field/1/14/0 w=20 h=2\nFirst\n");
        size_t m = (size_t)snprintf(movies, sizeof(movies), "@@ movie/US/1/2/00010\nFirst\n");
        for (int i = 0; i < n; i++) {
            f += (size_t)snprintf(field + f, sizeof(field) - f, "@@ field/1/13/%d w=10 h=1\nOther\n", i);
            m += (size_t)snprintf(movies + m, sizeof(movies) - m, "@@ movie/US/1/1/0000%d\nOther\n", i);
        }
        snprintf(field + f, sizeof(field) - f, "@@ field/1/14/0 w=30 h=3\nSecond\n");
        snprintf(movies + m, sizeof(movies) - m, "@@ movie/US/1/2/00010\nSecond\n");

        snprintf(id, sizeof(id), "twice-field-%d", n);
        p = textPack(dir, id, field, NULL, NULL);
        w = h = 0;
        CHECK(gives(id, gtPackFind(p, "field/1/14/0", &w, &h), "Second"));
        CHECK(w == 30 && h == 3);
        gtPackFree(p);

        snprintf(id, sizeof(id), "twice-movie-%d", n);
        p = textPack(dir, id, NULL, NULL, movies);
        CHECK(gives(id, gtPackFind(p, "movie/US/1/2/00010", NULL, NULL), "Second"));
        CHECK(gives(id, gtPackMovieCaption(p, 0, 1, 2, 10), "Second"));
        CHECK(gives(id, gtPackMovieCaption(p, 0, 1, 2, 15), "Second"));
        gtPackFree(p);
    }

    /* in two files: the one loaded last */
    p = textPack(dir, "twice-files", "@@ field/1/13/0 w=10 h=1\nOther\n@@ field/1/14/0 w=20 h=2\nField\n",
                 "@@ field/1/14/0 w=30 h=3\nWorld\n", NULL);
    w = h = 0;
    CHECK(gives("twice-files", gtPackFind(p, "field/1/14/0", &w, &h), "World"));
    CHECK(w == 30 && h == 3);
    gtPackFree(p);

    /* an empty cue after another at the same frame ends the caption there */
    p = textPack(dir, "twice-empty", NULL, NULL,
                 "@@ movie/US/1/2/00010\nFirst cue\n@@ movie/US/1/2/00010\n@@ movie/US/1/2/00020\nSecond cue\n");
    CHECK(gives("twice-empty", gtPackMovieCaption(p, 0, 1, 2, 10), NULL));
    CHECK(gives("twice-empty", gtPackMovieCaption(p, 0, 1, 2, 19), NULL));
    CHECK(gives("twice-empty", gtPackMovieCaption(p, 0, 1, 2, 20), "Second cue"));
    gtPackFree(p);

    /* keys that are no frame between two cues; the last pack has them in another
     * file, and one before the first cue, after another clip's */
#define CUE_10 "@@ movie/US/1/2/00010\nFirst cue\n"
#define CUE_20 "@@ movie/US/1/2/00020\nSecond cue\n"
#define SIX_DIGITS "@@ movie/US/1/2/000100\nSix digits\n"
#define LONGER "@@ movie/US/1/2/00012/x\nLonger\n"
    static const struct {
        const char *id, *world, *movies;
    } between[] = {
        {"between-digits", NULL, CUE_10 SIX_DIGITS CUE_20},
        {"between-longer", NULL, CUE_10 LONGER CUE_20},
        {"between-both", NULL, CUE_10 SIX_DIGITS LONGER CUE_20},
        {"between-world", SIX_DIGITS LONGER,
         "@@ movie/US/1/1/00005\nOther clip\n@@ movie/US/1/2/0000\nFour digits\n" CUE_10 CUE_20},
    };
    for (size_t i = 0; i < sizeof(between) / sizeof(between[0]); i++) {
        const char* name = between[i].id;
        p = textPack(dir, name, NULL, between[i].world, between[i].movies);
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 9), NULL));
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 10), "First cue"));
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 12), "First cue"));
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 16), "First cue"));
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 19), "First cue"));
        CHECK(gives(name, gtPackMovieCaption(p, 0, 1, 2, 20), "Second cue"));
        gtPackFree(p);
    }

    p = textPack(dir, "no-frames", NULL, NULL, SIX_DIGITS LONGER);
    CHECK(!gtPackHasMovies(p, 0) && !gtPackHasMovies(p, 1));
    CHECK(gives("no-frames", gtPackMovieCaption(p, 0, 1, 2, 19), NULL));
    gtPackFree(p);
#undef CUE_10
#undef CUE_20
#undef SIX_DIGITS
#undef LONGER
}

/* The proportional print: a glyph's ink, the pen, the printer's outline. */
static unsigned pixel(const uint16_t* image, int stride, int odd, int x, int y) {
    return (unsigned)(image[y * stride + x / 4] >> ((x & 3) * 4 + odd * 2)) & 3;
}

static void proportionalPrint(void) {
    uint16_t blank[11] = {0}, dot[11] = {0}, bar[11] = {0};
    int first = -1, last = -1;
    CHECK(gtGlyphInk(blank, &first, &last) == 0);
    dot[0] = 0x40;   /* column 1, row 0 */
    bar[5] = 0x2007; /* columns 5..7 and 10 */
    CHECK(gtGlyphInk(dot, &first, &last) && first == 1 && last == 1);
    CHECK(gtGlyphInk(bar, &first, &last) && first == 5 && last == 10);

    GtPen pen = {0, 0, 0};
    CHECK(gtPenGlyph(&pen, blank, 2, 2, 4, &first, &last) == -1 && pen.px == 8); /* a leading blank: its cell */
    CHECK(gtPenGlyph(&pen, dot, 2, 2, 4, &first, &last) == 8 && pen.end == 11 && pen.px == 11);
    CHECK(gtPenGlyph(&pen, blank, 2, 2, 4, &first, &last) == -1 && pen.px == 15); /* then the pack's space */
    CHECK(gtPenGlyph(&pen, bar, 3, 1, 4, &first, &last) == 15 && pen.end == 23 && pen.px == 22);

    uint16_t image[13 * 8];
    for (int i = 0; i < 13 * 8; i++) image[i] = 0xFFFF;
    gtClearColumns(image, 8, 1, 0, 31);
    CHECK(image[0] == 0x3333 && image[13 * 8 - 1] == 0x3333); /* the even line's plane kept */
    gtClearColumns(image, 8, 0, 0, 31);
    CHECK(image[0] == 0 && image[13 * 8 - 1] == 0);
    gtDrawGlyph(image, 8, 1, 4, dot, 1, 1, NULL); /* body at (5, 1) */
    CHECK(pixel(image, 8, 1, 5, 1) == 1 && pixel(image, 8, 1, 4, 0) == 2 && pixel(image, 8, 1, 6, 2) == 2 &&
          pixel(image, 8, 1, 4, 1) == 2 && pixel(image, 8, 1, 7, 1) == 0 && pixel(image, 8, 0, 5, 1) == 0);
    gtDrawGlyph(image, 8, 1, 5, dot, 1, 1, NULL); /* a body next to it: 1 | 2 */
    CHECK(pixel(image, 8, 1, 5, 1) == 3 && pixel(image, 8, 1, 6, 1) == 3);
}

static void countBattleTables(void* user, const GtKey* key, const uint8_t* table, int size) {
    (void)table;
    (void)size;
    int* count = user;
    if (key->kind == GT_KIND_BATTLE_EVENT) (*count)++;
}

/* A pack of the US disc's text, read back: every text the same bytes. */
/* A disc 1 image's text as a pack and back: every 7th field's texts the same
 * bytes (US: the font's own characters; JP: also its kanji, all identified). */
static int roundTrip(const char* dir, const char* discPath) {
    char why[512];
    GtImage* us = gtImageOpen(discPath, why, sizeof(why));
    if (us == NULL) {
        printf("gametexttest: no image (%s): the round trip is skipped\n", why);
        return 0;
    }
    const char* region = gtImageRegion(us);
    int battleTables = 0;
    gtImageTables(us, countBattleTables, &battleTables);
    printf("gametexttest: %s disc 1: %d battle dialogue tables\n", region, battleTables);
    CHECK(battleTables == 41);
    /* the pictures' members: LZSS streams that end inside a group, read with what follows them */
    static const int members[][3] = {{0x10, 1, 2}, {0x10, 1, 3}, {0x0C, 3, 1}, {0x0C, 3, 2}};
    for (int i = 0; i < 4; i++) {
        int n = 0, out = 0;
        uint8_t* stored = gtImageMember(us, members[i][0], members[i][1], members[i][2], &n);
        uint8_t* data = stored ? gtLzss(stored, n + GT_MEMBER_SLACK, &out) : NULL;
        CHECK(stored != NULL && data != NULL && out > 1000 && (uint32_t)out == (uint32_t)(stored[0] | stored[1] << 8 | stored[2] << 16));
        free(stored);
        free(data);
    }
    char pdir[4096];
    char id[8];
    snprintf(id, sizeof(id), "%s", !strcmp(region, "JP") ? "jp" : "us");
    snprintf(pdir, sizeof(pdir), "%s/packs/%s", dir, id);
    CHECK(gameTextExport(us, NULL, pdir, region, NULL, why, sizeof(why)));
    GtPack* pack = gtPackLoad(id, why, sizeof(why));
    CHECK(pack != NULL);
    int fontSize, uniCount;
    uint8_t* fontData = gtImageFont(us, &fontSize);
    GtFont font;
    CHECK(fontData && gtFontParse(fontData, fontSize, &font));
    GtEncode enc = {&font, gtFontUnicode(region, &uniCount), 0, NULL, NULL, 0, 0, 1};
    enc.toUniCount = uniCount;
    GtLayout layout;
    gtPackLayout(pack, &layout);
    CHECK(layout.windows == GT_WINDOWS_NATIVE);
    char imageId[32];
    snprintf(imageId, sizeof(imageId), "%s-image", id);
    snprintf(pdir, sizeof(pdir), "%s/packs/%s", dir, imageId);
    CHECK(gameTextExportImage(us, NULL, &font, enc.toUni, enc.toUniCount, pdir, region, NULL, why, sizeof(why)));
    GtPack* imagePack = gtPackLoad(imageId, why, sizeof(why));
    CHECK(imagePack != NULL);
    gtPackLayout(imagePack, &layout);
    CHECK(layout.windows == GT_WINDOWS_SOURCE && !layout.proportional);
    const GtFont* own = gtPackOwnFont(imagePack, NULL);
    CHECK(own != NULL && own->count == font.count &&
          !memcmp(own->bits, font.bits, (size_t)font.count * 22));
    int texts = 0, same = 0;
    for (int n = 0; n < 730 && pack != NULL; n += 7) {
        int size;
        uint8_t* blob = gtFieldSection(us, n, 7, &size);
        GtTable t;
        if (blob == NULL || !gtTableParse(blob, size, &t)) {
            free(blob);
            continue;
        }
        for (int i = 0; i < t.count; i++) {
            char key[64];
            snprintf(key, sizeof(key), "field/1/%d/%d", n, i);
            const char* text = gtPackFind(pack, key, NULL, NULL);
            int w = -1, h = -1;
            const uint8_t* wh = blob + 4 + 2 * t.count;
            CHECK(gtPackFind(imagePack, key, &w, &h) != NULL && w == wh[2 * i] && h == wh[2 * i + 1]);
            int length;
            const uint8_t* s = gtTableEntry(&t, i, &length);
            uint8_t out[4096], ref[4096];
            int a = text ? gtPackEncode(text, &enc, out, sizeof(out)) : 0;
            int b = gtTranscode(s, length, &font, NULL, 0, &font, ref, sizeof(ref)); /* the original up to its end */
            texts++;
            int ok = a > 0 && a == b && !memcmp(out, ref, (size_t)a);
            if (!ok && a > 0 && a == b) {
                /* a character the font has twice with the same picture (JP: ) - . 。) comes back as its first */
                ok = 1;
                for (int k = 0, la, lb; k < a && ok; k += la) {
                    int ga = gtFontDecode(&font, out + k, &la), gb = gtFontDecode(&font, ref + k, &lb);
                    ok = la == lb && (ga == gb ? !memcmp(out + k, ref + k, (size_t)la)
                                               : ga >= 0 && gb >= 0 && !memcmp(font.bits + ga * 22, font.bits + gb * 22, 22));
                }
            }
            same += ok;
        }
        free(blob);
    }
    printf("gametexttest: %s disc 1 round trip: %d of %d field texts the same\n", region, same, texts);
    CHECK(texts > 1000 && same == texts);
    free(fontData);
    gtImageClose(us);
    return 1;
}

/* A texture record's tag and size; its place in VRAM and its pixels stay 0. */
static void textureRecord(uint8_t* record, int w, int h) {
    record[1] = 0x11;
    record[12] = (uint8_t)w;
    record[14] = (uint8_t)h;
}

static void pictureSnapshots(void) {
    uint8_t sprites[40] = {1, 0, 0, 0, 8, 0, 0, 0, 1};
    sprites[16] = 12; sprites[18] = 11;
    uint8_t changed[40];
    memcpy(changed, sprites, sizeof(changed));
    changed[20] = 7;
    int size = 0, restoredSize = 0;
    uint8_t* file = gtPictureSnapshot(sprites, sizeof(sprites), changed, sizeof(changed), GT_PICTURE_SPRITES, &size);
    CHECK(file != NULL && size == 72);
    if (!file) return;
    uint8_t* restored = gtPictureRestore(sprites, sizeof(sprites), file, size, GT_PICTURE_SPRITES, &restoredSize);
    CHECK(restored && restoredSize == 40 && !memcmp(restored, changed, 40));
    free(restored);
    CHECK(!gtPictureRestore(changed, sizeof(changed), file, size, GT_PICTURE_SPRITES, &restoredSize));
    CHECK(!gtPictureRestore(sprites, sizeof(sprites), file, size - 1, GT_PICTURE_SPRITES, &restoredSize));
    CHECK(!gtPictureRestore(sprites, sizeof(sprites), file, size, GT_PICTURE_TIMS, &restoredSize));
    file[32 + 20] ^= 1;
    CHECK(!gtPictureRestore(sprites, sizeof(sprites), file, size, GT_PICTURE_SPRITES, &restoredSize));
    file[32 + 20] ^= 1;
    file[0] ^= 1;
    CHECK(!gtPictureRestore(sprites, sizeof(sprites), file, size, GT_PICTURE_SPRITES, &restoredSize));
    free(file);
    changed[4] = 38; /* a record running beyond its member */
    CHECK(!gtPictureSnapshot(sprites, sizeof(sprites), changed, sizeof(changed), GT_PICTURE_SPRITES, &size));
    CHECK(!gtPictureSnapshot(sprites, sizeof(sprites), sprites, GT_PICTURE_MEMBER_MAX + 1, GT_PICTURE_SPRITES, &size));
    uint8_t tim[30] = {1, 0, 0, 0, 8, 0, 0, 0, 0x10, 0, 0, 0, 2, 0, 0, 0, 14};
    tim[24] = 1; tim[26] = 1; tim[28] = 0x1f;
    file = gtPictureSnapshot(tim, sizeof(tim), tim, sizeof(tim), GT_PICTURE_TIMS, &size);
    CHECK(file != NULL);
    restored = gtPictureRestore(tim, sizeof(tim), file, size, GT_PICTURE_TIMS, &restoredSize);
    CHECK(restored && restoredSize == 30 && !memcmp(restored, tim, 30));
    free(restored); free(file);
    tim[24] = 255; /* image dimensions exceed its pixel block */
    CHECK(!gtPictureSnapshot(tim, sizeof(tim), tim, sizeof(tim), GT_PICTURE_TIMS, &size));
    uint8_t texture[26] = {1, 0, 0, 0, 8, 0, 0, 0, 0, 0x11};
    texture[20] = 1; texture[22] = 1;
    file = gtPictureSnapshot(texture, sizeof(texture), texture, sizeof(texture), GT_PICTURE_TEXTURES, &size);
    CHECK(file != NULL);
    restored = gtPictureRestore(texture, sizeof(texture), file, size, GT_PICTURE_TEXTURES, &restoredSize);
    CHECK(restored && restoredSize == 26 && !memcmp(restored, texture, 26));
    free(restored); free(file);
    texture[8] = 2;
    CHECK(!gtPictureSnapshot(texture, sizeof(texture), texture, sizeof(texture), GT_PICTURE_TEXTURES, &size));

    /* The game ignores texture offsets and reads the records one after
     * another: two 1x1 records, the second right after the first's pixels. */
    uint8_t two[48] = {2, 0, 0, 0, 12, 0, 0, 0, 30};
    textureRecord(two + 12, 1, 1);
    textureRecord(two + 30, 1, 1);
    file = gtPictureSnapshot(two, sizeof(two), two, sizeof(two), GT_PICTURE_TEXTURES, &size);
    CHECK(file != NULL && size == 80);
    restored = gtPictureRestore(two, sizeof(two), file, size, GT_PICTURE_TEXTURES, &restoredSize);
    CHECK(restored && restoredSize == 48 && !memcmp(restored, two, 48));
    free(restored); free(file);
    /* both offsets at the only record: the game's second is past the end */
    uint8_t repeated[30] = {2, 0, 0, 0, 12, 0, 0, 0, 12};
    textureRecord(repeated + 12, 1, 1);
    file = gtPictureSnapshot(repeated, sizeof(repeated), repeated, sizeof(repeated), GT_PICTURE_TEXTURES, &size);
    CHECK(file == NULL);
    free(file);
    /* offsets at two 1x1 records inside the pixels of a larger one, which
     * the game reads first: its second is past the end */
    uint8_t skipped[66] = {2, 0, 0, 0, 30, 0, 0, 0, 48};
    textureRecord(skipped + 12, 1, 19);
    textureRecord(skipped + 30, 1, 1);
    textureRecord(skipped + 48, 1, 1);
    file = gtPictureSnapshot(skipped, sizeof(skipped), skipped, sizeof(skipped), GT_PICTURE_TEXTURES, &size);
    CHECK(file == NULL);
    free(file);

    /* The game opens a TIM at a whole word: one at offset 8, then at 9. */
    uint8_t aligned[30] = {1, 0, 0, 0, 8, 0, 0, 0, 0x10, 0, 0, 0, 2, 0, 0, 0, 14};
    aligned[24] = 1; aligned[26] = 1; aligned[28] = 0x1f;
    file = gtPictureSnapshot(aligned, sizeof(aligned), aligned, sizeof(aligned), GT_PICTURE_TIMS, &size);
    CHECK(file != NULL && size == 62);
    free(file);
    uint8_t unaligned[31] = {1, 0, 0, 0, 9};
    memcpy(unaligned + 9, aligned + 8, sizeof(aligned) - 8);
    file = gtPictureSnapshot(unaligned, sizeof(unaligned), unaligned, sizeof(unaligned), GT_PICTURE_TIMS, &size);
    CHECK(file == NULL);
    free(file);
}

static void put16(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t* p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

enum { TIM_MEMBER = 74, TEXTURE_MEMBER = 78, SPRITE_MEMBER = 40 };

/* One 4-bit TIM at 8: its CLUT block at 16 (16 colours from 28), its image
 * block at 60. The image's size is as given, its pixels one word at 72. */
static void timMember(uint8_t member[TIM_MEMBER], int w, int h) {
    memset(member, 0, TIM_MEMBER);
    put32(member, 1);
    put32(member + 4, 8);
    put32(member + 8, 0x10);
    put32(member + 12, 8);
    put32(member + 16, 44);
    put16(member + 24, 16);
    put16(member + 26, 1);
    for (int k = 0; k < 16; k++) put16(member + 28 + 2 * k, 0x1234 + (uint32_t)k);
    put32(member + 60, 14);
    put16(member + 64, 320);
    put16(member + 66, 256);
    put16(member + 68, (uint32_t)w);
    put16(member + 70, (uint32_t)h);
}

/* A texture bundle's record: 0x1100 an image, 0x1101 a CLUT. */
static void bundleRecord(uint8_t* record, uint32_t tag, int x, int y, int w, int h) {
    put32(record, tag);
    put16(record + 4, (uint32_t)x);
    put16(record + 6, (uint32_t)y);
    put16(record + 12, (uint32_t)w);
    put16(record + 14, (uint32_t)h);
}

/* An image at 12, its size as given, its pixels one word at 28; its CLUT at
 * 30, 16 colours from 46. */
static void textureMember(uint8_t member[TEXTURE_MEMBER], int w, int h) {
    memset(member, 0, TEXTURE_MEMBER);
    put32(member, 2);
    put32(member + 4, 12);
    put32(member + 8, 30);
    bundleRecord(member + 12, 0x1100, 320, 256, w, h);
    bundleRecord(member + 30, 0x1101, 0, 480, 16, 1);
    for (int k = 0; k < 16; k++) put16(member + 46 + 2 * k, 0x2345 + (uint32_t)k);
}

/* A sprite of one 4-bit piece on textureMember's image, with the CLUT at (0, clutY). */
static void spriteMember(uint8_t member[SPRITE_MEMBER], int clutY) {
    memset(member, 0, SPRITE_MEMBER);
    put32(member, 1);
    put16(member + 4, 8);
    put16(member + 8, 1);
    put16(member + 12 + 0x14, (uint32_t)clutY);
    put16(member + 12 + 0x16, 320);
    put16(member + 12 + 0x18, 256);
}

/* The readers, each call named first: a bad read stops the test there. */
static void nameCall(const char* reader, const char* name) {
    printf("gametexttest: %s: %s\n", reader, name);
    fflush(stdout);
}

static int picturesIn(const char* name, int kind, uint8_t* member, int size, const uint8_t* sprites, Picture out[2]) {
    nameCall("memberPictures", name);
    return memberPictures(kind, member, size, sprites, SPRITE_MEMBER, out, 2);
}

static int rectsIn(const char* name, int kind, const uint8_t* member, int size, WordRect out[2]) {
    nameCall("imageRects", name);
    return imageRects(kind, member, size, out, 2);
}

static int paletteIn(const char* name, const uint8_t* member, int size, const uint8_t* sprites, Picture* out) {
    nameCall("texturePalette", name);
    return texturePalette(member, size, sprites, SPRITE_MEMBER, 320, 256, 1, 1, out);
}

/* The bounds of a member's pictures: offsets, lengths and sizes whose sums or
 * products pass 32 bits give no picture, no palette and no rectangle. */
static void pictureBounds(void) {
    Picture p[2] = {0};
    WordRect r[2] = {0};
    uint8_t sprites[SPRITE_MEMBER];
    spriteMember(sprites, 480);

    /* valid ones, each to its member's last byte */
    uint8_t tim[TIM_MEMBER];
    timMember(tim, 1, 1);
    CHECK(picturesIn("a TIM", PIC_TIMS, tim, sizeof(tim), sprites, p) == 1);
    CHECK(p[0].index == 0 && p[0].bpp == 4 && p[0].w == 4 && p[0].h == 1 && p[0].pixels == tim + 72);
    CHECK(p[0].colors == 16 && p[0].pal[0] == 0x1234 && p[0].pal[1] == 0x1235 && p[0].pal[15] == 0x1243);
    CHECK(rectsIn("a TIM", PIC_TIMS, tim, sizeof(tim), r) == 1);
    CHECK(r[0].x == 320 && r[0].y == 256 && r[0].w == 1 && r[0].h == 1 && r[0].words == tim + 72);
    uint8_t texture[TEXTURE_MEMBER];
    textureMember(texture, 1, 1);
    CHECK(picturesIn("a texture", PIC_TEXTURES, texture, sizeof(texture), sprites, p) == 1);
    CHECK(p[0].index == 0 && p[0].bpp == 4 && p[0].w == 4 && p[0].h == 1 && p[0].pixels == texture + 28);
    CHECK(p[0].colors == 16 && p[0].pal[0] == 0x2345 && p[0].pal[1] == 0x2346 && p[0].pal[15] == 0x2354);
    CHECK(rectsIn("a texture", PIC_TEXTURES, texture, sizeof(texture), r) == 1);
    CHECK(r[0].x == 320 && r[0].y == 256 && r[0].w == 1 && r[0].h == 1 && r[0].words == texture + 28);
    CHECK(paletteIn("a texture", texture, sizeof(texture), sprites, p) == 1);

    /* 32769 x 65534 words: 2^32 - 4 bytes, which pass 2^32 with the offset before them */
    uint8_t largeTim[TIM_MEMBER];
    timMember(largeTim, 32769, 65534);
    CHECK(picturesIn("a TIM of 32769 x 65534", PIC_TIMS, largeTim, sizeof(largeTim), sprites, p) == 0);
    CHECK(rectsIn("a TIM of 32769 x 65534", PIC_TIMS, largeTim, sizeof(largeTim), r) == 0);
    uint8_t largeTexture[TEXTURE_MEMBER];
    textureMember(largeTexture, 32769, 65534);
    CHECK(picturesIn("a texture of 32769 x 65534", PIC_TEXTURES, largeTexture, sizeof(largeTexture), sprites, p) == 0);
    CHECK(rectsIn("a texture of 32769 x 65534", PIC_TEXTURES, largeTexture, sizeof(largeTexture), r) == 0);

    /* a TIM's header at the end of its 16 bytes; read as a CLUT length, the
     * four after them would lead back to 4 */
    uint8_t header[20] = {1, 0, 0, 0, 8, 0, 0, 0, 0x10, 0, 0, 0, 8};
    put32(header + 16, 0xFFFFFFF4);
    CHECK(picturesIn("a TIM header at the end", PIC_TIMS, header, 16, sprites, p) == 0);
    CHECK(rectsIn("a TIM header at the end", PIC_TIMS, header, 16, r) == 0);

    /* members of 8 bytes, less than a record's 16: a whole record after them is not theirs */
    uint8_t smallImage[8 + 18] = {1, 0, 0, 0, 8};
    bundleRecord(smallImage + 8, 0x1100, 320, 256, 1, 1);
    CHECK(picturesIn("a texture after 8 bytes", PIC_TEXTURES, smallImage, 8, sprites, p) == 0);
    CHECK(rectsIn("a texture after 8 bytes", PIC_TEXTURES, smallImage, 8, r) == 0);
    uint8_t smallClut[8 + 48] = {1, 0, 0, 0, 8};
    bundleRecord(smallClut + 8, 0x1101, 0, 480, 16, 1);
    CHECK(paletteIn("a CLUT after 8 bytes", smallClut, 8, sprites, p) == 0);

    /* offsets that pass 2^32 with the header's size */
    uint8_t timOffset[TIM_MEMBER];
    timMember(timOffset, 1, 1);
    put32(timOffset + 4, 0xFFFFFFF8);
    CHECK(picturesIn("a TIM at FFFFFFF8", PIC_TIMS, timOffset, sizeof(timOffset), sprites, p) == 0);
    CHECK(rectsIn("a TIM at FFFFFFF8", PIC_TIMS, timOffset, sizeof(timOffset), r) == 0);
    uint8_t smallTim[8] = {1};
    put32(smallTim + 4, 0xFFFFFFF8);
    CHECK(picturesIn("a TIM at FFFFFFF8 of 8 bytes", PIC_TIMS, smallTim, sizeof(smallTim), sprites, p) == 0);
    CHECK(rectsIn("a TIM at FFFFFFF8 of 8 bytes", PIC_TIMS, smallTim, sizeof(smallTim), r) == 0);
    uint8_t textureOffset[TEXTURE_MEMBER];
    textureMember(textureOffset, 1, 1);
    put32(textureOffset + 4, 0xFFFFFFF0);
    CHECK(picturesIn("a texture at FFFFFFF0", PIC_TEXTURES, textureOffset, sizeof(textureOffset), sprites, p) == 0);
    CHECK(rectsIn("a texture at FFFFFFF0", PIC_TEXTURES, textureOffset, sizeof(textureOffset), r) == 0);
    uint8_t clutOffset[TEXTURE_MEMBER];
    textureMember(clutOffset, 1, 1);
    put32(clutOffset + 8, 0xFFFFFFF0);
    CHECK(paletteIn("a CLUT at FFFFFFF0", clutOffset, sizeof(clutOffset), sprites, p) == 0);
    CHECK(picturesIn("a CLUT at FFFFFFF0", PIC_TEXTURES, clutOffset, sizeof(clutOffset), sprites, p) == 0);

    /* a CLUT length that puts the image block at FFFFFFF4 */
    uint8_t clutLength[TIM_MEMBER];
    timMember(clutLength, 1, 1);
    put32(clutLength + 16, 0xFFFFFFE4);
    CHECK(picturesIn("a CLUT of FFFFFFE4 bytes", PIC_TIMS, clutLength, sizeof(clutLength), sprites, p) == 0);
    CHECK(rectsIn("a CLUT of FFFFFFE4 bytes", PIC_TIMS, clutLength, sizeof(clutLength), r) == 0);

    /* a CLUT row whose place in the record passes 2^31 words */
    uint8_t clutRow[TEXTURE_MEMBER], rowSprites[SPRITE_MEMBER];
    textureMember(clutRow, 1, 1);
    bundleRecord(clutRow + 30, 0x1101, 0, 0, 65535, 65535);
    spriteMember(rowSprites, 65000);
    CHECK(paletteIn("a CLUT's row 65000", clutRow, sizeof(clutRow), rowSprites, p) == 0);
    CHECK(picturesIn("a CLUT's row 65000", PIC_TEXTURES, clutRow, sizeof(clutRow), rowSprites, p) == 0);
}

/* A pack's PNG over a 4-bit picture (drawPng): the PNG the pack export writes
 * is drawn, its indices; the same file with its IDAT declaring more bytes
 * than the file holds is refused (0, the picture as it was) before SDL's
 * loader is called (it would allocate the declared length first; xg-pj28). */
static void picturePngs(const char* dir) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
    enum { W = 8, H = 4, ROW = W / 2 };
    uint8_t disc[ROW * H], given[ROW * H], before[ROW * H];
    for (int i = 0; i < ROW * H; i++) {
        disc[i] = (uint8_t)(i * 0x11);         /* both nibbles i & 15 */
        given[i] = (uint8_t)(0xF0 - i * 0x13); /* other indices */
    }
    Picture p = {0}, pack = {0};
    p.bpp = 4, p.w = W, p.h = H, p.colors = 16;
    for (int k = 0; k < 16; k++) p.pal[k] = (uint16_t)(k ? 0x8000 | k * 0x0421 : 0);
    pack = p;
    p.pixels = disc;
    pack.pixels = given;
    char path[4096], longChunk[4096];
    snprintf(path, sizeof(path), "%s/picture-png.png", dir);
    snprintf(longChunk, sizeof(longChunk), "%s/picture-png-long-chunk.png", dir);
    CHECK(writePng(path, &pack));
    int loads = pngLoads;
    CHECK(drawPng(path, &p) == 1 && pngLoads == loads + 1);
    CHECK(!memcmp(disc, given, sizeof(disc)));

    /* the same PNG, its IDAT's length raised past the end of the file */
    size_t n = 0;
    uint8_t* file = SDL_LoadFile(path, &n);
    size_t at = 8, idat = 0;
    while (file != NULL && at + 12 <= n && !idat) {
        uint32_t len = (uint32_t)file[at] << 24 | file[at + 1] << 16 | file[at + 2] << 8 | file[at + 3];
        if (!memcmp(file + at + 4, "IDAT", 4)) idat = at;
        else at += 12 + (size_t)len;
    }
    CHECK(idat > 0);
    if (idat > 0) {
        uint32_t len = (uint32_t)(n - idat); /* 8 bytes past the end with no CRC counted */
        file[idat] = (uint8_t)(len >> 24), file[idat + 1] = (uint8_t)(len >> 16);
        file[idat + 2] = (uint8_t)(len >> 8), file[idat + 3] = (uint8_t)len;
        CHECK(SDL_SaveFile(longChunk, file, n));
        for (int i = 0; i < ROW * H; i++) disc[i] = before[i] = (uint8_t)(i * 0x11);
        loads = pngLoads;
        CHECK(drawPng(longChunk, &p) == 0);
        CHECK(pngLoads == loads); /* SDL never saw it */
        CHECK(!memcmp(disc, before, sizeof(disc)));
        /* the valid file is still drawn after the refusal */
        CHECK(drawPng(path, &p) == 1 && !memcmp(disc, given, sizeof(disc)));
    }
    SDL_free(file);
#else
    (void)dir;
#endif
}

static void statusLabels(void) {
    enum { OFFSETS_END = 4 + 2 * 385, MAP_START = OFFSETS_END + 8,
           FIRST_SPRITE = MAP_START + 2 * PC_STATUS_LABEL_COUNT };
    uint8_t table[FIRST_SPRITE + 4] = {0x81, 1};
    s32 labels[PC_STATUS_LABEL_COUNT];
    CHECK(!pcGameTextStatusLabels(NULL, labels));
    CHECK(!pcGameTextStatusLabels(table, labels));
    table[4] = FIRST_SPRITE & 255;
    table[5] = FIRST_SPRITE >> 8;
    CHECK(!pcGameTextStatusLabels(table, labels));
    memcpy(table + OFFSETS_END, "xgmenu01", 8);
    table[MAP_START] = 7;
    table[FIRST_SPRITE - 2] = table[FIRST_SPRITE - 1] = 255;
    CHECK(pcGameTextStatusLabels(table, labels));
    CHECK(labels[0] == 7 && labels[PC_STATUS_LABEL_COUNT - 1] == 0xFFFF);
    table[FIRST_SPRITE - 1] = 2;
    CHECK(!pcGameTextStatusLabels(table, labels));
}

/* The battle's sprites that name a button, each with the source's sprite
 * that is right where Circle confirms and where Cross does: the attack
 * page's words around its buttons, the next presses (the fierce, the weak
 * and the strong attack's button), the Combo menu's words beside Circle and
 * Cross, the three pressed buttons and the fourth one. */
enum { BATTLE_COUNT = 234, BATTLE_RECORD = 4 + 0x1C, BATTLE_TABLE = 4 + (2 + BATTLE_RECORD) * BATTLE_COUNT,
       LAST_WORD = 6, LAST_PLACED = 9 };
static const struct {
    int sprite, circle, cross;
} buttonSprites[] = {{0x00, 0x03, 0x03}, {0x01, 0x02, 0x02}, {0x02, 0x01, 0x01}, {0x03, 0x00, 0x00},
                     {0x07, 0x0B, 0x0C}, {0x08, 0x0D, 0x0E}, {0x09, 0x0E, 0x0D}, {0x32, 0x33, 0x33},
                     {0x33, 0x32, 0x32}, {0x5D, 0x60, 0x60}, {0x5E, 0x5F, 0x5F}, {0x5F, 0x5E, 0x5E},
                     {0x60, 0x5D, 0x5D}};

static int rightSprite(int k, int circle) {
    for (size_t i = 0; i < sizeof(buttonSprites) / sizeof(buttonSprites[0]); i++) {
        if (buttonSprites[i].sprite == k) return circle ? buttonSprites[i].circle : buttonSprites[i].cross;
    }
    return k;
}

/* A battle table of one piece a sprite. A piece says whose it is: v twice
 * the sprite's number, h the table's. 0x5D and 0x60 are cut where the
 * release that confirms with Circle, or with Cross, has them; `cross` is
 * where 0x0C is drawn, which differs between the two releases' code. */
static void battleTable(uint8_t table[BATTLE_TABLE], int number, int circle, int cross) {
    memset(table, 0, BATTLE_TABLE);
    put32(table, BATTLE_COUNT);
    for (int k = 0; k < BATTLE_COUNT; k++) {
        int at = 4 + 2 * BATTLE_COUNT + BATTLE_RECORD * k;
        put16(table + 4 + 2 * k, (uint32_t)at);
        put32(table + at, 1);
        put16(table + at + 4, k == 0x5D ? (circle ? 208 : 244) : k == 0x60 ? (circle ? 244 : 208) : 16);
        put16(table + at + 6, (uint32_t)(2 * k));
        put16(table + at + 8, 1);
        put16(table + at + 10, (uint32_t)number);
        put16(table + at + 12, (uint32_t)(k == 0x0C ? cross : 3 * k + number));
        put16(table + at + 14, (uint32_t)(5 * k + number));
    }
}

/* A source's battle table with the other buttons: each sprite that names one
 * is the source's for the button the running code means, the next presses
 * where the disc has them, and the word beside Cross 4 pixels nearer where
 * the disc's own is further from its button than the source's (the JP code
 * with a US source). The attack page's words are the source's only where its
 * picture has others (`redrawn`), and stand where the disc's do. A source
 * with the same buttons keeps the numbers and its words their places. */
static void otherButtonsTable(void) {
    enum { US_CROSS = -44, JP_CROSS = -56 };
    static const struct {
        int circle, cross, sourceCircle, sourceCross, nearer;
    } cases[] = {{1, JP_CROSS, 0, US_CROSS, 4}, /* the JP release with US pictures */
                 {0, US_CROSS, 1, JP_CROSS, 0}, /* the US release with JP pictures */
                 {1, US_CROSS, 0, US_CROSS, 0}, /* a US disc with the Japanese buttons, with US pictures */
                 {0, US_CROSS, 0, US_CROSS, 0},
                 {1, JP_CROSS, 1, JP_CROSS, 0}};
    static uint8_t disc[BATTLE_TABLE], src[BATTLE_TABLE];
    /* the column of the pictures that the pieces of 0 to 6 are cut from */
    static uint8_t plain[2 * 2 * (LAST_WORD + 1)], drawn[sizeof(plain)];
    memset(drawn, 1, sizeof(drawn));
    for (size_t c = 0; c < 2 * sizeof(cases) / sizeof(cases[0]); c++) {
        const int redrawn = c & 1, circle = cases[c / 2].circle, other = circle != cases[c / 2].sourceCircle;
        const WordRect a = {4, 0, 1, sizeof(plain) / 2, plain};
        const WordRect b = {4, 0, 1, sizeof(plain) / 2, redrawn ? drawn : plain};
        battleTable(disc, 1, circle, cases[c / 2].cross);
        battleTable(src, 2, cases[c / 2].sourceCircle, cases[c / 2].sourceCross);
        int size = 0, wrong = 0;
        uint8_t* out = fittedSprites(disc, BATTLE_TABLE, src, BATTLE_TABLE, &a, 1, &b, 1, NULL, NULL, 0, &size);
        CHECK(out != NULL && size == BATTLE_TABLE);
        for (int k = 0; k < BATTLE_COUNT && out != NULL; k++) {
            int from = other ? rightSprite(k, circle) : k, taken = k <= LAST_WORD ? redrawn : from != k;
            uint8_t want[BATTLE_RECORD];
            memcpy(want, taken ? src + rd16(src + 4 + 2 * from) : disc + rd16(disc + 4 + 2 * k), BATTLE_RECORD);
            if (other && k <= LAST_PLACED) memcpy(want + 12, disc + rd16(disc + 4 + 2 * k) + 12, 4);
            if (other && k == 0x33) put16(want + 12, rd16(want + 12) - (uint32_t)cases[c / 2].nearer);
            wrong += memcmp(out + rd16(out + 4 + 2 * k), want, BATTLE_RECORD) != 0;
        }
        if (wrong) printf("buttons: case %d: %d sprites are not the expected ones\n", (int)c, wrong);
        CHECK(wrong == 0);
        free(out);
    }
    /* A button of more pieces than the disc's is not taken: the drawing has room for as many as the disc has. */
    battleTable(disc, 1, 0, US_CROSS);
    battleTable(src, 2, 1, JP_CROSS);
    put32(src + rd16(src + 4 + 2 * 0x0C), 2);
    int size = 0;
    uint8_t* out = fittedSprites(disc, BATTLE_TABLE, src, BATTLE_TABLE, NULL, 0, NULL, 0, NULL, NULL, 0, &size);
    CHECK(out != NULL && size == BATTLE_TABLE);
    CHECK(out && !memcmp(out + rd16(out + 4 + 2 * 7), disc + rd16(disc + 4 + 2 * 7), BATTLE_RECORD));
    CHECK(out && !memcmp(out + rd16(out + 4 + 2 * 8) + 4, src + rd16(src + 4 + 2 * 0x0E) + 4, 8));
    free(out);
}

static uint8_t* battleSprites(GtImage* im, int* size) {
    int stored = 0;
    uint8_t* member = gtImageMember(im, 0x0C, 3, 1, &stored);
    uint8_t* sprites = member ? gtLzss(member, stored + GT_MEMBER_SLACK, size) : NULL;
    free(member);
    return sprites;
}

static void spriteCorner(const uint8_t* rec, int at[2]) {
    at[0] = at[1] = 0x7FFF;
    for (uint32_t i = 0; i < rd32(rec); i++) {
        for (int c = 0; c < 2; c++) {
            int v = (int16_t)rd16(rec + 4 + 0x1C * i + 8 + 2 * c);
            if (v < at[c]) at[c] = v;
        }
    }
}

/* The same on real discs: `running`'s table with `source`'s pictures, which
 * has the other buttons. `ownWords`: the source's attack page has words of
 * its own (a translation), not the letters of both releases. */
static void otherButtonsDisc(const char* dir, const char* name, GtImage* running, GtImage* source, int ownWords) {
    char out[4096], path[4096];
    const int jp = !strcmp(gtImageRegion(running), "JP");
    retailImages[0] = running;
    snprintf(out, sizeof(out), "%s/other-buttons-%s", dir, name);
    snprintf(path, sizeof(path), "%s/pictures/battle/common/1/1.member", out);
    SDL_RemovePath(path);
    CHECK(gtPictureExport(source, NULL, out, 1) > 0);
    size_t bytes = 0;
    int size = 0, srcSize = 0;
    uint8_t *file = SDL_LoadFile(path, &bytes), *disc = battleSprites(running, &size),
            *src = battleSprites(source, &srcSize);
    CHECK(file != NULL && bytes > 32 && disc != NULL && src != NULL);
    for (int k = 0; k <= 0x60 && file != NULL && bytes > 32 && disc != NULL && src != NULL; k++) {
        const uint8_t *fitted = file + 32, *have = fitted + rd16(fitted + 4 + 2 * k);
        const uint8_t *own = disc + rd16(disc + 4 + 2 * k), *want = src + rd16(src + 4 + 2 * rightSprite(k, jp));
        if (k > LAST_WORD && rightSprite(k, jp) == k) continue; /* no button */
        if (k <= LAST_WORD && !ownWords) want = own;
        uint32_t pieces = rd32(want);
        CHECK(pieces > 0 && rd32(have) == pieces);
        if (rd32(have) != pieces) continue;
        int from[2], to[2];
        spriteCorner(want, from);
        spriteCorner(k <= LAST_PLACED ? own : want, to);
        if (jp && k == 0x33) to[0] -= 4;
        for (uint32_t at = 4; at < 4 + 0x1C * pieces; at += 0x1C) {
            int x = (int16_t)rd16(want + at + 8) + to[0] - from[0], y = (int16_t)rd16(want + at + 10) + to[1] - from[1];
            CHECK(!memcmp(have + at, want + at, 8) && !memcmp(have + at + 12, want + at + 12, 0x1C - 12));
            CHECK((int16_t)rd16(have + at + 8) == x && (int16_t)rd16(have + at + 10) == y);
            /* the JP code draws the words at 292 and 284 of the 320 pixels */
            if (jp && !ownWords && (k == 0x32 || k == 0x33))
                CHECK((k == 0x32 ? 292 : 284) + x + rd16(have + at + 4) < 320);
        }
    }
    SDL_free(file);
    free(disc);
    free(src);
    retailImages[0] = NULL;
}

/* The two releases' discs, each with the other's pictures, and the JP disc with a translated US one's. */
static void otherButtonsDiscs(const char* dir, const char* usPath, const char* jpPath, const char* germanPath) {
    char why[512];
    GtImage* us = gtImageOpen(usPath, why, sizeof(why));
    GtImage* jp = gtImageOpen(jpPath, why, sizeof(why));
    GtImage* de = germanPath ? gtImageOpen(germanPath, why, sizeof(why)) : NULL;
    CHECK(us != NULL && jp != NULL && (de != NULL) == (germanPath != NULL));
    if (us != NULL && jp != NULL) {
        otherButtonsDisc(dir, "us", us, jp, 0);
        otherButtonsDisc(dir, "jp", jp, us, 0);
    }
    if (jp != NULL && de != NULL) otherButtonsDisc(dir, "jp-german", jp, de, 1);
    if (us != NULL) gtImageClose(us);
    if (jp != NULL) gtImageClose(jp);
    if (de != NULL) gtImageClose(de);
}

/* A text image's pictures are kept against the running release's own
 * members (the snapshot's fingerprints, the fitted sprite tables). Without
 * this release's Disc 2 image, Disc 2 is left out and Disc 1's pictures are
 * still exported (a Disc 2 reader falls back to them): the export succeeds. */
static void pictureExport(const char* dir, const char* discPath, const char* atelierPath) {
    char why[512], out[4096], path[4096];
    GtImage* im = gtImageOpen(discPath, why, sizeof(why));
    if (im == NULL) return;
    for (int both = 1; both >= 0; both--) {
        retailImages[0] = im;
        retailImages[1] = both ? im : NULL;
        snprintf(out, sizeof(out), "%s/picture-export-%d", dir, both);
        snprintf(path, sizeof(path), "%s/pictures/menu/2/1/3.member", out);
        SDL_RemovePath(path);
        CHECK(gtPictureExport(im, im, out, 1) > 0);
        SDL_PathInfo info;
        CHECK((SDL_GetPathInfo(path, &info) ? 1 : 0) == both);
        snprintf(path, sizeof(path), "%s/pictures/menu/1/1/3.member", out);
        CHECK(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE);
    }
    if (atelierPath) {
        GtImage* fr = gtImageOpen(atelierPath, why, sizeof(why));
        CHECK(fr && gtImageAtelierFrench(fr));
        if (fr) {
            snprintf(out, sizeof(out), "%s/picture-export-atelier", dir);
            snprintf(path, sizeof(path), "%s/pictures/battle/common/1/1.member", out);
            SDL_RemovePath(path);
            CHECK(gtPictureExport(fr, NULL, out, 1) > 0);
            int storedSize = 0, size = 0;
            uint8_t* stored = gtImageMember(fr, 0x0C, 3, 1, &storedSize);
            uint8_t* sprites = stored ? gtLzss(stored, storedSize + GT_MEMBER_SLACK, &size) : NULL;
            size_t bytes = 0;
            uint8_t* snapshot = SDL_LoadFile(path, &bytes);
            CHECK(sprites && snapshot && bytes == 32 + (size_t)size && !memcmp(snapshot + 32, sprites, size));
            SDL_free(snapshot);
            free(sprites);
            free(stored);
            gtImageClose(fr);
        }
    }
    retailImages[0] = retailImages[1] = NULL;
    gtImageClose(im);
}

/* Helsionium's German status labels (gametext_picture.c readStatusLabels), as
 * a text image's pack keeps them, on the US and on the JP menu table: the
 * patch's own sprites, and on the JP table its repeated pieces left out. */
static void germanStatus(const char* dir, const char* usPath, const char* jpPath, const char* germanPath) {
    char why[512], out[4096], path[4096];
    GtImage* de = gtImageOpen(germanPath, why, sizeof(why));
    CHECK(de != NULL && !strcmp(gtImageRegion(de), "US"));
    const char* running[2] = {usPath, jpPath};
    for (int jp = 0; jp < 2 && de != NULL; jp++) {
        GtImage* im = gtImageOpen(running[jp], why, sizeof(why));
        CHECK(im != NULL && !strcmp(gtImageRegion(im), jp ? "JP" : "US"));
        if (im == NULL) continue;
        retailImages[0] = im;
        snprintf(out, sizeof(out), "%s/german-status-%s", dir, jp ? "jp" : "us");
        snprintf(path, sizeof(path), "%s/pictures/menu/1/1/3.member", out);
        SDL_RemovePath(path);
        CHECK(gtPictureExport(de, NULL, out, 1) > 0);
        size_t bytes = 0;
        uint8_t* file = SDL_LoadFile(path, &bytes);
        s32 labels[PC_STATUS_LABEL_COUNT];
        CHECK(file != NULL && bytes > 32 && pcGameTextStatusLabels(file + 32, labels));
        if (file != NULL && bytes > 32 && pcGameTextStatusLabels(file + 32, labels)) {
            /* "Level" "Erfahr." "Nächster Level", then a Gear's */
            static const s32 top[13] = {0x47, 0x48, 0x4D, 0x4E, 0x4F, 0x49, 0x4A, 0x4B, 0x4C, 0x4C, 0x47, 0x48, 0x48};
            for (int g = 0; g < 2; g++) {
                for (int i = 0; i < 13; i++) {
                    s32 want = jp && (i == 9 || i == 12) ? 0xFFFF : top[i];
                    CHECK(labels[g * 24 + i] == want);
                }
            }
            /* a Gear's two repeats of label 39 at its own place */
            CHECK(labels[44] == (jp ? 0xFFFF : 0x3E) && labels[45] == (jp ? 0xFFFF : 0x3E) && labels[39] == 0x3E);
        }
        SDL_free(file);
        retailImages[0] = NULL;
        gtImageClose(im);
    }
    gtImageClose(de);
}

/* A US disc 1 image of made-up files, a sector each. */
enum { IMAGE_SECTORS = 50, FONT_SECTOR = 45, FIELD_SECTOR = 46, COMMON_SECTOR = 48, EVENT_SECTOR = 49,
       FONT_ENTRY = 5, FIELD_DIR = 10, FIELD_ENTRY = FIELD_DIR + 0xB8 - 1,
       COMMON_ENTRY = FIELD_ENTRY + 5, EVENT_ENTRY = COMMON_ENTRY + 2, IMAGE_ENTRIES = EVENT_ENTRY + 1 };
static uint8_t textImage[IMAGE_SECTORS * 2352];

static uint8_t* imageSector(int lba) { return textImage + lba * 2352 + 24; }

static void imageEntry(int entry, int lba) {
    uint8_t* e = imageSector(24) + 7 * entry;
    e[0] = (uint8_t)lba;
    put32(e + 3, 2048);
}

/* An LZSS stream of literals alone. */
static void packLiterals(uint8_t* out, const uint8_t* data, int size) {
    put32(out, (uint32_t)size);
    out += 4;
    for (int i = 0; i < size; i++) {
        if (i % 8 == 0) *out++ = 0;
        *out++ = data[i];
    }
}

/* Field n's archive: its section 7 alone. */
static void imageField(int n, const uint8_t* table, int size) {
    uint8_t* archive = imageSector(FIELD_SECTOR + n);
    imageEntry(FIELD_ENTRY + 2 * n, FIELD_SECTOR + n);
    put32(archive + 0x10C + 4 * 7, (uint32_t)size);
    put32(archive + 0x130 + 4 * 7, 0x154);
    packLiterals(archive + 0x154, table, size);
}

/* A battle name and a script with two lines. The font's glyphs 7..9 are the digits 1..3. */
static void imageBattle(void) {
    static const uint8_t name[] = {0, 0, 0, 0, 6, 0, 0x11, 0};
    static const uint8_t lines[] = {1, 0, 0, 0, 8, 0, 14, 0, 0x14, 3, 0x11, 0x14, 4, 0, 0x14, 5, 0};
    put16(imageSector(40) + 2 * 0x0C, COMMON_ENTRY - 1);
    imageEntry(COMMON_ENTRY, COMMON_SECTOR);
    uint8_t* common = imageSector(COMMON_SECTOR);
    put32(common, 1);
    put32(common + 4, 8);
    packLiterals(common + 8, name, sizeof name);
    put16(imageSector(40) + 2 * 0x20, EVENT_ENTRY);
    imageEntry(EVENT_ENTRY, EVENT_SECTOR);
    uint8_t* events = imageSector(EVENT_SECTOR);
    put32(events, 2);
    put32(events + 4, 12);
    put32(events + 8, 28);
    packLiterals(events + 12, name, sizeof name); /* a script that looks like a table */
    packLiterals(events + 28, lines, sizeof lines);
}

static void makeTextImage(void) {
    static const char cnf[] = "BOOT = cdrom:\\SLUS_006.64;1\r\n";
    memset(textImage, 0, sizeof(textImage));
    for (int i = 0; i < IMAGE_SECTORS; i++) textImage[i * 2352 + 15] = 2;
    uint8_t* p = imageSector(16); /* the volume: its root at 44 */
    p[0] = 1;
    memcpy(p + 1, "CD001", 5);
    put32(p + 158, 44);
    put32(p + 166, 2048);
    memcpy(imageSector(23), "DS01_XENOGEARS", 14);
    p = imageSector(44);
    p[0] = 46;
    put32(p + 2, 43);
    put32(p + 10, sizeof(cnf) - 1);
    p[32] = 12;
    memcpy(p + 33, "SYSTEM.CNF;1", 12);
    memcpy(imageSector(43), cnf, sizeof(cnf) - 1);
    memset(imageSector(24) + 7 * IMAGE_ENTRIES, 255, 3);
    p = imageSector(40); /* directories 0, 1 and 4, and the disc's number */
    memset(p, 255, 120);
    put16(p, 1);
    put16(p + 2 * 1, 1);
    put16(p + 2 * 4, FIELD_DIR + 1);
    put16(p + 120, 1);
    const int patterns[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    int size;
    uint8_t* font = makeFont(0x10, 0x14, 2, 0, 10, patterns, &size);
    imageEntry(FONT_ENTRY, FONT_SECTOR);
    packLiterals(imageSector(FONT_SECTOR), font, size);
    free(font);
}

/* A field's window sizes: given only within its table, and a field without
 * room for them is left out of a pack. */
static void windowSizes(const char* dir) {
    static const uint8_t sized[] = {1, 0, 0, 0, 12, 0, 14, 0, 23, 4, 31, 2, 3, 0, 2, 0};
    GtTable t;
    CHECK(gtTableParse(sized, (int)sizeof(sized), &t) && gtTableWindowSizes(&t) == sized + 8);
    t.size = 12; /* to the last size's end, then a byte short */
    CHECK(gtTableWindowSizes(&t) == sized + 8);
    t.size = 11;
    CHECK(gtTableWindowSizes(&t) == NULL);
    /* the texts right after the offsets: the sizes overlap them */
    static const uint8_t overlap[] = {1, 0, 0, 0, 8, 0, 10, 0, 3, 0, 2, 0};
    CHECK(gtTableParse(overlap, (int)sizeof(overlap), &t) && gtTableWindowSizes(&t) == overlap + 8);
    CHECK(gtTableParse(overlap, (int)sizeof(overlap) - 1, &t) && gtTableWindowSizes(&t) == NULL);
    CHECK(!gtTableParse(sized, 6, &t) && gtTableWindowSizes(&t) == NULL && gtTableWindowSizes(NULL) == NULL);

    /* 40 entries of one text, which ends the table: its sizes would be at 84 to 164 */
    uint8_t noRoom[86] = {39};
    for (int i = 0; i < 40; i++) put16(noRoom + 4 + 2 * i, 84);
    noRoom[84] = 3;
    CHECK(gtTableParse(noRoom, (int)sizeof(noRoom), &t) && t.count == 40);

    char path[4096], pdir[4096], why[512];
    makeTextImage();
    imageField(0, noRoom, (int)sizeof(noRoom));
    imageField(1, sized, (int)sizeof(sized));
    imageBattle();
    packFile(dir, "windows.bin", textImage, sizeof(textImage));
    snprintf(path, sizeof(path), "%s/windows.bin", dir);
    snprintf(pdir, sizeof(pdir), "%s/packs/windows", dir);
    GtImage* im = gtImageOpen(path, why, sizeof(why));
    CHECK(im != NULL && !strcmp(gtImageRegion(im), "US") && gtImageDisc(im) == 1);
    CHECK(gameTextExport(im, NULL, pdir, "Windows", NULL, why, sizeof(why)));
    GtPack* pack = gtPackLoad("windows", why, sizeof(why));
    CHECK(pack != NULL);
    int w = 0, h = 0;
    const char* text = gtPackFind(pack, "field/1/1/0", &w, &h);
    CHECK(text != NULL && !strcmp(text, "<close>") && w == 23 && h == 4);
    text = gtPackFind(pack, "field/1/1/1", &w, &h);
    CHECK(text != NULL && !strcmp(text, "<wait>") && w == 31 && h == 2);
    CHECK(gtPackFind(pack, "field/1/0/0", NULL, NULL) == NULL);
    text = gtPackFind(pack, "battle/common/1/1/0", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "+"));
    CHECK(gtPackFind(pack, "battle/event/1/1/0", NULL, NULL) == NULL);
    text = gtPackFind(pack, "battle/event/1/2/0", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "1+2"));
    text = gtPackFind(pack, "battle/event/1/2/1", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "3"));
    gtPackFree(pack);

    /* An older battle.txt has the name alone. A missing line asks for the disc's text. */
    static const char old[] = "@@ battle/common/1/1/0\n+\n";
    packFile(pdir, "battle.txt", old, sizeof old - 1);
    pack = gtPackLoad("windows", why, sizeof why);
    CHECK(pack != NULL);
    text = gtPackFind(pack, "battle/common/1/1/0", NULL, NULL);
    CHECK(text != NULL && !strcmp(text, "+"));
    CHECK(gtPackFind(pack, "battle/event/1/2/0", NULL, NULL) == NULL);
    CHECK(gtPackFind(pack, "battle/event/1/2/1", NULL, NULL) == NULL);
    gtPackFree(pack);
    gtImageClose(im);
}

typedef uint8_t* Unpack(const uint8_t* src, int size, int* outSize);

/* Whether the first `size` bytes of src unpack to exactly these. */
static int unpacksTo(Unpack* unpack, const uint8_t* src, int size, const void* want, int wantSize) {
    int n = -1;
    uint8_t* out = unpack(src, size, &n);
    int same = out != NULL && n == wantSize && !memcmp(out, want, (size_t)wantSize);
    free(out);
    return same;
}

/* Whether they are refused: no buffer, and the size set to 0. */
static int refuses(Unpack* unpack, const uint8_t* src, int size) {
    int n = -1;
    uint8_t* out = unpack(src, size, &n);
    int none = out == NULL && n == 0;
    free(out);
    return none;
}

/* gtLzss on whole and damaged streams. A cut one is a whole one with a short
 * size given: read past that size, it would decode. */
static void lzssStreams(void) {
    /* literals alone, a whole group and two of the next */
    static const uint8_t letters[] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j'};
    uint8_t literals[4 + 1 + 8 + 1 + 2];
    packLiterals(literals, letters, (int)sizeof(letters));
    CHECK(unpacksTo(gtLzss, literals, (int)sizeof(literals), letters, (int)sizeof(letters)));
    for (int size = 0; size < 4; size++) CHECK(refuses(gtLzss, literals, size));
    CHECK(refuses(gtLzss, literals, 4 + 1 + 8));                 /* cut between the groups */
    CHECK(refuses(gtLzss, literals, (int)sizeof(literals) - 1)); /* cut before the last literal */

    /* a copy that reads what it writes: 6 bytes at distance 1 */
    static const uint8_t overlap[] = {8, 0, 0, 0, 0x04, 'a', 'b', 0x01, 0x30};
    CHECK(unpacksTo(gtLzss, overlap, (int)sizeof(overlap), "abbbbbbb", 8));
    /* a copy of 18 bytes where the stated size leaves room for 5 */
    static const uint8_t longCopy[] = {8, 0, 0, 0, 0x08, 'a', 'b', 'c', 0x03, 0xF0};
    CHECK(unpacksTo(gtLzss, longCopy, (int)sizeof(longCopy), "abcabcab", 8));

    /* a stream that ends inside its group, with a reference: 3 bytes at distance 2 */
    uint8_t copy[] = {5, 0, 0, 0, 0x04, 'a', 'b', 0x02, 0x00};
    CHECK(unpacksTo(gtLzss, copy, (int)sizeof(copy), "ababa", 5));
    CHECK(refuses(gtLzss, copy, (int)sizeof(copy) - 1)); /* cut inside the reference */
    copy[7] = 0;
    CHECK(refuses(gtLzss, copy, (int)sizeof(copy))); /* distance 0 */
    copy[7] = 3;
    nameCall("gtLzss", "a distance one past the output"); /* (let through, it reads far outside) */
    CHECK(refuses(gtLzss, copy, (int)sizeof(copy)));

    uint8_t stated[] = {1, 0, 0, 0, 0x00, 'a'};
    CHECK(unpacksTo(gtLzss, stated, (int)sizeof(stated), "a", 1));
    stated[0] = 0;
    CHECK(refuses(gtLzss, stated, (int)sizeof(stated))); /* a stated size of 0 */

    /* one literal, then copies of 18 at distance 1 to a byte past 16 MB: decoded
     * when it states 16 MB, refused when it states that byte too */
    enum { LIMIT = 16 << 20, COPIES = (LIMIT + 17) / 18, ITEMS = 1 + COPIES,
           STREAM = 4 + (ITEMS + 7) / 8 + 1 + 2 * COPIES };
    uint8_t* stream = malloc(STREAM);
    uint8_t* want = malloc(LIMIT);
    CHECK(stream != NULL && want != NULL);
    if (stream != NULL && want != NULL) {
        uint8_t* p = stream + 4;
        *p++ = 0xFE;
        *p++ = 'a';
        for (int i = 1; i < ITEMS; i++, p += 2) {
            if (i % 8 == 0) *p++ = 0xFF;
            put16(p, 0xF001);
        }
        CHECK(p == stream + STREAM);
        memset(want, 'a', LIMIT);
        put32(stream, LIMIT);
        CHECK(unpacksTo(gtLzss, stream, STREAM, want, LIMIT));
        put32(stream, LIMIT + 1);
        CHECK(refuses(gtLzss, stream, STREAM));
    }
    free(stream);
    free(want);
}

/* A 13-byte-glyph font's header; `each`: the bytes +6 counts for a glyph. */
static void j2cHeader(uint8_t* font, int count, int start, int lead, int first, int each) {
    memset(font, 0, 14);
    put16(font, (uint32_t)count);
    put16(font + 2, (uint32_t)start);
    put16(font + 4, (uint32_t)lead);
    put16(font + 6, (uint32_t)((lead - first) * each));
    put16(font + 12, (uint32_t)first);
}

/* gtFontUnpackJ2c on sizes that cut a glyph and on headers with one fault. */
static void j2cFontBounds(void) {
    enum { COUNT = 5, SIZE = 14 + 13 * COUNT, FOUR = 14 + 13 * 4 };
    uint8_t font[SIZE] = {0}, want[14 + 22 * COUNT] = {0};
    j2cHeader(font, COUNT, 14, 0x12, 0x10, 13);
    j2cHeader(want, COUNT, 14, 0x12, 0x10, 22);
    for (int g = 0; g < COUNT; g++) {
        for (int r = 0; r < 10; r++) { /* (the eleventh row stays empty) */
            int low = g * 40 + r * 3 + 1, high = (g + r) & 3;
            uint8_t* group = font + 14 + 13 * g + r / 4 * 5;
            group[0] |= (uint8_t)(high << (2 * (r % 4)));
            group[1 + r % 4] = (uint8_t)low;
            put16(want + 14 + 22 * g + 2 * r, (uint32_t)(low | high << 14));
        }
    }
    CHECK(unpacksTo(gtFontUnpackJ2c, font, SIZE, want, 14 + 22 * COUNT));
    /* four glyphs, then none, 1 and 12 bytes of the fifth, which are dropped */
    CHECK(unpacksTo(gtFontUnpackJ2c, font, FOUR, want, 14 + 22 * 4));
    CHECK(unpacksTo(gtFontUnpackJ2c, font, FOUR + 1, want, 14 + 22 * 4));
    CHECK(unpacksTo(gtFontUnpackJ2c, font, FOUR + 12, want, 14 + 22 * 4));

    CHECK(refuses(gtFontUnpackJ2c, font, 13)); /* less than the header */
    j2cHeader(font, COUNT, 13, 0x12, 0x10, 13);
    CHECK(refuses(gtFontUnpackJ2c, font, SIZE)); /* the glyphs inside the header */
    j2cHeader(font, COUNT, SIZE, 0x12, 0x10, 13);
    CHECK(refuses(gtFontUnpackJ2c, font, SIZE)); /* the glyphs at the end */
    j2cHeader(font, COUNT, 14, 0x10, 0x10, 13);
    CHECK(refuses(gtFontUnpackJ2c, font, SIZE)); /* no code before the lead */
    j2cHeader(font, COUNT, 14, 0x100, 0x10, 13);
    CHECK(refuses(gtFontUnpackJ2c, font, SIZE)); /* a lead that is no byte */
    j2cHeader(font, COUNT, 14, 0x12, 0x10, 13);
    CHECK(unpacksTo(gtFontUnpackJ2c, font, SIZE, want, 14 + 22 * COUNT)); /* the header put back */
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: gametexttest DIR [US-DISC1 [JP-DISC1 [ATELIER-DISC1|- [HELSIONIUM-DISC1]]]]\n");
        return 2;
    }
    SDL_CreateDirectory(argv[1]);
    fonts();
    fontSnapshots();
    blankWithoutCode();
    j2cFont();
    j2cFontBounds();
    lzssStreams();
    tables();
    packs(argv[1]);
    ownFont(argv[1]);
    markedPack(argv[1]);
    brokenUtf8(argv[1]);
    repeatedKeys(argv[1]);
    windowSizes(argv[1]);
    proportionalPrint();
    pictureSnapshots();
    pictureBounds();
    picturePngs(argv[1]);
    statusLabels();
    otherButtonsTable();
    for (int i = 2; i < argc && i <= 3; i++) roundTrip(argv[1], argv[i]); /* US disc 1, JP disc 1 */
    if (argc > 3) releaseTables(argv[2], argv[3]);
    if (argc > 3) otherButtonsDiscs(argv[1], argv[2], argv[3], argc > 5 ? argv[5] : NULL);
    if (argc > 2) pictureExport(argv[1], argv[2], argc > 4 && strcmp(argv[4], "-") ? argv[4] : NULL);
    if (argc > 5) germanStatus(argv[1], argv[2], argv[3], argv[5]);
    snapshotCapacity();
    printf("gametexttest: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
