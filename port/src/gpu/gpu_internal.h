#ifndef PORT_GPU_INTERNAL_H
#define PORT_GPU_INTERNAL_H

/* Internals shared by the files of port/src/gpu. */

#include <stdint.h>
#include <stdio.h>

#include "gpu.h"
#include "autores.h"
#include "displayread.h"
#include "scene_cover.h"
#include "scene_range.h"
#include "scene_span.h"

#define VRAM_W 1024
#define VRAM_H 512

/* ---- vram.c: the CPU copy of VRAM and what the GPU has changed since ----- */

/* The CPU copy. Exact wherever the GPU has not drawn since the last readback;
 * vramSync() brings it up to date. */
extern uint16_t vramShadow[VRAM_H][VRAM_W];

/* Regions are tracked in 16x16 tiles. */
#define TILE_SHIFT 4
#define TILES_X (VRAM_W >> TILE_SHIFT)
#define TILES_Y (VRAM_H >> TILE_SHIFT)

typedef struct {
    uint64_t rows[TILES_Y]; /* bit x of rows[y]: tile (x, y) */
} TileSet;

/* A rectangle in VRAM, inclusive bounds, already inside 0..1023 x 0..511. */
typedef struct {
    int x0, y0, x1, y1;
} VRect;

void tilesClear(TileSet* t);
void tilesAdd(TileSet* t, VRect r);
int tilesHit(const TileSet* t, VRect r);
/* Tiles the CPU reads after the frame drew them (vram.c): a native draw,
 * whether r is such, and the vertical blank that carries them over. */
void vramOwnedDraw(VRect r);
int vramCpuOwned(VRect r);
void vramOwnedDeviceDefault(int on, int gpuAt4x); /* vk.c: XG_CPU_OWNED wins over both defaults */
void vramOwnedVBlank(void);
void vramOwnedReset(void); /* none (a GPU reset) */

/* Mark a region the GPU has drawn (the CPU copy is stale there). */
void vramMarkDrawn(VRect r);
int vramIsDrawn(VRect r);
/* A CPU-rasterized draw has been uploaded. Its intersecting tiles must have
 * been synchronized before the draw; retain rendered provenance and versions. */
void vramResolveCpuDraw(VRect r);
/* CPU-authoritative draws may share a physical upload until a GPU read. */
void vramDeferCpuDraw(VRect r);
void vramFlushCpuWrites(VRect r);
/* Discard superseded device pixels only in completely overwritten tiles. */
void vramResolveCpuWrite(VRect r);
void vramFillShadow(VRect r, uint32_t rgb);
/* Bring the CPU copy up to date where the GPU has drawn inside r. */
void vramSyncRect(VRect r);
/* Decoded texture dependencies. Generations change on writes, never on
 * readback. Rendered provenance survives readback; a partial upload only
 * clears tiles it completely replaces (safe conservative capture exclusion). */
void vramReset(void);
uint64_t vramTileGeneration(int x, int y);
/* The newest generation in a block of VRAM_BLOCK_TILES x VRAM_BLOCK_TILES
 * tiles (64x64 pixels): an early answer to whether anything under a texture
 * changed, before its tiles are visited (texture.c current). */
#define VRAM_BLOCK_SHIFT 2
#define VRAM_BLOCK_TILES (1 << VRAM_BLOCK_SHIFT)
uint64_t vramBlockGeneration(int bx, int by);
int vramWasRendered(const TileSet* tiles);
void vramMarkUploaded(VRect r, int checkMask);
void vramMarkCopied(VRect r, int rendered);
/* Classify a whole native upload before overwriting it, independently of
 * the display copy's scale/history. StoreImage supplies its complete output
 * (contiguous rows), including transfers that wrap either VRAM edge. */
int vramLoadRendered(int x, int y, int w, int h, const uint16_t* src, int setMask, int checkMask);
void vramStoreCapture(int x, int y, int w, int h, const uint16_t* pixels);
/* The keep around a picture between (port/src/game/battling/between.c):
 * while it is on, a tile is kept (its pixels aside) before its first write;
 * vramKeepWrite from every VRAM write path (uploads, moves, fills, draws). */
void vramKeepWrite(VRect r);
/* A draw (device-only: the CPU copy is not written): the tiles wholly inside
 * the device-kept rectangle (vramKeepDeviceRect, from libgpu.c
 * pcVramKeepDevice) need no keep. */
void vramKeepDraw(VRect r);
void vramKeepDeviceRect(VRect r);
int vramKeepDeviceChanged(void); /* after vramKeepEnd: a tile inside it changed */
int vramKeeping(void);
/* Most recent unchanged upload/copy wholly covering the sample. Tile
 * validity is conservative: even an adjacent write in its tile invalidates. */
int vramUploadCover(VRect sample, VRect* upload);
/* The same, telling which ring entry it was (index, generation), and whether
 * that entry is still the upload it was, unchanged (texture.c's snap memo). */
int vramUploadCoverAt(VRect sample, VRect* upload, unsigned* index, uint64_t* gen);
int vramUploadIntact(unsigned index, VRect r, uint64_t gen);
/* The newest block generation under a rectangle (vramBlockGeneration over
 * its blocks). */
uint64_t vramBlockNewest(VRect r);
/* Counts the times every tile's history started over (vramReset, a state
 * load): generations alone cannot tell such a VRAM from the one before. */
extern uint32_t vramLayoutSerial;
/* Upload stamps (1 + the vblank of the upload that last wrote a pixel, 0
 * after draws, fills and rendered copies) and the stable region around a
 * sample: the box, inside page, of the load whose stamps run from..to
 * (vram.c). The decoder masks the box's other pixels. */
void vramStampClock(uint32_t vblank);
uint32_t vramStamp(int x, int y);
int vramStableRegion(VRect sample, VRect page, VRect* region, uint32_t* from, uint32_t* to);
/* Split a rectangle that may run past the edges of VRAM into the pieces the
 * PS1 wraps it into: at most 4, each with its offset inside the rectangle. */
typedef struct {
    VRect r;
    int dx, dy;
} VPiece;
int vramWrap(int x, int y, int w, int h, VPiece out[4]);

/* VRAM-to-VRAM copies (GP0(80h), MoveImage): psx-spx "VRAM to VRAM blitting"
 * says nothing of overlap. Measured with Beetle PSX as a black box
 * (work/clean-room/measure/gpu, M-G9: 588 copies overlapping in x and y
 * both ways, with mask settings and across the edges, every pixel): a copy
 * goes row by row from its first row, each row in pieces of COPY_PIECE
 * halfwords from its first column, and a piece reads its whole source
 * before it writes. libgpu.c moveCopy does that on the CPU copy; the device
 * and the hi-res copy (vk.c gvkHiMove) do the same in steps. */
#define COPY_PIECE 128
/* Whether the source and destination pieces of a copy meet. */
int vramCopyMeets(const VPiece* src, int ns, const VPiece* dst, int nd);
/* The steps of a copy: each piece (row r, piece k at step[r * pieces + k],
 * pieces = (w + COPY_PIECE - 1) / COPY_PIECE) gets one more than the latest
 * step of an earlier piece whose destination its source meets, else 0. The
 * pieces of a step may all read and then all write. Returns the number of
 * steps. step needs h * pieces entries. */
int vramCopySteps(int sx, int sy, int dx, int dy, int w, int h, uint16_t* step);
/* The pieces of step s as rectangles in the copy's own coordinates (joined
 * along rows and down rows with the same runs); returns how many (at most
 * h * pieces). */
int vramCopyStepRects(const uint16_t* step, int w, int h, int s, VRect* out);

/* ---- vk.c: the Vulkan device --------------------------------------------- */

