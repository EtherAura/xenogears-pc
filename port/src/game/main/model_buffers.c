/*
 * Models' primitive buffers on the PC, where the PC's primitives are bigger
 * than the PS1's: a buffer's size for the PC and for the PS1, and the PC
 * place of a PS1 offset in it. Moved out of src/main/model.c (a matched
 * file); its model converter (convert.c) and the world map (w_800834D0.c)
 * use them (pc_convert.h).
 */
#include "common.h"
#include "psyq.h"
#include "pc_convert.h"
#include "pc_retail_heap.h"

/* model.c's mesh block header and render table, as it declares them */
typedef struct {
    /* 0x00 */ u8 m0_primType;
    /* 0x01 */ u8 m1;
    /* 0x02 */ s16 m2_count;
} MeshBlock;

typedef s32 (*PrimFunc)(u8*, s32);

typedef s32 (*PrimInitFunc)(u8*, s16*, s16);

/* Noah: sPolyTypeRenderDefinition */
typedef struct {
    /* 0x00 */ PrimFunc m0_render[6];
    /* 0x18 */ PrimInitFunc m18_init;
    /* 0x1C */ s32 m1C_indexSize;
    /* 0x20 */ s32 m20_displayListSize;
    /* 0x24 */ s32 m24_primSize;
} PrimTypeDef; /* 0x28 */

extern PrimTypeDef polyRenderDefs[17] PORT_ALIAS;

s32 pcModelPrimBufferSize(u8* meshBlocks, s32 numMeshBlocks) {
    MeshBlock* mb;
    PrimTypeDef* def;
    s32 size = 0;

    while (--numMeshBlocks != -1) {
        mb = (MeshBlock*)meshBlocks;
        def = &polyRenderDefs[mb->m0_primType];
        size += mb->m2_count * def->m24_primSize;
        meshBlocks += 4 + mb->m2_count * def->m1C_indexSize;
    }
    return size;
}

/* The PS1 primitive sizes per polyRenderDefs row (POLY_F3 0x14, FT3 0x20, G3
 * 0x1C, GT3 0x28, F4 0x18, FT4 0x28, G4 0x24, GT4 0x34). */
static const u8 pcPs1PrimSize[17] = { 0x14, 0x20, 0x1C, 0x28, 0x14, 0x20, 0x1C, 0x28,
                                      0x18, 0x28, 0x24, 0x34, 0x18, 0x28, 0x24, 0x34, 0x20 };

s32 pcModelRetailPrimBufferSize(u8* mesh, s32 count) {
    s32 i;
    u64 size = 0;
    if (count < 0) return PC_HEAP_UNKNOWN;
    for (i = 0; i < count; i++) {
        MeshBlock* m = (MeshBlock*)mesh;
        if (m->m0_primType >= 17 || m->m2_count < 0) return PC_HEAP_UNKNOWN;
        size += m->m2_count * pcPs1PrimSize[m->m0_primType];
        if (size > 0x3FFFFFFFu) return PC_HEAP_UNKNOWN;
        mesh += 4 + m->m2_count * polyRenderDefs[m->m0_primType].m1C_indexSize;
    }
    return (s32)size;
}

u8* pcModelPrimBufferAt(u8* meshBlocks, s32 numMeshBlocks, u8* prims, s32 ps1Offset) {
    MeshBlock* mb;
    PrimTypeDef* def;
    s32 ps1Size;
    s32 k;
    s32 o;

    if (ps1Offset < 0) {
        return NULL;
    }
    while (--numMeshBlocks != -1) {
        mb = (MeshBlock*)meshBlocks;
        def = &polyRenderDefs[mb->m0_primType];
        ps1Size = pcPs1PrimSize[mb->m0_primType];
        if (ps1Offset < mb->m2_count * ps1Size) {
            k = ps1Offset / ps1Size;
            o = ps1Offset % ps1Size;
            return prims + k * def->m24_primSize + (o >= 4 ? PRIM_OFS(o) : o);
        }
        ps1Offset -= mb->m2_count * ps1Size;
        prims += mb->m2_count * def->m24_primSize;
        meshBlocks += 4 + mb->m2_count * def->m1C_indexSize;
    }
    return NULL;
}
