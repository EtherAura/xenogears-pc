#ifndef XG_GPU_TEXTURE_H
#define XG_GPU_TEXTURE_H

#include "gpu_internal.h"
#include "menu_art.h"

/* An ordered patch of logical UVs, before page wrap and texture-window
 * remapping. Width/height 1..256; origins -32768..32767. Cache identity
 * includes the location; content keys deliberately do not. */
typedef struct {
    uint16_t tpage, clut;
    uint32_t window;
    int u, v, w, h;
    /* A stable region (textureRequestSnapStable): texels whose upload stamps lie
     * outside stableFrom..stableTo decode as 0 (clear) and so stay out of the
     * content key. 0, 0 for every other request. */
    uint32_t stableFrom, stableTo;
} TextureRequest;

#define TEXTURE_CACHE_SLOTS 4096 /* a field with a 3D pack seen from a low free camera meets over a thousand a frame */
#define TEXTURE_CACHE_BYTES (64u << 20) /* decoded pixels kept at most */
typedef struct {
    TextureRequest request;
    int depth, paletteSize;
    uint64_t texelKey, paletteKey, revision;
    /* RGBA byte order on every host; alpha 0 transparent, 128 STP, 255 opaque.
     * Indexed requests retain one index byte per pixel and the exact CLUT.
     * Direct pixels retain two little-endian bytes per pixel in texels. */
    const uint8_t* rgba;
    const uint8_t* texels;
    uint16_t palette[256];
} DecodedTexture;

typedef struct {
    uint64_t hits, decodes, evictions, renderedSkips;
    uint64_t paletteOnly; /* re-decodes that only recoloured: the texels were unchanged */
    size_t bytes;
    int entries;
} TextureStats;

void textureCacheReset(void);
/* Snap to a covering unchanged upload when it fits the same logical page.
 * Wrapped/windowed or assembled patches retain their sampled rectangle. */
TextureRequest textureRequestSnap(TextureRequest request);
/* For 3D draws (a field's or an arena's polygons): the same, else the stable
 * region of the page around the patch (one load: a field texture page; see
 * vram.c), else the sampled rectangle. Sprites, HUD and text keep the
 * plain snap, so their keys are what they were. */
TextureRequest textureRequestSnapStable(TextureRequest request);
/* Returned storage remains valid until this slot is evicted/re-decoded or
 * reset. Direct-colour rendered tiles return NULL, even after readback. */
const DecodedTexture* textureCacheGet(TextureRequest request);
/* The texel key textureCacheGet would give the request now, from VRAM alone:
 * no entry is made (texture_pack.c probes a sprite cell's neighbours by it). */
uint64_t textureTexelKey(TextureRequest r);
/* The same keys from any 1024 x 512 VRAM image (the extras' viewers draw from VRAM of their
 * own): the texel key of a request, and the palette key of `size` CLUT entries (0 for none),
 * as DecodedTexture's texelKey and paletteKey. */
uint64_t textureTexelKeyIn(const uint16_t* vram, TextureRequest r);
uint64_t texturePaletteKeyIn(const uint16_t* vram, uint16_t clut, int size);
/* Field sprite poses (Enhanced; the sprite library's poses/ folder, built by
 * tools/field_sprite_pose.py): one whole-figure 8x index map per pose of an
 * actor, drawn in place of its part quads. The image's corners in the
 * reference part's texel frame (gp0.c spritePose): top left (a[0], b[0]),
 * top right (a[1], b[1]), bottom left (a[2], b[2]). */
typedef struct {
    int w, h, scale;          /* native texels, and the map's multiplier */
    float a[3], b[3];
    const uint8_t* indices;   /* w*scale x h*scale palette indices */
    uint64_t revision;        /* unique per loaded image (the GPU keeps it by this) */
    const uint32_t* palette;  /* interned RGBA8 palette override (NULL = live PS1 CLUT) */
    int paletteSize;          /* 0 = live PS1 CLUT; 16..256 = owned palette entry count */
} SpritePose;
/* Live PS1 CLUT behaviour applied on top of an owned 256-colour sprite palette:
 * - allClear: every entry 1..N-1 is 0 (transparent sprite)
 * - flashRgba: coherent uniform hit-flash (at least 4 non-zero entries, or all
 *   for tiny palettes, within +-2 in RGB and sharing the same STP bit)
 * - uniformStp: non-flash multicolour CLUT where every non-zero entry sets STP=1 */