/* One vertex of a triangle drawn into VRAM (draw.vert / draw.frag). */
typedef struct {
    float x, y;    /* VRAM pixel coordinates (pixel centres at +0.5) */
    float u, v;    /* texel coordinates; the shader rounds to nearest */
    float r, g, b; /* 0..255 */
    uint32_t mode; /* DRAW_* */
    uint32_t tex;  /* tpage | clut << 16 */
    uint32_t texWindow; /* GP0(E2h) bits 0-19 */
    uint32_t clipMin;   /* x | y << 16 */
    uint32_t clipMax;
    uint32_t span;      /* the triangle's rows in the span buffer (ivec4 index), or ~0 */
    uint32_t wideTex;   /* wide pass: 15-bit texels from the wide target (WIDE_TEX), else 0 */
    uint32_t wideEdge;  /* wide pass: the 4:3 draw area's x0 | x1 << 16 in target x */
} GpuVertex;

/* GpuVertex.mode (keep in sync with shaders/draw.frag). */
#define DRAW_TEXTURED 0x001u
#define DRAW_RAW 0x002u        /* texture without modulation */
#define DRAW_SEMI 0x004u       /* semi-transparency enabled */
#define DRAW_SEMI_SHIFT 3      /* bits 3-4: the semi-transparency mode */
#define DRAW_DITHER 0x020u
#define DRAW_SET_MASK 0x040u
#define DRAW_CHECK_MASK 0x080u
#define DRAW_FILL 0x100u       /* GP0(02h): no clip, mask or blending */
#define DRAW_GOURAUD 0x200u    /* colour from the spans, not the vertex */
#define DRAW_PRECISE 0x400u    /* display copy: sample attributes at the projected position */
#define DRAW_SURFACE 0x800u    /* display copy: original 3D surface coverage */
#define DRAW_FRINGE 0x1000u    /* display copy: fill uncovered seam pixels */
#define DRAW_RESOLVED 0x4000u /* final native words, opaque including black */
#define DRAW_CACHED 0x2000u    /* native decoded texels appended to span rows */
#define DRAW_FADE 0x8000u      /* PC: every texel blended half and half (pcFadePrim), STP or not */
#define DRAW_HDR_EMISSION 0x10000u /* display copy: bright texels of an additive sprite */
/* Motion smoothing's snapshots only (gp0.c recordPolygon, vk.c interpolationSealReplay): the
 * triangle's perimeter edges for the seam fringe its replay gives it as hiTriangle gives the live
 * one (bit i: the edge from vertex i to i + 1). Never reaches a shader. */
#define DRAW_SEAL_SHIFT 16
#define DRAW_SEAL_MASK (7u << DRAW_SEAL_SHIFT)
#define DRAW_SCENE_RASTER 0x80000u /* display copy: projected scene geometry */
#define DRAW_NATIVE_TEXEL 0x100000u /* display copy: flat text; each 1x pixel's block takes the native walk's texel */
#define DRAW_SPRITE_SEAM 0x200000u  /* display copy: a sprite cell's clear texel takes an opaque one within a short reach */
/* Motion smoothing's snapshots only (gp0.c recordPolygon, vk_interpolation.c interpolationWalkTexels):
 * the live draw kept this face within the texels its native walk sampled. Never reaches a shader. */
#define DRAW_WALK_TEXELS 0x400000u
#define DRAW_REFLECT 0x800000u /* a field surface identified by its texture (scene_reflections.h) */
/* Pre-shader per-class visual modifiers (hires.frag, bits 24..29, leaving
 * bits 30..31 free for FUSED's WIDE_ONLY/TWIN flags):
 *   bits 24..25: pixelation grid (0 Off, 1 1x, 2 2x, 3 4x)
 *   bits 26..27: blur/filter (0 Nearest/Ink-Snap, 1 Bilinear, 2 Soft, 3 Soft Strong)
 *   bits 28..29: PS1 colour finish (0 Off, 1 Subtle, 2 Authentic RGB555 + 4x4 Dither) */
#define DRAW_MOD_PIX_SHIFT 24
#define DRAW_MOD_BLUR_SHIFT 26
#define DRAW_MOD_PS1_SHIFT 28
#define DRAW_MOD_MASK 0x3F000000u
/* Display copy only (HiVertex): pre-shader look source was indexed (shares bit 13
 * with 1x-only DRAW_CACHED, which is cleared on HiVertex and ignored by base
 * hires.frag shaders so falling back to a base pipeline is always safe). */
#define DRAW_MOD_SOURCE_INDEXED 0x2000u

typedef struct {
    int x, y, w, h; /* VRAM area shown */
    int rgb24;
    int enabled;
    /* Where a TV shows it (present.c's 4:3 TV): the visible frame is 2560
     * GPU clocks from 260h by 240 lines from line 10h (PAL 288 from 13h,
     * LIBGPU's origins); the picture starts tvClock clocks and tvLine lines
     * into it, each pixel `clocks` wide, `rows` rows per line (2 interlaced).
     * clocks 0: not set yet. */
    int tvClock, tvLine, clocks, rows, frameLines;
} GpuDisplay;

int gvkInit(void* sdlWindow);
void gvkShutdown(void);
/* libgpu.c: report the next operation to the quit watchdog. String literals only. */
void gpuShutdownMark(const char* stage);
int gvkHasInterlock(void);
int gvkMsaaSupported(int samples);
/* 1: the chosen device is an integrated GPU, -1 a discrete or other one, 0 none chosen yet. */
int gvkDeviceIntegrated(void);
int gvkFastScale(void); /* the largest N that this device draws quickly, or 0: any */
int gvkDeviceDiscrete(void);
/* hires.c: the settings whose defaults depend on the device, applied once it is chosen. */
void hiresDeviceDefaults(void);
int gvkOrderedWrites(void);
uint32_t gvkOrderedOverflow(void);
/* Direct passes drawn so far beside the lists (vk.c hiDirectRun); 0 always
 * where the device has none. For orderedgputest. */
uint64_t gvkDirectPasses(void);
/* 1 where the device smooths the scene's edges in its direct passes when asked for scene MSAA. */
int gvkSceneEdges(void);
/* 1 where this device runs anisotropic filtering (off on PowerVR DXT-48-1536). */
int gvkAnisotropySupported(void);
void gvkSetOrderingMode(int mode);
/* Append triangles (n vertices, a multiple of 3). */
void gvkDraw(const GpuVertex* v, int n);
/* The same, for a PS1 triangle walked in fixed point (gp0.c): `ints` int32 of
 * span data (a multiple of 4) go to the span buffer and the vertices' `span`
 * field is set to where they landed. */
void gvkDrawSpans(GpuVertex* v, int n, const int32_t* spans, int ints);
/* End the current batch: what follows sees everything drawn so far. */
void gvkBarrier(void);
/* Flush narrow work; nonzero means independent wide enhanced work remains.
 * Its wide dependency sets must stay live until a full/wide boundary. */
int gvkNativeBarrier(void);
/* Write a rectangle inside VRAM from rows of `pitch` halfwords. */
void gvkUpload(VRect r, const uint16_t* src, int pitch);
void gvkUploadShadow(VRect r, int replicate);
/* The same into the wide target (wide.c). */
void gvkUploadWide(VRect r, const uint16_t* src, int pitch);
/* Save-state storage includes hidden columns. Restore those native pixels
 * without treating the storage width as an active high-resolution width. */
int gvkWideUsedWidth(void);
void gvkRestoreWideWidth(int columns);
void gvkRestoreWideState(int columns, int rows);
void gvkRestoreWide(VRect r, const uint16_t* src, int pitch);
/* Copy a rectangle inside VRAM to another place inside VRAM. Both pieces of a
 * copy go through a scratch image, so overlap behaves like a snapshot. */
void gvkCopyToScratch(VRect src, int sx, int sy);
void gvkCopyFromScratch(int sx, int sy, VRect dst);
/* A picture between's device-side keep (libgpu.c pcVramKeepDevice, wide.c
 * pcWideFrameKeep): VRAM's rectangle r and the hi-res copy's picture of it,
 * or the wide target's rows (x, y, w, h) and their hi-res copy, copied to
 * images of their own, and put back from them; 0 when the device has no
 * room for the images (nothing kept: keep the pixels on the CPU). */
