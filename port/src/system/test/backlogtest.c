/* The dialogue backlog's capture (xg-htn.57; system/backlog.c), linked whole
 * with the settings, fed the printer's calls as src/main/dialog.c makes them
 * (pcBacklogText at a text's start, pcBacklogLine for each glyph drawn into
 * the window's line image: 13 rows of 4-bit pixels, the even line of a pair
 * in bits 0-1, the odd one in bits 2-3). No disc and no game.
 *
 *   - off (the default): nothing kept, no controls, Select the game's;
 *   - an entry from a text's first glyph: a row per printed line, the
 *     line's pixels as printed (its pair half), nothing past the glyphs;
 *   - the same text again right after itself is kept once; a window that
 *     prints nothing leaves nothing; two windows print side by side;
 *   - the screens: field, world map and battle kept, the menus, Battling and
 *     the extras' worlds not; the port's own prompts never;
 *   - captions: each new one once;
 *   - the other reading of a room, battle or place, including through
 *     a live swap, a page turn, missing counterparts and ring wrap;
 *   - portraits: a field window's face kept with its text, pixel for pixel
 *     from a synthetic VRAM page and CLUT (mirrored when drawn on the right,
 *     from the texel after the quad's u0, the first it draws), copied once
 *     per portrait and reused, none without one, cleared with the backlog; a
 *     portrait set's picture in VRAM's place (not with the texture pack
 *     appearance or replacements withheld); after the player switches the
 *     set, or turns its pictures off or on by either of those two, the face
 *     made again, in place;
 *   - a battle's portraits: kept from the battle's one place in VRAM and its
 *     CLUT, though the next line's picture is uploaded over it; mirrored (from
 *     u0 itself); none for a line without one; the same id on the field a face
 *     of its own;
 *   - the newest BACKLOG_ENTRIES kept; off forgets them;
 *   - the controls: Select+Square (not with Start), H, and Select held as
 *     the port's chord button where text is kept, including when ownership
 *     overlaps with save-state shortcuts.
 */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/dialog.h"
#include "pc_backlog.h"
#include "pc_photo.h"
#include "gpu/portrait_pack.h"
#include "gpu/texture.h"
#include "pc_wide.h"
#include "system/backlog.h"
#include "system/gametext.h"
#include "system/secondtext.h"
#include "system/selectchord.h"
#include "system/settings.h"
#include "system/statepad.h"

static int checks;
static const char* context = ""; /* which turn of a loop a failure is from */
#define CHECK_CONTEXT fputs(context, stderr)
#include "test/check.h"

/* What backlog.c reads of the game and the port. */
uint16_t fontPalettes[32];
static int kind = PC_WIDE_FIELD, world;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
int pcWideGetMode(void) { return kind; }
int hwInWorld(void) { return world; }
static int requests;
void uiRequestBacklog(void) { requests++; }

static int statePadOwnsSelect;
int statePadHoldsSelect(void) { return statePadOwnsSelect; }

/* VRAM as gpuReadVram gives it: a synthetic portrait page and CLUT rows. */
static uint16_t vram[512 * 1024];
static int vramReads;
void gpuReadVram(uint16_t* dst) {
    vramReads++;
    if (dst != NULL) memcpy(dst, vram, sizeof vram);
}

/* A portrait set (port/src/gpu/portrait_pack.c) as the backlog asks it: the
 * keys stand in as the request's place and CLUT (the real ones hash the same
 * VRAM), one picture at 2x for portrait (u packU, v 0x80, CLUT row 0xE2),
 * none for the rest; the texture pack appearance and the A/B comparison as
 * set here. */
static int packOn, usePack, shown = 1, packAsks;
static unsigned packU = 0x80;
static int askedU = -1; /* the last request's u */
static uint8_t packRgba[128 * 128 * 4];
/* The sets' generation, moved by a switch or reload (portraitPackReload). */
static uint64_t packGeneration = 1;
void portraitPackStats(PortraitPackStats* out) {
    memset(out, 0, sizeof *out);
    out->generation = packGeneration;
}
int textureUsePack(int k) { return k == PC_TEX_PORTRAIT && usePack; }
int textureReplacementsShown(void) { return shown; }
uint64_t textureTexelKeyIn(const uint16_t* v, TextureRequest r) {
    askedU = r.u;
    return v == NULL || r.w != 64 || r.h != 64 || (r.tpage & 0x180) != 0x80 ? 0 : (uint64_t)r.u << 8 | (uint64_t)r.v;
}
uint64_t texturePaletteKeyIn(const uint16_t* v, uint16_t clut, int size) {
    return v == NULL || size != 256 ? 0 : clut;
}
int portraitPackImage(uint64_t texel, uint64_t palette, PortraitImage* out) {
    packAsks++;
    memset(out, 0, sizeof *out);
    if (!packOn || texel != (packU << 8 | 0x80u) || palette != (0xE2u << 6)) return 0;
    *out = (PortraitImage){packRgba, 128, 2, 1};
    return 1;
}
/* The picture: texel (x, y) of the 128 px image, alpha 0 on the top row;
 * `set` tells one set's picture from another's. */