typedef struct {
    uint32_t flashRgba; /* non-zero packed RGBA8 when live CLUT is a coherent uniform flash */
    int uniformStp;     /* non-zero when every non-zero live CLUT entry has STP=1 */
    int allClear;       /* non-zero when every live CLUT entry 1..N-1 is 0 (transparent) */
} TextureClutPolicy;
static inline TextureClutPolicy textureClutPolicyWords(const uint16_t* words, int count) {
    TextureClutPolicy pol = {0, 0, 0};
    if (!words || count <= 1) return pol;
    int seen = 0, stpOn = 0, stpOff = 0;
    int minR = 31, maxR = 0, minG = 31, maxG = 0, minB = 31, maxB = 0;
    uint16_t rep = 0;
    for (int i = 1; i < count; ++i) {
        uint16_t w = words[i];
        if (!w) continue;
        if (!seen) rep = w;
        if (w & 0x8000u) ++stpOn;
        else ++stpOff;
        int r = w & 31, g = (w >> 5) & 31, b = (w >> 10) & 31;
        if (r < minR) minR = r;
        if (r > maxR) maxR = r;
        if (g < minG) minG = g;
        if (g > maxG) maxG = g;
        if (b < minB) minB = b;
        if (b > maxB) maxB = b;
        ++seen;
    }
    if (seen == 0) {
        pol.allClear = 1;
        return pol;
    }
    int minFlash = count - 1 < 4 ? count - 1 : 4;
    if (seen >= minFlash && (maxR - minR) <= 2 && (maxG - minG) <= 2 && (maxB - minB) <= 2 &&
        (stpOn == 0 || stpOff == 0)) {
        uint32_t r = (uint32_t)(rep & 31), g = (uint32_t)((rep >> 5) & 31), b = (uint32_t)((rep >> 10) & 31);
        uint32_t r8 = (r << 3) | (r >> 2), g8 = (g << 3) | (g >> 2), b8 = (b << 3) | (b >> 2);
        uint32_t a8 = stpOn ? 128u : 255u;
        pol.flashRgba = r8 | (g8 << 8) | (b8 << 16) | (a8 << 24);
        return pol;
    }
    if (stpOff == 0 && stpOn > 0) pol.uniformStp = 1;
    return pol;
}
static inline TextureClutPolicy textureClutPolicy(const DecodedTexture* d) {
    TextureClutPolicy p = {0, 0, 0};
    return (d && d->paletteSize > 1) ? textureClutPolicyWords(d->palette, d->paletteSize) : p;
}
static inline const uint32_t* textureApplyClutPolicy(const uint32_t* base, int size, TextureClutPolicy pol, uint32_t scratch[256]) {
    if (!base || size <= 0 || size > 256) return base;
    if (pol.allClear) {
        for (int i = 0; i < size; ++i) scratch[i] = 0;
        return scratch;
    }
    if (pol.flashRgba) {
        scratch[0] = 0;
        for (int i = 1; i < size; ++i) scratch[i] = pol.flashRgba;
        return scratch;
    }
    if (pol.uniformStp) {
        scratch[0] = 0;
        for (int i = 1; i < size; ++i) scratch[i] = (base[i] & 0x00ffffffu) | (128u << 24);
        return scratch;
    }
    return base;
}
/* The pose with this key (gp0.c spritePoseKey), or NULL; cached, missing ones too. */
const SpritePose* texturePoseGet(uint64_t key);
/* Only complete, authored turns can cross camera directions. */
const SpritePose* texturePoseTurn(uint64_t from, uint64_t to, unsigned phase);
/* Progress through a transition on the actor's own clock. startWeight
 * scales the previous anchor's offset in the destination's sprite space.
 * Longer pauses are holds, not slow motion. */
#define POSE_MOTION_TICKS 32
const SpritePose* texturePoseStep(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                  float* startWeight);
/* Non-blocking variant for the game thread: computes new motion fields on the
 * pose loader pool (returning NULL until ready) and draws cached fields live. */
const SpritePose* texturePoseStepAsync(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                       float* startWeight);
int texturePoseMotionPending(void);

/* Enhanced field sprites: one actor's part quads, in one ordering table
 * (pcSpritePosePart, reset with the packets at each DrawOTag); gp0.c draws
 * the actor's pose from the library (texturePoseGet) in place of its parts. */