int gvkKeepFrame(VRect r);
void gvkKeepFramePutBack(void);
int gvkKeepWide(int x, int y, int w, int h);
void gvkKeepWidePutBack(void);
/* Read a VRAM rectangle into rows of `pitch` halfwords, waiting for the device. */
void gvkReadback(VRect r, uint16_t* dst, int pitch);
/* Show the display area (vertical blank number `vblank`). */
void gvkPresent(const GpuDisplay* d, uint32_t vblank);
/* The settings menu's frames (the game paused): the same display again with
 * the menu drawn over it (port/src/ui); shot: also write it as <shot>.png in
 * the present dump directory (dumpPresentNamed). */
void gvkPresentMenu(const GpuDisplay* d, uint32_t vblank, const char* shot);
void gvkMenuPicture(const DisplayPicture* picture); /* the next gvkPresentMenu shows it for the game's (displayread.h) */
int gvkMenuPictureMissed(void);                     /* 1: it could not, and showed the game's own */
int gvkCaptureMenu15(const GpuDisplay* d, uint16_t* pixels, int w, int h);
int gvkCaptureGame15(const GpuDisplay* d, uint16_t* pixels, int w, int h);
/* gpuPictureTake's work (gpu.h). vblank: the picture's, as gvkPresent has it. */
uint8_t* gvkPictureTake(const GpuDisplay* d, uint32_t vblank, int times, int* w, int* h);
/* The wide target (wide.c): triangles drawn into it, after the current
 * batch's VRAM draws (coordinates in the target; texels from VRAM, or from
 * the target itself where GpuVertex.wideTex says so). */
void gvkDrawWide(const GpuVertex* v, int n);
void gvkDrawSpansWide(GpuVertex* v, int n, const int32_t* spans, int ints);
/* Copy a rectangle w x h from (sx, sy) to (dx, dy); `from`/`to` are 0 for
 * VRAM, 1 for the wide target. Regions inside one image must not overlap. */
void gvkCopy(int from, int sx, int sy, int to, int dx, int dy, int w, int h);
void gvkWidePictureReset(void);
int gvkWidePictureBegin(int w, int h);
void gvkWidePictureEnd(int x, int y, int w, int h, int margin);
/* Read a rectangle of the wide target (w*h halfwords), waiting. */
void gvkReadWide(uint16_t* dst, int x, int y, int w, int h);
/* A capture's device pixels without waiting for them: a copy of VRAM (wide 0)
 * or the wide target (wide 1) queued behind the work so far; its pixels'
 * place in the buffer gvkLateWait gives (pitch w), or -1 (none: read now).
 * gvkLateWait waits for the set's copies if they are not done yet (normally
 * they are long done). The sets are apart: a list's (a rewind capture) and a
 * body's (the anchor) are queued, handed over, waited for and kept each
 * without the other (vk.c). */
enum { GVK_LATE_LIST, GVK_LATE_BODY, GVK_LATE_SETS };
void gvkPrepareAnchorReadback(void);
ptrdiff_t gvkLateRead(int set, int wide, VRect r);
/* The set's copies queued so far handed to the device now, without waiting. */
void gvkLateSubmit(int set);
int gvkLateReady(int set);
const uint16_t* gvkLateWait(int set);
/* Hand recorded work to the device without waiting. */
void gvkSubmit(void);

/* The present path's state, for XG_PRESENT_LOG and stall reports. */
#define PRESENT_NOT_TRIED 0x7FFFFFFF /* lastAcquire/lastPresent: no call */
typedef struct {
    uint32_t shown, skipped, recoveries;
    uint64_t nativeFrames, hostFrames, missedHostSlots, autoFrames, pending;
    int hostTarget, hostActive;
    int lastAcquire, lastPresent; /* VkResult */
    const char* acquireName;
    const char* presentName;
    uint32_t image;
    double acquireMs;
    int noPicture; /* vblanks in a row the visible window got no new picture */
    int width, height, images;
    int windowW, windowH;
    int haveSwapchain, stale;
    int surface; /* 1, 0 (none: headless), -1 (lost, being made again) */
    const char* mode;
} GvkPresentStats;
void gvkPresentStats(GvkPresentStats* out);
int presentLogging(void);
/* Read a rectangle of VRAM (wide 0) or of the wide target (wide 1) from
 * another thread while the game thread is stuck, through a queue of its own;
 * 0 when that cannot be done (no second queue, the device busy). */
int gvkRescueRead(int wide, uint16_t* dst, int x, int y, int w, int h);

/* ---- the hi-res copy (hires.c policy, vk.c device side) -------------------
 *
 * With upscale=fit, auto or 2..12 (settings.ini), every drawing command and
 * transfer also goes to a hidden copy of VRAM and of the wide target at N
 * times the resolution, and the window shows the copy. The game never reads
 * it: StoreImage, CLUTs and 4- and 8-bit texels come from the 1x VRAM, which
 * stays exactly as it is. upscale=1 (the default): no copy at all. */

/* A vertex of the copy's triangles (shaders/hires.vert, hires.frag). */
typedef struct {
    float x, y;    /* 1x coordinates (VRAM, or the wide target's) */
    float u, v;    /* the texel coordinates at the vertex */
    float r, g, b; /* 0..255 */
    uint32_t mode; /* DRAW_* */
    uint32_t tex;  /* tpage | clut << 16 */
    uint32_t texWindow;
    uint32_t clipMin, clipMax;
    uint32_t uvMin, uvMax; /* the texels the 1x pass sampled: u | v << 16, each 16-bit signed */
    uint32_t wideTex, wideEdge;
    /* The VRAM copy's triangle rasterised where the wide pass rasterised it
     * (x | y << 16, whole 1x pixels, signed; 0 for the wide pass and for
     * primitives drawn into VRAM alone): the device then gives both copies
     * the same coverage, texels and shades, and the fragment stores them
     * back at the VRAM place (hires.frag). */
    uint32_t rasterShift;
    float w; /* 1 affine; view depth / 4096 for perspective textures */
    uint32_t sample[4]; /* immutable decoded texture: word base, UV origin, size, filter */
    /* The scene's depth image (scene.c): the view depth here, negated for a
     * figure (a sprite: scene.c can keep those in focus), SCENE_Z_NONE (no
     * depth: the pixel keeps the one it has) or SCENE_Z_SHARP (a picture
     * kept in focus). Read only by the copy's depth passes (hires.vert DEPTH). */
    float z;
} HiVertex;
#define SCENE_Z_NONE 0.0f
#define SCENE_Z_SHARP 1.0e30f
#define SCENE_Z_IS_DEPTH(z) ((z) != SCENE_Z_NONE && (z) < 1.0e29f && (z) > -1.0e29f)
/* Marks a primitive's pixels carry into the scene's depth image (hires.frag
 * depthWord): its vertices' depth times one of these, which leaves the
 * depth's place across the primitive as it was and is told apart by its size.
 * LIT: a primitive the game lights itself (a Gear, a ship: metal sheen,
 * xg-rgcf.5.30). WET: a blended primitive that lies as water does (gp0.c
 * liesAsWater), which leaves the depth under it and only marks it (water over
 * its bed: water glints, xg-rgcf.5.28). Only while those effects are on. */
#define SCENE_Z_LIT 16777216.0f       /* 2^24 */
#define SCENE_Z_WET 281474976710656.0f /* 2^48 */
/* A projected triangle with its seam fringe (gp0.c hiSeal: strips along the perimeter edges the
 * mask names, filling only uncovered pixels), the fringe's scene depth carried on along the face's
 * plane when sceneDepth: out holds the triangle then the strips; returns their vertex count (3:
 * no strip). The live copy's and the motion smoothing's replay's (vk.c). */
