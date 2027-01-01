/* A line of the game's letters on a HUD (port/src/game/main/hudtext.c): its rectangles from a made-up image, and
 * what the rendering hands to the game's one-line printer. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "main/dialog.h"
#include "pc_hudtext.h"
#include "pc_wide.h"

static int checks;
#include "test/check.h"

enum { MAX = 12 };

u16 fontPalettes[16];

static struct {
    u8* codes;
    u16* image;
    s32 units, flag, calls, clean;
} rendered;
s32 renderString(u8* text, u16* img, s16 units, s32 flag) {
    rendered.codes = text;
    rendered.image = img;
    rendered.units = units;
    rendered.flag = flag;
    rendered.calls++;
    rendered.clean = 1;
    for (int i = 0; i < PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS; i++) {
        if (img[i]) rendered.clean = 0;
    }
    return 57;
}

static void* linked[32];
static void* linkedTo;
static int links;
void pcTextureTextPrim(void* ot, void* p) {
    linkedTo = ot;
    if (links < 32) linked[links] = p;
    links++;
}

static int wideCalls, wideDx, wideFlags;
static int skipHiCalls, hostCalls, hostW, hostH, hostScale, hostClass, hostDx, preSampled;
static u8 hostRgbaBuf[256 * (PC_HUDTEXT_ROWS + 2) * 4];
static const u8* hostRgba;
static void* hostPrim;
void AddPrim(void* ot, void* p) {
    (void)ot;
    hostPrim = p;
}
void pcSkipHiPrim(void* p) { (void)p; skipHiCalls++; }
void pcHostImagePrim(void* p, const void* rgba, int w, int h, int scale, int texClass, int dx, unsigned int flags,
                     unsigned long long rev) {
    size_t bytes = (size_t)w * (size_t)h * (size_t)scale * (size_t)scale * 4u;
    (void)p; (void)flags; (void)rev;
    hostCalls++;
    if (rgba && bytes <= sizeof(hostRgbaBuf)) {
        memcpy(hostRgbaBuf, rgba, bytes);
        hostRgba = hostRgbaBuf;
    } else {
        hostRgba = NULL;
    }
    hostW = w; hostH = h; hostScale = scale; hostClass = texClass; hostDx = dx;
}
int pcPreLookSampled(int kind) { return kind == PC_TEX_TEXT ? preSampled == 1 : kind == PC_TEX_BATTLE_TEXT && preSampled == 2; }
void pcWidePrim(void* p, int dx, unsigned int flags) {
    (void)p;
    wideCalls++;
    wideDx = dx;
    wideFlags = (int)flags;
}

static void put(u16* image, s32 stride, s32 x, s32 y, s32 v) {
    image[y * stride + (x >> 2)] |= v << ((x & 3) * 4);
}

static int isBlock(const TILE* t, s32 x, s32 y, s32 w, s32 h, s32 r, s32 g, s32 b) {
    return t->x0 == x && t->y0 == y && t->w == w && t->h == h && t->r0 == r && t->g0 == g && t->b0 == b &&
           t->code == 0x60;
}

static int isTile(const TILE* t, s32 x, s32 y, s32 w, s32 r, s32 g, s32 b) {
    return isBlock(t, x, y, w, 1, r, g, b);
}

/* The rectangles as they are drawn, the last one first: each pixel in its own colour, and nothing beside them. */
static int painted(const u16* image, s32 stride, s32 width) {
    static TILE tiles[2000];
    u8 seen[PC_HUDTEXT_ROWS][PC_HUDTEXT_STRIDE * 4] = {0};
    OTag ot[1];
    s32 n = pcHudTextDraw(ot, tiles, 0, 2000, image, stride, width, 0, 0, 0, PC_TEX_TEXT);
    s32 i, x, y;

    for (i = n; i-- > 0;) {
        for (y = tiles[i].y0; y < tiles[i].y0 + tiles[i].h; y++) {
            for (x = tiles[i].x0; x < tiles[i].x0 + tiles[i].w; x++) {
                seen[y][x] = tiles[i].r0 == 8 ? 2 : tiles[i].g0 ? 1 : 3;
            }
        }
    }
    for (y = 0; y < PC_HUDTEXT_ROWS; y++) {
        for (x = 0; x < stride * 4; x++) {
            s32 v = x < width + 4 ? image[y * stride + (x >> 2)] >> ((x & 3) * 4) & 3 : 0;
            if (seen[y][x] != v) return -1;
        }
    }
    return n;
}

