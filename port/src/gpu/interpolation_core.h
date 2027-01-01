#ifndef XG_INTERPOLATION_CORE_H
#define XG_INTERPOLATION_CORE_H

/* Owned draw snapshots. Nothing here reads game memory or advances a clock. */
#include "gpu_internal.h"
#include "interpolation_gear.h"

#define INTERP_MAX_VERTICES 65536
#define INTERP_MAX_DRAWS 16384
#define INTERP_MAX_OPS 8192
#define INTERP_FREEZES 16
#define INTERP_SETS (INTERP_FRAMES+2+INTERP_FRAMES*INTERP_FREEZES)
#define INTERP_MAX_PIXELS (2u * 1024u * 1024u) /* owned 32-bit storage words */
#define INTERP_MAX_MIP_WORDS (512u * 1024u)
#define INTERP_PACK_PAGES 64 /* one bit per shared page in InterpFrame */
/* Previous/current presentation endpoints, up to two completed native
 * buffers awaiting display, and the next frame being constructed. */
#define INTERP_FRAMES 5
/* How far a vertex moves between two frames at most (PS1 pixels): a jump past
 * it holds its face. A face no farther than this outside the view may come
 * into it before the next frame (interpFrameEdgeDraw). */
#define INTERP_MOTION 32
#define INTERP_SAMPLE_PALETTE (1u << 18)
/* Ordinary replay textures with bit 16 refer to a retained pack page.
 * Indexed pages keep their RGBA palette in the snapshot's word arena. */
#define INTERP_SAMPLE_RESIDENT (1u << 16)
#define INTERP_SAMPLE_INDEXED (1u << 17)
#define INTERP_SAMPLE_CAPTURE (1u << 19)
#define INTERP_SAMPLE_EVOLVING (1u << 20)
#define INTERP_SAMPLE_UNCACHED (1u << 21) /* owned immutable/ordered source */
/* For ordinary anisotropic textures only, bit 21 marks private mip data. */
#define INTERP_SAMPLE_MIPS (1u << 21)
#define INTERP_MIP_BASE_ONLY (1u << 30)
#define INTERP_MIP_SHARED (1u << 31)
#define INTERP_SAMPLE_NATIVE_CACHE (1u << 22)
#define INTERP_SAMPLE_STEP_SOURCE (1u << 23)
/* Mutually exclusive sample formats: captures use bit 23 for a step image;
 * ordinary owned textures use it for two losslessly packed PS1 words. */
#define INTERP_SAMPLE_NATIVE_WORD (1u << 23)
#define INTERP_SAMPLE_OPAQUE_BLACK (1u << 24) /* native words followed by a coverage bit plane */
#define INTERP_SAMPLE_NATIVE_STEP (1u << 16)
#define INTERP_SPAN_COLOR 2u /* sample[2] for an immutable capture's exact 1x wide colours */
enum { INTERP_OP_CACHE, INTERP_OP_COPY, INTERP_OP_FROZEN };
typedef struct {
    uint32_t vertex, kind, data;
    int sx, sy, dx, dy, w, h;
} InterpOp;

typedef struct {
    uint64_t from, to, tween;
    uint16_t step, ticks;
    uint16_t palSize;
    uint32_t palOffset; /* word offset into InterpFrame.pixels for RGBA palette */
    uint8_t active;
    uint8_t filter;
} InterpPoseMeta;

typedef struct {
    uint64_t object, face, material;
    uint32_t first, count;
    int kind; /* host coverage provenance, never native draw behaviour */
    int collapse; /* authored wide tile: clamp negative width after lerping */
    int placement;
    int outside; /* wholly outside the view (interpFrameEdgeDraw) */
    unsigned gear, bone, gearFirst;
    float anchor[3];
    InterpPoseMeta pose;
} InterpDraw;

