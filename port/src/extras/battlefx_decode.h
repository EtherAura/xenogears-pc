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
/* 1 when everything the game reads to draw a frame of the frame table at
 * offset at ends by size: its table entry, its record, each part's control
 * bytes and place, and each part's tile (with its pixels, unless the table
 * is pre-baked). Also 1 for a frame the game skips: below 1 or above the
 * table's count. 0 when data is NULL or the header word is not inside size. */
int xgSpriteFrameSafe(const uint8_t* data, int size, int at, int frame);
/* The models an ability's animations ask for (op EC 46 nn), found by walking
 * their code through its branches, both ways, and the animations it names
 * (E0, E3). lengths holds the length of each op from 0x80 on; BE counts as
 * three bytes whatever it says, and 0 ends a run. Returns how many different
 * ids there are. used is always cleared first, then used[id] is 1 for each:
 * all 0 when data is NULL, size < 8 or there is no memory for the walk, which
 * return 0. Nothing outside size is read. */
int xgBattleFxModelIds(const uint8_t* data, int size, const uint8_t lengths[128], uint8_t used[256]);
#ifdef __cplusplus
}
#endif
#endif
