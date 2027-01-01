/*
 * Per-element pre-shader pixelate, blur and PS1 colour modifiers (xg-l9341):
 *   - 11 independent asset classes (incl. PC_TEX_BATTLE_SPRITE auto-promotion),
 *     all-off defaults (incl. pre_3d_edge_snap = 0), and restart persistence;
 *   - All 8 vertical and horizontal 1px dark-ink phases at 8x->1x (Nearest,
 *     Bilinear, Soft), speckle rejection, 2x and 4x pixelation oracles;
 *   - Composable & standalone Bilinear / Soft / Soft strong on 8x packs and
 *     verified native 1x textures;
 *   - STP / destination MASK bit preservation on clear/STP boundaries;
 *   - Exact 4x4 (all 16 phases) PS1 RGB555 + ordered dither on textured and
 *     untextured draws, Authentic semi-transparent blend5 (123 vs 127), and
 *     untextured true-colour preservation when only Pixelate/Blur is active;
 *   - Per-class independence within one frame and 3D coarse edge snap;
 *   - A word's letters, each a quad of its own, blurred as the one picture they make,
 *     and a message's line, drawn as one strip or two;
 *   - 256-colour owned-palette sprite pack loading (parts.tsv + palettes.tsv
 *     without npcs.tsv, .pose fixture, OOB index rejection, coherent hit-flash
 *     vs sparse non-flash, uniform STP preservation, texturePackFind palette);
 *   - Crossed 2x2 upstream pre-effect x downstream .slangp shader stacking.
 */
#include <SDL3/SDL.h>
#ifdef __ANDROID__
#define SDL_MAIN_HANDLED
#endif
#include <SDL3/SDL_main.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "pc_wide.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/vk_internal.h"
#include "gpu/shaderchain.h"
#include "gpu/texture.h"
#include "gte_pc.h"
#include "system/settings.h"
#include "xg_spv_list.h"
#include "test/env.h"
#include "pack_fixture.h"

static int checks;
#include "test/check.h"

static uint32_t hiPixelRaw(int x, int y) {
    uint32_t p = 0;
    gvkHiRead(0, &p, x, y, 1, 1);
    return p;
}

static uint32_t hiPixel(int x, int y) { return hiPixelRaw(x, y) & 0x00ffffffu; }
static int hiMask(int x, int y) { return (hiPixelRaw(x, y) & (1u << 24)) != 0u; }

static int chanR(uint32_t p) { return (int)(p & 0xffu); }
static int chanG(uint32_t p) { return (int)((p >> 8) & 0xffu); }
static int chanB(uint32_t p) { return (int)((p >> 16) & 0xffu); }

static void makeQuad(POLY_FT4* p, int x, int y, int w, int h, int tp, int clut, int u0, int v0, int uw, int vh) {
    SetPolyFT4(p);
    SetShadeTex(p, 1);
    p->x0 = p->x2 = (int16_t)x;
    p->x1 = p->x3 = (int16_t)(x + w);
    p->y0 = p->y1 = (int16_t)y;
    p->y2 = p->y3 = (int16_t)(y + h);
    p->u0 = p->u2 = (uint8_t)u0;
    p->u1 = p->u3 = (uint8_t)(u0 + uw);
    p->v0 = p->v1 = (uint8_t)v0;
    p->v2 = p->v3 = (uint8_t)(v0 + vh);
    p->tpage = (uint16_t)tp;
    p->clut = (uint16_t)clut;
}

static void makeShadedQuad(POLY_GT4* p, int x, int y, int w, int h, int tp, int clut, int u0, int v0, int uw, int vh) {
    SetPolyGT4(p);
    SetShadeTex(p, 0);
    setRGB0(p, 128, 128, 128);
    setRGB1(p, 128, 128, 128);
    setRGB2(p, 128, 128, 128);
    setRGB3(p, 128, 128, 128);
    p->x0 = p->x2 = (int16_t)x;
    p->x1 = p->x3 = (int16_t)(x + w);
    p->y0 = p->y1 = (int16_t)y;
    p->y2 = p->y3 = (int16_t)(y + h);
    p->u0 = p->u2 = (uint8_t)u0;
    p->u1 = p->u3 = (uint8_t)(u0 + uw);
    p->v0 = p->v1 = (uint8_t)v0;
    p->v2 = p->v3 = (uint8_t)(v0 + vh);
    p->tpage = (uint16_t)tp;
    p->clut = (uint16_t)clut;
}

static void resetAllPre(void) {
    textureSetAllPrePixelate(PRE_PIXELATE_OFF);
    textureSetAllPreBlur(PRE_BLUR_NEAREST);
    textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
    textureSetPreEdgeSnap3d(0);
}

static int writeTextFile(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    size_t n = strlen(text);
    return fwrite(text, 1, n, f) == n && fclose(f) == 0;
}

static int writeRgbaPng(const char* path, int w, int h, const uint8_t* rgba) {
    SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, (void*)rgba, w * 4);
    if (!s) return 0;
    int ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

/* 8f. The game's letters: each a quad of its own, its cell as large as its ink. A word of them must come out as the one
 * picture they make, drawn from one quad with clear texels round it: no letter cut at its cell, no gap between two. */
typedef struct {
    int w, h;
    const char* ink; /* '.' clear, '#' the outline, 'o' the fill */
} LetterShape;
static const LetterShape letterShapes[] = {
    {6, 7, ".####."
           "#oooo#"
           "####o#"
           ".#oo#."
           "#o####"
           "#oooo#"
           "######"},
    {6, 7, ".####."
           "#oooo#"
           "#o##o#"
           "#oooo#"
           ".###o#"
           "#ooo#."
           "####.."},
    {3, 7, ".##" /* the left half of a round letter: its right half is the same cell mirrored */
           "#oo"
           "#o#"
           "#o#"
           "#o#"
           "#oo"
           ".##"},
};
typedef struct {
    int shape, x, y, flipX, flipY;
} Letter;
#define LETTERS_V 96 /* the letters' row in the texture page, side by side */
#define WORD_V 108   /* and the word's, as one picture with WORD_EDGE clear texels round it */
#define WORD_W 40
#define WORD_H 12
#define WORD_EDGE 2

static int shapeU(int shape) {
    int u = 4;
    while (shape-- > 0) u += letterShapes[shape].w;
    return u;
}

static void loadWord(const Letter* letter, int n) {
    static uint16_t page[WORD_V - LETTERS_V + WORD_H][64];
    uint8_t word[WORD_H][WORD_W] = {{0}};
    memset(page, 0, sizeof(page));
    for (int v = 0; v < 8; ++v) /* red all about the letters, for a look that reads past one */
        for (int u = 0; u < 32; ++u) page[v][u >> 2] |= (uint16_t)(1 << (u & 3) * 4);
    for (int s = 0; s < 3; ++s)
        for (int i = 0; i < letterShapes[s].w * letterShapes[s].h; ++i) {
            char c = letterShapes[s].ink[i];
            int u = shapeU(s) + i % letterShapes[s].w, shift = (u & 3) * 4;
            uint16_t* at = &page[i / letterShapes[s].w][u >> 2];
            *at = (uint16_t)((*at & ~(15 << shift)) | (c == '#' ? 3 : c == 'o' ? 4 : 0) << shift);
        }
    for (int k = 0; k < n; ++k) {
        const LetterShape* s = &letterShapes[letter[k].shape];
        for (int i = 0; i < s->w * s->h; ++i) {
            int x = i % s->w, y = i / s->w;
            if (s->ink[i] == '.') continue;
            if (letter[k].flipX) x = s->w - 1 - x;
            if (letter[k].flipY) y = s->h - 1 - y;
            word[WORD_EDGE + letter[k].y + y][WORD_EDGE + letter[k].x + x] = s->ink[i] == '#' ? 3 : 4;
        }
    }
    for (int y = 0; y < WORD_H; ++y)
        for (int x = 0; x < WORD_W; ++x)
            page[WORD_V - LETTERS_V + y][x >> 2] |= (uint16_t)(word[y][x] << (x & 3) * 4);
    RECT at = {640, 256 + LETTERS_V, 64, WORD_V - LETTERS_V + WORD_H}, paletteAt = {976, 484, 16, 1};
    uint16_t palette[16] = {0, 0x001f, 0x7c00, 0x0842, 0x7fff}; /* red, blue, a dark outline, a white fill */
    LoadImage(&at, page[0]);
    LoadImage(&paletteAt, palette);
}

/* How a word is drawn: its corner, and pixels per texel (whole pixels at 1, else as the GTE places them). */
enum { WORD_TEXT, WORD_READOUT, WORD_ARTWORK }; /* the font's, the battle display's in the font, among the wheel's own artwork */
typedef struct {
    double x, y, scale;
    int from, tinted;
} WordLook;

/* A cell from (x0, y0) to (x1, y1) of the word, vertex 0 with texel (u0, v0). */
static void letterQuad(POLY_FT4* p, const WordLook* look, int x0, int y0, int x1, int y1, int u0, int v0, int u1, int v1) {
    int precise = look->scale != 1;
    double x[2] = {look->x + x0 * look->scale, look->x + x1 * look->scale};
    double y[2] = {look->y + y0 * look->scale, look->y + y1 * look->scale};
    makeQuad(p, 0, 0, 0, 0, GetTPage(0, 0, 640, 256), GetClut(976, 484), u0, v0, u1 - u0, v1 - v0);
    if (look->tinted) {
        SetShadeTex(p, 0);
        setRGB0(p, 128, 64, 40);
    }
    int16_t* corner[4] = {&p->x0, &p->x1, &p->x2, &p->x3};
    for (int k = 0; k < 4; ++k) {
        GtePrecise at = {.x = x[k & 1], .y = y[k >> 1], .z = 1000, .valid = 1};
        corner[k][0] = (int16_t)SDL_floor(at.x);
        corner[k][1] = (int16_t)SDL_floor(at.y);
        memcpy(&at.word, corner[k], 4);
        if (precise) gtePrecisionRecord(corner[k], &at);
    }
    pcTextureClass(p, look->from == WORD_ARTWORK ? PC_TEX_BATTLE_HUD : PC_TEX_TEXT);
    if (look->from == WORD_READOUT) pcBattleHudGlyphPrim(p);
    if (look->from == WORD_ARTWORK) pcLetterPrim(p);
}

static void drawLetters(const Letter* letter, int n, const WordLook* look) {
    static POLY_FT4 quad[16];
    OTag table;
    ClearOTagR(&table, 1);
    for (int k = n - 1; k >= 0; --k) { /* the packet added last is drawn first */
        const LetterShape* s = &letterShapes[letter[k].shape];
        int x0 = letter[k].x, x1 = x0 + s->w, y0 = letter[k].y, y1 = y0 + s->h, u = shapeU(letter[k].shape), v = LETTERS_V;
        /* A mirrored part has its corners swapped and starts one texel early (font.c). */
        int fx = letter[k].flipX, fy = letter[k].flipY;
        letterQuad(&quad[k], look, fx ? x1 : x0, fy ? y1 : y0, fx ? x0 : x1, fy ? y0 : y1, u - fx, v - fy, u - fx + s->w, v - fy + s->h);
        if (n > 1) AddPrim(&table, &quad[k]);
    }
    if (n > 1) DrawOTag(&table);
    else DrawPrim(&quad[0]);
}

static void drawWordPicture(const WordLook* look) {
    POLY_FT4 quad;
    letterQuad(&quad, look, -WORD_EDGE, -WORD_EDGE, WORD_W - WORD_EDGE, WORD_H - WORD_EDGE, 0, WORD_V, WORD_W, WORD_V + WORD_H);
    DrawPrim(&quad);
}

/* The most any channel differs between two places of the copy, w x h native pixels at scale 8. */
static int copyDifference(int xa, int ya, int xb, int yb, int w, int h) {
    static uint32_t a[64 * 16 * 64], b[64 * 16 * 64];
    int most = 0;
    if (!gvkHiRead(0, a, xa * 8, ya * 8, w * 8, h * 8) || !gvkHiRead(0, b, xb * 8, yb * 8, w * 8, h * 8)) return 256;
    for (int i = 0; i < w * h * 64; ++i)
        for (int shift = 0; shift < 24; shift += 8) {
            int d = abs((int)(a[i] >> shift & 255) - (int)(b[i] >> shift & 255));
            if (d > most) most = d;
        }
    return most;
}