#define POSE_PARTS 16
typedef struct {
    const void* xy[3];    /* the part's vertices 0, 1 (beside 0), 2 (below 0) in its packet */
    TextureRequest cell;  /* its whole sheet cell */
    int16_t sx[3], sy[3]; /* the same vertices in sprite space (pcSpritePoseSpace) */
    uint8_t space;        /* 1 when sx, sy are set */
} PosePart;
typedef struct {
    const void* actor;
    unsigned view, turnMirror;
    int n, overflow;
    PosePart part[POSE_PARTS];
    int computed, ref, drawn[2];
    uint64_t key;
    const SpritePose* pose;
    const SpritePose* nativeCells; /* whole native picture at its original sampling density */
    float poseDx, poseDy; /* transition offset in the current reference part's texels */
    unsigned hintHold;    /* bytecode-known hold duration in widePoseTime() tables (0 = measure) */
    uint64_t poseFrom, poseTo, poseTween;
    uint16_t poseStep, poseTicks;
    uint8_t poseStepped;
} PoseGroup;
/* A borrowed composite for motion or for sampling across part boundaries. */
const SpritePose* texturePoseFromCells(PoseGroup* group);
PoseGroup* widePoseGroup(int group); /* WidePacket.poseGroup */
unsigned widePoseSerial(void);        /* tables drawn, including photos (cache lifetime) */
unsigned widePoseTime(void);          /* the game's tables (pose hold times) */
void textureCacheStats(TextureStats* out);

/* Borrowed decoded pixels or a cached, patch-clamped 2x edge variant.
 * The GPU copies these into the current frame's immutable storage before
 * another lookup may evict them. w/h are logical texels; packs support
 * integer scales through 8, at most 1 million replacement pixels.
 * keep: a pack image, kept on the GPU once uploaded (vk.c), by revision;
 * indices (one byte a pixel, rgba NULL): an index map the GPU colours with
 * the primitive's live CLUT. */
typedef struct TextureSample {
    const uint8_t* rgba;
    uint64_t revision;
    int u, v, w, h, scale;
    const uint8_t* indices;
    int keep;
    int window;
    const uint32_t* palette;  /* optional canonical RGBA8 palette override for indices (NULL = live CLUT) */
    int paletteSize;          /* 0 = live CLUT, 1..256 entries */
} TextureSample;
int textureSampleGet(const DecodedTexture* texture, TextureRequest patch, int filter, TextureSample* out);
/* Internal sample encoding passed to the display-copy draw. The low four
 * bits hold the tap limit, bit 5 preserves Linear during magnification. */
#define TEXTURE_FILTER_ANISOTROPIC 16
#define TEXTURE_FILTER_ANISOTROPIC_LINEAR 32
#define TEXTURE_FILTER_ANISOTROPIC_PACK 64
size_t textureMipmapPixels(int w, int h);
int textureMipmapSample(const DecodedTexture* texture, TextureRequest patch, TextureSample* out);
/* A replacement's lower levels, described without allocating or generating pixels. */
typedef struct TexturePackMip {
    TextureRequest patch;
    const DecodedTexture* palette;
    size_t pixels;
    int keep;
} TexturePackMip;
int texturePackMipRequest(const TextureSample* sample, TextureRequest patch, const DecodedTexture* original,
                          TexturePackMip* out);
int texturePackMipSample(const TextureSample* sample, const TexturePackMip* mip, TextureSample* out);
int textureMipmapReplacement(const TextureSample* sample, TextureRequest patch, const DecodedTexture* original,
                             TextureSample* out);
void textureSampleReset(void);
/* The 2x/4x variant cache (Edge, Upscaled), since a reset: lookups served,
 * variants made (one malloc each), Scale2x passes run, the bytes made, and
 * each variant's bytes once a frame it is drawn in (the GPU copies those). */
typedef struct {
    uint64_t hits, made, passes, madeBytes, evictions, frameBytes;
    size_t bytes;
    int entries;
} TextureSampleStats;
void textureSampleStats(TextureSampleStats* out);
int textureUpscaleSample(const DecodedTexture* texture, TextureRequest patch, int scale, TextureSample* out);
int textureCelCanvas(TextureRequest canvas, int scale);
int textureCelSample(const DecodedTexture* texture, TextureRequest patch, int scale, TextureSample* out);
void textureCelShutdown(void);

