/* A line of the game's own dialogue letters for a screen's HUD (include/pc_hudtext.h): the Enemy info window's way
 * of drawing its names, for every screen. */
#include "common.h"
#include "psyq.h"
#include "main/dialog.h"
#include "pc_wide.h"
#include "pc_hudtext.h"

s32 pcHudTextRender(u8* codes, u16* image) {
    s32 k;

    for (k = 0; k < PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS; k++) {
        image[k] = 0;
    }
    return renderString(codes, image, PC_HUDTEXT_UNITS, 0);
}

static u8 colour(u16 c, s32 shift) {
    return ((c >> shift) & 0x1F) << 3;
}

#define ACROSS (PC_HUDTEXT_STRIDE * 4) /* the pixels of a row whose rectangles can grow */

/* Pixel px of a row in one of the two layers: the letters (1, 3), or the outline (2) under all of them. */
static s32 pixel(const u16* row, s32 px, s32 under) {
    s32 v = (row[px >> 2] >> ((px & 3) * 4)) & 3;

    if (under) return v ? 2 : 0;
    return v == 2 ? 0 : v;
}

static s32 drawLayer(OTag* ot, TILE* tiles, s32 used, s32 max, const u16* image, s32 stride, s32 end, s32 x, s32 y,
                     s32 wideDx, s32 under, s32 skipHi) {
    TILE* above[ACROSS] = {0}; /* the last rectangle from each pixel: an equal run right below makes it a row higher */
    s32 row;
    s32 px;

    for (row = 0; row < PC_HUDTEXT_ROWS; row++) {
        px = 0;
        while (px < end) {
            s32 v = pixel(&image[row * stride], px, under);
            s32 start = px;
            TILE* t;
            u16 c;
            if (v == 0) {
                px++;
                continue;
            }
            while (px < end && pixel(&image[row * stride], px, under) == v) {
                px++;
            }
            c = fontPalettes[v]; /* the line's CLUT: 1 and 3 body, 2 outline */
            t = start < ACROSS ? above[start] : NULL;
            if (t != NULL && t->w == px - start && t->y0 + t->h == y + row && t->r0 == colour(c, 0) &&
                t->g0 == colour(c, 5) && t->b0 == colour(c, 10)) {
                t->h++;
                continue;
            }
            if (used >= max) {
                return used;
            }
            if (start < ACROSS) above[start] = &tiles[used];
            setlen(&tiles[used], 3);
            setcode(&tiles[used], 0x60); /* TILE, opaque */
            setRGB0(&tiles[used], colour(c, 0), colour(c, 5), colour(c, 10));
            tiles[used].x0 = x + start;
            tiles[used].y0 = y + row;
            tiles[used].w = px - start;
            tiles[used].h = 1;
            pcTextureTextPrim(ot, &tiles[used]);
            pcWidePrim(&tiles[used], wideDx, 0);
            if (skipHi) pcSkipHiPrim(&tiles[used]);
            used++;
        }
    }
    return used;
}

/* One host quad per name, status or digit. A full roster can exceed 64
 * before DrawOTag consumes the list. Match the packet's 8-bit image pool.
 * Letters reach the image's sides: a clear pixel all round lets a blurred
 * outline fade out there instead of ending on the quad's edge. */
enum { HUDTEXT_HOST_SLOTS = 256, HUDTEXT_HOST_EDGE = 1, HUDTEXT_HOST_MAX_W = 256 };
static POLY_F4 hudTextHostQuads[HUDTEXT_HOST_SLOTS];
static u32 hudTextHostNext;
static unsigned long long hudTextHostRev;

static int drawHostImage(OTag* ot, const u16* image, s32 stride, s32 end, s32 x, s32 y, s32 wideDx, int texClass) {
    s32 w = end > HUDTEXT_HOST_MAX_W - 2 * HUDTEXT_HOST_EDGE ? HUDTEXT_HOST_MAX_W - 2 * HUDTEXT_HOST_EDGE : end;
    s32 across = w + 2 * HUDTEXT_HOST_EDGE, down = PC_HUDTEXT_ROWS + 2 * HUDTEXT_HOST_EDGE;
    s32 row, px, any = 0;
    u32 slot;
    u8 rgba[HUDTEXT_HOST_MAX_W * (PC_HUDTEXT_ROWS + 2 * HUDTEXT_HOST_EDGE) * 4];
    POLY_F4* q;

    if (w <= 0) return 0;
    for (row = 0; row < PC_HUDTEXT_ROWS && !any; row++) {
        for (px = 0; px < w; px++) {
            if (((image[row * stride + (px >> 2)] >> ((px & 3) * 4)) & 3) != 0) { any = 1; break; }
        }
    }
    if (!any) return 0;
    slot = hudTextHostNext++ & (HUDTEXT_HOST_SLOTS - 1);
    __builtin_memset(rgba, 0, across * down * 4);
    for (row = 0; row < PC_HUDTEXT_ROWS; row++) {
        for (px = 0; px < w; px++) {
            s32 v = (image[row * stride + (px >> 2)] >> ((px & 3) * 4)) & 3;
            u8* p = rgba + ((row + HUDTEXT_HOST_EDGE) * across + px + HUDTEXT_HOST_EDGE) * 4;
            if (v != 0) {
                u16 c = fontPalettes[v];
                p[0] = colour(c, 0);
                p[1] = colour(c, 5);
                p[2] = colour(c, 10);
                p[3] = 0xFF;
            }
        }
    }
    q = &hudTextHostQuads[slot];
    setlen(q, 5);
    setcode(q, 0x28);
    setRGB0(q, 0x80, 0x80, 0x80);
    setXYWH(q, x - HUDTEXT_HOST_EDGE, y - HUDTEXT_HOST_EDGE, across, down);
    AddPrim(ot, q);
    pcHostImagePrim(q, rgba, across, down, 1, texClass, wideDx, 0, ++hudTextHostRev);
    return 1;
}

s32 pcHudTextDraw(OTag* ot, TILE* tiles, s32 used, s32 max, const u16* image, s32 stride, s32 width, s32 x, s32 y,
                  s32 wideDx, int texClass) {
    s32 end = width + 4 < stride * 4 ? width + 4 : stride * 4;
    s32 useHost = pcPreLookSampled(texClass) && drawHostImage(ot, image, stride, end, x, y, wideDx, texClass);

    /* The letters are linked first, which puts them on top. The outline only where no letter is would come in more
     * than twice as many pieces, too many for a full Enemy info window in Japanese. */
    used = drawLayer(ot, tiles, used, max, image, stride, end, x, y, wideDx, 0, useHost);
    return drawLayer(ot, tiles, used, max, image, stride, end, x, y, wideDx, 1, useHost);
}
