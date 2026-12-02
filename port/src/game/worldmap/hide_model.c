/*
 * The world map's models: model 4's hidden flag stored where the PS1's
 * store lands when the mode has fewer than five models, as
 * worldmapInitAllModels (src/worldmap/w_800834D0.c) does on the PC, moved
 * out of that matched file.
 */
#include "common.h"
#include "psyq.h"
#include "main/memory.h"
#include "worldmap/worldmap.h"
#include "pc_convert.h"
#include "pc_game.h"

extern sWorldmapModel* worldmapModels;
extern s16 worldmapNumModels;

/* worldmapModels[4].m0_hidden = 1 below is stored also when the mode has fewer
 * than five models (event mode 13 has three). The PS1 then writes the halfword
 * past the array, into the next heap block: model 0's first primitive buffer,
 * which initModel1 allocates right after the array (0x54-byte models, 4-byte
 * heap grain, 8-byte block header). Event 13: its second quad's uv3 becomes
 * (1, 0), so the lightning ring's streak quad samples its texture page from
 * u 0x39 back to 1 (Beetle RAM 0x800C4088, the picture; the quad keeps it,
 * setWorldmapModelSemiTransGrey copies buffer 0 to buffer 1). The PC's models
 * and primitives are bigger, so the same index lands elsewhere (event 13: the
 * quad's uv2). Store where the PS1 does, when the PC heap has model 0's buffer
 * right after the array too (as the PS1's, the same allocation order). With
 * four models the PS1 store hits that block's header: nothing is stored. */
void pcWorldmapHideModel4(void) {
    s32 n = worldmapNumModels;
    ModelBlock* b;
    u8* at;

    if (n > 4) {
        worldmapModels[4].m0_hidden = 1;
        return;
    }
    if (worldmapModels[0].m48_primBuffers[0] !=
        (u8*)worldmapModels + ((n * (s32)sizeof(sWorldmapModel) + HEAP_GRAIN - 1) & ~(HEAP_GRAIN - 1)) + HEAP_HEADER) {
        return;
    }
    b = worldmapModels[0].m40_modelBlock;
    at = pcModelPrimBufferAt(b->m10_meshBlocks, b->m6_numMeshBlocks, worldmapModels[0].m48_primBuffers[0],
                             4 * 0x54 - ((n * 0x54 + 3) & ~3) - 8);
    if (at != NULL) {
        *(s16*)at = 1;
    }
}
