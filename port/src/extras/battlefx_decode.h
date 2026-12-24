#ifndef PORT_BATTLEFX_DECODE_H
#define PORT_BATTLEFX_DECODE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Supported native sprite-effect commands. Relative payloads must stay in
 * this bytecode region; dynamic payloads and scene/camera/audio ops are omitted. */
int xgBattleFxCommandSafe(const uint8_t* data, int size, int pc);
/* Native F3 custom-polygon model: bounded packets and vertex/normal indices. */
int xgBattleFxModelSafe(const uint8_t* data, int size, int pc);
/* A complete sprite bundle's first three tables, including FX files with
 * later sound banks or additional sprite bundles. */
int xgBattleFxBundle(const uint8_t* data, int size);
/* 1 when the common effect bank (2C/02) has its 16-byte header and the
 * animations' and frames' offsets each leave a u16 inside size; 0 otherwise. */
int xgSpriteEffectsBank(const uint8_t* data, int size);
/* A sprite bundle's header as the sprite viewer reads it: the three table
 * offsets (clutAt 0: a native root without a palette), the container's
 * animation count (low 6 bits, clamped to the 16-bit entries that fit
 * between animsAt + 2 and size), the frame table's count (9 bits) and
 * pre-baked bit, the palettes' 16-colour rows (as colours) and count. */
typedef struct XgSpriteHeader {
    int animsAt, framesAt, clutAt;
    int anims, frames, prebaked;
    int colours, palettes;
} XgSpriteHeader;
/* 1 and *out filled when data holds 3 to 16 members (64 with nativeEffects)
 * and every offset leaves its four bytes inside size; 0 otherwise. The
 * palette count is clamped to the bytes after the CLUT header (at least 1);
 * enemyPalette (-1 without an enemy sheet) may raise it to that slot + 1
 * when below 16 and those words fit. */
int xgSpriteHeaderRead(const uint8_t* data, int size, int nativeEffects, int enemyPalette, XgSpriteHeader* out);
/* An animation table's entry count at offset at: the header word's low 6
 * bits, capped to the 16-bit entries that fit between at + 2 and size. 0
 * when data is NULL, size < 2, or the header word is not inside size. */
int xgSpriteAnimTableCount(const uint8_t* data, int size, int at);
#ifdef __cplusplus
}
#endif
#endif
