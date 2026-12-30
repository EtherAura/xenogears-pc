/* Where uploads with known names lie in VRAM, found by what VRAM holds (texture_beetle.c). */
#ifndef PORT_TEXTURE_BEETLE_FIND_H
#define PORT_TEXTURE_BEETLE_FIND_H

#include <SDL3/SDL.h>
#include <stdint.h>

typedef struct {
    uint32_t crc; /* the name (texture.h: beetleCrc) */
    int w, h;     /* a size it can have: halfwords, rows */
} BeetleShape;

typedef struct {
    uint32_t crc;
    int x, y, w, h;
} BeetlePlace;

#define BEETLE_FIND_SAME 16 /* a shape at more places than this is a plain area: none of them counts */

/* The places in vram (VRAM_H rows of VRAM_W halfwords) whose rectangle has the name and size of one of
 * the shapes, x a multiple of step, no rectangle over VRAM's edge: at most cap of them, in no useful
 * order. -1 without memory or once *stop is set (any thread; reads vram and shapes only). */
int beetleFind(const uint16_t* vram, const BeetleShape* shapes, int count, int step, BeetlePlace* out, int cap,
               SDL_AtomicInt* stop);

/* texture_pack.c: each upload the pack has pictures for, with every size those can be a picture of, and
 * each palette as a CLUT of 16 and of 256 entries. The caller frees both. The files' sizes are read here
 * (any thread; the pack must not be read again meanwhile). 0 when *stop was set or there is none. */
int texturePackBeetleShapes(BeetleShape** uploads, int* uploadCount, BeetleShape** palettes, int* paletteCount,
                            SDL_AtomicInt* stop);
/* Whether the upload has a picture for one of the palettes (ascending) or needs none (15-bit). */
int texturePackBeetleAnyPalette(uint32_t upload, const uint32_t* palettes, int count);

#endif