void SetDrawMode(DR_MODE* p, s32 dfe, s32 dtd, s32 tpage, RECT* tw); /* prim.c; the game headers that name it are not a test's */

static int checkWords(void) {
    static const Letter whole[] = {
        {0, 0, 0, 0, 0}, {1, 6, 0, 0, 0},  /* side by side */
        {2, 12, 0, 0, 0}, {2, 15, 0, 1, 0}, /* one round letter of two halves */
        {0, 17, 1, 0, 0},                   /* over the last one's edge */
        {1, 24, 0, 0, 0},                   /* one clear texel on */
        {2, 30, 0, 1, 1},
    };
    static const Letter alone[] = {{1, 0, 0, 0, 0}};
    static const Letter apart[] = {{0, 0, 0, 0, 0}, {1, 8, 0, 0, 0}, {2, 20, 1, 0, 0}};
    static const struct {
        const Letter* letter;
        int n, window;
    } words[] = {{whole, 7, 0}, {alone, 1, 0}, {apart, 3, 0}, {whole, 7, 1}};
    /* Original, Linear, Edge, and artwork that has none of these letters. */
    static const int styles[2][4] = {{0, 1, 2, 6}, {0, 1, 2, 9}};
    POLY_F4 ground;
    SetPolyF4(&ground);
    setRGB0(&ground, 200, 96, 16);
    setXYWH(&ground, 30, 90, 60, 80);
    pcWideSetMode(PC_WIDE_BATTLE);
    for (int w = 0; w < 4; ++w) {
        loadWord(words[w].letter, words[w].n);
        /* A window's offset without a mask, as some stages leave it: it moves no texel. */
        DR_MODE window;
        RECT offset = {0, words[w].window ? 240 : 0, 256, 256};
        SetDrawMode(&window, 1, 1, GetTPage(0, 0, 640, 256), &offset);
        DrawPrim(&window);
        for (int at = 0; at < 4 * 2 * 2 * 3 * 4; ++at) {
            int blur = at % 4, fractions = at / 8 % 2, style = at / 48;
            WordLook look = {40, 100, 1, at / 16 % 3, at / 4 % 2};
            /* On the copy's 1/256 grid, and no sample on a texel's middle, where Soft changes one of its taps. */
            if (fractions) look = (WordLook){40 + 77 / 256.0, 100 + 159 / 256.0, 0.8125, look.from, look.tinted};
            int artwork = look.from == WORD_ARTWORK;
            CHECK(textureSetAppearance(artwork ? PC_TEX_BATTLE_HUD : PC_TEX_TEXT, styles[artwork][style]));
            hiresSetPrecision(fractions);
            resetAllPre();
            textureSetPreBlur(look.from == WORD_TEXT ? PC_TEX_BATTLE_TEXT : PC_TEX_BATTLE_HUD, blur);
            DrawPrim(&ground);
            drawLetters(words[w].letter, words[w].n, &look);
            look.y += 32; /* the 1x picture's 4x4 dither falls the same */
            drawWordPicture(&look);
            /* Nearest, letters between pixels keep to their own cells' edges: rounded each for itself, there is no one
             * picture. So do the filters of the texture styles, which leave no half-clear pixels to show. */
            int most = blur || (!fractions && (style == 0 || style == 3)) ? copyDifference(36, 96, 36, 128, 44, 16) : 0;
            if (most > 1) fprintf(stderr, "word %d, look %d: %d apart\n", w, at, most);
            CHECK(most <= 1);
            /* The 1x picture is the game's own whatever the look. */
            uint16_t letters[44 * 16], picture[44 * 16];
            RECT from = {36, 96, 44, 16};
            StoreImage(&from, (u32*)letters);
            from.y = 128;
            StoreImage(&from, (u32*)picture);
            DrawSync(0);
            CHECK(fractions || !memcmp(letters, picture, sizeof(letters)));
        }
    }
    DR_MODE none;
    RECT page = {0, 0, 256, 256};
    SetDrawMode(&none, 1, 1, GetTPage(0, 0, 640, 256), &page);
    DrawPrim(&none);
    CHECK(textureSetAppearance(PC_TEX_TEXT, 0));
    CHECK(textureSetAppearance(PC_TEX_BATTLE_HUD, 0));
    hiresSetPrecision(0);
    pcWideSetMode(PC_WIDE_FIELD);
    return 0;
}

/* 8g. A line of a message: a strip of the picture the printer wrote its letters into, up to its edges, or two strips
 * where it goes on in the next texture page (the right one drawn first). Both must come out as the same line with clear
 * texels round it. */
#define LINE_W 40
#define LINE_H 13
#define LINE_SEAM 24 /* the left strip's width */
#define LINE_V 180   /* the strips' row in both pages, red all about them; below, the line with WORD_EDGE clear texels */
#define LINE_PICTURE_V (LINE_V + LINE_H + 4)

static int lineInk(int x, int y) {
    return (x * 7 + y * 5) % 11 < 5 ? 3 : (x + y) % 5 == 0 ? 4 : 0;
}

static void loadLine(int strips) {
    static uint16_t page[LINE_PICTURE_V - LINE_V + 4 + LINE_H + 2 * WORD_EDGE][128];
    memset(page, 0, sizeof(page));
    memset(page, 0x11, (LINE_H + 8) * sizeof(page[0]));
    for (int y = 0; y < LINE_H; ++y)
        for (int x = 0; x < LINE_W; ++x) {
            int u = (strips == 1 ? 256 : 256 - LINE_SEAM) + x, shift = (u & 3) * 4;
            uint16_t* at = &page[4 + y][u >> 2];
            *at = (uint16_t)((*at & ~(15 << shift)) | lineInk(x, y) << shift);
            u = WORD_EDGE + x;
            page[LINE_PICTURE_V - LINE_V + 4 + WORD_EDGE + y][u >> 2] |= (uint16_t)(lineInk(x, y) << (u & 3) * 4);
        }
    RECT at = {640, 256 + LINE_V - 4, 128, sizeof(page) / sizeof(page[0])};
    LoadImage(&at, page[0]);
}

static void drawLine(int x, int y, int strips, int tinted) {
    RECT whole = {0, 0, 256, 256};
    for (int k = strips - 1; k >= 0; --k) {
        int right = strips == 1 || k == 1, from = k ? LINE_SEAM : 0;
        DR_MODE mode;
        SetDrawMode(&mode, 1, 0, GetTPage(0, 0, right ? 704 : 640, 256), &whole); /* a sprite has no dither: nor may its picture */
        DrawPrim(&mode);
        SPRT p;
        SetSprt(&p);
        SetShadeTex(&p, !tinted);
        setRGB0(&p, 128, 64, 40);
        p.x0 = (int16_t)(x + from);
        p.y0 = (int16_t)y;
        p.u0 = (uint8_t)(right ? 0 : 256 - LINE_SEAM);
        p.v0 = LINE_V;
        p.w = (uint16_t)(strips == 1 ? LINE_W : k ? LINE_W - LINE_SEAM : LINE_SEAM);
        p.h = LINE_H;
        p.clut = (uint16_t)GetClut(976, 484);
        pcTextureClass(&p, PC_TEX_TEXT);
        if (strips == 2) pcTextLinePrim(&p, k ? -1 : 1);
        DrawPrim(&p);
    }
}

static int checkLines(void) {
    static const int styles[] = {0, 1, 2, 6}; /* Original, Linear, Edge, and artwork that has none of this */
    enum { W = LINE_W + 8, H = LINE_H + 8 };
    POLY_F4 ground;
    SetPolyF4(&ground);
    setRGB0(&ground, 200, 96, 16);
    setXYWH(&ground, 30, 90, 60, 80);
    resetAllPre();
    for (int at = 0; at < 4 * 2 * 4 * 2; ++at) {
        int blur = at % 4, tinted = at / 4 % 2, style = at / 8 % 4, strips = at / 32 + 1;
        CHECK(textureSetAppearance(PC_TEX_TEXT, styles[style]));
        textureSetPreBlur(PC_TEX_TEXT, blur);
        loadLine(strips);
        DrawPrim(&ground);
        drawLine(40, 100, strips, tinted);
        POLY_FT4 quad;
        makeQuad(&quad, 40 - WORD_EDGE, 132 - WORD_EDGE, LINE_W + 2 * WORD_EDGE, LINE_H + 2 * WORD_EDGE, GetTPage(0, 0, 640, 256),
                 GetClut(976, 484), 0, LINE_PICTURE_V, LINE_W + 2 * WORD_EDGE, LINE_H + 2 * WORD_EDGE);
        if (tinted) {
            SetShadeTex(&quad, 0);
            setRGB0(&quad, 128, 64, 40);
        }
        pcTextureClass(&quad, PC_TEX_TEXT);
        DrawPrim(&quad);
        int most = blur || style == 0 || style == 3 ? copyDifference(36, 96, 36, 128, W, H) : 0;
        if (most > 1) fprintf(stderr, "line of %d, look %d: %d apart\n", strips, at, most);
        CHECK(most <= 1);
        uint16_t line[W * H], picture[W * H];
        RECT from = {36, 96, W, H};
        StoreImage(&from, (u32*)line);
        from.y = 128;
        StoreImage(&from, (u32*)picture);
        DrawSync(0);
        CHECK(!memcmp(line, picture, sizeof(line)));
    }
    DR_MODE dither;
    RECT whole = {0, 0, 256, 256};
    SetDrawMode(&dither, 1, 1, GetTPage(0, 0, 640, 256), &whole);
    DrawPrim(&dither);
    CHECK(textureSetAppearance(PC_TEX_TEXT, 0));
    resetAllPre();
    return 0;
}

#ifdef XG_HAVE_GLSLANG
static int surfaceDiffers(SDL_Surface* a, SDL_Surface* b) {
    if (!a || !b || a->w != b->w || a->h != b->h) return 0;
    SDL_Surface* ra = SDL_ConvertSurface(a, SDL_PIXELFORMAT_RGB24);
    SDL_Surface* rb = SDL_ConvertSurface(b, SDL_PIXELFORMAT_RGB24);
    if (!ra || !rb) {
        SDL_DestroySurface(ra);
        SDL_DestroySurface(rb);
        return 0;
    }
    int diff = 0;
    for (int y = 0; y < ra->h; ++y) {
        if (memcmp((uint8_t*)ra->pixels + (size_t)y * ra->pitch,
                   (uint8_t*)rb->pixels + (size_t)y * rb->pitch, (size_t)ra->w * 3) != 0) {
            diff = 1;
            break;
        }
    }
    SDL_DestroySurface(ra);
    SDL_DestroySurface(rb);
    return diff;
}
#endif

