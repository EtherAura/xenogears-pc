/*
 * The battle sky's bands in the wide picture with expanded vertical framing,
 * as drawBattleHorizonBackdrop (src/battle/b_8009EBA8.c) draws them on the
 * PC, moved out of that matched file.
 */
#include "common.h"
#include "psyq.h"
#include "battle/battle.h" /* setXY4 */
#include "pc_game.h"

/*
 * The sky's bands with expanded vertical framing (xg-2fmy). The display copy
 * has scene rows above the PS1's top row (include/pc_wide.h), but the bands
 * are laid against that row: the flat sky starts at y 0 (createBattleHorizon),
 * and a band whose edge is above the row is left out. So the rows above showed
 * the clouds over black, darkened by the additive gradient's tail, and once
 * the horizon rose into them the flat ground (from edge to edge, so stretched
 * up by the GPU) covered the sky there. With extra rows, the display copy draws
 * each band from a copy laid against its own top row (-pcVerticalCull) and
 * across its margins; VRAM, the 4:3 picture, still gets the PS1's bands.
 * The copies keep the band's slot in the ordering table; a band the PS1 linked
 * this frame is then left out of the display copy (PC_WIDE_NATIVE_ONLY).
 * Pieces: the left margin, the 4:3 picture and the right margin, each inside
 * the GPU's 1024-pixel polygon limit; no stretching, which would carry the
 * ground's flat band up to the top again.
 */
void pcBattleSkyFlat(POLY_F4* native, OTag* ot, s32 top, s32 bottom, s32 linked) {
    s16 x[4] = {-pcWideView, 0, 0x140, 0x140 + pcWideView};
    POLY_F4* p = pcWideAlloc(3 * sizeof(POLY_F4));
    s32 i;

    if (p == NULL) {
        return;
    }
    for (i = 0; i < 3; i++, p++) {
        if (x[i] < x[i + 1]) {
            *p = *native;
            setXY4(p, x[i], top, x[i + 1], top, x[i], bottom, x[i + 1], bottom);
            addPrim(ot, p);
            pcWidePrim(p, 0, PC_WIDE_ONLY | PC_WIDE_NOEXTEND);
        }
    }
    if (linked) {
        pcWidePrim(native, 0, PC_WIDE_NATIVE_ONLY);
    }
}

void pcBattleSkyGradient(POLY_G4* native, OTag* ot, s32 top, s32 bottom, s32 linked) {
    s16 x[4] = {-pcWideView, 0, 0x140, 0x140 + pcWideView};
    POLY_G4* p = pcWideAlloc(3 * sizeof(POLY_G4));
    s32 i;

    if (p == NULL) {
        return;
    }
    for (i = 0; i < 3; i++, p++) {
        if (x[i] < x[i + 1]) {
            *p = *native;
            setXY4(p, x[i], top, x[i + 1], top, x[i], bottom, x[i + 1], bottom);
            addPrim(ot, p);
            pcWidePrim(p, 0, PC_WIDE_ONLY | PC_WIDE_NOEXTEND);
        }
    }
    if (linked) {
        pcWidePrim(native, 0, PC_WIDE_NATIVE_ONLY);
    }
}