/* Pack images and known misses held (texture_pack.c). */
#define TEXTURE_PACK_SLOTS 8192 /* a room's NPC cels, the party's (up to ~2600 at three) and its pages and misses */
void texturePackShutdown(void);
/* Bounded PNG decoder shared by independent user artwork libraries. */
struct SDL_Surface* texturePackReadPng(const char* path, int w, int h, int* scale, int* found);
/* vk.c: the GPU keeps pack images and colours index maps itself, so whole
 * images go to it as they are (no crops, no recolouring on the CPU). */
void texturePackSetGpu(int on);
int texturePackEnabled(void);
uint64_t textureVisiblePack(void); /* selection in the display copy, zero if none or hidden */
int texturePackChosen(void); /* enabled, and the user's own pack (texture_pack), not the default library */
/* Since the last call, did a draw fall back to the game's own picture
 * because a pack page was still decoding? Game thread only. */
int texturePackDrewLoading(void);
int texturePackSample(const DecodedTexture* texture, TextureRequest patch, int filter, TextureSample* out);
/* Optional per-draw side-wing variant (0 normal, 1 wideL, 2 wideR): set by gp0SetPacket
 * so texturePackSample prefers <texel>-<pal>.wideL.png / .wideR.png when present. */
void texturePackSetVariant(int variant);
int textureSpriteCelEnabled(void);
/* A library's image by content key, for pictures drawn from VRAM other than the game's (the
 * extras' viewers, port/src/extras/replace.c): TEXTURE_FIND_PACK, the texture pack (an RGBA
 * image by texel and palette key, else its index map by texel key; limit the palette's size,
 * 0 for 15-bit); TEXTURE_FIND_CEL, the sprite library's index map by texel key. 1 with *out,
 * 0 when the library has none, -1 while it is still loading (ask again). Not withheld by the
 * A/B comparison (textureReplacementsShow): a viewer chooses for itself. The pixels stay the
 * library's: valid until its next look-up. textureSpriteCelKnown: the sprite library holds
 * a file for this key (no decode). */
#define TEXTURE_FIND_PACK 0
#define TEXTURE_FIND_CEL 1
typedef struct {
    const uint8_t* rgba;    /* an RGBA image (alpha 0 clear, 128 STP, 255 opaque), or */
    const uint8_t* indices; /* an index map, coloured with the drawing's CLUT */
    int w, h, scale;        /* native texels and the multiplier */
    uint64_t revision;      /* unique per loaded image */
    const uint32_t* palette; /* optional interned RGBA8 palette override for indices (NULL = live CLUT) */
    int paletteSize;         /* 0 = live CLUT, 16..256 entries */
} TexturePackImage;
int texturePackFind(int library, uint64_t texel, uint64_t palette, int w, int h, int limit, TexturePackImage* out);
int texturePackGpuKeeps(void); /* texturePackSetGpu's choice: samples are kept on the GPU by revision */

/* Beetle PSX HW replacement packs (texture_beetle.c; the folder, its files and their decoding in
 * texture_pack.c: beetle_pack). A replacement is named by the CRC-32 of the upload that owns a
 * texel and of the draw's palette, '<upload>-<palette>.png' (15-bit '<upload>-0.png'), and covers
 * the whole upload at the draw's depth. */
typedef struct {
    int tracking, slots;
    uint64_t uploads, walks, walkNs, singles, composites, compositeReuses, compositeEvictions, paletteMissing, draws;
    uint64_t searches, searchNs, found; /* VRAM looked through for the pack's uploads, and how many it held */
    size_t compositeBytes;
} BeetleStats;
void beetleTrackEnable(int on);
int beetleTrackEnabled(void);
/* libgpu.c's transfers: an upload (rectangle and its halfwords), a VRAM copy, a fill; VRAM's
 * reset and a state load; a 60 Hz Battling picture between (nothing it does is tracked). */
void beetleTrackLoad(int x, int y, int w, int h, const uint16_t* src);
void beetleTrackStore(int x, int y, int w, int h, const uint16_t* data);
void beetleTrackMove(int sx, int sy, int dx, int dy, int w, int h);
void beetleTrackFill(int x, int y, int w, int h);
void beetleTrackReset(void);
void beetleTrackStateLoaded(void);
void beetleTrackHold(int on);
/* What a state load or a pack chosen in mid-play finds in VRAM is looked through for the pack's
 * uploads on a thread. beetleFindStop: ends it (before the pack's names go); beetleFindPending:
 * whether it is still at it (takes a finished search's answer). */