static int checkRestart(const char* scratch) {
    char ini[3200];
    snprintf(ini, sizeof(ini), "%s/settings.ini", scratch);
    CHECK(testSetEnv("XG_SETTINGS", ini) == 0);
    CHECK(SDL_Init(0));
    CHECK(texturePrePixelate(PC_TEX_3D) == PRE_PIXELATE_1X);
    CHECK(texturePreBlur(PC_TEX_3D) == PRE_BLUR_BILINEAR);
    CHECK(texturePrePs1Color(PC_TEX_3D) == PRE_PS1_COLOR_AUTHENTIC);
    CHECK(texturePrePixelate(PC_TEX_SPRITE) == PRE_PIXELATE_2X);
    CHECK(texturePreBlur(PC_TEX_SPRITE) == PRE_BLUR_NEAREST);
    CHECK(texturePrePs1Color(PC_TEX_SPRITE) == PRE_PS1_COLOR_SUBTLE);
    CHECK(texturePrePixelate(PC_TEX_BATTLE_SPRITE) == PRE_PIXELATE_4X);
    CHECK(texturePreBlur(PC_TEX_BATTLE_SPRITE) == PRE_BLUR_SOFT);
    CHECK(texturePrePs1Color(PC_TEX_BATTLE_SPRITE) == PRE_PS1_COLOR_OFF);
    CHECK(texturePrePixelate(PC_TEX_PORTRAIT) == PRE_PIXELATE_OFF);
    CHECK(texturePreBlur(PC_TEX_PORTRAIT) == PRE_BLUR_SOFT_STRONG);
    CHECK(texturePrePs1Color(PC_TEX_PORTRAIT) == PRE_PS1_COLOR_SUBTLE);
    CHECK(texturePrePixelate(PC_TEX_MENU_PORTRAIT) == PRE_PIXELATE_2X);
    CHECK(texturePrePixelate(PC_TEX_MENU_THUMB_PORTRAIT) == PRE_PIXELATE_2X);
    CHECK(texturePrePixelate(PC_TEX_BATTLE_PORTRAIT) == PRE_PIXELATE_1X);
    CHECK(texturePreBlur(PC_TEX_HUD) == PRE_BLUR_BILINEAR);
    CHECK(texturePreBlur(PC_TEX_BATTLE_HUD) == PRE_BLUR_SOFT);
    CHECK(texturePrePs1Color(PC_TEX_ICON) == PRE_PS1_COLOR_AUTHENTIC);
    CHECK(texturePreBlur(PC_TEX_TEXT) == PRE_BLUR_SOFT_STRONG);
    CHECK(texturePreBlur(PC_TEX_BATTLE_TEXT) == PRE_BLUR_BILINEAR);
    CHECK(texturePrePixelate(PC_TEX_BATTLE_TEXT) == PRE_PIXELATE_4X);
    CHECK(texturePrePs1Color(PC_TEX_BATTLE_TEXT) == PRE_PS1_COLOR_OFF);
    CHECK(texturePreEdgeSnap3d() == 1);
    SDL_Quit();

    /* Also verify starting the GPU with pre-shader look options ALREADY active
     * draws Authentic PS1 colour on the first frame via the lazy pre-shader variant. */
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(gpuInit(NULL));
    hiresSetUpscale(8);
    hiresSetColor(HIRES_COLOR_RAW);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, 320, 224);
    PutDrawEnv(&env);
    RECT clr = {0, 0, 320, 224};
    ClearImage(&clr, 0, 0, 0);
    POLY_G4 gf;
    SetPolyG4(&gf);
    setRGB0(&gf, 128, 128, 128); setRGB1(&gf, 128, 128, 128);
    setRGB2(&gf, 128, 128, 128); setRGB3(&gf, 128, 128, 128);
    gf.x0 = gf.x2 = 20; gf.x1 = gf.x3 = 28;
    gf.y0 = gf.y1 = 20; gf.y2 = gf.y3 = 28;
    pcTextureClass(&gf, PC_TEX_3D);
    DrawPrim(&gf);
    /* Sony 4x4 dither on (20,20): dither[0] = -4 -> (128-4)>>3 = 15 -> 123; (21,20): dither[1] = 0 -> 16 -> 132. */
    CHECK(chanR(hiPixel(20 * 8 + 4, 20 * 8 + 4)) == 123);
    CHECK(chanR(hiPixel(21 * 8 + 4, 20 * 8 + 4)) == 132);
    gpuShutdown();
    SDL_Quit();
    printf("pre-shader settings restart: %d checks passed\n", checks);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc >= 2);
    const char* scratch = argv[1];
    if (argc > 2 && strcmp(argv[2], "restart") == 0) return checkRestart(scratch);

    char ini[3200], packRoot[3200], presentDir[3200];
    snprintf(ini, sizeof(ini), "%s/settings.ini", scratch);
    snprintf(packRoot, sizeof(packRoot), "%s/pack", scratch);
    snprintf(presentDir, sizeof(presentDir), "%s/present", scratch);
    CHECK(SDL_CreateDirectory(scratch));
    CHECK(packDir(packRoot));
    CHECK(SDL_CreateDirectory(presentDir));
    remove(ini);
    CHECK(testSetEnv("XG_SETTINGS", ini) == 0);
    CHECK(testSetEnv("XG_DUMP_PRESENT", presentDir) == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));

    /* 1. Default values (everything Off including pre_3d_edge_snap) and class routing. */
    for (int k = 0; k < PC_TEX_CLASSES; ++k) {
        CHECK(texturePrePixelate(k) == PRE_PIXELATE_OFF);
        CHECK(texturePreBlur(k) == PRE_BLUR_NEAREST);
        CHECK(texturePrePs1Color(k) == PRE_PS1_COLOR_OFF);
        CHECK(texturePreModeBits(k) == 0u);
    }
    CHECK(texturePreEdgeSnap3d() == 0);

    POLY_FT4 dummy;
    pcWideSetMode(PC_WIDE_FIELD);
    pcTextureClass(&dummy, PC_TEX_SPRITE);
    CHECK(widePacket(&dummy) && widePacket(&dummy)->texClass == PC_TEX_SPRITE);
    widePacketsDone();
    pcWideSetMode(PC_WIDE_BATTLE);
    pcTextureClass(&dummy, PC_TEX_SPRITE);
    CHECK(widePacket(&dummy) && widePacket(&dummy)->texClass == PC_TEX_BATTLE_SPRITE);
    widePacketsDone();
    pcWideSetMode(PC_WIDE_FIELD);

    CHECK(gpuInit(NULL));
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, 320, 224);
    env.dtd = 1;
    PutDrawEnv(&env);
    hiresSetUpscale(8);
    hiresSetColor(HIRES_COLOR_RAW);
    hiresSetPrecision(0);
    hiresSetSeamGuard(0);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);

    /* Upload base 8x8 4-bit texture at (640, 256) (u=0, v=0) + palette. */
    RECT imgRect = {640, 256, 2, 8}, palRect = {976, 480, 16, 1};
    uint16_t rawTex[16];
    for (int i = 0; i < 16; ++i) rawTex[i] = 0x2211;
    uint16_t pal[16] = {0, 0x001f, 0x7c00, 0x03e0, 0x7fff}; /* 1=red, 2=blue, 3=green, 4=white */
    LoadImage(&imgRect, rawTex);
    LoadImage(&palRect, pal);
    int tp = GetTPage(0, 0, 640, 256), clut = GetClut(976, 480);
    TextureRequest req = {tp, clut, 0, 0, 0, 8, 8, 0, 0};
    const DecodedTexture* native = textureCacheGet(req);
    CHECK(native != NULL);
    DecodedTexture d = *native;

    /* 2. Synthetic 8x OVA cel texture (64x64):
     *    - Row 0..7 (logical y=0..1, hi y=0..15): vertical 1px dark ink line at EACH phase 0..7
     *      inside logical cols 0..3? Even cleaner: put ALL 8 vertical 1px ink phases in logical
     *      rows 0..3 x cols 0..1 (each cell gets its own 1px line at x_in_cell = phase)!
     *      Specifically:
     *        - Logical col 0..3, row 0 (y=0..7): vertical 1px ink at x%8 == (x/8) (phases 0,1,2,3)
     *        - Logical col 0..3, row 1 (y=8..15): vertical 1px ink at x%8 == 4 + (x/8) (phases 4,5,6,7)
     *        - Logical col 0..3, row 2 (y=16..23): horizontal 1px ink at y%8 == (x/8) (phases 0,1,2,3)
     *        - Logical col 0..3, row 3 (y=24..31): horizontal 1px ink at y%8 == 4 + (x/8) (phases 4,5,6,7)
     *        - Logical col 0, row 4 (x=0..7, y=32..39): single isolated 1px speckle at (3, 35) (must be rejected!)
     *        - Logical col 1, row 4 (x=8..15, y=32..39): pure warm cel skin (240, 210, 170)
     *        - Logical col 2, row 4 (x=16..23, y=32..39): 2px dark ink at x=19..20 (for 2x & 4x tests)
     *        - Logical col 3, row 4 (x=24..31, y=32..39): left half clear (a=0), right half STP green (a=128)
     *    - Logical cols 4..5 (x=32..47): crisp red (240, 24, 24) | blue (24, 24, 240) split at x=40.
     *    - Logical cols 6..7 (x=48..63): smooth mid-grey (128, 128, 128) for 4x4 PS1 dither. */
    static uint8_t rgba8[64 * 64 * 4];
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            uint8_t* px = rgba8 + (y * 64 + x) * 4;
            px[0] = 240; px[1] = 210; px[2] = 170; px[3] = 255;
            if (x < 32) {
                int lx = x / 8, ly = y / 8, ix = x & 7, iy = y & 7;
                if (ly == 0 && ix == lx) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 1 && ix == lx + 4) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 2 && iy == lx) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 3 && iy == lx + 4) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 4 && lx == 0 && ix == 3 && iy == 3) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 4 && lx == 2 && (ix == 3 || ix == 4)) { px[0] = 18; px[1] = 16; px[2] = 20; }
                else if (ly == 4 && lx == 3) {
                    if (ix < 4) { px[0] = 0; px[1] = 0; px[2] = 0; px[3] = 0; }
                    else { px[0] = 30; px[1] = 220; px[2] = 40; px[3] = 128; }
                }
            } else if (x < 40) {
                px[0] = 240; px[1] = 24; px[2] = 24;
            } else if (x < 48) {
                px[0] = 24; px[1] = 24; px[2] = 240;
            } else {
                px[0] = 128; px[1] = 128; px[2] = 128;
            }
        }
    }
    CHECK(packPng(packRoot, &d, 0, 64, 64, rgba8));
    texturePackSetRoot(packRoot);
    CHECK(texturePackEnabled());

    /* 2a. Full 8x baseline (modifiers off) at (10, 10) -> hi (80..143, 80..143). */
    resetAllPre();
    POLY_FT4 q;
    makeQuad(&q, 10, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t baseSkin = hiPixel(80 + 8, 80 + 36);
    uint32_t baseInk = hiPixel(80 + 19, 80 + 36);
    CHECK(chanR(baseSkin) == 240 && chanG(baseSkin) == 210 && chanB(baseSkin) == 170);
    CHECK(chanR(baseInk) == 18 && chanG(baseInk) == 16 && chanB(baseInk) == 20);

    /* 2a2. Async background compilation: when async is enabled, the very first modified draw
     *      queues the _pre pipeline on a background thread and draws immediately with the base
     *      pipeline (no render-thread pause); once gvkHiPreWait() completes, the next draw
     *      uses the newly compiled _pre pipeline. */
    gvkHiPreSetAsync(1);
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_NEAREST);
    makeQuad(&q, 20, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t asyncFirstInk = hiPixel(160 + 19, 80 + 36);
    CHECK(chanR(asyncFirstInk) == 18 && chanG(asyncFirstInk) == 16 && chanB(asyncFirstInk) == 20);
    gvkHiPreWait();
    CHECK(gvkHiPrePending() == 0);
    makeQuad(&q, 20, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t asyncReadyInk = hiPixel(160 + 19, 80 + 36);
    CHECK(chanR(asyncReadyInk) >= 195 && chanR(asyncReadyInk) <= 220);
    gvkHiPreSetAsync(0);

    /* 2b. PS1-native linear-light 1x pixelation (PRE_PIXELATE_1X + PRE_BLUR_NEAREST) at (20, 10) -> x=160..223:
     *     Verify ALL 8 vertical 1px phases AND ALL 8 horizontal 1px phases produce consistent,
     *     balanced linear-light shading (no black-crushing < 65, darker than pure skin 240),
     *     single-pixel speckle stays warm skin, uniform 8x8 screen blocks, and STP MASK preserved! */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_NEAREST);
    makeQuad(&q, 20, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    for (int phase = 0; phase < 8; ++phase) {
        int lx = phase & 3;
        int lyV = phase >> 2;
        int lyH = 2 + (phase >> 2);
        uint32_t pv = hiPixel(160 + lx * 8 + 4, 80 + lyV * 8 + 4);
        uint32_t ph = hiPixel(160 + lx * 8 + 4, 80 + lyH * 8 + 4);
        /* 14/16 skin (240,210,170) + 2/16 dark (18,16,20) in linear light -> ~(225, 197, 159) */
        CHECK(chanR(pv) >= 218 && chanR(pv) <= 232 && chanG(pv) >= 190 && chanG(pv) <= 204);
        CHECK(chanR(ph) >= 218 && chanR(ph) <= 232 && chanG(ph) >= 190 && chanG(ph) <= 204);
        CHECK(hiPixel(160 + lx * 8, 80 + lyV * 8) == pv);          /* crisp uniform 1x cell */
        CHECK(hiPixel(160 + lx * 8 + 7, 80 + lyV * 8 + 7) == pv);
    }
    uint32_t speckleCell = hiPixel(160 + 4, 80 + 36);
    CHECK(chanR(speckleCell) >= 230 && chanG(speckleCell) >= 200); /* isolated 1px speckle stays warm skin */
    CHECK(hiMask(160 + 24 + 4, 80 + 32 + 4));                      /* STP MASK preserved on 50% clear/STP cell */

    /* 2c. 2x pixelation oracle (PRE_PIXELATE_2X) at (30, 10) -> x=240..303:
     *     Row 4 col 2 has 2px dark line at x=19..20 -> left/right 4px halves each have 25% dark
     *     in linear light (~208), uniform 4px blocks, while pure skin col 1 stays 240. */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_2X);
    makeQuad(&q, 30, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t pix2Half0 = hiPixel(240 + 16, 80 + 36);
    uint32_t pix2Half1 = hiPixel(240 + 20, 80 + 36);
    CHECK(chanR(pix2Half0) >= 195 && chanR(pix2Half0) <= 218);
    CHECK(chanR(pix2Half1) >= 195 && chanR(pix2Half1) <= 218);
    for (int dx = 0; dx < 4; ++dx) CHECK(hiPixel(240 + 16 + dx, 80 + 36) == pix2Half0);
    CHECK(chanR(hiPixel(240 + 12, 80 + 36)) == 240);

    /* 2d. 4x pixelation oracle (PRE_PIXELATE_4X) at (30, 20) -> x=240..303, y=160..223:
     *     Logical col 2 (x=16..23) splits into four 2px wide blocks: [16..17]=skin (240),
     *     [18..19]=50% dark (~170), [20..21]=50% dark (~170), [22..23]=skin (240)! */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_4X);
    makeQuad(&q, 30, 20, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t p4_0 = hiPixel(240 + 16, 160 + 36);
    uint32_t p4_1 = hiPixel(240 + 18, 160 + 36);
    uint32_t p4_2 = hiPixel(240 + 20, 160 + 36);
    uint32_t p4_3 = hiPixel(240 + 22, 160 + 36);
    CHECK(chanR(p4_0) == 240 && hiPixel(240 + 17, 160 + 36) == p4_0);
    CHECK(chanR(p4_1) >= 160 && chanR(p4_1) <= 182 && hiPixel(240 + 19, 160 + 36) == p4_1);
    CHECK(chanR(p4_2) >= 160 && chanR(p4_2) <= 182 && hiPixel(240 + 21, 160 + 36) == p4_2);
    CHECK(chanR(p4_3) == 240 && hiPixel(240 + 23, 160 + 36) == p4_3);

    /* 3. Composable & standalone Bilinear / Soft blur on 8x pack (red/blue split at x=40):
     *    3a. Pixelate 1x + Bilinear at (40, 10) -> x=320..383. */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    makeQuad(&q, 40, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t biMidL = hiPixel(320 + 39, 80 + 36);
    uint32_t biMidR = hiPixel(320 + 40, 80 + 36);
    CHECK(chanR(biMidL) > 80 && chanB(biMidL) > 80);
    CHECK(chanR(biMidR) > 80 && chanB(biMidR) > 80);
    CHECK(chanR(biMidL) > chanR(biMidR));
    CHECK(hiMask(320 + 24 + 4, 80 + 32 + 4)); /* STP MASK preserved under Bilinear */

    /*    3b. Pixelate Off (Full 8x) + Soft blur vs Soft blur (strong) at (50, 10) and (60, 10). */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_OFF);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_SOFT);
    makeQuad(&q, 50, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    CHECK(hiMask(400 + 24 + 3, 80 + 32 + 4)); /* clear fringe next to STP preserves STP MASK */
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_SOFT_STRONG);
    makeQuad(&q, 60, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t softEdge = hiPixel(400 + 39, 80 + 36);
    CHECK(chanR(softEdge) > 60 && chanB(softEdge) > 60);
    int softSpread = 0, strongSpread = 0;
    for (int dx = 32; dx < 48; ++dx) {
        uint32_t ps = hiPixel(400 + dx, 80 + 36);
        uint32_t pg = hiPixel(480 + dx, 80 + 36);
        if (chanR(ps) > 35 && chanB(ps) > 35) ++softSpread;
        if (chanR(pg) > 35 && chanB(pg) > 35) ++strongSpread;
    }
    CHECK(softSpread >= 2 && strongSpread > softSpread);

    /*    3c. Standalone Bilinear on VERIFIED NATIVE 1x texture at (640, 272) -> v = 16,
     *        appearance = Original (no pack), 0x1111 (pure red cols 0..3) / 0x2222 (pure blue cols 4..7). */
    RECT natRect = {640, 272, 2, 8};
    uint16_t natTex[16];
    for (int row = 0; row < 8; ++row) {
        natTex[row * 2 + 0] = 0x1111; /* cols 0..3 = index 1 (pure red) */
        natTex[row * 2 + 1] = 0x2222; /* cols 4..7 = index 2 (pure blue) */
    }
    LoadImage(&natRect, natTex);
    CHECK(textureSetAppearance(PC_TEX_3D, 0)); /* Original: guaranteed native 1x path */
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_OFF);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    makeQuad(&q, 70, 10, 8, 8, tp, clut, 0, 16, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    uint32_t natRed = hiPixel(560 + 4, 80 + 16);
    uint32_t natBlue = hiPixel(560 + 60, 80 + 16);
    uint32_t natBlend = hiPixel(560 + 31, 80 + 16);
    CHECK(chanR(natRed) == 255 && chanG(natRed) == 0 && chanB(natRed) == 0);
    CHECK(chanR(natBlue) == 0 && chanG(natBlue) == 0 && chanB(natBlue) == 255);
    CHECK(chanR(natBlend) > 60 && chanB(natBlend) > 60 && chanG(natBlend) == 0);
    CHECK(textureSetAppearance(PC_TEX_3D, 5)); /* Restore pack appearance for subsequent 8x tests */

    /* 4. Exact 4x4 PS1 RGB555 + ordered dither (ALL 16 phases) on mid-grey (128,128,128) cols 6..7,
     *    plus untextured flat 128 true-colour check (#14) and Authentic semi-transparent blend5 (#13). */
    static const int sonyDither[16] = {-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2};
    resetAllPre();
    /* 4a. Untextured flat 128 with Pixelate=1x + Blur=Bilinear (PS1 colour Off) MUST stay expand5(16)=132 in TRUE colour! */
    hiresSetColor(HIRES_COLOR_TRUE);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_TRUE) == 8);
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    POLY_F4 flat;
    SetPolyF4(&flat);
    setRGB0(&flat, 128, 128, 128);
    flat.x0 = flat.x2 = 100; flat.x1 = flat.x3 = 108;
    flat.y0 = flat.y1 = 20; flat.y2 = flat.y3 = 28;
    DrawPrim(&flat); /* unclassified untextured flat */
    uint32_t flatUnmod = hiPixel(800 + 4, 160 + 4);
    CHECK(chanR(flatUnmod) == 132 && chanG(flatUnmod) == 132 && chanB(flatUnmod) == 132);
    pcTextureClass(&flat, PC_TEX_3D);
    DrawPrim(&flat); /* classified untextured flat with PS1 colour Off */
    flatUnmod = hiPixel(800 + 4, 160 + 4);
    CHECK(chanR(flatUnmod) == 132 && chanG(flatUnmod) == 132 && chanB(flatUnmod) == 132);

    /* 4b. Hardware-accurate PS1 RGB555:
     *     - Unshaded/raw POLY_FT4 (portraits, HUD, raw sprites: DRAW_DITHER=0) quantizes cleanly
     *       to 15-bit RGB555 (132 on mid-grey 128) WITHOUT fake checkerboard dither!
     *     - Shaded Gouraud POLY_GT4 / POLY_G4 (DRAW_DITHER=1) verifies ALL 16 Sony 4x4 dither phases! */
    resetAllPre();
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
    makeQuad(&q, 80, 20, 8, 8, tp, clut, 0, 0, 8, 8); /* raw unshaded POLY_FT4 -> clean RGB555 */
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    for (int ly = 0; ly < 4; ++ly) {
        for (int lx = 6; lx < 8; ++lx) {
            uint32_t pu = hiPixel((80 + lx) * 8 + 4, (20 + ly) * 8 + 4);
            CHECK(chanR(pu) == 132 && chanG(pu) == 132 && chanB(pu) == 132);
        }
    }
    POLY_GT4 sq;
    makeShadedQuad(&sq, 80, 10, 8, 8, tp, clut, 0, 0, 8, 8); /* Gouraud POLY_GT4 -> 4x4 PS1 dither */
    pcTextureClass(&sq, PC_TEX_3D);
    DrawPrim(&sq);
    for (int ly = 0; ly < 4; ++ly) {
        for (int lx = 6; lx < 8; ++lx) {
            int gx = 80 + lx, gy = 10 + ly;
            int expected = sonyDither[(gy & 3) * 4 + (gx & 3)] < 0 ? 123 : 132;
            uint32_t p0 = hiPixel(gx * 8, gy * 8);
            CHECK(chanR(p0) == expected && chanG(p0) == expected && chanB(p0) == expected);
            CHECK(hiPixel(gx * 8 + 7, gy * 8 + 7) == p0);
        }
    }
    /* All 16 phases verified on untextured Gouraud 128 (POLY_G4, DRAW_DITHER=1) at (100..103, 10..13). */
    POLY_G4 gflat;
    SetPolyG4(&gflat);
    setRGB0(&gflat, 128, 128, 128);
    setRGB1(&gflat, 128, 128, 128);
    setRGB2(&gflat, 128, 128, 128);
    setRGB3(&gflat, 128, 128, 128);
    gflat.x0 = gflat.x2 = 100; gflat.x1 = gflat.x3 = 108;
    gflat.y0 = gflat.y1 = 10; gflat.y2 = gflat.y3 = 18;
    pcTextureClass(&gflat, PC_TEX_3D);
    DrawPrim(&gflat);
    for (int ly = 0; ly < 4; ++ly) {
        for (int lx = 0; lx < 4; ++lx) {
            int gx = 100 + lx, gy = 10 + ly;
            int expected = sonyDither[(gy & 3) * 4 + (gx & 3)] < 0 ? 123 : 132;
            uint32_t pf = hiPixel(gx * 8 + 4, gy * 8 + 4);
            CHECK(chanR(pf) == expected && chanG(pf) == expected && chanB(pf) == expected);
        }
    }

    /* 4c. Subtle dither on Gouraud POLY_GT4 produces intermediate blended values (125..130). */
    textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_SUBTLE);
    makeShadedQuad(&sq, 90, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&sq, PC_TEX_3D);
    DrawPrim(&sq);
    int seenSubLow = 0, seenSubHigh = 0;
    for (int ly = 0; ly < 4; ++ly) {
        int r = chanR(hiPixel((90 + 6) * 8, (10 + ly) * 8));
        CHECK(r >= 124 && r <= 131);
        if (r < 128) ++seenSubLow;
        if (r > 128) ++seenSubHigh;
    }
    CHECK(seenSubLow > 0 && seenSubHigh > 0);

    /* 4d. Authentic PS1 semi-transparent blend5: 50% white (255) over black (0) -> expand5(15) = 123 (NOT 127!). */
    resetAllPre();
    POLY_F4 bg, fg;
    SetPolyF4(&bg); setRGB0(&bg, 0, 0, 0);
    bg.x0 = bg.x2 = 110; bg.x1 = bg.x3 = 118; bg.y0 = bg.y1 = 10; bg.y2 = bg.y3 = 18;
    DrawPrim(&bg);
    SetPolyF4(&fg); SetSemiTrans(&fg, 1); setRGB0(&fg, 255, 255, 255);
    fg.x0 = fg.x2 = 110; fg.x1 = fg.x3 = 118; fg.y0 = fg.y1 = 10; fg.y2 = fg.y3 = 18;
    textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
    pcTextureClass(&fg, PC_TEX_3D);
    DrawPrim(&fg);
    uint32_t semiAuth = hiPixel(110 * 8 + 4, 10 * 8 + 4);
    CHECK(chanR(semiAuth) == 123 && chanG(semiAuth) == 123 && chanB(semiAuth) == 123);

    /* A dialogue frame has three operations on one sheet: subtract the
     * shadow, keep the background, paint the rim. Neither transition may
     * borrow the other operation's colour. An actor part stops one texel
     * before the sheet's padding, including with the seam guard disabled. */
    {
        uint16_t edgePal[16] = {0, 0x800a, 0x7fff, 0x001f, 0x7c00};
        uint16_t edges[32];
        for (int y = 0; y < 8; ++y) {
            edges[2*y] = 0x0011;
            edges[2*y+1] = 0x1122;
            edges[16+2*y] = y == 7 ? 0x4444 : 0x3333;
            edges[17+2*y] = y == 7 ? 0x4444 : 0x4333;
        }
        RECT edgeRect = {640, 288, 2, 16}, edgeClut = {976, 482, 16, 1};
        LoadImage(&edgeRect, edges);
        LoadImage(&edgeClut, edgePal);
        int palId = GetClut(976, 482);
        for (int blur = PRE_BLUR_BILINEAR; blur <= PRE_BLUR_SOFT_STRONG; ++blur) {
            resetAllPre();
            textureSetPreBlur(PC_TEX_HUD, blur);
            textureSetPreBlur(PC_TEX_SPRITE, blur);
            POLY_F4 tile;
            SetPolyF4(&tile); setRGB0(&tile, 160, 160, 160);
            setXYWH(&tile, 220, 32, 24, 8);
            DrawPrim(&tile);
            makeQuad(&q, 220, 32, 8, 8, GetTPage(0, 2, 640, 256), palId, 0, 32, 8, 8);
            SetSemiTrans(&q, 1);
            pcTextureClass(&q, PC_TEX_HUD);
            DrawPrim(&q);
            for (int x = 0; x < 64; ++x) {
                uint32_t rgb = hiPixel(220*8 + x, 36*8);
                if (x < 16 || x >= 48) {
                    CHECK(chanR(rgb) >= 70 && chanR(rgb) <= 90 && chanG(rgb) >= 155 && chanG(rgb) <= 166);
                } else if (x < 32) {
                    CHECK(chanR(rgb) >= 155 && chanR(rgb) <= 166 && chanG(rgb) == chanR(rgb));
                } else {
                    CHECK(rgb == 0xffffffu);
                }
            }
            makeQuad(&q, 232, 32, 8, 8, tp, palId, 0, 40, 7, 7);
            pcTextureClass(&q, PC_TEX_SPRITE);
            pcSpritePosePart(&tile, &q, &q.x0, &q.x1, &q.x2, tp, palId, 0, 40, 8, 8);
            DrawPrim(&q);
            CHECK(hiPixel(232*8 + 63, 36*8) == 0x0000ffu);
            CHECK(hiPixel(236*8, 32*8 + 63) == 0x0000ffu);
            widePacketsDone();
        }
    }

    /* 4e. Full 32-level native 15-bit grey ramp (0..31), raw and unshaded:
     *     Authentic and Subtle PS1 colour must return EVERY native level exact
     *     (e.g. 0x4210 -> 0x848484, never +1 to 0x8c8c8c). */
    resetAllPre();
    CHECK(textureSetAppearance(PC_TEX_3D, 0)); /* Original (native 15-bit) */
    uint16_t ramp[32 * 4];
    for (int y = 0; y < 4; ++y) {
        for (int lv = 0; lv < 32; ++lv) {
            uint16_t w = (uint16_t)(lv | (lv << 5) | (lv << 10));
            if (lv == 0) w = 0x8000u; /* opaque black (STP=1, RGB=0) */
            ramp[y * 32 + lv] = w;
        }
    }
    RECT rampRect = {704, 0, 32, 4};
    LoadImage(&rampRect, ramp);
    int rampTp = GetTPage(2, 0, 704, 0);
    for (int pass = 0; pass < 3; ++pass) {
        textureSetPrePs1Color(PC_TEX_3D, pass == 0 ? PRE_PS1_COLOR_OFF :
                              pass == 1 ? PRE_PS1_COLOR_SUBTLE : PRE_PS1_COLOR_AUTHENTIC);
        makeQuad(&q, 120, 10 + pass * 6, 32, 4, rampTp, 0, 0, 0, 32, 4);
        pcTextureClass(&q, PC_TEX_3D);
        DrawPrim(&q);
        for (int lv = 0; lv < 32; ++lv) {
            int want = (lv << 3) | (lv >> 2);
            uint32_t got = hiPixel((120 + lv) * 8 + 4, (10 + pass * 6) * 8 + 4);
            CHECK(chanR(got) == want && chanG(got) == want && chanB(got) == want);
        }
    }
    CHECK(textureSetAppearance(PC_TEX_3D, 5)); /* Restore pack appearance */

    /* 4f. Soft blur transparent-edge coverage rounds identically in interlock and ordered paths:
     *     draw a soft-blurred white island over dark blue and verify the edge blend is smooth
     *     and matches quantized 8-bit coverage. */
    resetAllPre();
    hiresSetColor(HIRES_COLOR_RAW);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
    SetPolyF4(&bg); setRGB0(&bg, 16, 32, 96);
    bg.x0 = bg.x2 = 160; bg.x1 = bg.x3 = 176; bg.y0 = bg.y1 = 10; bg.y2 = bg.y3 = 26;
    DrawPrim(&bg);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_SOFT);
    makeQuad(&q, 160, 10, 8, 8, tp, clut, 0, 0, 8, 8);
    pcTextureClass(&q, PC_TEX_3D);
    DrawPrim(&q);
    {
        /* Col 5 is transparent in the 8x test pack; soft blur bleeds col 4 (blue) into col 5. */
        uint32_t edgePx = hiPixel(160 * 8 + 40, 10 * 8 + 36);
        CHECK(chanB(edgePx) > 96 && chanB(edgePx) < 255);
    }

    /* 5. Per-class independence in a single frame (8x HUD + 2x Field Sprite + 1x Authentic Battle Sprite + 1x Bilinear 3D). */
    resetAllPre();
    hiresSetColor(HIRES_COLOR_RAW);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    textureSetPrePixelate(PC_TEX_SPRITE, PRE_PIXELATE_2X);
    textureSetPreBlur(PC_TEX_SPRITE, PRE_BLUR_NEAREST);
    textureSetPrePixelate(PC_TEX_BATTLE_SPRITE, PRE_PIXELATE_1X);
    textureSetPrePs1Color(PC_TEX_BATTLE_SPRITE, PRE_PS1_COLOR_AUTHENTIC);
    POLY_FT4 mix[4];
    makeQuad(&mix[0], 10, 30, 8, 8, tp, clut, 0, 0, 8, 8);
    makeQuad(&mix[1], 20, 30, 8, 8, tp, clut, 0, 0, 8, 8);
    makeQuad(&mix[2], 30, 30, 8, 8, tp, clut, 0, 0, 8, 8);
    makeQuad(&mix[3], 40, 30, 8, 8, tp, clut, 0, 0, 8, 8);
    OTag ot;
    ClearOTagR(&ot, 1);
    pcWideSetMode(PC_WIDE_FIELD);
    pcTextureClass(&mix[0], PC_TEX_3D);
    pcTextureClass(&mix[1], PC_TEX_SPRITE);
    pcTextureClass(&mix[3], PC_TEX_HUD);
    pcWideSetMode(PC_WIDE_BATTLE);
    pcTextureClass(&mix[2], PC_TEX_SPRITE); /* auto-promoted to PC_TEX_BATTLE_SPRITE */
    pcWideSetMode(PC_WIDE_FIELD);
    for (int i = 0; i < 4; ++i) AddPrim(&ot, &mix[i]);
    DrawOTag(&ot);
    CHECK(chanR(hiPixel(80 + 39, 240 + 36)) > 80 && chanB(hiPixel(80 + 39, 240 + 36)) > 80);
    CHECK(chanR(hiPixel(160 + 16, 240 + 36)) >= 195 && chanR(hiPixel(160 + 16, 240 + 36)) <= 218 &&
          chanR(hiPixel(160 + 12, 240 + 36)) == 240);
    {
        int br = chanR(hiPixel(240 + 48, 240 + 36));
        CHECK(br == 123 || br == 132);
    }
    CHECK(chanR(hiPixel(320 + 8, 240 + 36)) == 240 && chanR(hiPixel(320 + 19, 240 + 36)) == 18);

    /* 6. 3D coarse edge snap logic (default Off -> On -> scale/MSAA/edges interaction). */
    resetAllPre();
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_NEAREST);
    CHECK(texturePre3dRasterScale() == 0 && hiresSceneScaleNow() == 8); /* default Off */
    textureSetPreEdgeSnap3d(1);
    CHECK(texturePre3dRasterScale() == 1 && hiresSceneScaleNow() == 1);
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_2X);
    CHECK(texturePre3dRasterScale() == 2 && hiresSceneScaleNow() == 2);
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_4X);
    CHECK(texturePre3dRasterScale() == 4 && hiresSceneScaleNow() == 4);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    CHECK(texturePre3dRasterScale() == 0 && hiresSceneScaleNow() == 8);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_NEAREST);
    textureSetPreEdgeSnap3d(0);
    CHECK(texturePre3dRasterScale() == 0 && hiresSceneScaleNow() == 8);

    /* 7. 256-colour owned-palette sprite packs:
     *    - parts.tsv + palettes.tsv WITHOUT npcs.tsv (retains palette index, #8)
     *    - correct v=32 & depth=4 for 4-bit source at (640, 288) (#18)
     *    - coherent hit-flash vs sparse 1-colour CLUT non-flash vs uniform STP (#11)
     *    - OOB index rejection when owned palette is smaller than live 8-bit depth (#7)
     *    - .pose fixture with owned 256-colour palette + texturePackFind palette (#10) */
    resetAllPre();
    {
        char spriteRoot[3200], posesDir[3400];
        snprintf(spriteRoot, sizeof(spriteRoot), "%s/sprites", scratch);
        CHECK(packDir(spriteRoot));
        snprintf(posesDir, sizeof(posesDir), "%s/%s/poses", spriteRoot, texturePackVersion());
        CHECK(SDL_CreateDirectory(posesDir));

        /* 4-bit cel at (640, 288) -> tpage ty=256, v=32! */
        RECT sprRect = {640, 288, 2, 8}, sprPalRect = {976, 482, 16, 1};
        uint16_t sprTex[16];
        for (int i = 0; i < 16; ++i) sprTex[i] = 0x3311;
        uint16_t sprPal[16] = {0, 0x001f, 0x03e0, 0x7c00, 0x7fff};
        LoadImage(&sprRect, sprTex);
        LoadImage(&sprPalRect, sprPal);
        int stp = GetTPage(0, 0, 640, 256), sclut = GetClut(976, 482);
        TextureRequest sreq = {stp, sclut, 0, 0, 32, 8, 8, 0, 0};
        const DecodedTexture* snat = textureCacheGet(sreq);
        CHECK(snat != NULL);
        DecodedTexture sd = *snat;

        /* Second 8-bit source at (640, 304) -> v=48, for OOB index rejection with 16-colour owned palette. */
        RECT oobRect = {640, 304, 4, 8};
        uint16_t oobTex[32];
        for (int i = 0; i < 32; ++i) oobTex[i] = 0x0201;
        LoadImage(&oobRect, oobTex);
        int oobTp = GetTPage(1, 0, 640, 256); /* depth=1 (8-bit, 256 live entries) */
        TextureRequest oreq = {oobTp, sclut, 0, 0, 48, 8, 8, 0, 0};
        const DecodedTexture* onat = textureCacheGet(oreq);
        CHECK(onat != NULL);
        DecodedTexture od = *onat;

        /* Third 4-bit source at (640, 320) -> v=64, for 3-line conflicting palettes.tsv rejection. */
        RECT clashRect = {640, 320, 2, 8};
        uint16_t clashTex[16];
        for (int i = 0; i < 16; ++i) clashTex[i] = 0x2211;
        LoadImage(&clashRect, clashTex);
        TextureRequest creq = {stp, sclut, 0, 0, 64, 8, 8, 0, 0};
        const DecodedTexture* cnat = textureCacheGet(creq);
        CHECK(cnat != NULL);
        DecodedTexture cd = *cnat;

        /* Write parts.tsv + palettes.tsv ONLY (no npcs.tsv, no poses.tsv!). */
        char partsPath[3400], palPath[3400];
        snprintf(partsPath, sizeof(partsPath), "%s/parts.tsv", spriteRoot);
        snprintf(palPath, sizeof(palPath), "%s/palettes.tsv", spriteRoot);
        char partsText[512];
        snprintf(partsText, sizeof(partsText),
                 "hero256 %016" PRIx64 " 8 8 4\n"
                 "small16 %016" PRIx64 " 8 8 8\n"
                 "clash3 %016" PRIx64 " 8 8 4\n",
                 sd.texelKey, od.texelKey, cd.texelKey);
        CHECK(writeTextFile(partsPath, partsText));

        char palText[8192];
        int pos = snprintf(palText, sizeof(palText), "hero256");
        for (int i = 1; i <= 255; ++i) {
            uint32_t rgb = 0x010101;
            if (i == 1) rgb = 0x14c8be;
            else if (i == 120) rgb = 0xf5c31e;
            else if (i == 240) rgb = 0xaa28dc;
            pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, " %06x", rgb);
        }
        pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, "\nsmall16");
        for (int i = 1; i <= 15; ++i)
            pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, " %06x", 0x102030);
        /* Three conflicting lines for clash3: the 2nd clears it and the 3rd must stay rejected too. */
        const uint32_t clashCols[3] = {0x112233, 0x445566, 0x778899};
        for (int cl = 0; cl < 3; ++cl) {
            pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, "\nclash3");
            for (int i = 1; i <= 15; ++i)
                pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, " %06x", clashCols[cl]);
        }
        pos += snprintf(palText + pos, sizeof(palText) - (size_t)pos, "\n");
        CHECK(writeTextFile(palPath, palText));

        static uint8_t idxPng[64 * 64 * 4];
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                uint8_t idx = x < 16 ? 1 : x < 40 ? 120 : 240;
                uint8_t* p = idxPng + (y * 64 + x) * 4;
                p[0] = p[1] = p[2] = idx;
                p[3] = 255;
            }
        }
        static uint8_t clashPng[64 * 64 * 4];
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                uint8_t idx = x < 32 ? 1 : 2;
                uint8_t* p = clashPng + (y * 64 + x) * 4;
                p[0] = p[1] = p[2] = idx;
                p[3] = 255;
            }
        }
        CHECK(packPng(spriteRoot, &sd, 1, 64, 64, idxPng));
        /* Same 240-index PNG on small16 (whose owned palette only has 16 entries): MUST be rejected! */
        CHECK(packPng(spriteRoot, &od, 1, 64, 64, idxPng));
        CHECK(packPng(spriteRoot, &cd, 1, 64, 64, clashPng));

        /* Also write two .pose fixtures with DIFFERENT owned 256-colour palettes to verify
         * both .pose loading AND texturePoseStep copying the sampled endpoint's palette (#9). */
        const uint64_t poseKeyA = UINT64_C(0x1122334455667788);
        const uint64_t poseKeyB = UINT64_C(0x1122334455667789);
        const uint64_t poseKeyM = UINT64_C(0x112233445566778a);
        const uint64_t poseKeys[3] = {poseKeyA, poseKeyB, poseKeyM};
        const uint32_t poseCols[3] = {0xaa28dc, 0x20dd66, 0xee9911};
        for (int pk = 0; pk < 3; ++pk) {
            char posePath[3500], posePngPath[3500];
            snprintf(posePath, sizeof(posePath), "%s/%016" PRIx64 ".pose", posesDir, poseKeys[pk]);
            snprintf(posePngPath, sizeof(posePngPath), "%s/%016" PRIx64 ".indices.png", posesDir, poseKeys[pk]);
            char poseText[4096];
            int ppos = snprintf(poseText, sizeof(poseText), "size 8 8\nquad 0 0 8 0 0 8\npalette");
            for (int i = 1; i <= 255; ++i) {
                uint32_t rgb = i == 240 ? poseCols[pk] : 0x223344;
                ppos += snprintf(poseText + ppos, sizeof(poseText) - (size_t)ppos, " %06x", rgb);
            }
            ppos += snprintf(poseText + ppos, sizeof(poseText) - (size_t)ppos, "\n");
            CHECK(writeTextFile(posePath, poseText));
            CHECK(writeRgbaPng(posePngPath, 64, 64, idxPng));
        }

        settingsSet("sprite_packs", spriteRoot);
        texturePackReload();
        CHECK(textureSetAppearance(PC_TEX_SPRITE, 9)); /* Cel 8x */

        /* Verify .pose loaded with interned 256-colour palette, texturePoseStep copies sampled
         * endpoint's palette even when endpoints differ, and texturePackFind exposes palette (#9, #10). */
        const SpritePose* poseA = texturePoseGet(poseKeyA);
        const SpritePose* poseB = texturePoseGet(poseKeyB);
        const SpritePose* poseM = texturePoseGet(poseKeyM);
        CHECK(poseA != NULL && poseA->palette != NULL && poseA->paletteSize == 256);
        CHECK(poseB != NULL && poseB->palette != NULL && poseB->paletteSize == 256);
        CHECK(poseM != NULL && poseM->palette != NULL && poseM->paletteSize == 256);
        CHECK((poseA->palette[240] & 0x00ffffffu) == (0xdcu << 16 | 0x28u << 8 | 0xaau));
        float sw = 0.0f;
        const SpritePose* stepMid = texturePoseStep(poseKeyA, poseKeyB, poseKeyM, 2, 4, &sw);
        CHECK(stepMid == poseM); /* recoloured middle drawing survives motionRepeated (#9) */
        const SpritePose* stepEarly = texturePoseStep(poseKeyA, poseKeyB, poseKeyM, 1, 4, &sw);
        CHECK(stepEarly != NULL && stepEarly->palette != NULL && stepEarly->paletteSize == 256);
        CHECK(stepEarly->palette == poseA->palette || stepEarly->palette == poseM->palette);
        const SpritePose* stepLate = texturePoseStep(poseKeyA, poseKeyB, poseKeyM, 3, 4, &sw);
        CHECK(stepLate != NULL && stepLate->palette != NULL && stepLate->paletteSize == 256);
        CHECK(stepLate->palette == poseB->palette || stepLate->palette == poseM->palette);
        TexturePackImage foundImg;
        CHECK(texturePackFind(TEXTURE_FIND_CEL, sd.texelKey, 0, 8, 8, 16, &foundImg) == 1);
        CHECK(foundImg.palette != NULL && foundImg.paletteSize == 256);
        /* OOB 240-index PNG against 16-entry owned palette MUST be rejected by decoder! */
        CHECK(texturePackFind(TEXTURE_FIND_CEL, od.texelKey, 0, 8, 8, 256, &foundImg) == 0);
        /* Part with 3 conflicting lines in palettes.tsv MUST stay without an owned palette! */
        CHECK(texturePackFind(TEXTURE_FIND_CEL, cd.texelKey, 0, 8, 8, 16, &foundImg) == 1);
        CHECK(foundImg.palette == NULL && foundImg.paletteSize == 0);

        /* Normal CLUT draw at v=32 -> owned 256-colour palette applies (even without npcs.tsv)! */
        makeQuad(&q, 10, 50, 8, 8, stp, sclut, 0, 32, 8, 8);
        pcTextureClass(&q, PC_TEX_SPRITE);
        DrawPrim(&q);
        uint32_t c1 = hiPixel(80 + 4, 400 + 16);
        uint32_t c120 = hiPixel(80 + 24, 400 + 16);
        uint32_t c240 = hiPixel(80 + 48, 400 + 16);
        CHECK(chanR(c1) == 0x14 && chanG(c1) == 0xc8 && chanB(c1) == 0xbe);
        CHECK(chanR(c120) == 0xf5 && chanG(c120) == 0xc3 && chanB(c120) == 0x1e);
        CHECK(chanR(c240) == 0xaa && chanG(c240) == 0x28 && chanB(c240) == 0xdc);

        /* Sparse 1-colour CLUT MUST NOT trigger solid hit-flash (#11). */
        uint16_t sparsePal[16] = {0, 0x7fff};
        LoadImage(&sprPalRect, sparsePal);
        makeQuad(&q, 20, 50, 8, 8, stp, sclut, 0, 32, 8, 8);
        pcTextureClass(&q, PC_TEX_SPRITE);
        DrawPrim(&q);
        uint32_t sparsePx = hiPixel(160 + 24, 400 + 16);
        CHECK(chanR(sparsePx) == 0xf5 && chanG(sparsePx) == 0xc3 && chanB(sparsePx) == 0x1e);

        /* Multicolour all-STP CLUT preserves owned RGBs AND sets destination MASK bit (#11). */
        uint16_t stpPal[16] = {0, 0x801f, 0x83e0, 0xfc00, 0xffff};
        LoadImage(&sprPalRect, stpPal);
        makeQuad(&q, 30, 50, 8, 8, stp, sclut, 0, 32, 8, 8);
        pcTextureClass(&q, PC_TEX_SPRITE);
        DrawPrim(&q);
        uint32_t stpPx = hiPixel(240 + 24, 400 + 16);
        CHECK(chanR(stpPx) == 0xf5 && chanG(stpPx) == 0xc3 && chanB(stpPx) == 0x1e);
        CHECK(hiMask(240 + 24, 400 + 16));

        /* Coherent uniform white hit-flash CLUT -> overrides owned palette with solid white! */
        uint16_t flashPal[16];
        flashPal[0] = 0;
        for (int i = 1; i < 16; ++i) flashPal[i] = 0x7fff;
        LoadImage(&sprPalRect, flashPal);
        makeQuad(&q, 40, 50, 8, 8, stp, sclut, 0, 32, 8, 8);
        pcTextureClass(&q, PC_TEX_SPRITE);
        DrawPrim(&q);
        uint32_t flashPx = hiPixel(320 + 24, 400 + 16);
        CHECK(chanR(flashPx) == 255 && chanG(flashPx) == 255 && chanB(flashPx) == 255);

        /* Slice 1: Cel 8x minification (4x display = 2:1) integrates 1-texel ink lines
         * and anti-aliases diagonal transparent silhouettes via textCover without halos. */
        {
            uint16_t edgeTex[2 * 8];
            for (int y = 0; y < 8; ++y) { edgeTex[y * 2 + 0] = 0x1111; edgeTex[y * 2 + 1] = 0x2222; }
            RECT edgeRect = {640, 336, 2, 8}; /* ty=256, v=80 */
            LoadImage(&edgeRect, edgeTex);
            TextureRequest er = {(uint16_t)stp, (uint16_t)sclut, 0, 0, 80, 8, 8, 0, 0};
            const DecodedTexture* edp = textureCacheGet(er);
            CHECK(edp != NULL);
            DecodedTexture ed = *edp;
            char partsAppend[256];
            snprintf(partsAppend, sizeof(partsAppend), "edge8x %016" PRIx64 " 8 8 4\n", ed.texelKey);
            FILE* pf = fopen(partsPath, "ab");
            CHECK(pf != NULL);
            if (pf) { fputs(partsAppend, pf); fclose(pf); }
            char palAppend[256];
            int epos = snprintf(palAppend, sizeof(palAppend), "edge8x 14c8be 101010");
            for (int i = 3; i <= 15; ++i) epos += snprintf(palAppend + epos, sizeof(palAppend) - (size_t)epos, " 203040");
            epos += snprintf(palAppend + epos, sizeof(palAppend) - (size_t)epos, "\n");
            FILE* plf = fopen(palPath, "ab");
            CHECK(plf != NULL);
            if (plf) { fputs(palAppend, plf); fclose(plf); }
            static uint8_t edgePng[64 * 64 * 4];
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 64; ++x) {
                    /* Vertical outer ink edge at odd cel x=17 (straddles display px dx=8),
                     * interior 1-px ink line at x=24 (straddles dx=12), solid cyan elsewhere,
                     * diagonal transparent cutout x + y < 48. */
                    uint8_t idx = 0;
                    if (x >= 17 && x < 48 && y >= 8 && y < 56) {
                        if (x + y < 48) idx = 0;
                        else if (x == 17 || x == 24) idx = 2; /* 1-cel-texel dark ink lines */
                        else idx = 1;                         /* bright cyan fill */
                    }
                    uint8_t* p = edgePng + (y * 64 + x) * 4;
                    p[0] = p[1] = p[2] = idx;
                    p[3] = 255;
                }
            }
            CHECK(packPng(spriteRoot, &ed, 1, 64, 64, edgePng));
            texturePackReload();
            /* Restore non-flash CLUT so owned palette applies. */
            uint16_t normPal[16] = {0, 0x001f, 0x03e0, 0x7c00, 0x7fff};
            LoadImage(&sprPalRect, normPal);
            hiresSetUpscale(4);
            CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
            RECT bgRect = {60, 50, 8, 8};
            ClearImage(&bgRect, 240, 20, 20);
            makeQuad(&q, 60, 50, 8, 8, stp, sclut, 0, 80, 8, 8);
            pcTextureClass(&q, PC_TEX_SPRITE);
            DrawPrim(&q);
            /* At 4x display, 1 display px covers 2x2 cel texels:
             * - dx = 12 covers cel x=[24,26): half ink (0x10), half cyan (0x14,0xc8,0xbe) -> (0x12,0x6c,0x67).
             * - dx = 8  covers cel x=[16,18): half clear, half ink -> textCover=0.5 over red (240,20,20).
             * - dx = 16 covers cel x=[32,34): pure cyan body.
             * - Diagonal x + y == 48 crosses display pixels with partial textCover over red (240,20,20). */
            uint32_t inkPx = hiPixel(60 * 4 + 12, 50 * 4 + 18);
            uint32_t edgePx = hiPixel(60 * 4 + 8, 50 * 4 + 18);
            uint32_t bodyPx = hiPixel(60 * 4 + 16, 50 * 4 + 18);
            CHECK(chanR(inkPx) == 0x12 && chanG(inkPx) == 0x6c && chanB(inkPx) == 0x67);
            CHECK(chanR(edgePx) > 100 && chanR(edgePx) < 155 && chanG(edgePx) < 30);
            CHECK(chanR(bodyPx) == 0x14 && chanG(bodyPx) == 0xc8 && chanB(bodyPx) == 0xbe);
            int smoothDiag = 0;
            for (int dy = 4; dy < 20; ++dy) {
                for (int dx = 8; dx < 24; ++dx) {
                    uint32_t px = hiPixel(60 * 4 + dx, 50 * 4 + dy);
                    int r = chanR(px), g = chanG(px), b = chanB(px);
                    if (r > 40 && r < 220 && g > 40 && g < 185 && b > 40 && b < 180) smoothDiag++;
                }
            }
            CHECK(smoothDiag >= 4);
            hiresSetUpscale(8);
            CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
        }
    }

    /* 8. Crossed 2x2 upstream pre-effect x downstream .slangp shader stacking (#19):
     *    (pre=Off, chain=Off), (pre=On, chain=Off), (pre=Off, chain=On), (pre=On, chain=On). */