int gp0SealTriangle(const HiVertex src[3], HiVertex out[21], unsigned perimeter, int sceneDepth);
/* Whether the last triangle it sealed gets the same strips a whole number of pixels away, to the bit. */
int gp0SealMoves(void);

/* hires.c: upscale_color */
#define HIRES_COLOR_TRUE 0     /* no dither, blending in 8 bits (shaders/hires.frag) */
#define HIRES_COLOR_DITHER_1X 1 /* 15-bit, the PS1's dither at its own pixel size */
#define HIRES_COLOR_DITHER_HI 2 /* 15-bit, dithered at the copy's pixel size */
#define HIRES_COLOR_RAW 3       /* 8-bit fronts and blending, no dither */

/* vk.c. The copy's N now (0: none). */
uint32_t gearOrder(HiVertex* vertices, uint32_t count, uint32_t capacity, const uint8_t* cuts);
int gvkHiScale(void);
void gvkHiPrepareScale(int n); /* timed Auto change, or 0 to cancel */
/* Make the copy N times (0: none), refilled from the 1x images (rescaling
 * existing hi-res VRAM detail tiles when changing between scales > 1), with
 * colour mode `color`; between frames. Returns the N made (0 when the device
 * could not hold it). */
int gvkHiConfigure(int n, int color);
int gvkHiVramPreserved(void);
/* What the device allows: the largest image side; its device-local memory. */
void gvkHiLimits(int* maxDim, uint64_t* heapBytes);
/* Optional whole-submission GPU timing, read at existing fence waits. Old
 * epochs (resolution/setting/state changes) never enter a new sample. */
int gvkGpuTimeEnable(int on);
void gvkGpuTimeReset(void);
int gvkGpuTimeTake(double* ms, unsigned* frames, unsigned* shown, int* scale); /* shown: the pictures shown since the last one */
void gvkHiresHold(int put);
/* Triangles into the copy of VRAM / of the wide target, with the batch. */
/* Bracket a GP0 command so the enhanced copies can pair its triangles. */
int gvkHiSharedEnabled(void);
void gvkHiPacketBegin(void);
void gvkHiPacketEnd(void);
void gvkHiDraw(const HiVertex* v, int n);
void gvkHiDrawWide(const HiVertex* v, int n);
/* Can the draw's clip rectangles reach the capture rows below the frame buffers? */
int gvkHiMayWriteCaptures(const HiVertex* v, int n);
struct TextureSample;
struct TexturePackMip;
int gvkHiFeedbackSource(VRect source);
/* A triangle of a command (gvkHiFacesBegin starts one), sealed along its
 * `edges`: into the wide target first, then into VRAM. The second is taken
 * from the first where it is the same but for its place. */
void gvkHiFacesBegin(void);
void gvkHiFace(const HiVertex v[3], unsigned edges, int depth, int wide, const struct TextureSample* sample, int filter,
               const struct TexturePackMip* packMip);
/* One live projected triangle, optionally followed by its seam-edge strips.
 * All vertices share clip, texture and sampling state. */
void gvkHiDrawFace(const HiVertex* v, int n, int wide, const struct TextureSample* sample, int filter,
                  const struct TexturePackMip* packMip);
void gvkHiDrawCaptured(const HiVertex* v,int n,int wide);
void gvkHiDrawTexture(const HiVertex* v, int n, int wide, const struct TextureSample* sample, int filter);
/* An upload's side in the copy, recorded before its 1x upload: `data` (rows
 * of `pitch` halfwords) is the new 1x picture of VRAM rectangle r. how 0:
 * replicated; 1: pixels whose colour VRAM already has there keep the copy's
 * pixels (bit 15 from the upload); 2: the same against stash `slot`, whose 1x
 * picture is `ref` (rows of refPitch). */
#define HI_LOAD_REPLICATE 0
#define HI_LOAD_KEEP 1
#define HI_LOAD_STASH 2
void gvkHiResolveCpu(VRect r, const uint16_t* data, int pitch);
void gvkHiLoad(VRect r, const uint16_t* data, int pitch, int how, int slot, const uint16_t* ref, int refPitch);
/* The copy of VRAM rectangle r kept in stash slot (StoreImage). */
#define HI_STASH_SLOTS 2
#define HI_STASH_W 320
#define HI_STASH_H 256
void gvkHiStash(VRect r, int slot);
/* A private, out-of-place source for the arena CPU blur. Both rectangles
 * are native coordinates; a NULL wide rectangle means a narrow capture. */
int gvkHiEffectCapture(VRect narrow, const VRect* wide);
int gvkHiEffectBlur(int target, VRect dst, int narrowCentre);
void gvkHiEffectReset(void);
int wideEffectRect(VRect key, VRect* physical, int* shifted);
/* MoveImage's side in the copy (the pieces vramWrap gives for w x h). */
void gvkHiMove(const VPiece* src, int ns, const VPiece* dst, int nd, int w, int h, int setMask, int checkMask);
/* A clear is about to cover r; a whole 4:3 frame r, and its place in the wide
 * target (dx, dy) away, have just been cleared (vk.c HiTwin). */
void gvkHiFrameClearing(VRect r);
void gvkHiFrameCleared(VRect r, int dx, int dy);
/* An upload into the wide target whose only change is the mask bit on every
 * pixel (pcWideCaptureMask): the copy keeps its pixels and gets the bit. */
void gvkUploadWideMasked(VRect r, const uint16_t* src, int pitch);
void gvkHiMovieZoom(VRect src, VRect dst, double zoom, double centreY, int displayHeight);
/* Read hi-res pixels (x, y, w, h in the copy's pixels) of the copy of VRAM
 * (wide 0) or of the wide target (1), waiting; 0 if it cannot. */
int gvkHiRead(int wide, uint32_t* dst, int x, int y, int w, int h);
void gvkHiReadTrim(void); /* give back what reading a whole picture took */
/* How wide the copy of the wide target is now (1x columns). */
int gvkHiWideWidth(void);
int gvkHiWideHeight(void);
int gvkHiWideSystem(void); /* 1: that copy is in system memory (device memory was short) */
void gvkHiTrimWide(int rows);
/* Column x1 of the wide target is about to be drawn (gp0.c, before the
 * draw): the copy grows to it. Copies and uploads say so themselves. */
void gvkWideTouch(int x1);
/* Reserve all transfers including padding. A whole picture also gives
 * the likely dimensions of the next scene, before the margins. */
void gvkPrepareWideCapture(int columns, int rows, int pictureW, int pictureH);

/* hires.c */
typedef struct {
    AutoResolution automatic, outside, screens[3];
    int kind, outsideKept, menuFailed, fightCoarse;
    int timingActive, pending, pendingFor, failedAt, bare;
} HiresPolicy;
HiresPolicy hiresPolicy(void);
int hiresLimit(int n, int side, uint64_t heap, int cols, int allocated, int interlock, int fixed, int failedAt);
int hiresPhotoActive(void); /* drawing a larger picture off screen */
/* At each vblank, after the present pass (target: the window's size). */
void hiresVBlank(const GpuDisplay* d, int targetW, int targetH);
int hiresStartupScale(void); /* fixed scale after device limits, or 0 until the window determines it */
void hiresGpuTimePause(void); /* menu/movie/blank: keep cap, invalidate samples */
/* gp0.c: tiles of VRAM where the copy has drawn (more than its 1x picture). */
void hiresMarkDetail(VRect r);
int hiresHasDetail(VRect r);
/* libgpu.c pcVramKeepDevice: which tiles of r have detail, kept across a
 * picture between and put back with the copy's pixels there. */
void hiresDetailKeep(VRect r);
void hiresDetailPutBack(void);
/* libgpu.c: a LoadImage piece. hiresLoadPlan before the CPU copy takes the
 * new picture (it compares with the old one), hiresLoadApply after it and
 * before the 1x upload. */