static int layers(void) {
    u16 image[PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS];
    u32 seed = 1;
    s32 i, x, y;

    /* a letter in its outline: its stem and its foot, and the outline in three */
    memset(image, 0, sizeof image);
    for (y = 1; y < 8; y++) {
        for (x = 4; x < (y < 5 ? 8 : 11); x++) {
            s32 body = (x > 4 && x < 7 && y > 1 && y < 7) || (y == 6 && x > 4 && x < 10);
            if (y > 1 || x < 8) put(image, PC_HUDTEXT_STRIDE, x, y, body ? 1 : 2);
        }
    }
    CHECK(painted(image, PC_HUDTEXT_STRIDE, 20) == 4);

    /* whatever the image holds, up to the width and to the end of its rows */
    for (i = 0; i < 50; i++) {
        memset(image, 0, sizeof image);
        for (x = 0; x < PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS; x++) {
            seed = seed * 1103515245 + 12345;
            image[x] = (seed >> 16) & 0x3333;
        }
        CHECK(painted(image, PC_HUDTEXT_STRIDE, i * 3) > 0);
        CHECK(painted(image, 4, 4 + i % 16) > 0);
    }
    return 0;
}

/* Equal runs right below each other are one rectangle; another width, place or colour, or a row between, is not. The
 * letters come first, then the outline's colour under all of it. */
static int blocks(void) {
    u16 image[PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS];
    TILE tiles[MAX];
    OTag ot[1];
    s32 y;

    memset(image, 0, sizeof image);
    for (y = 1; y < 4; y++) { /* a stem three rows high, two pixels wide, and a foot */
        put(image, PC_HUDTEXT_STRIDE, 5, y, 1);
        put(image, PC_HUDTEXT_STRIDE, 6, y, 1);
    }
    put(image, PC_HUDTEXT_STRIDE, 5, 4, 1);
    put(image, PC_HUDTEXT_STRIDE, 9, 2, 2); /* beside it, a colour each row, then the first again */
    put(image, PC_HUDTEXT_STRIDE, 9, 3, 3);
    put(image, PC_HUDTEXT_STRIDE, 9, 5, 3);
    put(image, PC_HUDTEXT_STRIDE, 5, 12, 1);
    links = 0;
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 20, 100, -2, 0, PC_TEX_TEXT) == 10);
    CHECK(links == 10);
    CHECK(isBlock(&tiles[0], 105, -1, 2, 3, 0xF8, 0xF8, 0xF8));
    CHECK(isTile(&tiles[1], 109, 1, 1, 0xF8, 0, 0));
    CHECK(isTile(&tiles[2], 105, 2, 1, 0xF8, 0xF8, 0xF8));
    CHECK(isTile(&tiles[3], 109, 3, 1, 0xF8, 0, 0));
    CHECK(isTile(&tiles[4], 105, 10, 1, 0xF8, 0xF8, 0xF8));
    CHECK(isBlock(&tiles[5], 105, -1, 2, 3, 8, 8, 8));
    CHECK(isBlock(&tiles[6], 109, 0, 1, 2, 8, 8, 8));
    CHECK(isTile(&tiles[7], 105, 2, 1, 8, 8, 8));
    return 0;
}

static int rectangles(void) {
    u16 image[PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS];
    TILE tiles[MAX + 1];
    OTag ot[1];
    s32 i;

    memset(image, 0, sizeof image);
    fontPalettes[1] = 0x7FFF; /* white */
    fontPalettes[2] = 0x0421; /* the darkest grey: 1, 1, 1 */
    fontPalettes[3] = 0x001F; /* red */
    /* row 0: a run over a halfword's edge, then its shadow right behind it; row 12: one alone */
    for (i = 2; i < 7; i++) put(image, PC_HUDTEXT_STRIDE, i, 0, 1);
    put(image, PC_HUDTEXT_STRIDE, 7, 0, 2);
    put(image, PC_HUDTEXT_STRIDE, 9, 12, 3);
    put(image, PC_HUDTEXT_STRIDE, 30, 12, 1); /* beyond the width */

    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 20, 100, 50, 53, PC_TEX_TEXT) == 4);
    CHECK(isTile(&tiles[0], 102, 50, 5, 0xF8, 0xF8, 0xF8));
    CHECK(isTile(&tiles[1], 109, 62, 1, 0xF8, 0, 0));
    CHECK(isTile(&tiles[2], 102, 50, 6, 8, 8, 8));
    CHECK(isTile(&tiles[3], 109, 62, 1, 8, 8, 8));
    CHECK(links == 4 && linkedTo == ot && linked[0] == &tiles[0] && linked[3] == &tiles[3]);
    CHECK(wideCalls == 4 && wideDx == 53 && wideFlags == 0);

    /* behind what is taken already, and never past the caller's last one */
    links = 0;
    memset(&tiles[MAX], 0xA5, sizeof tiles[MAX]);
    CHECK(pcHudTextDraw(ot, tiles, MAX - 2, MAX, image, PC_HUDTEXT_STRIDE, 20, 0, 0, 0, PC_TEX_TEXT) == MAX);
    CHECK(links == 2 && linked[0] == &tiles[MAX - 2] && ((u8*)&tiles[MAX])[0] == 0xA5);
    CHECK(pcHudTextDraw(ot, tiles, MAX, MAX, image, PC_HUDTEXT_STRIDE, 20, 0, 0, 0, PC_TEX_TEXT) == MAX && links == 2);

    /* an empty image takes none */
    memset(image, 0, sizeof image);
    CHECK(pcHudTextDraw(ot, tiles, 1, MAX, image, PC_HUDTEXT_STRIDE, 140, 0, 0, 0, PC_TEX_TEXT) == 1 && links == 2);

    /* another image's own row length, whose end ends a run and the row */
    put(image, 2, 7, 1, 1);
    put(image, 2, 0, 2, 1);
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, 2, 8, 0, 0, 0, PC_TEX_TEXT) == 4);
    CHECK(isTile(&tiles[0], 7, 1, 1, 0xF8, 0xF8, 0xF8) && isTile(&tiles[1], 0, 2, 1, 0xF8, 0xF8, 0xF8));
    return 0;
}