#ifdef XG_HAVE_GLSLANG
    {
        char slangPath[3400];
        snprintf(slangPath, sizeof(slangPath), "%s/port/src/gpu/test/slang/twopass.slangp", XG_ROOT);
        DISPENV disp;
        SetDefDispEnv(&disp, 0, 0, 320, 224);
        PutDispEnv(&disp);
        SetDispMask(1);

        const char* names[4] = {"present_000001.png", "present_000002.png", "present_000003.png", "present_000004.png"};
        SDL_Surface* shots[4] = {NULL, NULL, NULL, NULL};
        for (int c = 0; c < 4; ++c) {
            int preOn = c & 1;
            int chainOn = (c >> 1) & 1;
            resetAllPre();
            if (preOn) {
                textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
                textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
            }
            if (chainOn) {
                CHECK(shaderChainSetPath(slangPath));
                CHECK(shaderChainPasses() > 0);
            } else {
                shaderChainSetPath("");
            }
            makeQuad(&q, 60, 60, 64, 64, tp, clut, 0, 0, 8, 8);
            pcTextureClass(&q, PC_TEX_3D);
            DrawPrim(&q);
            gpuVBlank();
            char path[3400];
            snprintf(path, sizeof(path), "%s/%s", presentDir, names[c]);
            shots[c] = SDL_LoadPNG(path);
            CHECK(shots[c] != NULL);
        }
        /* Upstream pre-effect works alone, downstream shader stacks on top, AND pre-effect survives through shader! */
        CHECK(surfaceDiffers(shots[0], shots[1])); /* pre=Off/chain=Off vs pre=On/chain=Off */
        CHECK(surfaceDiffers(shots[1], shots[3])); /* pre=On/chain=Off  vs pre=On/chain=On  */
        CHECK(surfaceDiffers(shots[2], shots[3])); /* pre=Off/chain=On  vs pre=On/chain=On  */
        for (int c = 0; c < 4; ++c) SDL_DestroySurface(shots[c]);
        shaderChainSetPath("");
    }