int hiresLoadPlan(VRect r, const uint16_t* src, int pitch, int setMask, int checkMask);
int hiresPutBackPlan(VRect r);
void hiresLoadApply(VRect r, int plan);
/* A StoreImage piece (the CPU copy current there). */
void hiresStore(VRect r);
/* A MoveImage, after its 1x part. */
void hiresMove(int sx, int sy, int dx, int dy, int w, int h, int setMask, int checkMask);
/* dump.c: hires_<vblank>.png (XG_DUMP_HIRES). */
void hiresDump(const GpuDisplay* d, uint32_t vblank, int frameWritten);
/* At exit: a line on the uploads it kept hi-res. */
void hiresSummary(void);

/* ---- scene.c: a drawn scene's depth, the depth of field and the scene lighting
 * (docs/PORT_HD2D.md) --
 *
 * While the game's DrawOTag walks a scene registered with pcSceneDepth
 * (include/pc_scene.h), the copy's draws also write each replaced pixel's
 * view depth into a depth image of their own, the size of the frame being
 * drawn. When the walk reaches the tag after the scene, the copy's frame is
 * lit (shaders/light.comp) and blurred by that depth (shaders/dof.comp)
 * before anything else is drawn over it. The 1x VRAM and the wide target
 * never see any of it. */

/* The blur by depth: relative depth u (1 - focus / z behind the focus,
 * z / focus - 1 in front); nothing inside |u| <= band, then gain per unit of
 * u up to `radius` PS1 pixels. */
typedef struct {
    float focus;  /* view depth kept sharp */
    float band, gain;
    float radius; /* the largest blur radius, in PS1 pixels */
    int debug;    /* 1: the blur amounts as colours instead, 2: inverted (XG_DOF_DEBUG) */
    int figures;  /* how sharp figures (sprites) are held wherever they stand, in 256ths: 256 in focus, 0 blurred by their depth */
    /* The tilt-shift (xg-rgcf.5.14): the radius at the edges of what the
     * display shows (PS1 pixels; 0: none), and the rows at the
     * bottom of the scene's frame that it does not show (a field draws 224,
     * the TV shows 216). */
    float tilt;
    int tiltHidden;
    float bokeh; /* bokeh's strength (0: none; xg-rgcf.5.27) */
} DofParams;
/* The most actors' ground points a scene's shadows take (pcSceneFigure). */
#define SCENE_FIGURES 32
#define SCENE_DUST 48 /* footstep dust's puffs alive at once, at most (light.comp DUST_MAX) */
/* The lighting and the shadows: each part's strength (0: without it), and the
 * view the scene was projected with, which gives each pixel its place and its
 * normal. */
typedef struct {
    int on;        /* the lighting runs (with every strength 0 too: it must then change nothing) */
    int all;       /* every pass runs, whatever the strengths (the checks, the debug colours) */
    float top, shade, bounce, glow;
    float up[3];   /* the room's up, in view space (x right, y down, z into the picture) */
    float screenZ; /* the projection distance */
    float centerX, centerY; /* the projection centre in the game's frame, PS1 pixels */
    float focus;   /* the focus depth: lengths are PS1 pixels at this depth, and the backdrop is told by it */
    int debug;     /* as colours instead: 1 the parts, 2 what the water's light reaches (XG_LIGHT_DEBUG) */
    float shadow;  /* how dark a full shadow makes what it falls on (0: no shadows) */
    float sun[3];  /* towards the room's sun, in view space */
    int figures;   /* the actors' ground points (view space) the characters' shadows start from */
    float figure[SCENE_FIGURES][4]; /* xyz ground point, w height of the feet above it, in view units */
    float fieldContact; /* soft contact radius in view units, zero retains the original oval */
    /* Fog: the most of a pixel's colour the haze takes, and how quickly it
     * thickens past the focus (0: no fog). The colour grade's amount (0: none). */
    float fogMost, fogDensity, grade;
    float fogCap;  /* the farthest past the focus the fog thickens to (relative depth; 0: no cap) */
    float vignette; /* how much darker the frame's corners are (0: no vignette, xg-rgcf.5.13) */
    /* Film, pass 27: scenery and sprite matte strengths and their
     * grain amounts. All work with or without lighting. */
    float matte, matteCharacters, grain, grainCharacters;
    int trueBlacks; /* 0 off, 1 gentle, 2 deep, independent of matte and grain */
    /* Keep contrast (xg-rgcf.5.32): the line the finished picture's light is
     * put through when rangeOn: light = rangeTarget + (light - rangeMiddle)
     * times rangeDark below the middle, rangeBright above it; rangeMeasure:
     * this frame's ends and middles are measured (light.comp pass 26) and come
     * back to sceneRangeMeasured with rangeGen. */
    float rangeMiddle, rangeTarget, rangeDark, rangeBright;
    int rangeOn, rangeMeasure, rangeGen, rangeSeq; /* rangeSeq: this measured frame's number in its generation, from 1 */
    /* Metal sheen's strength (xg-rgcf.5.30) and water glints' strength and
     * how many (xg-rgcf.5.28), 0: none; the frame's time for them, seconds. */
    float sheen, glints, glintDensity, surfaceTime;
    /* Reflections: the strength on a marked surface (positive water, negative floor, zero off); how far below the eye
     * the half transparent water in view lies (0: none is), and whether it may have nothing under it (MIRROR_SEA). */
    float reflections, reflectionLevel;
    int reflectionSea;
    /* The open sea may be where nothing is drawn below the horizon (glints
     * there): a field outdoors whose fill is a sea, or the world map. */
    int glintSea;
    /* The light water throws (xg-rgcf.5.39): its strength (0: none), a cell
     * of its pattern, how far up a wall it reaches and a character's height
     * (view units); whether the room is outdoors by day, whether it is one at
     * sea, and whether the characters take it. The pattern's place in the
     * room and its time are roomTrans and surfaceTime. */
    float waterLight, waterCell, waterReach, waterTall;
    int waterDay, waterSea, waterFigures;
    /* The fog, the grade and the sun glare leave the sky its colour
     * (light.comp skyKept): 1 in a field outdoors, 2 in one that is a
     * painted view, in a battle the depth its backdrop lies at, 0 elsewhere. */
    int keepSky;
    /* Light shafts (xg-rgcf.5.16): their strength (0: none) and the time
     * their bands drift by (seconds). */
    float shafts, shaftTime;
    /* Cloud shadows (xg-rgcf.5.17): how much of the sun a cloud takes (0:
     * none), a cloud's size (view units), the drift (cloud sizes, wrapped
     * every SCENE_CLOUD_PERIOD), and whether the far backdrop is a painting
     * that takes none (fields); the room's origin is roomTrans. With leaves
     * they are the shadows of leaves (xg-rgcf.5.36): how much a leaf takes of
     * the shown colour, the size a patch's; they sway by surfaceTime, and lie
     * on what the game's own tint will leave of the picture (leafTint: what
     * it takes, 0..1 a channel, scene_tint.h). */
    float clouds, cloudSize, cloudDrift[2];
    int cloudFar, leaves;
    float leafTint[3];
    /* The sprites take the lighting too (xg-rgcf.5.19): their own sun, rim,
     * shade at their feet and glow (light.comp pass 24, CHARACTERS). */
    int figureLight;
    /* Flickering firelight (xg-rgcf.5.20): how deep (0: none), the time
     * (seconds), the speed (flickers a second) and how irregular (0..1);
     * the room's origin is roomTrans. */
    float flicker, flickerTime, flickerSpeed, flickerIrregular;
    /* Lamps (xg-rgcf.5.37, .38): the halo's gain, how dark a lamp's shadow is,
     * its pool's strength (0: none), how deep lamps flicker, and a character's
     * height (view units). */
    float lampHalo, lampShadow, lampPool, lampFlicker, lampHeight;
    /* A field's fixtures stay in room coordinates until the final camera
     * (including the camera between game frames) is known. */
    int fixtureRoom;
    float fixtureScale, fixtureGain;
    /* The colour grade adapting to the area (xg-rgcf.5.22): how much (0: none). */
    float gradeArea;
    /* Footstep dust (xg-rgcf.5.23): the live puffs, each its centre at the
     * ground (view space), its age (0 born .. 1 gone), how strong, a seed,
     * and the Gear's sole radius in view units (zero for characters). */
    int dustCount;
    float dust[SCENE_DUST][7];
    float dustSize, dustCover; /* a puff's radius when born (view units), how much it covers at most */
    float glare; /* sun glare's strength (0: none, 1 Medium; xg-rgcf.5.24) */
    /* Ambient particles (xg-rgcf.5.10): their level (0: none) and size scale,
     * the time they drift by (seconds), the room's frame they keep their
     * places in (view = roomRot * room + roomTrans, the room in view units),
     * the box they wrap in (view units), the depth of field's band, gain
     * and largest radius (PS1 pixels; 0: no blur) for their own blur, and
     * the tilt-shift's radius and rows not shown (DofParams): in its strips
     * they fade as its blur would dim them. */
    int particles;
    float particleSize, particleTime, particleBox;
    float roomRot[3][3], roomTrans[3]; /* every lit scene has them (sceneParams) */
    /* The player's render origin less roomTrans, in view space: non-zero on
     * the world map, where roomTrans is the map's own origin and the sky dome
     * and horizon panels stay centred on the player. */
    float roomOffset[3];
    float blurBand, blurGain, blurRadius;
    float blurTilt;
    int blurTiltHidden;
    /* Particles of the place (xg-rgcf.5.35): the kind (field_places.h, 0: dust
     * and embers), whether pass 18 measures how much of the ground is snow
     * (the world map), and the map's origin (view units; the world map is
     * drawn about the player). */
    int placeKind, placeMeasure;
    float placeOrigin[2];
    /* Battle impact for this scene only. View position and radius, RGB and power. */
    float battleLight[2][4];
} LightParams;