void beetleFindStop(void);
int beetleFindPending(void);
/* The CRC-32 (IEEE 802.3) of count halfwords, little-endian: an upload's or a palette's name. */
uint32_t beetleCrc(const uint16_t* words, size_t count);
/* The upload owning VRAM halfword (x, y): its slot (0 none), name, size and the place in it. */
int beetleOwner(int x, int y, uint32_t* crc, int* w, int* h, int* ux, int* uy);
/* A CLUT's name: 1 with the CRC-32 when uploads own all its entries, else 0 ('missing'). */
int beetlePaletteName(uint16_t clut, int entries, uint32_t* crc);
/* The pack's picture of a decoded request (texture_pack.c's packSample): 1 with *out. */
int textureBeetleSample(const DecodedTexture* d, TextureRequest patch, TextureSample* out);
void textureBeetleReset(void);
void beetleStats(BeetleStats* out);
/* beetle_pack_log: each name a draw meets, once, as the core's dump would name it. */
void beetleNameLogOpen(const char* path);
void beetleNameLogPatch(TextureRequest patch, uint32_t vblank);
/* texture_pack.c: the Beetle pack's image for an upload of w x h texels at the draw's depth
 * (1 with *out, RGBA only; 0 none; -1 still loading), whether the pack holds any file for an
 * upload CRC, and a counter that moves when an image arrives or the pack is read again. */
int texturePackBeetleHasUpload(uint32_t upload);
/* An upload of w x h halfwords is in VRAM now: its pictures are decoded in the background, those with a palette
 * that has come lately (texturePackBeetlePalette) first, so that its first draw need not wait for one. */
void texturePackBeetleArrived(uint32_t upload, int w, int h);
void texturePackBeetlePalette(uint32_t palette);
int texturePackBeetleImage(uint32_t upload, uint32_t palette, int w, int h, TexturePackImage* out);
uint64_t texturePackBeetleGeneration(void);
int texturePackBeetleEnabled(void);
void texturePackBeetleInit(void); /* gpuInit: a chosen Beetle pack is read at once (its tracking sees every upload) */
int textureSpriteCelKnown(uint64_t key);
int textureSpriteCelSample(const DecodedTexture* texture, TextureRequest patch, int filter, TextureSample* out);
/* A sprite quad's cell from its corners (texture_pack.c), for a draw whose sampled texels
 * (patch) the look-up above cannot place: a part drawn scaled or x-mirrored. corners: the
 * vertices' UV range, inclusive; mirrored: u runs right to left on screen. 1 with the cell the
 * sprite library holds; 0 when there is none or the patch's own look-up finds its cell. */
int textureSpriteCelCorners(TextureRequest patch, TextureRequest corners, int mirrored, TextureRequest* cell);
/* Independent portrait lookup (kind: PC_TEX_*); shared by live drawing and motion snapshots,
 * including the authored transparent silhouette. */
int portraitPackClassSample(const DecodedTexture* texture, TextureRequest patch, int kind, TextureSample* out);

void textureGlyphReset(void);
void textureGlyphUpload(int x, int y, int w, int h, const uint16_t* data);
void textureGlyphDiscover(TextureRequest request);
int textureGlyphSample(const DecodedTexture* texture, TextureSample* out);
/* Compose after the caller has resolved the category's appearance policy. */
int textureGlyphCompose(const DecodedTexture* texture, TextureSample* out);
/* A registered atlas glyph with authored subpixel artwork. Quad halves use
 * this complete canvas rather than their separately rounded native spans. */
int textureGlyphCanvas(TextureRequest canvas);
/* Content-verified retail button art only; the backing VRAM stays original. */
int texturePromptRemap(TextureRequest from, TextureRequest* to);
/* The internal prompt texture's id for a glyph in a style (prompt.glsl promptTexel). */
unsigned texturePromptId(int glyph, int style);

/* Opt-in draw observer, independent of resolution. Unset XG_TEXDUMP: no
 * allocations, decodes, readbacks or files. Dump I/O failures disable it. */
void textureDumpInit(void);
void textureDumpShutdown(void);
int textureDumpEnabled(void);
/* stable: a 3D draw, snapped as textureRequestSnapStable. */
void textureDumpObserve(uint32_t tex, uint32_t window, uint32_t uvMin, uint32_t uvMax, int stable);
void textureDumpVBlank(uint32_t vblank);
void textureDumpMode(int mode);
void textureDumpGlyph(uint64_t key, const uint8_t* indices, int w, int h, int limit);

#endif