typedef struct {
    uint64_t scene, serial;
    int x, y, w, h;
    int viewSet, wide, viewX, viewY, viewW, viewH, originX, originY;
    int aspect, aspectW, aspectH, expanded;
    uint32_t background;
    int capture;
    int frozen;
    int frozenCount, frozenDirty, frozenWrites;
    VRect frozenRects[INTERP_FREEZES];
    VRect frozenRect; /* physical source copied into this snapshot, at local (0,0) */
    InterpOp* ops;
    uint32_t opCount, opCapacity;
    HiVertex* vertices;
    InterpGearRig gears[INTERP_GEAR_RIGS];
    InterpGearVertex* gearVertices;
    uint32_t gearCount, gearVertexCount, gearVertexCapacity;
    InterpDraw* draws;
    uint32_t* pixels;
    uint32_t* mipWords;
    uint32_t mipCount, mipCapacity;
    uint64_t packPages;
    uint32_t* lookup; /* object/face -> draw index + 1 */
    uint32_t* anchors; /* object -> placement draw index + 1 */
    uint32_t vertexCount, drawCount, pixelCount;
    uint32_t vertexCapacity, drawCapacity, pixelCapacity;
    int cleared, valid;
    const char* rejection; /* first capture failure; host diagnostics only */
    /* A registered scene (scene.c) ended after `sceneEnd` vertices and was
     * lit and blurred by `fx`: a picture between does the same at that
     * point. */
    int sceneBlur, sceneLight, sceneFilm; /* sceneFilm: the matte and the grain (xg-rgcf.5.41) */
    int preMod; /* any recorded draw carries DRAW_MOD_MASK bits */
    uint32_t sceneEnd;
    SceneParams fx;
} InterpFrame;

/* Actual 8-bit UV/window texel bounds, in the owned capture image. */
int interpCaptureRect(const HiVertex* v, VRect* rect);
/* A footprint's texels (uvMin..uvMax inclusive, each u | v << 16 with signed
 * 16-bit halves) clamped to the sample rectangle su,sv,sw,sh. patch gets
 * {left, top, right, bottom}, right and bottom exclusive (not a VRect, whose
 * bounds are inclusive). Returns 0, patch untouched, when nothing is left. Pure. */
int interpFootprintPatch(uint32_t uvMin, uint32_t uvMax, int su, int sv, int sw, int sh, int patch[4]);
/* INTERP_OP_COPY's data flags: 1 when the w x h source at sx,sy lies wholly
 * inside the frame's view (viewX,viewY viewW x viewH; a rectangle flush with
 * the right or bottom edge is inside), 2 when the destination at dx,dy does. Pure. */
unsigned interpCopyFlags(const InterpFrame* f, int sx, int sy, int dx, int dy, int w, int h);
/* The VRAM rectangle a transition's pieces sample (inclusive, as every VRect). */
#define INTERP_TRANSITION_SOURCE ((VRect){704, 256, 1023, 511})
/* Whether r shares a pixel with INTERP_TRANSITION_SOURCE. Pure. */
int interpTransitionSourceTouched(VRect r);
/* The first texel of tex's texture page (HiVertex.tex: tpage | clut << 16).
 * wide adds wideTex's offset (WIDE_TEX: signed 16-bit x, signed 15-bit y in
 * bits 16-30; bit 31 is not part of it). Pure. */
void interpTpageOrigin(uint32_t tex, uint32_t wideTex, int wide, int* x, int* y);
int interpCaptureSteps(const HiVertex* v,const int32_t* rows,VRect box,uint32_t* map,int n,int* overlap);
void interpFrameClear(InterpFrame* f);
void interpFrameFree(InterpFrame* f);
void interpFrameReject(InterpFrame* f, const char* reason);
void interpFramePlacement(InterpFrame* f, float x, float y, float z);
int interpFrameOp(InterpFrame* f, InterpOp op);
int interpFrameWords(InterpFrame* f, const uint32_t* words, uint32_t count, uint32_t* offset);
int interpFrameDraw(InterpFrame* f, const HiVertex* v, int count, uint64_t object, uint64_t face, uint64_t material);
/* The same for a face wholly outside the view (object not 0). The frame does
 * not show it, the picture between may: ground that comes in at an edge as
 * the camera moves is missing there otherwise, a black strip for one picture,
 * and a face that has just left holds still beside neighbours that move. It
 * never costs the frame anything: left out (0) where a store is three
 * quarters full or its identity taken, and a face inside the view takes the
 * identity over. Whether two frames belong together is judged without it. */