static inline int sceneFilmOn(const LightParams* p) {
    return p->matte > 0 || p->matteCharacters > 0 || p->grain > 0 || p->grainCharacters > 0 || p->trueBlacks;
}

#define SCENE_CLOUD_PERIOD 512.0
/* What is done to a scene when it ends: the lighting, then the blur. */
typedef struct {
    DofParams dof;
    LightParams light;
    /* Measure the depth at the picture's centre for the next scenes' focus
     * (first-person look): where that centre is in the game's frame, PS1 pixels. */
    int measureFocus;
    float centreX, centreY;
    /* Smooth motion's record of the scene (interpolationSceneCover): a painted
     * view's scale (zoom 0: none) and its frame in the wide target. */
    SceneCover cover;
    VRect coverFrame;
} SceneParams;
void sceneParams(SceneParams* p);
/* libgpu.c's walk: a registered scene is being drawn (sceneWalkTag at each tag). */
extern int sceneWalkOn;
/* libgpu.c DrawOTagEnv: the draw environment's tag its walk starts at, for the
 * walk only (NULL otherwise): the scene starts after that packet (scene.c). */
extern const void* sceneWalkEnvTag;
void sceneWalkBegin(void);
int sceneWalkFast(const void** envTag, const void** uiTag, const void* table[2], size_t bytes[2]);
void sceneWalkTag(const void* tag);
void sceneWalkEnd(void);
/* hires.c: the option wants the copy (at 1x too), and the GTE's table of
 * projected vertices for their view depths (hiresPrecisionTable sets it). */
int sceneWantsCopy(void);
void hiresPrecisionTable(void);
void hiresPreRasterWillChange(void);
void hiresPreModifierChanged(int rasterChanged);
/* The room's up in view space, of the scene being drawn; NULL: it came without a view. */
const float* sceneUp(void);
/* The field number for reflection texture matching, or -1 when disabled or outside a field. */
int sceneReflectionField(void);
float sceneFieldContact(void);
/* Whether the scene being drawn is a battle (PC_SCENE_BATTLE). */
int sceneIsBattle(void);
/* A visible additive battle sprite in coordinates before the drawing offset. */
void sceneBattleSpark(const SceneVertex v[4], int blend, int r, int g, int b);
/* gp0.c: the depth of the packets that follow (SCENE_Z_*), while `on`. */
void gp0SceneDepth(int on, float z);
/* What the scene's polygons spanned since its walk started. all: the nearest
 * and farthest view depth a vertex carried (figures too; 0 when none did), on
 * the screen or not. picture: the same of the polygons in the picture given
 * before the walk, and the scenery's own depths and corners (scene_span.h).
 * wide: the scene's frame is a wide one, and the picture and the corners are
 * in the wide target's pixels; else they are in VRAM's. */
typedef struct {
    float nearest, farthest;
} SceneDepths;
void gp0ScenePicture(SceneArea picture, int wide);
void gp0SceneSpan(SceneDepths* all, SceneSpan* picture);
/* How far below the eye the scene's half transparent water lies (scene_reflections.h; view units), 0 when none was
 * drawn. */
float gp0SceneWater(void);
/* The draw area as a 1x rectangle of VRAM, and of the wide target when the
 * frame is drawn wide (returns 2; inset: where VRAM's rectangle lies inside
 * the wide one), else 1; 0 when there is none. */
int gp0SceneRects(VRect* narrow, VRect* wide, int inset[2]);
/* vk.c. Begin: depth images for those rectangles, cleared to "far", and the
 * copy's draws write depth from the next batch on; 0 when the device cannot
 * (no copy, ordered batches, no room): nothing changes then. End: the writes
 * stop, and with `effects` the copy's two rectangles are lit and blurred. */
int gvkSceneBegin(VRect narrow, const VRect* wide, int insetX, int insetY);
/* The scene's pipelines still compiling on their thread (an effect turned on
 * during play): gvkSceneBegin gives 0 until they are ready. */
int gvkScenePreparing(void);
void gvkSceneEnd(const SceneParams* effects);
/* Right after it, whatever the effects: a painted view's frame (scene.c
 * coverPainting) scaled in the wide target and its copy, before the interface
 * is drawn over it (scene_cover.h). Nothing outside the frame changes, nor
 * anything when it stays as drawn. 0: it could not be (no copy, no pipeline),
 * and the frame is as it was. */
int gvkSceneCover(const SceneCover* cover);
/* scene.c: the depth at a picture's centre, measured (vk.c reads it back a
 * few frames later, when the frame's buffers come round again). */
void sceneFocusMeasured(float z);
/* A frame's range as light.comp's pass 26 measured it (scene_range.h: the
 * darkest and brightest 2% of the picture as light, its median light and how
 * much of it is black, of the game's own picture and of the one shown), the
 * line that frame was shown with (middle, dark gain (0: none), bright gain,
 * target) and the LightParams' rangeGen it was made with. */
void sceneRangeMeasured(const float measured[RANGE_MEASURES], const float used[4], int gen, int seq);
/* The measure of frame `seq` of generation `gen`, if a frame context still
 * holds it: waited for and handed to sceneRangeMeasured (vk.c). */
void gvkSceneRangeFetch(int gen, int seq);
void gvkSceneFocusFetch(void);
/* interpolation.c: the scene of the snapshot being recorded ended here. */
void interpolationSceneEnd(const SceneParams* effects);
/* ... and was scaled there by gvkSceneCover, in `frame` of the wide target. */
void interpolationSceneCover(const SceneCover* cover, VRect frame);

/* ---- present.c: the display options' side of the present pass ------------ */

