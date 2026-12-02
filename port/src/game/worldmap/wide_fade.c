/*
 * The world map's fade-in in the wide picture, as worldmapFadeIn
 * (src/worldmap/w_80070CFC.c) draws it on the PC, moved out of that matched
 * file. The pieces are that file's (worldmapFadeWidePieces).
 */
#include "common.h"
#include "psyq.h"
#include "pc_game.h"

/*
 * The wide picture of worldmapFadeIn (include/pc_wide.h): its strips show
 * the screen captured at (0x2C0, 0x100). When that capture has a wide copy
 * with this frame's margins, the strips are drawn from it and pieces beside
 * them show its margins (the fade overlay reaches them by itself); without
 * one (the screen before was 4:3) the frame stays 4:3. ft4: the strips,
 * pieces: this buffer's nine (worldmapFadeWidePieces, w_80070CFC.c).
 */
void pcWorldmapFadeWide(OTag* ot, POLY_FT4* ft4, POLY_FT4* pieces) {
    POLY_FT4* p = pieces;
    s32 m = pcWideView;
    s32 side;
    s32 end;
    s32 x0;
    s32 x1;
    s32 i;
    s32 top;
    s32 bottom;

    if (!pcWideCaptureLines(0x2C0, 0x100, &top, &bottom) ||
        (m == 0 && top == 0 && bottom == 0) || pcWideCaptureMargin(0x2C0, 0x100) != m) {
        return;
    }
    for (i = 0; i < 3; i++) {
        pcWidePrim(&ft4[i], 0, PC_WIDE_HANDLED);
    }
    for (side = 0; side < 2; side++) {
        end = side == 0 ? 0 : 0x140 + m;
        for (x0 = side == 0 ? -m : 0x140; x0 < end; x0 = x1, p++) {
            x1 = x0 + 0x80 < end ? x0 + 0x80 : end;
            *p = ft4[0];
            p->x0 = p->x2 = x0;
            p->x1 = p->x3 = x1;
            p->u0 = p->u2 = 0;
            p->u1 = p->u3 = x1 - x0;
            p->y0 = p->y1 = -top;
            p->v0 = p->v1 = 0;
            p->v2 = p->v3 = ft4[0].v2 + top;
            addPrim(ot, p);
            /* Texel u of the piece is the capture's column x0 + u. */
            pcWidePrimTex2D(p, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, x0, -top);
        }
    }
    for (i = 0; top > 0 && i < 3; i++, p++) {
        *p = ft4[i];
        p->y0 = p->y1 = -top;
        p->y2 = p->y3 = 0;
        p->v0 = p->v1 = 0;
        p->v2 = p->v3 = top;
        addPrim(ot, p);
        pcWidePrimTex2D(p, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, 0, -top);
    }
}
