#ifndef PC_MODELPORTRAIT_H
#define PC_MODELPORTRAIT_H

#ifdef PLATFORM_PC
#include "common.h"

struct sLoadedMechas;

/* A fighter's picture from its 3D model (port/src/game/main/modelportrait.c), PC_TURN_PICTURE pixels each way: a
 * palette of 256 whose entry 0 is clear, a pixel's entry each, the outer pixel clear. It shows the whole model in its
 * standing pose, half from the side, looking left, with a dark edge for a white ground.
 * vram is a copy of it, at least of the textures. Reads only: the model, its keyframes, the copy; no GTE, no ordering
 * table.
 * cells, unless NULL, takes the same picture PC_TURN_FINE cells each way, as pcTurnFineMake() reads them.
 * Returns 1, or 0 when there is nothing to draw or the model isn't whole in memory. */
s32 pcModelPortrait(const struct sLoadedMechas* mecha, const u16 (*vram)[1024], u16* palette, u8* pixels, u16* cells);
#endif

#endif