/* The present pass's push constants (shaders/present.frag). */
typedef struct {
    int32_t disp[4];   /* VRAM x, y, width, height (src 1: in the wide target) */
    int32_t dest[4];   /* target x, y, width, height */
    int32_t osd[4];    /* the note: target x, y, width, height (width 0: none) */
    int32_t clip[4];   /* the picture shows only inside: x, y, width, height */
    int32_t rgb24;
    int32_t enabled;
    int32_t filterMode; /* PRESENT_FILTER_* (shaders/filters.glsl), never SAME */
    int32_t osdScale;  /* target pixels per font pixel */
    int32_t osdStride; /* the note's bitmap width in pixels */
    int32_t osdBase;   /* its first word in the frame's span buffer (vk.c) */
    int32_t src;       /* 0: VRAM; 1: the wide target (wide.c) */
    int32_t fill;      /* beside a 4:3 picture in a wide frame: 0 black, 1 blurred picture */
    int32_t picture;   /* the picture prepass (vk.c): its pixels' first word in the span buffer, -1 none */
    int32_t codes;     /* its xbr codes, -1 none */
    int32_t hdrHighlights; /* encode highlight strength in the HDR composition pass */
    int32_t tv;        /* TV colour (tvcolor.h): its block's first word in the span buffer, 0 none */
    int32_t wideSize[2]; /* logical extent when presenting enhanced wide VRAM */
} PresentConstants;

/* TV colour's block for this picture (tvcolor.h, TV_COLOR_WORDS floats): 1
 * when tv_color is on, 0 (block untouched) when off. */
int presentTvColor(float* block);

/* The constants for a target of w x h pixels. The note's 1-bit bitmap, if
 * one is showing, goes to bits (at most cap words; the caller places it and
 * sets osdBase); returns its size in words, else 0. */
int presentConstants(const GpuDisplay* d, int w, int h, PresentConstants* pc, uint32_t* bits, int cap);
/* For a file: fit the whole target to the limits, then cut off the bars.
 * Returns the visible size and moves the constants to its top left. */
int presentPictureLayout(const GpuDisplay* d, int w, int h, int times, int maxW, int maxH,
                         int maxPixels, PresentConstants* pc, int size[2]);
/* Once per vblank (the note's timer). */
void presentVBlank(void);

/* ---- gp0.c: the GP0 command processor ------------------------------------- */

void gp0Reset(void);
/* Feed words to GP0 as the DMA or the CPU would. */
void gp0Write(const uint32_t* words, int n);
int gp0StripRow(const uint32_t* words);
/* The current drawing state, for libgpu.c. */
void gp0SetMaskBits(uint32_t e6);
int gp0SetMask(void);
int gp0CheckMask(void);
/* End the current batch (before a transfer). */
void gp0Flush(void);
/* The texture cache: invalidate its texels; clear it and the CLUT cache
 * (GP0(01h)). */
void gp0InvalidateTexture(void);
void gp0ClearCache(void);
/* VRAM is about to change in r (gp0.c: owed texture-cache walks are done first). */
void gp0VramChanging(VRect r);
void gp0ClearImage(int x, int y, int w, int h, uint32_t rgb);
/* Fill a rectangle inside VRAM on the device (the CPU copy is the caller's). */
void gp0Fill(VRect r, uint32_t rgb);
/* The packet being fed: pcWidePrim's treatment of it (or NULL), for the wide
 * copy, and its tag in the ordering table being drawn (NULL: DrawPrim's), for
 * the letters after a letter (gp0.c textRunAt). */
struct WidePacket;
void gp0SetPacket(const struct WidePacket* p, const void* tag);
void gp0SceneRaster(int enabled);
void gp0ProbeVBlank(uint32_t vblank);
/* Fill a rectangle of the wide target. */
void gp0WideFill(VRect r, uint32_t rgb);

/* ---- wide.c: true widescreen (include/pc_wide.h) ---------------------------
 *
 * The wide target is a WIDE_W x WIDE_H image like VRAM. Its first VRAM_H rows
 * mirror each frame buffer F at x - F.x0 + M on the same rows (M: the margin
 * each side; up to WIDE_FRAME_W wide in all, a 640-wide display's too); the
 * optional vertical expansion repacks frames into separate 256-line slots
 * with aligned Y shifts (native VRAM coordinates never move). The
 * rows below hold screen captures, slot k at (0, WIDE_SLOT_Y + 256k), and
 * below those a picture of the display made from VRAM (WIDE_VIEW_Y). */
#define WIDE_W 2048
#define WIDE_H 2048
#define WIDE_FRAME_W 2048
#define WIDE_SLOT_X 0
#define WIDE_SLOT_Y 512
#define WIDE_SLOT_H 256
#define WIDE_SLOTS 4
/* The field distortion's column of saved tiles at the right edge of VRAM. */
#define WIDE_STRIP_W 64
#define WIDE_STRIP_H 16
/* A display that shows nothing drawn wide: its picture with black margins. */
#define WIDE_VIEW_Y (WIDE_SLOT_Y + WIDE_SLOTS * WIDE_SLOT_H)
/* GpuVertex.wideTex: 15-bit texels at (x + dx, y + dy) of the target. */
#define WIDE_TEX(dx, dy) (0x80000000u | ((uint32_t)(dy)&0x7FFFu) << 16 | ((uint32_t)(dx)&0xFFFFu))

typedef struct WidePacket {
    int dx;         /* moved in the wide picture */
    unsigned flags; /* PC_WIDE_* */
    int texDx;      /* added to texel x (captures) */
    int texDy;      /* added after native texture Y wrapping */
    int texClass;   /* PC_TEX_*; independent of aspect and wide flags */
    /* Share the old classification word so active packets keep their state layout. */
    unsigned classified : 1;
    unsigned interfaceArt : 1;
    unsigned figure : 1; /* not the room's scenery (wideFigurePrim) */
    unsigned backdrop : 1; /* part of the scene's flat backdrop (pcSceneBackdrop) */
    unsigned turnBox : 1; /* pcTurnBoxPrim: flat rectangle in the turn order column */
    unsigned turnLeft : 2, turnTop : 2, turnRight : 2, turnBottom : 2; /* thirds of a pixel */
    unsigned skipHi : 1; /* pcSkipHiPrim: native 1x VRAM only, skipped in hi-res copy */
    unsigned nativeTexel : 1; /* pcNativeTexelPrim: preserve native 1x texel walk on flat HUD quads */
    unsigned hostImage : 8; /* pcHostImagePrim: 1-based index into wideHostImages[] */
    unsigned gearGroup : 9; /* 1 + the battle Gear's slot, or 0. Shares the previous padding. */
    int geometry;   /* PC_GEOMETRY_*; independent of aspect and wide flags */
    int geometryAbr; /* 0 inherit, 1..4 private untextured blend mode */
    int poseGroup;   /* 1 + the actor's part group (pcSpritePosePart), else 0 */
    int fade;        /* drawn half transparent (pcFadePrim: scenery between the free camera and the party) */
} WidePacket;



/* A drawing command's wide copy, if its draw area is (inside) a frame buffer
 * and the frame is wide: target x = VRAM x + shift, the draw area widened to
 * clipX0..clipX1 (target x), edgeX0..edgeX1 the unwidened one. */
typedef struct {
    int shift;
    int shiftY;
    int clipX0, clipX1;
    int clipY0, clipY1;
    int edgeX0, edgeX1;
    int edgeY0, edgeY1;
    int fb;
    int fbY1;    /* the frame buffer's last row */
    int belowY1; /* the last row PC_WIDE_BELOW primitives may draw (scratch) */
} WideDraw;
/* PC_WIDE_BELOW: the scratch rows below a frame buffer in the wide target. */
#define WIDE_BELOW_ROWS 32

void wideReset(void);
/* Rectangles kept per frame for tools/widecheck.py (WideView.mask). */
#define WIDE_MASKS 32
/* At each vertical blank, before the dumps and the present pass: what this
 * vblank shows, and the margin of the frame that follows. */
