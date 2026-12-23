#ifndef XG_EXTRAS_MODEL_PACKET_H
#define XG_EXTRAS_MODEL_PACKET_H

#include <math.h>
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

/* The archive colour a block's instance data keeps for one primitive (NULL:
 * none), *at moved past the primitive. The layout is the one a first set-up
 * in mode 2 writes, as main/model.c's init functions advance
 * currentModeBlock18: prim0/prim8 a colour and a face normal, prim2 a colour,
 * prim1/prim9 a face normal, the others nothing. */
static inline const uint8_t* modelInstanceColour(int type, const uint8_t** at) {
    const uint8_t* stored = *at;
    if (stored == NULL) return NULL;
    switch (type) {
    case 0:
    case 8:
        *at += 12;
        return stored;
    case 2:
        *at += 4;
        return stored;
    case 1:
    case 9:
        *at += 8;
        return NULL;
    default:
        return NULL;
    }
}

/* A display value (0 to 1) as the linear one glTF's COLOR_0 holds: the sRGB
 * curve of IEC 61966-2-1. */
static inline float modelLinearColour(float c) {
    if (c >= 1.0f) return 1.0f;
    if (c <= 0.04045f) return c / 12.92f;
    return powf((c + 0.055f) / 1.055f, 2.4f);
}

#endif