int interpFrameEdgeDraw(InterpFrame* f, const HiVertex* v, int count, uint64_t object, uint64_t face, uint64_t material);
/* Whether the frame's stores have room for such a face: a quarter of each is
 * kept for the view's own. */
int interpFrameEdgeRoom(const InterpFrame* f);
void interpFrameGearDraw(InterpFrame* f, unsigned gear, unsigned bone, const InterpGearVertex* vertices);
int interpFramePixels(InterpFrame* f, const uint8_t* rgba, size_t count, uint32_t* offset);
/* Lossless owned palette + packed indices when it saves storage, otherwise
 * RGBA words. No palette or indices are borrowed from native resources. */
int interpFrameSample(InterpFrame* f, const uint8_t* rgba, size_t count, uint32_t* offset, uint32_t* format);
int interpFrameMipSample(InterpFrame* f, const uint8_t* rgba, size_t count, uint32_t* offset, uint32_t* format);
int interpFrameMipWords(InterpFrame* f, const uint32_t* words, uint32_t count, uint32_t* offset);
int interpSampleEqual(const InterpFrame* f, uint32_t offset, uint32_t format, const uint8_t* rgba, size_t count);
/* A PS1 15-bit colour as an RGBA word, red in the low byte: 0 is transparent
 * black, bit 15 gives alpha 128 and any other colour alpha 255; each 5-bit
 * channel widens as (c<<3)|(c>>2). Pure. */
uint32_t interpColor15(uint16_t color);
/* Unknown/discrete draws have object zero. Scene/projection discontinuities
 * reject the pair; changing faces retain their earlier authored image while
 * compatible faces move. Sprite poses follow a separate actor anchor.
 * Ordering-table order is held from the earlier endpoint. */
int interpFramesCompatible(const InterpFrame* before, const InterpFrame* after);
/* NULL means compatible. Stable reason tokens are also used by coverage tools. */
const char* interpFramesMismatch(const InterpFrame* before, const InterpFrame* after);
/* Local incompatibilities hold just this authored face/pose. */
const char* interpDrawMismatch(const InterpFrame* before, const InterpFrame* after, uint32_t draw);
const InterpDraw* interpDrawPartner(const InterpFrame* after, const InterpDraw* draw);
int interpFramesMove(const InterpFrame* before, const InterpFrame* after);
uint32_t interpFramesMotionKinds(const InterpFrame* before, const InterpFrame* after);
/* The before frame's draw order and discrete attributes, with identified
 * projected positions between the two endpoints. Returns vertex count. */
int interpFrameVertices(const InterpFrame* before, const InterpFrame* after, double alpha, HiVertex* out, size_t cap);

/* Native vblank timestamps, with a one-native-frame presentation delay. */
typedef struct {
    uint64_t serial;
    double activated, interval;
    int previous, current;
} InterpTimeline;
void interpTimelineReset(InterpTimeline* t);
void interpTimelineActivate(InterpTimeline* t, uint64_t serial, int frame, double vblank);
double interpTimelineAlpha(const InterpTimeline* t, double vblank);
/* The slot to build the next snapshot in: the first one from next (0 to
 * INTERP_FRAMES-1), wrapping, that the presentation no longer needs. t's
 * previous and current slots are kept, and so is a pending snapshot: one with
 * a serial newer than t's that no newer snapshot of the same x,y,w,h has
 * replaced. Returns -1 when every slot is kept. Pure. */
int interpFrameBuildSlot(const InterpFrame frames[INTERP_FRAMES], int next, const InterpTimeline* t);

/* Pure host deadline calculation, independent of virtual PS1 events. */
typedef struct { uint64_t anchor, tick; int hz; } InterpPacer;
void interpPacerReset(InterpPacer* p, uint64_t now, int hz);
uint64_t interpPacerDeadline(const InterpPacer* p);
/* Skip missed deadlines instead of creating a burst. */
void interpPacerAdvance(InterpPacer* p, uint64_t now);
/* Preserve the requested output target; bound preparation under native/WSI
 * contention. The adaptive latch belongs to host scheduling, not game state. */
int interpPrepareRate(int requested, int current, double delivered, int* adaptive);

#endif