static int rendering(void) {
    static u16 image[PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS];
    u8 codes[4] = {0x30, 0x31, 0};

    memset(image, 0xFF, sizeof image);
    CHECK(pcHudTextRender(codes, image) == 57);
    CHECK(rendered.calls == 1 && rendered.codes == codes && rendered.image == image && rendered.clean);
    CHECK(rendered.units == PC_HUDTEXT_UNITS && rendered.flag == 0);
    return 0;
}

static int hostImage(void) {
    static u16 image[PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS];
    static TILE tiles[MAX];
    OTag ot[1];
    fontPalettes[1] = 0x7FFF;
    fontPalettes[2] = 0x0421;
    fontPalettes[3] = 0x001F;
    memset(image, 0, sizeof image);
    put(image, PC_HUDTEXT_STRIDE, 2, 1, 1);
    put(image, PC_HUDTEXT_STRIDE, 3, 1, 2);
    put(image, PC_HUDTEXT_STRIDE, 4, 1, 3);

    preSampled = 0;
    skipHiCalls = hostCalls = 0;
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_TEXT) > 0);
    CHECK(hostCalls == 0 && skipHiCalls == 0);

    preSampled = 1;
    skipHiCalls = hostCalls = 0;
    s32 n = pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_TEXT);
    CHECK(n > 0 && hostCalls == 1 && skipHiCalls == n);
    /* the line's 12 x 13 pixels and a clear one on every side */
    CHECK(hostW == 14 && hostH == PC_HUDTEXT_ROWS + 2 && hostScale == 1 && hostClass == PC_TEX_TEXT && hostDx == 40);
    CHECK(hostRgba != NULL);
    {
        const POLY_F4* q = hostPrim;
        CHECK(q->x0 == 9 && q->y0 == 19 && q->x3 == 9 + 14 && q->y3 == 19 + PC_HUDTEXT_ROWS + 2);
    }
    /* (2,1) white body, (3,1) dark outline, (4,1) red body; the rest clear */
    CHECK(hostRgba[(2 * hostW + 3) * 4 + 0] == 0xF8 && hostRgba[(2 * hostW + 3) * 4 + 3] == 0xFF);
    CHECK(hostRgba[(2 * hostW + 4) * 4 + 0] == 0x08 && hostRgba[(2 * hostW + 4) * 4 + 3] == 0xFF);
    CHECK(hostRgba[(2 * hostW + 5) * 4 + 0] == 0xF8 && hostRgba[(2 * hostW + 5) * 4 + 2] == 0x00 &&
          hostRgba[(2 * hostW + 5) * 4 + 3] == 0xFF);
    {
        int filled = 0;
        for (int i = 0; i < hostW * hostH; i++) filled += hostRgba[i * 4 + 3] != 0;
        CHECK(filled == 3);
    }

    /* letters on every side of the line: none of them on the image's edge */
    for (s32 i = 0; i < PC_HUDTEXT_ROWS; i++) {
        put(image, PC_HUDTEXT_STRIDE, 0, i, 1);
        put(image, PC_HUDTEXT_STRIDE, 11, i, 1);
    }
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_TEXT) > 0);
    for (int y = 0; y < hostH; y++) {
        for (int x = 0; x < hostW; x++) {
            int side = x == 0 || y == 0 || x == hostW - 1 || y == hostH - 1;
            if (side) CHECK(hostRgba[(y * hostW + x) * 4 + 3] == 0);
            else if (x == 1 || x == hostW - 2) CHECK(hostRgba[(y * hostW + x) * 4 + 3] == 0xFF);
        }
    }
    n = pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_TEXT);
    preSampled = 2;
    hostCalls = skipHiCalls = 0;
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_TEXT) == n);
    CHECK(hostCalls == 0 && skipHiCalls == 0);
    CHECK(pcHudTextDraw(ot, tiles, 0, MAX, image, PC_HUDTEXT_STRIDE, 8, 10, 20, 40, PC_TEX_BATTLE_TEXT) == n);
    CHECK(hostCalls == 1 && skipHiCalls == n && hostClass == PC_TEX_BATTLE_TEXT);
    preSampled = 0;
    return 0;
}

int main(void) {
    if (rectangles() || blocks() || layers() || rendering() || hostImage()) return 1;
    printf("hudtexttest: %d checks passed\n", checks);
    return 0;
}
