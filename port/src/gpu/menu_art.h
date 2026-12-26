/* The menu has its own copy of the disc's pictures. It shares the game's
 * indexed artwork, never the live contents or upload history of VRAM. */
#ifndef XG_MENU_ART_H
#define XG_MENU_ART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint64_t texturePackGeneration(void);
uint64_t textureGlyphKey(const uint8_t* indices, int w, int h, int depth);
int texturePackGlyph(uint64_t key, int w, int h, int limit, const uint8_t** indices, int* scale);
int textureHDGlyph(uint64_t key, int w, int h, int limit, const uint8_t** indices, int* scale);

uint64_t textureCelGeneration(void);
/* Absolute texel coordinates. Returns the matching subimage, with a row
 * stride in bytes. As for glyphs, consume it before the next lookup. */
const uint8_t* textureMenuCel(int depth, int x, int y, int w, int h, const uint8_t* native, int scale, int* stride);

#ifdef __cplusplus
}
#endif
#endif