void wideVBlank(const GpuDisplay* d);
typedef struct {
    int has;         /* the display shows a frame buffer drawn wide */
    int wide;        /* ... and shown from the copy (wide aspect or expanded Y) */
    int m;           /* its margin */
    int top, bottom; /* extra display lines, independent of horizontal margins */
    int x, y, w, h;  /* the picture with margins, in the wide target */
    int clean, shifted;
    /* Where a shifted picture's centre is not the 4:3 frame (2D moved away
     * or drawn only in the wide picture), in the 4:3 frame's pixels: nMask
     * rectangles, or -1 when that is not known (the whole centre). */
    int nMask;
    VRect mask[WIDE_MASKS];
    const char* why; /* why not clean */
    const char* none; /* !has, aspect wide: why the display has no wide picture */
} WideView;
const WideView* wideCurrentView(void);
/* scene.c: the frame being drawn in the frame buffer at VRAM (x, y) is a
 * painted view narrower than the frame that gvkSceneCover could not scale, so
 * the present pass shows it scaled up by `zoom` about the frame's centre and
 * it reaches the frame's sides (0: as it is, and every frame that was scaled
 * as its scene ended). On a frame wider than 16:9 a painted view is the 16:9
 * picture in the middle of the frame, and its zoom is 1 or more, the 16:9
 * picture's. The present pass asks for the scale of the frame the display
 * shows (wideViewCover, 0: none). */
void wideSceneCover(int x, int y, float zoom);
/* That frame's scene was scaled (gvkSceneCover) in `frame` of the wide target:
 * its centre is not VRAM's any more, and what the scene drew reaches farther. */
void wideSceneScaled(int x, int y, VRect frame, const SceneCover* cover);
/* Half the width of a w:h TV frame in the display's pixels (the 4:3 frame's
 * is half the display's width at 320), 0 before any display. */
float wideFrameHalf(int w, int h);
float wideViewCover(void);
/* Read-only bounds of an already drawn framebuffer's expanded image.
 * 1 ready, 0 original/unavailable, -1 unsafe wide contents. */
int wideFrameView(VRect native, WideView* view);
/* The complete immutable transition slot, including rows the triangle's
 * native UV clamp can reach below the captured screen. */
int wideTransitionCaptureRect(VRect* rect);
int wideMargin(void);
int wideStartupWidth(void);
int wideActive(void);
/* The reasons the picture is kept 4:3 now (PC_WIDE_BLOCK_*, pcWideBlock). */
int wideBlockReasons(void);

/* gp0.c */
int wideDrawTarget(int clipX0, int clipY0, int clipX1, int clipY1, WideDraw* out);
/* The wide pass's texel source for a primitive textured from (tpage, u, v
 * bounds); marks the frame 4:3 when it samples a capture or a frame without
 * PC_WIDE_HANDLED. */
uint32_t wideTexture(const WideDraw* wd, uint32_t tpage, int u0, int u1, int v0, int v1, const WidePacket* pkt);
/* A packet moved or drawn only in the wide picture was drawn: box (target
 * coordinates) is where the wide picture's centre differs from VRAM's for it
 * (where it was drawn, or where VRAM has it and the wide picture does not). */
void wideNoteShifted(const WideDraw* wd, VRect box);
/* Past the scene (PC_WIDE_SCENE_EFFECT, PC_WIDE_NOT_SCENE): a scene draw's
 * box (target coordinates, clipped) widens its frame's scene box; an
 * effect's draw area (target coordinates, in and out) is narrowed to that
 * box outside the unwidened draw area. */
void wideNoteScene(const WideDraw* wd, VRect box);
void wideSceneClip(const WideDraw* wd, int* x0, int* y0, int* x1, int* y1);
/* VRAM written by drawing (screen captures there go stale). */
void wideNoteWrite(VRect r);
/* VRAM written by a drawing command the wide target did not get (its draw
 * area is no frame buffer): the frame buffers' wide pictures take it. */
void wideNoteDraw(VRect r);
extern int wideSlotsLive;
/* libgpu.c transfers, after VRAM has them. */
void wideFill(VRect r, uint32_t rgb);
void wideLoad(VRect r);
void wideMovieFrame(void);
void wideMove(VRect src, VRect dst);
void wideStripPadding(int defer);
/* pcWidePrim's table: the treatment of a packet, and the end of a DrawOTag. */
const WidePacket* widePacket(const void* packet);
typedef struct WideHostImage {
    const uint8_t* rgba;
    uint64_t rev;
    uint16_t w, h;
    uint8_t scale;
} WideHostImage;
const WideHostImage* wideHostImage(unsigned idx);
/* The packet is part of what stands or moves in a field's scene and not of its
 * scenery: a Gear, its cloth, a shadow, a particle (interpolation.c, whose
 * calls name every such packet, smooth motion on or off). Only the span of a
 * scene's picture asks (gp0.c scenePolygon). Only a wide field frame is
 * marked: in any other, all but the sprites count as scenery there. */
void wideFigurePrim(void* prim);
void wideGearPrim(void* prim, unsigned group);
void widePacketsDone(void);

/* ---- libgpu.c -------------------------------------------------------------- */

void gpuLoad(int x, int y, int w, int h, const uint16_t* src);
void gpuMove(int sx, int sy, int dx, int dy, int w, int h);
void gpuFill(int x, int y, int w, int h, uint32_t rgb);
/* Note that drawing happened (for DrawSyncCallback). */
void gpuDrawIssued(void);
void gpuHostWrite(void);
/* What the display shows now (the last PutDispEnv and SetDispMask). */
const GpuDisplay* gpuDisplay(void);
uint32_t gpuPictureVBlank(void); /* the same clock as the presentation dumps */
int gpuCapturing(void);

/* ---- dump.c ------------------------------------------------------------- */

int pngWrite(const char* path, int w, int h, const uint8_t* rgb);
/* The same writer on a file already opened exclusively. The caller closes it. */
int pngWriteFile(FILE* f, const char* path, int w, int h, const uint8_t* rgb);
void dumpInit(void);
void dumpVBlank(const GpuDisplay* d, uint32_t vblank);
/* VRAM into the dump directory as vram_<vblank>.png/.bin. */
void dumpVram(uint32_t vblank);
/* The dump directory (XG_DUMP_FRAMES, else the working directory). */
const char* dumpDir(void);
/* w x h 15-bit pixels as <path>.png, and with bin also raw as <path>.bin. */
void dumpImage15(const char* path, const uint16_t* px, int w, int h, int bin);
/* The display area as 8-bit RGB (w*h*3 bytes) from the CPU copy. */
void displayToRgb(const GpuDisplay* d, uint8_t* out);
/* XG_DUMP_PRESENT: whether this vblank's presented image is wanted, and the
 * image itself (w*h RGBA bytes). */
int dumpPresentWanted(uint32_t vblank);
void dumpPresent(uint32_t vblank, int w, int h, const uint8_t* rgba);
/* The same as <name>.png in XG_DUMP_PRESENT's directory (else XG_DUMP_FRAMES'
 * or the working directory), whether it changed or not. */
void dumpPresentNamed(const char* name, int w, int h, const uint8_t* rgba);

/* ---- logging --------------------------------------------------------------- */

void gpuLog(const char* fmt, ...);
/* Report a missing feature once per distinct key. */
void gpuWarnOnce(const char* key, const char* fmt, ...);

/* ---- save states (system/savestate.h) ------------------------------------ */

/* vk.c: the hi-res copies made again from the 1x VRAM and wide target. */
void gvkHiRefill(void);
/* hires.c: forget detail and stashes. A state load also refills the copy. */
void hiresForgetDetail(void);
void hiresStateLoaded(void);
/* vram.c: VRAM as the last save took it (its thumbnail). */
const uint16_t* vramSaved(void);

#endif /* PORT_GPU_INTERNAL_H */