#endif

    /* 8b. Live On -> Off -> On toggle + 16:9 wide/narrow face-reuse parity (#7):
     *     both narrow (VRAM) and wide targets must apply pre-shader modifiers
     *     identically even when hiFaceAgain reuses a face, and switching back to
     *     Off immediately returns to the unmodified base pipeline. */
    resetAllPre();
    {
        hiresSetColor(HIRES_COLOR_RAW);
        CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
        presentSetAspectText("16:9");
        pcWideSetMode(PC_WIDE_FIELD);
        GpuDisplay wdisp = {0};
        wdisp.w = 320; wdisp.h = 224; wdisp.enabled = 1; wdisp.clocks = 8;
        wideVBlank(&wdisp);
        DRAWENV wenv;
        SetDefDrawEnv(&wenv, 0, 0, 320, 224);
        PutDrawEnv(&wenv);
        RECT wclr = {0, 0, 320, 224};
        ClearImage(&wclr, 0, 0, 0);

        /* On: 1x Pixelate + Authentic PS1 colour on shaded 128 quad -> both narrow & wide match! */
        textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
        textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
        POLY_GT4 wq;
        makeShadedQuad(&wq, 80, 100, 8, 8, tp, clut, 0, 0, 8, 8);
        OTag wot;
        ClearOTagR(&wot, 1);
        pcTextureClass(&wq, PC_TEX_3D);
        AddPrim(&wot, &wq);
        DrawOTag(&wot);
        gvkBarrier();
        int shift = wideMargin();
        for (int ly = 0; ly < 4; ++ly) {
            for (int lx = 6; lx < 8; ++lx) {
                int gx = 80 + lx, gy = 100 + ly;
                int expected = sonyDither[(gy & 3) * 4 + (gx & 3)] < 0 ? 123 : 132;
                uint32_t np = hiPixel(gx * 8 + 4, gy * 8 + 4);
                uint32_t wp = 0;
                gvkHiRead(1, &wp, (gx + shift) * 8 + 4, gy * 8 + 4, 1, 1);
                wp &= 0x00ffffffu;
                CHECK(chanR(np) == expected && chanG(np) == expected && chanB(np) == expected);
                CHECK(np == wp);
            }
        }

        /* Off: immediately returns to unmodified 8x base pipeline (col 6..7 stays exact 128). */
        resetAllPre();
        ClearImage(&wclr, 0, 0, 0);
        ClearOTagR(&wot, 1);
        makeShadedQuad(&wq, 80, 100, 8, 8, tp, clut, 0, 0, 8, 8);
        pcTextureClass(&wq, PC_TEX_3D);
        AddPrim(&wot, &wq);
        DrawOTag(&wot);
        gvkBarrier();
        uint32_t offN = hiPixel((80 + 6) * 8 + 4, 100 * 8 + 4);
        uint32_t offW = 0;
        gvkHiRead(1, &offW, (80 + 6 + shift) * 8 + 4, 100 * 8 + 4, 1, 1);
        offW &= 0x00ffffffu;
        CHECK(chanR(offN) == 128 && offN == offW);

        /* On again: reuses cached preShaderLook=true pipeline cleanly. */
        textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
        textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
        ClearImage(&wclr, 0, 0, 0);
        ClearOTagR(&wot, 1);
        makeShadedQuad(&wq, 80, 100, 8, 8, tp, clut, 0, 0, 8, 8);
        pcTextureClass(&wq, PC_TEX_3D);
        AddPrim(&wot, &wq);
        DrawOTag(&wot);
        gvkBarrier();
        uint32_t onAgainN = hiPixel((80 + 6) * 8 + 4, 100 * 8 + 4);
        int exp0 = sonyDither[(100 & 3) * 4 + ((80 + 6) & 3)] < 0 ? 123 : 132;
        CHECK(chanR(onAgainN) == exp0);

        widePacketsDone();
        presentSetAspectText("4:3tv");
    }

    /* 8c. Guard that every optimised hires.frag variant in gpu.cmake has a _pre
     *     partner and that vk.c's hiPreShaders[] + vk_scene.c's 6 scene-only depth
     *     modules cover every single one (no silent missing entry). */
    {
#define SPV_NAME_ENTRY(id, file) file,
        static const char* const allShaders[] = {XG_SPV_LIST(SPV_NAME_ENTRY)};
#undef SPV_NAME_ENTRY
        int baseCount = 0, preCount = 0;
        const size_t nShaders = sizeof(allShaders) / sizeof(*allShaders);
        for (size_t i = 0; i < nShaders; ++i) {
            const char* name = allShaders[i];
            size_t len = strlen(name);
            if (strncmp(name, "hires", 5) != 0 || len < 6 || strcmp(name + len - 5, ".frag") != 0) continue;
            if (strcmp(name, "hires_util.frag") == 0) continue;
            if (len >= 8 && strcmp(name + len - 8, "_o0.frag") == 0) continue;
            if (len >= 9 && strcmp(name + len - 9, "_pre.frag") == 0) {
                preCount++;
                continue;
            }
            baseCount++;
            char want[128];
            snprintf(want, sizeof(want), "%.*s_pre.frag", (int)(len - 5), name);
            int found = 0;
            for (size_t j = 0; j < nShaders; ++j) {
                if (strcmp(allShaders[j], want) == 0) { found = 1; break; }
            }
            CHECK(found);
        }
        CHECK(baseCount > 0 && preCount == baseCount);
        CHECK(gvkHiPreShaderCount() + 6 == preCount);
    }

    /* 8d. Host RGBA image quads (pcHostImagePrim + pcSkipHiPrim):
     *     - 3x opaque Battle portrait (enemy turn picture) blurs under Battle portraits Soft blur
     *       and pixelates cleanly under 1x without changing native 1x VRAM;
     *     - 1x transparent Battle text bitmap (Enemy info name/digits) blurs softly over background under
     *       Battle text Soft blur while pcSkipHiPrim keeps the flat TILE out of the hi-res copy. */
    resetAllPre();
    {
        static uint8_t port3x[16 * 3 * 16 * 3 * 4];
        for (int y = 0; y < 48; ++y) {
            for (int x = 0; x < 48; ++x) {
                uint8_t* p = port3x + (y * 48 + x) * 4;
                if (x < 24) { p[0] = 240; p[1] = 240; p[2] = 240; }
                else        { p[0] = 16;  p[1] = 16;  p[2] = 220; }
                p[3] = 255;
            }
        }
        static uint8_t txt1x[16 * 12 * 4];
        memset(txt1x, 0, sizeof(txt1x));
        for (int y = 2; y < 10; ++y) {
            for (int x = 4; x < 8; ++x) {
                uint8_t* p = txt1x + (y * 16 + x) * 4;
                p[0] = 248; p[1] = 248; p[2] = 248; p[3] = 255;
            }
        }
        RECT hclr = {160, 140, 64, 32};
        ClearImage(&hclr, 0, 0, 0);
        textureSetPreBlur(PC_TEX_BATTLE_PORTRAIT, PRE_BLUR_SOFT_STRONG);
        textureSetPreBlur(PC_TEX_BATTLE_TEXT, PRE_BLUR_SOFT_STRONG);
        CHECK(pcPreLookSampled(PC_TEX_BATTLE_PORTRAIT) && pcPreLookSampled(PC_TEX_BATTLE_TEXT) && !pcPreLookSampled(PC_TEX_TEXT));

        OTag hot;
        ClearOTagR(&hot, 1);
        TILE nativeOnly;
        setlen(&nativeOnly, 3);
        setcode(&nativeOnly, 0x60);
        setRGB0(&nativeOnly, 0, 240, 0);
        nativeOnly.x0 = 190; nativeOnly.y0 = 144; nativeOnly.w = 16; nativeOnly.h = 12;
        AddPrim(&hot, &nativeOnly);
        pcSkipHiPrim(&nativeOnly);

        POLY_F4 pq, tq;
        setlen(&pq, 5); setcode(&pq, 0x28); setRGB0(&pq, 128, 128, 128);
        setXYWH(&pq, 164, 144, 16, 16);
        AddPrim(&hot, &pq);
        pcHostImagePrim(&pq, port3x, 16, 16, 3, PC_TEX_BATTLE_PORTRAIT, 0, 0, 9001);

        setlen(&tq, 5); setcode(&tq, 0x28); setRGB0(&tq, 128, 128, 128);
        setXYWH(&tq, 190, 144, 16, 12);
        AddPrim(&hot, &tq);
        pcHostImagePrim(&tq, txt1x, 16, 12, 1, PC_TEX_BATTLE_TEXT, 0, 0, 9002);

        DrawOTag(&hot);
        gvkBarrier();

        /* Portrait boundary at x = 164 + 8 = 172 (hi x = 172*8): Soft blur mixes white (240) and blue (16,16,220). */
        uint32_t pb = hiPixel(172 * 8, 152 * 8);
        CHECK(chanR(pb) > 40 && chanR(pb) < 210 && chanB(pb) > 150);
        /* Text edge at x = 190 + 3 (1px left of white bar, hi x = 193*8 + 7): soft halo over black, NO green native tile! */
        uint32_t te = hiPixel(193 * 8 + 7, 150 * 8);
        CHECK(chanR(te) > 15 && chanR(te) < 230 && chanG(te) == chanR(te) && chanB(te) == chanR(te));
        /* Far transparent area at x = 190 + 13 (hi x = 203*8 + 4): stays black (skipped green native tile). */
        uint32_t tf = hiPixel(203 * 8 + 4, 150 * 8);
        CHECK(tf == 0);
        /* Native 1x VRAM still received the green TILE at (203, 150)! */
        uint32_t nv = 0;
        RECT nr = {203, 150, 2, 1};
        StoreImage(&nr, &nv);
        DrawSync(0);
        uint16_t nv0 = (uint16_t)(nv & 0xffffu);
        CHECK(((nv0 >> 5) & 31) >= 28 && (nv0 & 31) == 0);

        /* The turn column can use either the ordinary portrait filter or
         * the pre-shader Bilinear choice. Test the actual generated image
         * at 3x (finer picture) and 1x (original engine, smaller sprite). */
        resetAllPre();
        textureSetFilter(PC_TEX_BATTLE_PORTRAIT, TEXTURE_FILTER_NEAREST);
        CHECK(!pcPreLookSampled(PC_TEX_BATTLE_PORTRAIT));
        for (int pass = 0; pass < 2; ++pass) {
            textureSetFilter(PC_TEX_BATTLE_PORTRAIT, pass ? TEXTURE_FILTER_NEAREST : TEXTURE_FILTER_LINEAR);
            textureSetPreBlur(PC_TEX_BATTLE_PORTRAIT, pass ? PRE_BLUR_BILINEAR : PRE_BLUR_NEAREST);
            CHECK(pcPreLookSampled(PC_TEX_BATTLE_PORTRAIT));
            for (int sc = 1; sc <= 3; sc += 2) {
                uint8_t small[16 * 16 * 4];
                for (int y = 0; y < 16; ++y)
                    for (int x = 0; x < 16; ++x)
                        memcpy(&small[4 * (y * 16 + x)], &port3x[4 * (y * 3 * 48 + x * 3)], 4);
                ClearImage(&hclr, 0, 0, 0);
                ClearOTagR(&hot, 1);
                AddPrim(&hot, &pq);
                pcHostImagePrim(&pq, sc == 1 ? small : port3x, 16, 16, sc, PC_TEX_BATTLE_PORTRAIT,
                                0, 0, 9010 + pass * 4 + sc);
                DrawOTag(&hot);
                uint32_t edge = hiPixel(172 * 8, 152 * 8);
                CHECK(chanR(edge) > 45 && chanR(edge) < 206 && chanB(edge) > 200);
            }
        }

        /* Half-scale PC_TEX_BATTLE_HUD quad with pcNativeTexelPrim matches PC_TEX_BATTLE_TEXT
         * pixel-for-pixel when all options are off, and blurs under Battle HUD when on. */
        resetAllPre();
        ClearImage(&hclr, 0, 0, 0);
        POLY_FT4 hqA, hqB;
        makeQuad(&hqA, 164, 144, 4, 4, tp, clut, 0, 16, 8, 8);
        pcTextureClass(&hqA, PC_TEX_BATTLE_TEXT);
        DrawPrim(&hqA);
        makeQuad(&hqB, 180, 144, 4, 4, tp, clut, 0, 16, 8, 8);
        pcTextureClass(&hqB, PC_TEX_BATTLE_HUD);
        pcNativeTexelPrim(&hqB);
        DrawPrim(&hqB);
        for (int dy = 0; dy < 32; ++dy) {
            for (int dx = 0; dx < 32; ++dx) {
                CHECK(hiPixel(164 * 8 + dx, 144 * 8 + dy) == hiPixel(180 * 8 + dx, 144 * 8 + dy));
            }
        }
    }

    /* 8e. A command word/digit and a battle's other text share a native
     * red-blue glyph. The marked glyph follows the Battle HUD's filter, the
     * other Battle text's, and neither that of the text outside battles. */
    pcWideSetMode(PC_WIDE_BATTLE);
    LoadImage(&natRect, natTex);
    LoadImage(&palRect, pal);
    for (int pass = 0; pass < 6; ++pass) {
        resetAllPre();
        if (pass == 1 || pass == 5) textureSetPreBlur(PC_TEX_BATTLE_HUD, PRE_BLUR_BILINEAR);
        if (pass == 2) textureSetPreBlur(PC_TEX_BATTLE_HUD, PRE_BLUR_SOFT);
        if (pass == 3 || pass == 5) textureSetPreBlur(PC_TEX_BATTLE_TEXT, PRE_BLUR_BILINEAR);
        if (pass == 4) textureSetPreBlur(PC_TEX_TEXT, PRE_BLUR_BILINEAR);
        const int hudSmooth = pass == 1 || pass == 2 || pass == 5, textSmooth = pass == 3 || pass == 5;
        POLY_FT4 glyph, label;
        makeQuad(&glyph, 164, 144, 8, 8, tp, clut, 0, 16, 8, 8);
        pcBattleHudGlyphPrim(&glyph);
        pcTextureClassDefault(&glyph, PC_TEX_TEXT);
        pcWidePrim(&glyph, 0, PC_WIDE_NOEXTEND);
        CHECK(widePacket(&glyph) && widePacket(&glyph)->texClass == PC_TEX_BATTLE_TEXT);
        CHECK(widePacket(&glyph)->flags & PC_WIDE_BATTLE_HUD_GLYPH);
        DrawPrim(&glyph);
        makeQuad(&label, 180, 144, 8, 8, tp, clut, 0, 16, 8, 8);
        pcTextureClass(&label, PC_TEX_TEXT);
        DrawPrim(&label);
        uint32_t a = hiPixel(164 * 8 + 31, 148 * 8);
        uint32_t b = hiPixel(180 * 8 + 31, 148 * 8);
        if (hudSmooth) CHECK(chanR(a) > 50 && chanB(a) > 50);
        else CHECK(chanR(a) > 220 && chanB(a) == 0);
        if (textSmooth) CHECK(chanR(b) > 50 && chanB(b) > 50);
        else CHECK(chanR(b) > 220 && chanB(b) == 0);
        if (hudSmooth == textSmooth) CHECK(a == b);
    }
    pcWideSetMode(PC_WIDE_FIELD);

    /* 8f. A word is one picture; a cell of ink alone is a piece of something and keeps its square edge. */
    CHECK(checkWords() == 0);
    CHECK(checkLines() == 0);
    pcWideSetMode(PC_WIDE_BATTLE);
    resetAllPre();
    textureSetPreBlur(PC_TEX_BATTLE_TEXT, PRE_BLUR_BILINEAR);
    LoadImage(&natRect, natTex);
    LoadImage(&palRect, pal);
    makeQuad(&q, 164, 144, 8, 8, tp, clut, 0, 16, 8, 8);
    pcTextureClass(&q, PC_TEX_TEXT);
    uint32_t beside = hiPixel(164 * 8 - 1, 148 * 8);
    DrawPrim(&q);
    CHECK(hiPixel(164 * 8 - 1, 148 * 8) == beside && hiPixel(164 * 8, 148 * 8) == 0x0000ffu);
    pcWideSetMode(PC_WIDE_FIELD);

    /* 9. Save distinct non-default settings across all 11 classes + pre_3d_edge_snap=1 for restart pass. */
    resetAllPre();
    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_3D, PRE_BLUR_BILINEAR);
    textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_AUTHENTIC);
    textureSetPrePixelate(PC_TEX_SPRITE, PRE_PIXELATE_2X);
    textureSetPreBlur(PC_TEX_SPRITE, PRE_BLUR_NEAREST);
    textureSetPrePs1Color(PC_TEX_SPRITE, PRE_PS1_COLOR_SUBTLE);
    textureSetPrePixelate(PC_TEX_BATTLE_SPRITE, PRE_PIXELATE_4X);
    textureSetPreBlur(PC_TEX_BATTLE_SPRITE, PRE_BLUR_SOFT);
    textureSetPrePs1Color(PC_TEX_BATTLE_SPRITE, PRE_PS1_COLOR_OFF);
    textureSetPrePixelate(PC_TEX_PORTRAIT, PRE_PIXELATE_OFF);
    textureSetPreBlur(PC_TEX_PORTRAIT, PRE_BLUR_SOFT_STRONG);
    textureSetPrePs1Color(PC_TEX_PORTRAIT, PRE_PS1_COLOR_SUBTLE);
    textureSetPrePixelate(PC_TEX_MENU_PORTRAIT, PRE_PIXELATE_2X);
    textureSetPrePixelate(PC_TEX_BATTLE_PORTRAIT, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_HUD, PRE_BLUR_BILINEAR);
    textureSetPreBlur(PC_TEX_BATTLE_HUD, PRE_BLUR_SOFT);
    textureSetPrePs1Color(PC_TEX_ICON, PRE_PS1_COLOR_AUTHENTIC);
    textureSetPreBlur(PC_TEX_TEXT, PRE_BLUR_SOFT_STRONG);
    textureSetPrePixelate(PC_TEX_BATTLE_TEXT, PRE_PIXELATE_4X);
    textureSetPreBlur(PC_TEX_BATTLE_TEXT, PRE_BLUR_BILINEAR);
    textureSetPreEdgeSnap3d(1);

    printf("pre-shader GPU modifiers: %d checks passed\n", checks);
    gpuShutdown();
    SDL_Quit();
    return 0;
}