static void fillPack(unsigned set) {
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            uint8_t* p = packRgba + ((size_t)y * 128 + x) * 4;
            p[0] = (uint8_t)x;
            p[1] = (uint8_t)y;
            p[2] = (uint8_t)((unsigned)(x ^ y) + set);
            p[3] = y == 0 ? 0 : (x & 1) ? 128 : 255;
        }
    }
}
/* The face the backlog keeps from it: each 2x2 block's top left. */
static int packMatches(const uint32_t* face, int mirrored) {
    for (int y = 0; y < BACKLOG_FACE; y++) {
        for (int x = 0; x < BACKLOG_FACE; x++) {
            const uint8_t* s = packRgba + ((size_t)y * 2 * 128 + (size_t)x * 2) * 4;
            uint32_t want = s[3] ? (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24 : 0;
            if (face[y * BACKLOG_FACE + (mirrored ? BACKLOG_FACE - 1 - x : x)] != want) return 0;
        }
    }
    return 1;
}

/* The field's portrait page (0x2C0, 0x100, 8-bit) and CLUT rows 0xE0 + n, as
 * f_8007DCF8.c sets the quad: GetTPage(1, 0, 0x2C0, 0x100), GetClut(0, row). */
#define FACE_TPAGE ((1u << 7) | (0x100u / 256) << 4 | (0x2C0u / 64))
#define FACE_CLUT(row) ((unsigned)(row) << 6)
static unsigned texel(int u, int v) { return (unsigned)(u * 3 + v * 7) & 0xFF; }
static uint16_t clutColour(int row, unsigned index) {
    return index == 0 ? 0 : (uint16_t)(((index * 5 + (unsigned)row) & 0x7FFF) | 1);
}
static void fillVram(void) {
    for (int v = 0; v < 256; v++) {
        for (int u = 0; u < 256; u += 2) {
            vram[(0x100 + v) * 1024 + 0x2C0 + u / 2] = (uint16_t)(texel(u, v) | texel(u + 1, v) << 8);
        }
    }
    for (int row = 0xE0; row < 0xE6; row++) {
        for (unsigned i = 0; i < 256; i++) vram[row * 1024 + i] = clutColour(row, i);
    }
}
static uint32_t expectRgba(uint16_t c) {
    if (c == 0) return 0;
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u;
}
/* The face at (u0, v0) through CLUT row `row`, mirrored or not, pixel for pixel. */
static int faceMatches(const uint32_t* face, int u0, int v0, int row, int mirrored) {
    for (int y = 0; y < BACKLOG_FACE; y++) {
        for (int x = 0; x < BACKLOG_FACE; x++) {
            uint32_t want = expectRgba(clutColour(row, texel((u0 + x) & 255, (v0 + y) & 255)));
            if (face[y * BACKLOG_FACE + (mirrored ? BACKLOG_FACE - 1 - x : x)] != want) return 0;
        }
    }
    return 1;
}

/* The battle's portrait (be_801E5160.c): one 64x64 8-bit picture at 0x3C0,
 * 0x100 and its CLUT at 0, 0x1D0, each line's uploaded over the last's;
 * `picture` tells one upload from another. */
#define BATTLE_TPAGE ((1u << 7) | (0x100u / 256) << 4 | (0x3C0u / 64))
#define BATTLE_CLUT FACE_CLUT(0x1D0)
static unsigned battleTexel(int picture, int u, int v) { return (unsigned)(u * 5 + v * 11 + picture * 29) & 0xFF; }
static void uploadBattle(int picture) {
    for (int v = 0; v < 64; v++) {
        for (int u = 0; u < 64; u += 2) {
            vram[(0x100 + v) * 1024 + 0x3C0 + u / 2] =
                (uint16_t)(battleTexel(picture, u, v) | battleTexel(picture, u + 1, v) << 8);
        }
    }
    for (unsigned i = 0; i < 256; i++) vram[0x1D0 * 1024 + i] = clutColour(0x1D0 + picture, i);
}
static int battleFaceMatches(const uint32_t* face, int picture, int mirrored) {
    for (int y = 0; y < BACKLOG_FACE; y++) {
        for (int x = 0; x < BACKLOG_FACE; x++) {
            uint32_t want = expectRgba(clutColour(0x1D0 + picture, battleTexel(picture, x, y)));
            if (face[y * BACKLOG_FACE + (mirrored ? BACKLOG_FACE - 1 - x : x)] != want) return 0;
        }
    }
    return 1;
}

#define STRIDE 16 /* halfwords a row: 64 pixels */
typedef struct {
    DialogWindow18 window;
    uint16_t image[13 * STRIDE];
} Window;

/* A glyph `width` units (4 pixels each) wide at `x` on `line`: its pixels
 * value v (1 letter, 2 outline) in the pair half `odd`, the other half
 * left as it was. */
static void glyph(Window* w, int x, int width, int line, int odd, unsigned v) {
    for (int y = 0; y < 13; y++) {
        for (int p = x * 4; p < (x + width) * 4; p++) {
            uint16_t* word = &w->image[y * STRIDE + p / 4];
            int shift = (p & 3) * 4 + (odd ? 2 : 0);
            *word = (uint16_t)((*word & ~(3u << shift)) | ((((unsigned)p + (unsigned)y) % 2 ? v : 0) << shift));
        }
    }
    pcBacklogLine(w, w->image, STRIDE, x, width, line, odd);
}

static unsigned pixel(const BacklogEntry* e, int row, int y, int x) {
    return e->pixels[(size_t)(row * BACKLOG_LINE + y) * e->stride + x];
}

/* A text of `rows` lines of `glyphs` glyphs each, every glyph's value v. */
static void text(Window* w, int rows, int glyphs, unsigned v) {
    pcBacklogText(w);
    for (int r = 0; r < rows; r++) {
        for (int g = 0; g < glyphs; g++) glyph(w, g * 2, 2, r % 4, r % 2, v);
    }
}

static int newest(BacklogEntry* e) {
    return backlogGet(backlogCount() - 1, e);
}

/* The text reader lends one buffer, just like the game. The real page
 * layout and drawing code runs on the captured copy. */
s32 fieldMapNumber = 0x4000 + 123;
static const char* second = "";
static int online, reads, missing, scriptLine, wrong, waits, before;
static u8 start[8];
static SecondItem letters[96];
const char* secondTextSource(void) { return second; }
int pcGameTextDiscDialogue(void) { return online; }
int gtCurrentDisc(void) { return 2; }
const u8* gameTextWindowStart(const void* window, int* age) {
    (void)window;
    (void)age;
    return start;
}
int gameTextWindowLine(const void* window, const u8* text, int* table) {
    (void)window;
    *table = kind == PC_WIDE_FIELD ? SECOND_ROOM : kind == PC_WIDE_BATTLE ? SECOND_BATTLE : SECOND_PLACE;
    return text == start ? scriptLine : -1;
}
int gameTextPageBreaks(const u8* text, const u8* at, int* passed) {
    if (text != start || at != start + before) wrong++;
    *passed = before;
    return waits;
}
static int translate(const char* source, int line, const SecondValues* values, SecondLine* out) {
    reads++;
    if (line != scriptLine || values->m70_vars[0] != 12345 || values->m70_vars[3] != -12 ||
        values->m80_stringRef != 0x123) wrong++;
    if (missing) return 0;
    int n = !strcmp(source, "disc") ? 2 : 4;
    if (line == 9) n = 84;
    for (int i = 0; i < n; i++) {
        letters[i] = (SecondItem){.width = 2, .character = 'A'};
        letters[i].rows[4] = (uint16_t)(0x7C ^ (line & 3));
    }
    if (waits) letters[1] = (SecondItem){.kind = SECOND_WAIT};
    *out = (SecondLine){.items = letters, .count = n};
    return 1;
}
int gameTextSecondLine(const char* src, int disc, int room, int line, const SecondValues* v, SecondLine* out) {
    if (disc != 2 || room != 123 || kind != PC_WIDE_FIELD) wrong++;
    return translate(src, line, v, out);
}
int gameTextSecondTable(const char* src, int table, int line, const SecondValues* v, SecondLine* out) {
    if (kind == PC_WIDE_FIELD || table != (kind == PC_WIDE_BATTLE ? SECOND_BATTLE : SECOND_PLACE)) wrong++;
    return translate(src, line, v, out);
}

static int readings(void) {
    static Window w;
    w.window = (DialogWindow18){.m1C_currentStringToPrint = start, .m70_vars = {12345, 0, 0, -12},
                                .m80_stringRef = 0x123};
    BacklogEntry a, b, original;
    kind = PC_WIDE_FIELD;
    second = "other";
    pcBacklogPortrait(&w, 2, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    second = "disc"; /* swap during the opening animation, before the first glyph */
    text(&w, 1, 1, 1);
    kind = PC_WIDE_BATTLE;
    pcBacklogPortrait(&w, -1, 0, 0, 0, 0, 0);
    text(&w, 1, 2, 2);
    kind = PC_WIDE_WORLDMAP;
    second = "other"; /* swap back */
    text(&w, 1, 3, 1);
    CHECK(reads == 3 && !wrong && backlogCount() == 3);
    memset(letters, 0, sizeof letters);
    unsigned revision = settingsRevision();
    for (int i = 0; i < 3; i++) {
        CHECK(backlogGet(i, &original));
        CHECK(backlogRead(i, "disc", 288, &a) && backlogRead(i, "other", 288, &b));
        CHECK((a.pixels == original.pixels) == (i != 1));
        CHECK((b.pixels == original.pixels) == (i == 1));
        const BacklogEntry* alt = i == 1 ? &a : &b;
        CHECK(alt->made == original.made && alt->serial == original.serial && alt->kind == original.kind);
        CHECK(alt->face == original.face && alt->body == original.body && alt->outline == original.outline);
        CHECK(alt->rows == 1 && alt->stride == (i ? 288 : 288 - BACKLOG_FACE_TEXT));
        CHECK(pixel(alt, 0, 5, 3) && (pixel(alt, 0, 5, 27) != 0) == (i != 1));
        CHECK(backlogRead(i, "pack:unknown", 288, &a) && a.pixels == original.pixels);
    }
    CHECK(reads == 3 && settingsRevision() == revision);
    CHECK(backlogNewest(1, &a) && backlogGet(1, &b) && a.pixels == b.pixels);
    CHECK(!backlogRead(-1, "disc", 288, &a) && !backlogRead(3, "disc", 288, &a));

    /* Nothing past the next wait, even with a swap mid-line. */
    kind = PC_WIDE_FIELD;
    waits = 1;
    text(&w, 1, 1, 1);
    CHECK(backlogRead(3, "other", 288, &a) && a.rows == 1 && a.stride == 288);
    second = "disc";
    before = 1;
    w.window.m10_flags = 0x80;
    w.window.m20_savedString = start + 1;
    glyph(&w, 0, 2, 0, 0, 1);
    CHECK(backlogRead(3, "other", 288, &a) && a.rows == 2 && pixel(&a, 1, 5, 3));
    CHECK(backlogRead(3, "disc", 288, &a) && a.rows == 2 && a.stride == STRIDE * 4);
    CHECK(reads == 4 && !wrong);
    waits = before = w.window.m10_flags = 0;
    scriptLine = 9;
    second = "pack:sample";
    text(&w, 1, 2, 1);
    CHECK(backlogRead(4, second, 288, &a) && a.rows >= 3);
    CHECK(backlogRead(4, second, 160, &b) && b.rows > a.rows);
    CHECK(backlogRead(4, second, 288, &b) && b.rows == a.rows);

    /* Unknown, absent or disabled translations leave the printer's copy. */
    scriptLine = -1;
    text(&w, 1, 3, 1);
    scriptLine = 1;
    missing = 1;
    text(&w, 1, 4, 1);
    missing = 0;
    online = 1;
    text(&w, 1, 5, 1);
    online = 0;
    backlogCaption("Caption");
    CHECK(reads == 6 && backlogCount() == 9 && !wrong);
    for (int i = 5; i < 9; i++) {
        CHECK(backlogRead(i, second, 288, &a) && backlogGet(i, &b));
        CHECK(a.pixels == b.pixels && a.text == b.text);
    }
    /* Three printed pages, two translated. Don't reveal the ending at
     * the first prompt just because the number of breaks differs. */
    waits = 2;
    text(&w, 1, 1, 1);
    CHECK(backlogRead(9, second, 288, &a) && a.rows == 1 && a.stride == 288);
    before = 2;
    w.window.m1C_currentStringToPrint = start + before;
    glyph(&w, 0, 2, 0, 0, 1);
    CHECK(backlogRead(9, second, 288, &a) && a.rows == 2 && !wrong);
    waits = before = 0;
    w.window.m1C_currentStringToPrint = start;
    /* Identical printed lines may have different counterparts. A real
     * repeat is still dropped, and the surviving pair wraps together. */
    backlogClear();
    for (int i = 0; i <= BACKLOG_ENTRIES; i++) {
        scriptLine = i % 2;
        text(&w, 1, 2, 1);
    }
    pcBacklogText(&w);
    CHECK(backlogCount() == BACKLOG_ENTRIES && !wrong);
    CHECK(backlogRead(0, second, 288, &a) && backlogRead(1, second, 288, &b));
    CHECK(memcmp(a.pixels, b.pixels, (size_t)BACKLOG_LINE * a.stride));
    backlogClear();
    text(&w, 1, 2, 1);
    text(&w, 1, 2, 1);
    pcBacklogText(&w);
    CHECK(backlogCount() == 1);
    second = "";
    backlogClear();
    return 0;
}

int main(void) {
    SDL_setenv_unsafe("XG_SETTINGS", "none", 1);
    SDL_unsetenv_unsafe("XG_DIALOGUE_BACKLOG");
    fontPalettes[1] = 0x7FFF;
    fontPalettes[2] = 0x2108;
    static Window a, b, c;
    BacklogEntry e;

    /* Off: nothing kept, no controls. */
    CHECK(backlogChosen() == 0);
    text(&a, 2, 3, 1);
    CHECK(backlogCount() == 0);
    backlogCaption("A caption");
    CHECK(backlogCount() == 0);
    backlogPad(0x0180);
    backlogPad(0);
    CHECK(requests == 0 && backlogKey(SDL_SCANCODE_H, 0) == 0 && requests == 0);
    CHECK(backlogHoldsSelect() == 0);

    /* On: a text's rows, as printed. */
    backlogSetChosen(1);
    CHECK(backlogChosen() == 1 && backlogHoldsSelect() == 1);
    pcBacklogText(&a);
    CHECK(backlogCount() == 0); /* nothing printed yet */
    /* The photo sees the first line, then borrows the window for a prompt.
     * Neither may reach the game's log or change the window's track. */
    drawing = 1;
    glyph(&a, 0, 2, 0, 0, 1);
    glyph(&a, 2, 3, 0, 0, 2);
    pcBacklogIgnore(&a);
    backlogCaption("A caption");
    drawing = 0;
    CHECK(backlogCount() == 0);
    glyph(&a, 0, 2, 0, 0, 1);
    drawing = 1;
    pcBacklogText(&a);
    drawing = 0;
    glyph(&a, 2, 3, 0, 0, 2);
    CHECK(backlogCount() == 1 && newest(&e) && e.rows == 1 && e.width == 20);
    glyph(&a, 0, 1, 1, 1, 1); /* the next line: its pair's odd half */
    a.image[5 * STRIDE + 10] = 0xFFFF; /* stale pixels past the glyphs (an earlier text's) */
    glyph(&a, 1, 1, 1, 1, 1);
    CHECK(backlogCount() == 1 && newest(&e));
    CHECK(e.kind == BACKLOG_FIELD && e.rows == 2 && e.width == 20 && e.stride == STRIDE * 4 && e.text == NULL);
    CHECK(e.body == 0x7FFF && e.outline == 0x2108);
    CHECK(pixel(&e, 0, 0, 1) == 1 && pixel(&e, 0, 0, 0) == 0 && pixel(&e, 0, 1, 0) == 1); /* (x + y) odd: the value */
    CHECK(pixel(&e, 0, 0, 9) == 2 && pixel(&e, 0, 1, 9) == 0);
    CHECK(pixel(&e, 1, 0, 1) == 1 && pixel(&e, 1, 0, 2) == 0 && pixel(&e, 1, 1, 2) == 1); /* the odd half */
    for (int x = 8; x < 64; x++) CHECK(pixel(&e, 1, 5, x) == 0); /* nothing past the glyphs */
    CHECK(pixel(&e, 0, 5, 40) == 0 && pixel(&e, 1, 12, 8) == 0);

    /* The same text again: kept once. Another: kept. A window that prints
     * nothing: nothing. */
    text(&a, 2, 3, 1);
    text(&a, 2, 3, 1);
    pcBacklogText(&a);
    int n = backlogCount();
    CHECK(n == 2); /* the first entry differs (its glyphs' widths and values) */
    text(&a, 3, 2, 2);
    pcBacklogText(&a);
    CHECK(backlogCount() == 3 && newest(&e) && e.rows == 3);
    pcBacklogText(&b);
    pcBacklogText(&b);
    CHECK(backlogCount() == 3);
    /* A text said again later, after another, is kept again. */
    text(&a, 2, 3, 1);
    pcBacklogText(&a);
    CHECK(backlogCount() == 4);

    /* Two windows side by side: each its own entry and rows. */
    pcBacklogText(&a);
    pcBacklogText(&b);
    glyph(&a, 0, 2, 0, 0, 1);
    glyph(&b, 0, 2, 0, 0, 2);
    glyph(&a, 0, 2, 1, 1, 1);
    glyph(&b, 2, 2, 0, 0, 2);
    CHECK(backlogCount() == 6);
    BacklogEntry ea, eb;
    CHECK(backlogGet(4, &ea) && backlogGet(5, &eb));
    CHECK(ea.rows == 2 && ea.width == 8 && eb.rows == 1 && eb.width == 16);

    /* The screens. */
    static const int keptKinds[] = {PC_WIDE_FIELD, PC_WIDE_WORLDMAP, PC_WIDE_BATTLE};
    static const int keptAs[] = {BACKLOG_FIELD, BACKLOG_WORLDMAP, BACKLOG_BATTLE};
    for (int i = 0; i < 3; i++) {
        kind = keptKinds[i];
        n = backlogCount();
        text(&c, 1, 1 + i, 1);
        CHECK(backlogCount() == n + 1 && newest(&e) && e.kind == keptAs[i]);
        CHECK(backlogHoldsSelect() == 1);
    }
    static const int notKept[] = {PC_WIDE_KERNEL, PC_WIDE_MENU, PC_WIDE_BATTLING, PC_WIDE_MOVIE};
    for (int i = 0; i < 4; i++) {
        kind = notKept[i];
        n = backlogCount();
        text(&c, 1, 5, 2);
        CHECK(backlogCount() == n && backlogHoldsSelect() == 0);
    }
    kind = PC_WIDE_FIELD;
    world = 1; /* an extras sandbox */
    n = backlogCount();
    text(&c, 1, 5, 2);
    CHECK(backlogCount() == n && backlogHoldsSelect() == 0);
    world = 0;
    pcBacklogIgnore(&b); /* the port's prompt */
    text(&b, 2, 2, 2);
    text(&b, 1, 4, 1);
    CHECK(backlogCount() == n);
    text(&c, 1, 6, 2);
    CHECK(backlogCount() == n + 1);
    /* one of the field's windows borrowed for a prompt: the game's again once the field creates it anew */
    n = backlogCount();
    pcBacklogPortrait(&c, -1, 0, 0, 0, 0, 0);
    pcBacklogIgnore(&c);
    text(&c, 1, 7, 2);
    CHECK(backlogCount() == n);
    pcBacklogPortrait(&c, -1, 0, 0, 0, 0, 0);
    text(&c, 1, 8, 2);
    CHECK(backlogCount() == n + 1);

    /* Captions: each new one once. */
    n = backlogCount();
    backlogCaption("We'll meet again.");
    backlogCaption("We'll meet again.");
    CHECK(backlogCount() == n + 1 && newest(&e) && e.kind == BACKLOG_MOVIE && e.pixels == NULL);
    CHECK(strcmp(e.text, "We'll meet again.") == 0);
    backlogCaption(NULL);
    backlogCaption("We'll meet again."); /* the same one again right after: once */
    CHECK(backlogCount() == n + 1);
    backlogCaption("");
    backlogCaption("Fei!");
    CHECK(backlogCount() == n + 2 && newest(&e) && strcmp(e.text, "Fei!") == 0);

    /* The newest BACKLOG_ENTRIES. */
    for (int i = 0; i < BACKLOG_ENTRIES + 40; i++) {
        pcBacklogText(&c);
        for (int g = 0; g <= i % 14; g++) glyph(&c, g, 1, 0, 0, 1 + (unsigned)(i / 14) % 2);
    }
    pcBacklogText(&c);
    CHECK(backlogCount() == BACKLOG_ENTRIES);
    BacklogEntry first, last;
    CHECK(backlogGet(0, &first) && newest(&last) && last.serial - first.serial == BACKLOG_ENTRIES - 1);
    CHECK(!backlogGet(BACKLOG_ENTRIES, &e) && !backlogGet(-1, &e));

    /* Retained captions in chronological order, before and after wrap. */
    backlogClear();
    char caption[16];
    for (int i = 0; i < BACKLOG_ENTRIES; i++) {
        snprintf(caption, sizeof caption, "c%03d", i);
        backlogCaption(caption);
    }
    CHECK(backlogCount() == BACKLOG_ENTRIES);
    uint32_t firstSerial = 0;
    for (int i = 0; i < BACKLOG_ENTRIES; i++) {
        snprintf(caption, sizeof caption, "c%03d", i);
        CHECK(backlogGet(i, &e) && e.kind == BACKLOG_MOVIE && e.pixels == NULL);
        CHECK(e.text != NULL && strcmp(e.text, caption) == 0);
        if (i == 0) firstSerial = e.serial;
        else CHECK(e.serial == firstSerial + (uint32_t)i);
    }

    snprintf(caption, sizeof caption, "c%03d", BACKLOG_ENTRIES);
    backlogCaption(caption);
    CHECK(backlogCount() == BACKLOG_ENTRIES);
    for (int i = 0; i < BACKLOG_ENTRIES; i++) {
        snprintf(caption, sizeof caption, "c%03d", i + 1);
        CHECK(backlogGet(i, &e) && e.kind == BACKLOG_MOVIE && e.pixels == NULL);
        CHECK(e.text != NULL && strcmp(e.text, caption) == 0);
        CHECK(e.serial == firstSerial + (uint32_t)i + 1);
    }

    /* The newest, from the other end: up to BACKLOG_NEWEST of them. */
    for (int back = 0; back < BACKLOG_NEWEST; back++) {
        BacklogEntry same;
        CHECK(backlogNewest(back, &e) && backlogGet(BACKLOG_ENTRIES - 1 - back, &same) && e.serial == same.serial);
        CHECK(e.text == same.text && e.kind == BACKLOG_MOVIE && e.story == -1 && e.room == -1);
    }
    CHECK(!backlogNewest(BACKLOG_NEWEST, &e) && !backlogNewest(-1, &e) && !backlogNewest(0, NULL));
    backlogClear();
    CHECK(!backlogNewest(0, &e));
    text(&a, 2, 3, 1);
    CHECK(backlogNewest(0, &e) && e.rows == 2 && e.story == -1 && e.room == -1 && !backlogNewest(1, &e));
    /* A text said twice is dropped and its serial used again; `made` tells the two apart. */
    text(&a, 2, 3, 1);
    CHECK(backlogCount() == 2 && backlogNewest(0, &e));
    uint32_t droppedSerial = e.serial, droppedMade = e.made;
    text(&a, 1, 5, 2);
    CHECK(backlogCount() == 2 && backlogNewest(0, &e) && e.serial == droppedSerial && e.made == droppedMade + 1);
    CHECK(backlogNewest(1, &e) && e.serial == droppedSerial - 1 && e.made == droppedMade - 1);

    /* Portraits: a field window's face kept with its text, copied once per
     * portrait, none for a window without one; cleared with the backlog. */
    backlogClear();
    fillVram();
    kind = PC_WIDE_FIELD;
    static Window fa, fb;
    CHECK(backlogFaceCount() == 0);
    pcBacklogPortrait(&fa, 0x12, 0x40, 0x00, FACE_CLUT(0xE1), FACE_TPAGE, 0);
    drawing = 1;
    pcBacklogPortrait(&fa, -1, 0, 0, 0, 0, 0);
    drawing = 0;
    pcBacklogText(&fa);
    CHECK(vramReads == 0); /* not before the text prints */
    glyph(&fa, 0, 2, 0, 0, 1);
    CHECK(backlogCount() == 1 && newest(&e) && e.portrait == 0x12 && e.face != NULL);
    CHECK(vramReads == 1 && backlogFaceCount() == 1);
    CHECK(faceMatches(e.face, 0x40, 0x00, 0xE1, 0));
    const uint32_t* first12 = e.face;
    /* A window without one: none, and its text as before. */
    pcBacklogPortrait(&fb, -1, 0, 0, FACE_CLUT(0xE0), FACE_TPAGE, 0);
    text(&fb, 1, 3, 2);
    CHECK(backlogCount() == 2 && newest(&e) && e.portrait == -1 && e.face == NULL && e.rows == 1);
    CHECK(vramReads == 1 && backlogFaceCount() == 1);
    /* The same portrait again, another text: the face copied before, reused. */
    text(&fa, 2, 2, 1);
    CHECK(backlogCount() == 3 && newest(&e) && e.portrait == 0x12 && e.face == first12);
    CHECK(vramReads == 1 && backlogFaceCount() == 1);
    /* The same portrait drawn on the window's right (mirrored, the other CLUT half): its own copy. The
     * quad's u0 is its right edge, 64 pixels from u0 + 64 at its left: it draws texels 64 to 127. */
    pcBacklogPortrait(&fb, 0x12, 63, 0x40, FACE_CLUT(0xE4), FACE_TPAGE, 1);
    text(&fb, 1, 2, 2);
    CHECK(newest(&e) && e.portrait == 0x12 && e.face != first12 && faceMatches(e.face, 64, 0x40, 0xE4, 1));
    CHECK(vramReads == 2 && backlogFaceCount() == 2);
    /* The same words with and without the face are two texts. */
    pcBacklogPortrait(&fa, -1, 0, 0, 0, FACE_TPAGE, 0);
    text(&fa, 1, 2, 2);
    CHECK(newest(&e) && e.face == NULL && backlogCount() == 5);
    /* Not on the world map (only the field's and the battle's windows report one). */
    kind = PC_WIDE_WORLDMAP;
    pcBacklogPortrait(&fa, 0x30, 0x40, 0x40, FACE_CLUT(0xE3), FACE_TPAGE, 0);
    text(&fa, 1, 4, 1);
    CHECK(newest(&e) && e.kind == BACKLOG_WORLDMAP && e.face == NULL && e.portrait == -1 && vramReads == 2);
    CHECK(backlogCount() == 6); /* the face-less one stayed beside its twin with a face */
    kind = PC_WIDE_FIELD;
    /* Cleared with the backlog: copied afresh after. */
    backlogClear();
    CHECK(backlogCount() == 0 && backlogFaceCount() == 0);
    pcBacklogPortrait(&fa, 0x12, 0x40, 0x00, FACE_CLUT(0xE1), FACE_TPAGE, 0);
    text(&fa, 1, 1, 1);
    CHECK(newest(&e) && e.portrait == 0x12 && vramReads == 3 && backlogFaceCount() == 1);
    CHECK(faceMatches(e.face, 0x40, 0x00, 0xE1, 0));
    /* Captions have none. */
    backlogCaption("A face-less line.");
    CHECK(newest(&e) && e.portrait == -1 && e.face == NULL);

    /* A battle's story lines, as battleEvent_DisplayDialog reports them: the
     * face from the battle's place in VRAM through its CLUT. */
    backlogClear();
    kind = PC_WIDE_BATTLE;
    static Window ba;
    int battleReads = vramReads;
    uploadBattle(1);
    pcBacklogPortrait(&ba, 0x12, 0, 0, BATTLE_CLUT, BATTLE_TPAGE, 0);
    pcBacklogText(&ba);
    CHECK(vramReads == battleReads); /* not before the text prints */
    glyph(&ba, 0, 2, 0, 0, 1);
    CHECK(backlogCount() == 1 && newest(&e) && e.kind == BACKLOG_BATTLE && e.portrait == 0x12 && e.face != NULL);
    CHECK(vramReads == battleReads + 1 && backlogFaceCount() == 1 && battleFaceMatches(e.face, 1, 0));
    const uint32_t* battle12 = e.face;
    /* Mirrored on the window's right, from a file of its own: flipped, and
     * the first line's face as it was though its picture is gone from VRAM. */
    uploadBattle(2);
    pcBacklogPortrait(&ba, 0x12, 0, 0, BATTLE_CLUT, BATTLE_TPAGE, 1);
    text(&ba, 1, 2, 2);
    CHECK(newest(&e) && e.kind == BACKLOG_BATTLE && e.portrait == 0x12 && e.face != battle12);
    CHECK(battleFaceMatches(e.face, 2, 1) && !battleFaceMatches(e.face, 2, 0) && battleFaceMatches(battle12, 1, 0));
    CHECK(askedU == 0); /* the battle's mirrored quad starts at u0 itself: a set's picture is asked for there */
    CHECK(vramReads == battleReads + 2 && backlogFaceCount() == 2);
    /* The next line without one (-1): none, not the last one's. */
    pcBacklogPortrait(&ba, -1, 0, 0, BATTLE_CLUT, BATTLE_TPAGE, 0);
    text(&ba, 1, 3, 1);
    CHECK(backlogCount() == 3 && newest(&e) && e.kind == BACKLOG_BATTLE && e.portrait == -1 && e.face == NULL);
    CHECK(vramReads == battleReads + 2 && backlogFaceCount() == 2);
    /* The first portrait again: the face copied before. */
    uploadBattle(1);
    pcBacklogPortrait(&ba, 0x12, 0, 0, BATTLE_CLUT, BATTLE_TPAGE, 0);
    text(&ba, 1, 4, 1);
    CHECK(newest(&e) && e.portrait == 0x12 && e.face == battle12 && vramReads == battleReads + 2);
    /* The same id on the field, not mirrored either and of the same CLUT
     * half: another picture there, so another face, and the battle's stays. */
    kind = PC_WIDE_FIELD;
    pcBacklogPortrait(&fa, 0x12, 0x40, 0x00, FACE_CLUT(0xE0), FACE_TPAGE, 0);
    text(&fa, 1, 2, 1);
    CHECK(newest(&e) && e.kind == BACKLOG_FIELD && e.portrait == 0x12 && e.face != battle12);
    CHECK(faceMatches(e.face, 0x40, 0x00, 0xE0, 0) && battleFaceMatches(battle12, 1, 0));
    CHECK(vramReads == battleReads + 3 && backlogFaceCount() == 3);
    /* The other way round: an id the field showed first. */
    pcBacklogPortrait(&fa, 0x15, 0x00, 0x40, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    text(&fa, 1, 3, 1);
    CHECK(newest(&e) && e.portrait == 0x15 && faceMatches(e.face, 0x00, 0x40, 0xE2, 0));
    const uint32_t* field15 = e.face;
    kind = PC_WIDE_BATTLE;
    uploadBattle(3);
    pcBacklogPortrait(&ba, 0x15, 0, 0, BATTLE_CLUT, BATTLE_TPAGE, 0);
    text(&ba, 1, 5, 1);
    CHECK(newest(&e) && e.portrait == 0x15 && e.face != field15 && battleFaceMatches(e.face, 3, 0));
    CHECK(faceMatches(field15, 0x00, 0x40, 0xE2, 0) && vramReads == battleReads + 5 && backlogFaceCount() == 5);
    /* A world map text keeps none, whatever its window last reported. */
    kind = PC_WIDE_WORLDMAP;
    text(&ba, 1, 6, 1);
    CHECK(newest(&e) && e.kind == BACKLOG_WORLDMAP && e.portrait == -1 && e.face == NULL);
    CHECK(vramReads == battleReads + 5 && backlogFaceCount() == 5);
    kind = PC_WIDE_FIELD;

    /* A portrait set's picture: the pack swaps the face only as the quad
     * draws, so the backlog asks it by the face's keys and keeps its picture
     * (64x64 from the 2x one, mirrored as the quad) in place of VRAM's. */
    backlogClear();
    fillPack(0);
    packOn = 1;
    packAsks = 0;
    pcBacklogPortrait(&fa, 0x21, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    text(&fa, 1, 1, 2);
    CHECK(newest(&e) && e.portrait == 0x21 && packAsks == 1 && packMatches(e.face, 0));
    CHECK(e.face[0] == 0 && (e.face[BACKLOG_FACE] >> 24) == 255); /* the pack's clear texels stay clear */
    CHECK(askedU == 0x80);
    /* Mirrored: asked for by the first texel the quad draws, the one after its u0. */
    packU = 64;
    pcBacklogPortrait(&fb, 0x21, 63, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 1);
    text(&fb, 1, 2, 2);
    CHECK(newest(&e) && e.portrait == 0x21 && packAsks == 2 && packMatches(e.face, 1));
    CHECK(askedU == 64);
    packU = 0x80;
    /* A face the set lacks: VRAM's, as before. */
    pcBacklogPortrait(&fa, 0x22, 0x40, 0x00, FACE_CLUT(0xE1), FACE_TPAGE, 0);
    text(&fa, 1, 3, 2);
    CHECK(newest(&e) && packAsks == 3 && faceMatches(e.face, 0x40, 0x00, 0xE1, 0));
    /* Portraits from the texture pack appearance, or replacements withheld
     * (the A/B comparison): the window showed VRAM's face, and so does this. */
    backlogClear();
    usePack = 1;
    pcBacklogPortrait(&fa, 0x21, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    text(&fa, 1, 1, 2);
    CHECK(newest(&e) && packAsks == 3 && faceMatches(e.face, 0x80, 0x80, 0xE2, 0));
    usePack = 0;
    backlogClear();
    shown = 0;
    pcBacklogPortrait(&fa, 0x21, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    text(&fa, 1, 1, 2);
    CHECK(newest(&e) && packAsks == 3 && faceMatches(e.face, 0x80, 0x80, 0xE2, 0));
    shown = 1;
    /* The player switches the portrait set (portraitPackSelect, or a reload:
     * the sets' generation moves): a face made under the old set is made
     * again from the new one at its next text, in its own memory, so the
     * entries made before still name good memory; while the set stays, the
     * face is reused, VRAM not read again. */
    backlogClear();
    fillPack(0);
    int reads = vramReads, asks = packAsks;
    pcBacklogPortrait(&fa, 0x21, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
    text(&fa, 1, 1, 2);
    CHECK(newest(&e) && e.portrait == 0x21 && packMatches(e.face, 0) && vramReads == reads + 1);
    const uint32_t* setA = e.face;
    uint32_t setATexel = e.face[BACKLOG_FACE + 1]; /* the picture's (2, 2): opaque */
    int madeUnderA = backlogCount() - 1;
    text(&fa, 1, 2, 2); /* no switch: the same face */
    CHECK(newest(&e) && e.face == setA && vramReads == reads + 1 && packAsks == asks + 1 && backlogFaceCount() == 1);
    packGeneration++; /* switched: another set's picture for the same keys */
    fillPack(0x40);
    text(&fa, 1, 3, 2);
    CHECK(newest(&e) && e.portrait == 0x21 && vramReads == reads + 2 && packAsks == asks + 2);
    CHECK(packMatches(e.face, 0) && e.face[BACKLOG_FACE + 1] != setATexel && (setATexel >> 24) == 255);
    CHECK(e.face == setA && backlogFaceCount() == 1); /* made again where it was */
    BacklogEntry old;
    CHECK(backlogGet(madeUnderA, &old) && old.portrait == 0x21 && old.face == e.face && packMatches(old.face, 0));
    text(&fa, 1, 4, 2); /* the new set stays: reused */
    CHECK(newest(&e) && e.face == setA && vramReads == reads + 2 && packAsks == asks + 2);
    /* Switched to a set without that picture (the originals): VRAM's face. */
    packGeneration++;
    packOn = 0;
    text(&fa, 1, 5, 2);
    CHECK(newest(&e) && vramReads == reads + 3 && faceMatches(e.face, 0x80, 0x80, 0xE2, 0));
    CHECK(backlogGet(madeUnderA, &old) && old.face == e.face && backlogFaceCount() == 1);
    /* A switch alone reads nothing: a face is made again when its portrait
     * next shows. */
    packOn = 1;
    packGeneration++;
    CHECK(backlogCount() == 5 && vramReads == reads + 3 && packAsks == asks + 3); /* (the last made asked the originals) */
    /* The set's pictures turned off and on again, by each of the two switches
     * the window's draw asks: portraits from the texture pack, and
     * replacements withheld (the A/B comparison). The set stays, so its
     * generation does not move. The next text shows the face as its window
     * does, made again in its own memory; while the switch stays, the face
     * is reused, VRAM not read again. */
    fillPack(0);
    static int* const switches[] = {&usePack, &shown};
    static const char* const switchNames[] = {"portraits from the texture pack: ", "replacements withheld: "};
    for (int i = 0; i < 2; i++) {
        context = switchNames[i];
        backlogClear();
        reads = vramReads;
        asks = packAsks;
        pcBacklogPortrait(&fa, 0x21, 0x80, 0x80, FACE_CLUT(0xE2), FACE_TPAGE, 0);
        text(&fa, 1, 1, 2);
        CHECK(newest(&e) && e.portrait == 0x21 && packMatches(e.face, 0));
        CHECK(vramReads == reads + 1 && packAsks == asks + 1 && backlogFaceCount() == 1);
        const uint32_t* kept = e.face;
        *switches[i] = !*switches[i]; /* off: VRAM's face, at the next text and not before */
        CHECK(vramReads == reads + 1 && packMatches(kept, 0));
        text(&fa, 1, 2, 2);
        CHECK(newest(&e) && e.face == kept && faceMatches(e.face, 0x80, 0x80, 0xE2, 0));
        CHECK(vramReads == reads + 2 && packAsks == asks + 1 && backlogFaceCount() == 1);
        CHECK(backlogGet(0, &old) && old.face == kept); /* the first text's entry: a good pointer still */
        text(&fa, 1, 3, 2); /* still off: reused */
        CHECK(newest(&e) && e.face == kept && vramReads == reads + 2 && backlogFaceCount() == 1);
        *switches[i] = !*switches[i]; /* on again: the set's picture */
        text(&fa, 1, 4, 2);
        CHECK(newest(&e) && e.face == kept && packMatches(e.face, 0));
        CHECK(vramReads == reads + 3 && packAsks == asks + 2 && backlogFaceCount() == 1);
        text(&fa, 1, 5, 2); /* still on: reused */
        CHECK(newest(&e) && e.face == kept && vramReads == reads + 3 && packAsks == asks + 2 && backlogFaceCount() == 1);
    }
    context = "";
    packOn = 0;
    backlogClear();
    CHECK(readings() == 0);

    /* Square already equipped, sorted or attacked. Adding Select must
     * not claim that press, even a second time before Square comes up. */
    const int screens[] = {PC_WIDE_MENU, PC_WIDE_BATTLE, PC_WIDE_FIELD, PC_WIDE_WORLDMAP};
    for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
        kind = screens[i];
        backlogPad(0x0080);
        backlogPad(0x0180);
        backlogPad(0x0080);
        backlogPad(0x0180);
        backlogPad(0x0100);
        CHECK(requests == 0);
        backlogPad(0x0180); /* a fresh Square while Select stays down */
        backlogPad(0x0180);
        CHECK(requests == 1);
        backlogPad(0);
        backlogPad(0x0180); /* both together */
        backlogPad(0x0080);
        backlogPad(0);
        CHECK(requests == 2);
        requests = 0;
    }
    kind = PC_WIDE_FIELD;

    /* The controls. */
    backlogPad(0);
    backlogPad(0x0100); /* Select */
    CHECK(requests == 0);
    backlogPad(0x0180); /* ... and Square */
    CHECK(requests == 1);
    backlogPad(0x0180); /* held: once */
    backlogPad(0);
    backlogPad(0x0980); /* with Start: the soft reset's buttons */
    CHECK(requests == 1);
    backlogPad(0);
    CHECK(backlogKey(SDL_SCANCODE_H, 0) == 1 && requests == 2);
    CHECK(backlogKey(SDL_SCANCODE_J, 0) == 0 && requests == 2);

    /* Off forgets. */
    backlogSetChosen(0);
    CHECK(backlogCount() == 0 && backlogChosen() == 0 && backlogHoldsSelect() == 0);
    text(&a, 1, 2, 1);
    CHECK(backlogCount() == 0);
    CHECK(backlogKey(SDL_SCANCODE_H, 0) == 0 && requests == 2);

    /* Turning off the backlog mid-press leaves Select buffered by the
     * save-state shortcuts. Each call supplies one vblank's live mask. */
    const unsigned select = 0x0100u;
    backlogSetChosen(1);
    CHECK(backlogHoldsSelect() == 1);
    statePadOwnsSelect = 1;
    for (int poll = 0; poll < 3; poll++) CHECK(selectChordFilter(select) == 0);
    backlogSetChosen(0);
    CHECK(backlogHoldsSelect() == 0);
    for (int poll = 0; poll < 3; poll++) CHECK(selectChordFilter(select) == 0);
    for (int poll = 0; poll < 6; poll++) CHECK(selectChordFilter(0) == select);
    CHECK(selectChordFilter(0) == 0);
    statePadOwnsSelect = 0;
    CHECK(selectChordFilter(select) == select);

    printf("backlogtest: %d checks passed\n", checks);
    return 0;
}
