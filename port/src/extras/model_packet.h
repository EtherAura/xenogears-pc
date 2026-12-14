#ifndef XG_EXTRAS_MODEL_PACKET_H
#define XG_EXTRAS_MODEL_PACKET_H

#include <stdint.h>

#include "psyq.h"

/* Mesh block sizes from main's model.c. */
typedef struct {
    s32 (*render[6])(u8*, s32);
    s32 (*init)(u8*, s16*, s16);
    s32 indexSize, displayListSize, primSize;
} ModelPolyDef;
extern ModelPolyDef polyRenderDefs[17];

typedef struct {
    int textured, semi, raw, quad, gouraud, n;
    uint8_t code;
    uint16_t tpage, clut;
    uint8_t u[4], v[4];
    uint8_t r[4], g[4], b[4];
} ModelPacket;

/* The GP0 polygon after initModel2 has filled and lit the primitive. */
static inline int modelReadPacket(const u8* prim, ModelPacket* packet) {
    const u32* words = (const u32*)(prim + PRIM_OFS(4));
    uint8_t code = (uint8_t)(words[0] >> 24);
    *packet = (ModelPacket){0};
    if ((code & 0xe0) != 0x20) return 0;
    packet->code = code;
    packet->gouraud = (code & 0x10) != 0;
    packet->quad = (code & 0x08) != 0;
    packet->textured = (code & 0x04) != 0;
    packet->semi = (code & 0x02) != 0;
    packet->raw = (code & 0x01) != 0;
    packet->n = packet->quad ? 4 : 3;
    int at = 0;
    for (int vertex = 0; vertex < packet->n; ++vertex) {
        u32 color = vertex == 0 || packet->gouraud ? words[at++] : words[0];
        packet->r[vertex] = (uint8_t)color;
        packet->g[vertex] = (uint8_t)(color >> 8);
        packet->b[vertex] = (uint8_t)(color >> 16);
        ++at; /* position */
        if (packet->textured) {
            u32 texel = words[at++];
            packet->u[vertex] = (uint8_t)texel;
            packet->v[vertex] = (uint8_t)(texel >> 8);
            if (vertex == 0) packet->clut = (uint16_t)(texel >> 16);
            if (vertex == 1) packet->tpage = (uint16_t)(texel >> 16);
        }
    }
    return 1;
}

#endif
