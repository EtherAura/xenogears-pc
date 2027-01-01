#ifndef PORT_GPU_TEST_HOSTILEGPU_H
#define PORT_GPU_TEST_HOSTILEGPU_H

/*
 * What the tests of the GPU's saved numbers share (gp0, wide, vram and gpu: the *hostiletest.c files here, over
 * system/test/statehostile.h): the renderer, stood in for, and a frame of a game. The rest of the GPU is the real
 * thing (the command stream, the transfers, the wide picture, the present pass's layout), so a number that a state
 * brought back goes wherever it goes in the game. The renderer (vk.c, vk_present.c) looks at next to nothing of what
 * it is given, so its stand-in does: a rectangle lies in VRAM or in the wide target, there is memory behind every
 * pixel handed over or asked for, and what the present pass and the dumps work out of the picture on show can be
 * worked out.
 *
 * Included after the file under test, the state harness and test/check.h.
 */

#include <math.h>

#include "common.h"
#include "psyq.h"
#include "gpu/gpu_internal.h"
#include "gpu/interpolation.h"
#include "gpu/interpolation_gear.h"
#include "gpu/portrait_pack.h"
#include "gpu/shaderchain.h"
#include "gpu/texture.h"
#include "gpu/tvcolor.h"
#include "gte_pc.h"
#include "pc_game.h"
#include "pc_geometry.h"
#include "pc_pad.h"
#include "pc_scene.h"
#include "pc_wide.h"
#include "system/cputime.h"
#include "system/hw.h"
#include "system/ps1time.h"
#include "system/settings.h"
#include "system/uihooks.h"

/* ---- the renderer ------------------------------------------------------------------------------------------------ */

static int gpuScale;    /* the enhanced copy's N (0: none) */
static int gpuOrdered;  /* the device keeps the draws of a batch in order */
static int gpuKeeps;    /* it has room for a picture kept aside */
static int gpuGeometry; /* subpixel geometry */
static int gpuColumns = 432;
static volatile int64_t gpuSeen; /* what is read only to see that it can be */

/* A number that no state may leave to the renderer: the run is over after a few. */
static void gpuEnough(void) {
    if (failures > 20) {
        fprintf(stderr, "too many failures\n");
        exit(1);
    }
}

/* w x h pixels at (x, y) of VRAM (wide 0) or of the wide target (1). */
static int gpuInside(int wide, int64_t x, int64_t y, int64_t w, int64_t h) {
    int in = x >= 0 && y >= 0 && w >= 1 && h >= 1 && x + w <= (wide ? WIDE_W : VRAM_W) && y + h <= (wide ? WIDE_H : VRAM_H);
    EXPECTF(in, "%lldx%lld at (%lld,%lld) of %s", (long long)w, (long long)h, (long long)x, (long long)y,
            wide ? "the wide target" : "VRAM");
    gpuEnough();
    return in;
}

static int gpuInsideRect(int wide, VRect r) {
    return gpuInside(wide, r.x0, r.y0, (int64_t)r.x1 - r.x0 + 1, (int64_t)r.y1 - r.y0 + 1);
}

/* Those pixels in the caller's memory, in rows of `pitch`: looked at, or filled in. */
static void gpuTake(const uint16_t* from, VRect r, int pitch) {
    gpuSeen = from[0];
    gpuSeen = from[(ptrdiff_t)(r.y1 - r.y0) * pitch + r.x1 - r.x0];
}

static void gpuGive(uint16_t* to, VRect r, int pitch, int fill) {
    for (int y = 0; y <= r.y1 - r.y0; y++) {
        uint16_t* row = to + (ptrdiff_t)y * pitch;
        int w = r.x1 - r.x0 + 1;
        if (fill) memset(row, 0x42, (size_t)w * 2);
        else row[0] = row[0], row[w - 1] = row[w - 1]; /* (the device has what the CPU's copy has) */
    }
}

int gvkInit(void* window) { return window == NULL; }
void gvkShutdown(void) {}
int gvkHiScale(void) { return gpuScale; }
int gvkHiSharedEnabled(void) { return gpuScale != 0; }
int gvkOrderedWrites(void) { return gpuOrdered; }
void gvkBarrier(void) {}
int gvkNativeBarrier(void) { return gpuOrdered; }
void gvkSubmit(void) {}
int gvkWideUsedWidth(void) { return gpuColumns; }

void gvkUpload(VRect r, const uint16_t* src, int pitch) {
    if (gpuInsideRect(0, r)) gpuTake(src, r, pitch);
}
void gvkUploadShadow(VRect r, int replicate) { (void)replicate, gpuInsideRect(0, r); }
void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    if (gpuInsideRect(0, r)) gpuGive(dst, r, pitch, 0);
}
void gvkCopyToScratch(VRect src, int sx, int sy) {
    gpuInsideRect(0, src);
    gpuInside(0, sx, sy, src.x1 - src.x0 + 1, src.y1 - src.y0 + 1); /* (the scratch image is VRAM's size) */
}
void gvkCopyFromScratch(int sx, int sy, VRect dst) { gvkCopyToScratch(dst, sx, sy); }
int gvkKeepFrame(VRect r) { return gpuInsideRect(0, r) && gpuKeeps; }
void gvkKeepFramePutBack(void) {}

void gvkUploadWide(VRect r, const uint16_t* src, int pitch) {
    if (gpuInsideRect(1, r)) gpuTake(src, r, pitch);
}
void gvkUploadWideMasked(VRect r, const uint16_t* src, int pitch) { gvkUploadWide(r, src, pitch); }
void gvkRestoreWide(VRect r, const uint16_t* src, int pitch) { gvkUploadWide(r, src, pitch); }
void gvkRestoreWideState(int columns, int rows) {
    EXPECTF(columns >= 0 && columns <= WIDE_W && rows >= 0 && rows <= WIDE_H, "%d columns, %d rows", columns, rows);
}
void gvkReadWide(uint16_t* dst, int x, int y, int w, int h) {
    if (gpuInside(1, x, y, w, h)) gpuGive(dst, (VRect){x, y, x + w - 1, y + h - 1}, w, 1);
}
int gvkKeepWide(int x, int y, int w, int h) { return gpuInside(1, x, y, w, h) && gpuKeeps; }
void gvkKeepWidePutBack(void) {}
void gvkPrepareWideCapture(int columns, int rows, int w, int h) {
    gpuInside(1, 0, 0, columns, rows);
    if (w) gpuInside(1, 0, 0, w, h);
}
int gvkWidePictureBegin(int w, int h) { return gpuInside(1, 0, WIDE_VIEW_Y, w, h) && gpuKeeps; }
void gvkWidePictureEnd(int x, int y, int w, int h, int margin) {
    gpuInside(0, x, y, w, h);
    gpuInside(1, margin, WIDE_VIEW_Y, w, h);
}
void gvkWidePictureReset(void) {}
void gvkWideTouch(int x1) { gpuInside(1, x1, 0, 1, 1); }
void gvkCopy(int from, int sx, int sy, int to, int dx, int dy, int w, int h) {
    gpuInside(from, sx, sy, w, h);
    gpuInside(to, dx, dy, w, h);
}
int gvkRescueRead(int wide, uint16_t* dst, int x, int y, int w, int h) {
    if (gpuInside(wide, x, y, w, h)) gpuGive(dst, (VRect){x, y, x + w - 1, y + h - 1}, w, 1);
    return 1;
}

/* A draw: its corners are numbers, and the drawing area that goes with them lies in the surface. */
static void gpuCorners(float x, float y, uint32_t lo, uint32_t hi, int wide) {
    EXPECTF(isfinite(x) && isfinite(y) && fabsf(x) < 65536 && fabsf(y) < 65536, "a corner at (%g,%g)", x, y);
    EXPECTF((hi & 0xFFFF) < (wide ? WIDE_W : VRAM_W) && (hi >> 16) < (wide ? WIDE_H : VRAM_H) && (lo & 0xFFFF) < WIDE_W &&
            (lo >> 16) < WIDE_H, "a drawing area %08x-%08x", lo, hi);
    gpuEnough();
}
static void gpuTriangles(const GpuVertex* v, int n, int wide) {
    EXPECT(n > 0 && n % 3 == 0);
    gpuCorners(v[0].x, v[0].y, v[0].clipMin, v[0].clipMax, wide);
    gpuCorners(v[n - 1].x, v[n - 1].y, v[n - 1].clipMin, v[n - 1].clipMax, wide);
}
static void gpuSpans(GpuVertex* v, int n, const int32_t* spans, int ints, int wide) {
    gpuTriangles(v, n, wide);
    EXPECT(ints > 0 && ints % 4 == 0);
    gpuSeen = spans[0];
    gpuSeen = spans[ints - 1];
    for (int i = 0; i < n; i++) v[i].span = 0;
}
static void gpuEnhanced(const HiVertex* v, int n, int wide) {
    EXPECT(n > 0 && n % 3 == 0);
    gpuCorners(v[0].x, v[0].y, v[0].clipMin, v[0].clipMax, wide);
    gpuCorners(v[n - 1].x, v[n - 1].y, v[n - 1].clipMin, v[n - 1].clipMax, wide);
}
void gvkDraw(const GpuVertex* v, int n) { gpuTriangles(v, n, 0); }
void gvkDrawWide(const GpuVertex* v, int n) { gpuTriangles(v, n, 1); }
void gvkDrawSpans(GpuVertex* v, int n, const int32_t* spans, int ints) { gpuSpans(v, n, spans, ints, 0); }
void gvkDrawSpansWide(GpuVertex* v, int n, const int32_t* spans, int ints) { gpuSpans(v, n, spans, ints, 1); }
void gvkHiMovieZoom(VRect src, VRect dst, double zoom, double centreY, int displayHeight) {
    (void)src; (void)dst; (void)zoom; (void)centreY; (void)displayHeight;
    failures++; /* A restored state never owns a movie replacement. */
}

void gvkHiPacketBegin(void) {}
void gvkHiPacketEnd(void) {}
void gvkHiFrameClearing(VRect r) { (void)r; }
void gvkHiFrameCleared(VRect r, int dx, int dy) { (void)r; (void)dx; (void)dy; }
void gvkHiEffectReset(void) {}
int gvkHiFeedbackSource(VRect r) { return gpuInsideRect(1, r); }
void gvkHiDrawFace(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter, const TexturePackMip* mip) {
    (void)sample, (void)filter, (void)mip;
    gpuEnhanced(v, n, wide);
}
void gvkHiFacesBegin(void) {}
void gvkHiFace(const HiVertex v[3], unsigned edges, int depth, int wide, const TextureSample* sample, int filter, const TexturePackMip* mip) {
    HiVertex sealed[21];
    gvkHiDrawFace(edges ? sealed : v, edges ? gp0SealTriangle(v, sealed, edges, depth) : 3, wide, sample, filter, mip);
}
void gvkHiDrawCaptured(const HiVertex* v, int n, int wide) { gpuEnhanced(v, n, wide); }
void gvkHiDrawTexture(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter) {
    (void)sample, (void)filter;
    gpuEnhanced(v, n, wide);
}
void gvkHiResolveCpu(VRect r, const uint16_t* data, int pitch) { gvkUpload(r, data, pitch); }

/* ---- the picture on show ----------------------------------------------------------------------------------------- */

/* A text of the port's own, printed: whole, and in memory that is there. */
static void gpuText(const char* text) {
    if (text != NULL) EXPECT(strlen(text) < 200);
}

/* The picture into a window, as the present pass has it: the layout (present.c), the enhanced copy's size for it
 * (hires.c, wanted), where each of the window's pixels comes from (vk_present.c). */
void gvkPresent(const GpuDisplay* d, uint32_t vblank) {
    static const int window[][2] = {{1280, 720}, {640, 480}, {3440, 1440}, {600, 1000}};
    const WideView* v = wideCurrentView();
    (void)vblank;
    for (size_t i = 0; i < sizeof window / sizeof window[0]; i++) {
        PresentConstants pc;
        uint32_t note[256];
        presentConstants(d, window[i][0], window[i][1], &pc, note, 256);
        EXPECTF(pc.dest[2] >= 0 && pc.dest[3] >= 0 && pc.dest[2] <= (1 << 20) && pc.dest[3] <= (1 << 20),
                "a picture of %dx%d", pc.dest[2], pc.dest[3]);
        EXPECTF((int64_t)(2 * pc.dest[2] + 1) * pc.disp[2] <= INT32_MAX &&
                    (int64_t)(2 * pc.dest[3] + 1) * pc.disp[3] <= INT32_MAX,
                "a filter product of %dx%d by %dx%d", pc.dest[2], pc.dest[3], pc.disp[2], pc.disp[3]);
        if (d->enabled && d->w > 0 && d->h > 0) {
            gpuSeen = pc.dest[3] / (v->wide && (v->top || v->bottom) ? v->h : d->h);
        }
        if (pc.src) gpuInside(1, pc.disp[0], pc.disp[1], pc.disp[2], pc.disp[3]);
        else EXPECT(pc.disp[0] >= 0 && pc.disp[0] < VRAM_W && pc.disp[1] >= 0 && pc.disp[1] < VRAM_H);
        for (int k = 0; k < 2; k++) {
            int from = pc.dest[k] > pc.clip[k] ? pc.dest[k] : pc.clip[k];
            int to = pc.dest[k] + pc.dest[k + 2] < pc.clip[k] + pc.clip[k + 2] ? pc.dest[k] + pc.dest[k + 2]
                                                                              : pc.clip[k] + pc.clip[k + 2];
            if (from >= to) continue;
            int64_t at = pc.disp[k] + (2LL * (to - 1 - pc.dest[k]) + 1) * pc.disp[k + 2] / (2LL * pc.dest[k + 2]);
            EXPECTF(at >= pc.disp[k] && at < pc.disp[k] + pc.disp[k + 2], "the last pixel shown is %lld", (long long)at);
        }
    }
    gpuEnough();
}
void gvkPresentMenu(const GpuDisplay* d, uint32_t vblank, const char* shot) { (void)shot, gvkPresent(d, vblank); }
int gvkCaptureMenu15(const GpuDisplay* d, uint16_t* pixels, int w, int h) {
    PresentConstants pc;
    presentConstants(d, w, h, &pc, NULL, 0);
    return pixels != NULL;
}
int gvkCaptureGame15(const GpuDisplay* d, uint16_t* pixels, int w, int h) {
    (void)d, (void)w, (void)h;
    return pixels != NULL;
}
uint8_t* gvkPictureTake(const GpuDisplay* d, uint32_t vblank, int times, int* w, int* h) {
    PresentConstants pc;
    (void)vblank;
    presentConstants(d, 320 * times, 240 * times, &pc, NULL, 0);
    *w = *h = 0;
    return NULL;
}
void gvkPresentStats(GvkPresentStats* out) {
    memset(out, 0, sizeof *out);
    out->acquireName = out->presentName = out->mode = "none";
}

/* The dumps' look at it (dump.c, dumpWide): its pixels, its reasons, and the line of its shifted places. */
void dumpVBlank(const GpuDisplay* d, uint32_t vblank) {
    const WideView* v = wideCurrentView();
    (void)d, (void)vblank;
    if (!v->has) gpuText(v->none);
    if (!v->has || v->w <= 0 || v->h <= 0 || v->w > WIDE_FRAME_W || v->h > VRAM_H) return;
    static uint16_t pixels[VRAM_H * WIDE_W];
    gvkReadWide(pixels, v->x, v->y, v->w, v->h);
    gpuText(v->why);
    int n = 7;
    for (int i = 0; v->shifted && i < v->nMask; i++) {
        VRect m = v->mask[i];
        n += snprintf(NULL, 0, "%s%d,%d,%d,%d", i ? ";" : "", m.x0, m.y0, m.x1, m.y1);
    }
    EXPECTF(n < WIDE_MASKS * 24 + 16, "%d letters of shifted places", n);
}
void dumpInit(void) {}
void dumpVram(uint32_t vblank) { (void)vblank; }
const char* dumpDir(void) { return "."; }
void dumpImage15(const char* path, const uint16_t* px, int w, int h, int bin) { (void)path, (void)px, (void)w, (void)h, (void)bin; }

/* ---- the rest of the port, off or absent ------------------------------------------------------------------------- */

int presentLogging(void) { return 0; }
void shaderChainBypass(int on) { (void)on; }
int diagnosticsOverlayText(char* out, int size) { return snprintf(out, (size_t)size, "a line\nand another\n") > 0; }
const char* l10nText(const char* english) { return english; }
void tvColorMatrices(const TvColorParams* p, float out[TV_COLOR_WORDS]) { (void)p, memset(out, 0, TV_COLOR_WORDS * sizeof out[0]); }
const char* settingsGet(const char* key) { return key ? NULL : key; }
int settingsBool(const char* key, int def) { return key ? def : 0; }
int settingsInt(const char* key, int def) { return key ? def : 0; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
int settingsSave(void) { return 1; }
unsigned settingsRevision(void) { return 1; }
const char* settingsOverride(const char* key) { return key ? NULL : key; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
const GpuFailure* gpuFailure(void) { return NULL; }
int gpuHdrActive(void) { return 0; }
void gpuHdrDisplayChanged(void) {}
void gpuHostWrite(void) {}

int cpuTimingOn;
void cpuTimeBegin(int kind) { (void)kind; }
void cpuTimeEnd(int kind) { (void)kind; }
void cpuTimingVBlank(uint32_t vblank) { (void)vblank; }
void hwSetDisplayTiming(int interlaced, int clocks) { (void)interlaced, (void)clocks; }
void pcSceneLoaded(void) {}
void pcTextImageUploaded(const void* data, s32 bytes) { (void)data, (void)bytes; }
int pcPadUndoDiscButtons(void) { return 0; }
int gteLitLookup(const void* addr) { return addr == NULL; }
void gteLitNewScene(void) {}
int gtePrecisionLookup(const void* addr, u32 word, GtePrecise* out) { return (void)word, (void)out, addr == NULL; }
void gtePrecisionNewFrame(void) {}

int sceneWalkOn;
const void* sceneWalkEnvTag;
void sceneWalkBegin(void) {}
int sceneWalkFast(const void** envTag, const void** uiTag, const void* table[2], size_t bytes[2]) {
    (void)envTag; (void)uiTag; (void)table; (void)bytes; return 0;
}
void sceneWalkTag(const void* tag) { (void)tag; }
void sceneWalkEnd(void) {}
int sceneMetalSheen(void) { return 0; }
int sceneWaterGlints(void) { return 0; }
int sceneReflectionField(void) { return -1; }
float sceneFieldContact(void) { return 0; }
const float* sceneUp(void) { return NULL; }
int sceneLampHalos(void) { return 0; }
int sceneLampShadows(void) { return 0; }
int sceneIsBattle(void) { return 0; }
void sceneBattleSpark(const SceneVertex v[4], int blend, int r, int g, int b) {
    (void)v, (void)blend, (void)r, (void)g, (void)b;
}

int hiresScaleNow(void) { return gpuScale ? gpuScale : 1; }
int hiresSceneScale(void) { return 0; }
int hiresSceneScaleNow(void) { return hiresScaleNow(); }
int hiresSceneMsaaNow(void) { return 0; }
int hiresSceneEdgesNow(void) { return 0; }
int hiresAnisotropyNow(void) { return 0; }
int hiresCoarseLarge(void) { return 0; }
int hiresSlivers(void) { return gpuGeometry; }
int hiresPrecision(void) { return gpuGeometry; }
int hiresPerspective(void) { return gpuGeometry; }
int hiresSeamGuard(void) { return gpuGeometry; }
void hiresMarkDetail(VRect r) { gpuInsideRect(0, r); }
int hiresHasDetail(VRect r) { return gpuInsideRect(0, r) && gpuScale; }
void hiresDetailKeep(VRect r) { gpuInsideRect(0, r); }
void hiresDetailPutBack(void) {}
int hiresLoadPlan(VRect r, const uint16_t* src, int pitch, int setMask, int checkMask) {
    (void)setMask, (void)checkMask;
    if (gpuInsideRect(0, r)) gpuTake(src, r, pitch);
    return HI_LOAD_REPLICATE;
}
int hiresPutBackPlan(VRect r) { return gpuInsideRect(0, r) ? HI_LOAD_KEEP : HI_LOAD_REPLICATE; }
void hiresLoadApply(VRect r, int plan) { (void)plan, gpuInsideRect(0, r); }
void hiresStore(VRect r) { gpuInsideRect(0, r); }
void hiresMove(int sx, int sy, int dx, int dy, int w, int h, int setMask, int checkMask) {
    (void)setMask, (void)checkMask;
    EXPECT(sx >= 0 && sy >= 0 && dx >= 0 && dy >= 0 && w >= 1 && w <= VRAM_W && h >= 1 && h <= VRAM_H);
}
void hiresStateLoaded(void) {}

int interpolationCapturing(void) { return 0; }
int interpolationCaptureSample(void) { return 0; }
int interpolationRecording(int wide) { return wide < 0; }
int interpolationGeometryPacket(void) { return 0; }
int interpolationWavePacket(void) { return 0; }
int interpolationWaveFrame(void) { return 0; }
int interpolationTransitionPacket(void) { return 0; }
int interpolationGearPacket(void) { return 0; }
void interpolationPacket(const void* packet) { (void)packet; }
void interpolationPacketsDone(void) {}
void interpolationReset(void) {}
void interpolationShutdown(void) {}
void interpolationCacheClear(void) {}
void interpolationReject(const char* reason) { gpuText(reason); }
void interpolationClear(VRect r, uint32_t rgb) { (void)r, (void)rgb; }
void interpolationTransfer(VRect r) { gpuInsideRect(0, r); }
void interpolationSourceChanging(VRect r) { gpuInsideRect(0, r); }
void interpolationCopy(int wide, int sx, int sy, int dx, int dy, int w, int h) {
    (void)wide, (void)sx, (void)sy, (void)dx, (void)dy, (void)w, (void)h;
}
void interpolationDraw(const HiVertex* v, int n, int kind, int wide, int dx, int dy, unsigned piece) {
    (void)v, (void)n, (void)kind, (void)wide, (void)dx, (void)dy, (void)piece;
}
void interpolationDrawPolygons(const HiVertex* v, int n, int kind, int wide, int dx, int dy, unsigned piece,
                               const InterpTextureFootprint* footprints, InterpGearVertex* gear) {
    (void)v, (void)n, (void)kind, (void)wide, (void)dx, (void)dy, (void)piece, (void)footprints, (void)gear;
}
void interpolationPoseDraw(const HiVertex* v, int n, int wide, int dx, int dy, const DecodedTexture* palette,
                           const TextureSample* sample, const InterpPoseStep* step) {
    (void)v, (void)n, (void)wide, (void)dx, (void)dy, (void)palette, (void)sample, (void)step;
}
void interpolationSampleDraw(const HiVertex* v, int n, int kind, int wide, int dx, int dy,
                             const DecodedTexture* palette, const TextureSample* sample) {
    (void)v, (void)n, (void)kind, (void)wide, (void)dx, (void)dy, (void)palette, (void)sample;
}
int interpCaptureRect(const HiVertex* v, VRect* rect) { return (void)rect, v == NULL; }
int interpCaptureSteps(const HiVertex* v, const int32_t* rows, VRect box, uint32_t* map, int n, int* overlap) {
    (void)rows, (void)box, (void)map, (void)n, (void)overlap;
    return v == NULL;
}

/* An upload's words, each counted for the pixel it goes to (texture_beetle.c). */
void beetleTrackLoad(int x, int y, int w, int h, const uint16_t* src) {
    if (w < 1 || h < 1 || w > VRAM_W || h > VRAM_H) return;
    gpuSeen = (y + h - 1) & (VRAM_H - 1);
    gpuSeen = (x + w - 1) & (VRAM_W - 1);
    gpuTake(src, (VRect){0, 0, w - 1, h - 1}, w);
}
void beetleTrackStore(int x, int y, int w, int h, const uint16_t* data) {
    (void)x, (void)y, (void)w, (void)h, (void)data;
}
void beetleTrackMove(int sx, int sy, int dx, int dy, int w, int h) {
    (void)sx, (void)sy, (void)dx, (void)dy, (void)w, (void)h;
}
void beetleTrackFill(int x, int y, int w, int h) { (void)x, (void)y, (void)w, (void)h; }
void beetleTrackHold(int on) { (void)on; }
void beetleTrackStateLoaded(void) {}
int portraitPackClassEnabled(int kind) { return kind < 0; }
int portraitPackClassSample(const DecodedTexture* t, TextureRequest r, int kind, TextureSample* out) {
    return (void)r, (void)kind, (void)out, t == NULL;
}
void portraitPackShutdown(void) {}
void textureCacheReset(void) {}
const DecodedTexture* textureCacheGet(TextureRequest r) { return (void)r, NULL; }
TextureRequest textureRequestSnap(TextureRequest r) { return r; }
TextureRequest textureRequestSnapStable(TextureRequest r) { return r; }
uint64_t textureTexelKey(TextureRequest r) { return r.tpage; }
static uint64_t gpuTweenKey;
static const SpritePose* gpuTween;
const SpritePose* texturePoseGet(uint64_t key) { return key == gpuTweenKey ? gpuTween : NULL; }
const SpritePose* texturePoseFromCells(PoseGroup* group) { (void)group; return NULL; }
static const SpritePose* gpuTurn;
const SpritePose* texturePoseTurn(uint64_t from, uint64_t to, unsigned phase) {
    return gpuTurn && from == 1 && to == 2 && phase < 3 ? gpuTurn + phase : NULL;
}
static const SpritePose* gpuSteps;
const SpritePose* texturePoseStep(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                  float* startWeight) {
    if (!gpuSteps || from != 1 || to != 2 || tween != gpuTweenKey || !step || step >= ticks || ticks > POSE_MOTION_TICKS)
        return NULL;
    *startWeight = 1.0f - (float)step / ticks;
    return &gpuSteps[step - 1];
}
const SpritePose* texturePoseStepAsync(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                       float* startWeight) {
    return texturePoseStep(from, to, tween, step, ticks, startWeight);
}
int textureFilter(int kind) { return (void)kind, 0; }
int textureTurnPortraitFilter(void) { return 0; }
int textureInterfaceFilter(void) { return 0; }
int textureHudScale(int kind) { return (void)kind, 0; }
int textureUsePack(int kind) { return (void)kind, 0; }
int textureUseGlyphs(int kind) { return (void)kind, 0; }
int textureUseSpriteCel(int kind) { return (void)kind, 0; }
int textureCelScale(int kind) { return (void)kind, 0; }
int texturePrePixelate(int kind) { return (void)kind, 0; }
int texturePreBlur(int kind) { return (void)kind, 0; }
int texturePrePs1Color(int kind) { return (void)kind, 0; }
int texturePreEdgeSnap3d(void) { return 0; }
uint32_t texturePreModeBits(int kind) { return (void)kind, 0; }
int texturePreAnyActive(void) { return 0; }
int texturePreEverActive(void) { return 0; }
int texturePre3dRasterScale(void) { return 0; }
int textureReplacementsShown(void) { return 0; }
int textureSampleGet(const DecodedTexture* t, TextureRequest r, int filter, TextureSample* out) {
    return (void)r, (void)filter, (void)out, t == NULL;
}
int textureMipmapSample(const DecodedTexture* t, TextureRequest r, TextureSample* out) { return (void)r, (void)out, t == NULL; }
int textureUpscaleSample(const DecodedTexture* t, TextureRequest r, int scale, TextureSample* out) {
    return (void)r, (void)scale, (void)out, t == NULL;
}
int textureCelCanvas(TextureRequest r, int scale) { return (void)r, (void)scale, 0; }
int textureCelSample(const DecodedTexture* t, TextureRequest r, int scale, TextureSample* out) {
    return (void)r, (void)scale, (void)out, t == NULL;
}
void textureCelShutdown(void) {}
int textureSpriteCelEnabled(void) { return 0; }
int textureSpriteCelCorners(TextureRequest r, TextureRequest corners, int mirrored, TextureRequest* cell) {
    return (void)r, (void)corners, (void)mirrored, cell == NULL;
}
int textureSpriteCelSample(const DecodedTexture* t, TextureRequest r, int filter, TextureSample* out) {
    return (void)r, (void)filter, (void)out, t == NULL;
}
int textureGlyphSmooth(void) { return 0; }
int textureGlyphCanvas(TextureRequest r) { return (void)r, 0; }
int textureGlyphCompose(const DecodedTexture* t, TextureSample* out) { return (void)out, t == NULL; }
void textureGlyphDiscover(TextureRequest r) { (void)r; }
void textureGlyphReset(void) {}
void textureGlyphUpload(int x, int y, int w, int h, const uint16_t* data) { (void)x, (void)y, (void)w, (void)h, (void)data; }
int texturePromptRemap(TextureRequest from, TextureRequest* to) { return (void)from, to == NULL; }
int texturePackActive(void) { return 0; }
int texturePackBeetleEnabled(void) { return 0; }
void texturePackBeetleInit(void) {}
void texturePackSetVariant(int variant) { (void)variant; }
void texturePackShutdown(void) {}
int texturePackSample(const DecodedTexture* t, TextureRequest r, int filter, TextureSample* out) {
    return (void)r, (void)filter, (void)out, t == NULL;
}
int texturePackMipRequest(const TextureSample* sample, TextureRequest r, const DecodedTexture* original, TexturePackMip* out) {
    return (void)r, (void)original, (void)out, sample == NULL;
}
int textureDumpEnabled(void) { return 0; }
void textureDumpInit(void) {}
void textureDumpMode(int mode) { (void)mode; }
void textureDumpObserve(uint32_t tex, uint32_t window, uint32_t lo, uint32_t hi, int stable) {
    (void)tex, (void)window, (void)lo, (void)hi, (void)stable;
}
void textureDumpVBlank(uint32_t vblank) { (void)vblank; }
void textureDumpShutdown(void) {}

/* ---- a game's frame ------------------------------------------------------------------------------------------------ */

/* The game's memory: the pixels it loads, its packets. The packets are linked in the order they are added. */
static uint16_t gpuPixels[512 * 256];
static _Alignas(16) uint8_t gpuPackets[1 << 14];
static size_t gpuPacketsUsed;
static OTag* gpuLast;

static inline uint32_t gpuXy(int x, int y) { return (uint32_t)(uint16_t)x | (uint32_t)(uint16_t)y << 16; }

static void gpuOrderingTable(void) {
    gpuPacketsUsed = 16;
    gpuLast = (OTag*)gpuPackets;
    *gpuLast = OT_LINK_MASK; /* no words, the end */
}

static void* gpuAdd(const uint32_t* words, int n) {
    OTag* p = (OTag*)(gpuPackets + gpuPacketsUsed);
    gpuPacketsUsed += (sizeof(OTag) + (size_t)n * 4 + 15) & ~(size_t)15;
    if (gpuPacketsUsed > sizeof gpuPackets) hostileStop("no room for another packet", "");
    *p = OT_LEN(n) | OT_LINK_MASK;
    memcpy(p + 1, words, (size_t)n * 4);
    *gpuLast = (*gpuLast & ~OT_LINK_MASK) | OT_LINK(p);
    return gpuLast = p;
}
#define GPU_PACKET(...) gpuAdd((const uint32_t[]){__VA_ARGS__}, (int)(sizeof((const uint32_t[]){__VA_ARGS__}) / 4))

/* The pages a frame's textures come from: 4 bits a texel at (640,0) with its colours at (0,480), 8 bits at (768,256)
 * with its at (0,481), and the 15-bit screen captured at (704,256). */
enum { GPU_PAGE4 = 10, GPU_PAGE8 = 12 | 1 << 4 | 1 << 7, GPU_PAGE15 = 11 | 1 << 4 | 2 << 7, GPU_CLUT4 = 480 << 6, GPU_CLUT8 = 481 << 6 };

/* A frame's primitives, each kind of them, at (x, y) and beyond. */
static void gpuScene(int x, int y) {
    GPU_PACKET(0x28402010, gpuXy(x - 30, y), gpuXy(x + 40, y + 3), gpuXy(x - 28, y + 40), gpuXy(x + 44, y + 38));
    GPU_PACKET(0x30804020, gpuXy(x, y), 0x00FF00, gpuXy(x + 30, y + 8), 0x0000FF, gpuXy(x + 6, y + 31));
    GPU_PACKET(0x2C808080, gpuXy(x, y), GPU_CLUT4 << 16 | 0x0810, gpuXy(x + 33, y + 1), GPU_PAGE4 << 16 | 0x0830,
               gpuXy(x + 2, y + 35), 0x2A10, gpuXy(x + 36, y + 34), 0x2A30);
    GPU_PACKET(0x3E808080, gpuXy(x + 40, y), GPU_CLUT8 << 16, 0x404040, gpuXy(x + 60, y + 1), GPU_PAGE8 << 16 | 0x14,
               0x808080, gpuXy(x + 41, y + 20), 0x1400, 0xFFFFFF, gpuXy(x + 62, y + 22), 0x1414);
    GPU_PACKET(0xE1000000 | GPU_PAGE4, 0x64808080, gpuXy(x - 9, y + 50), GPU_CLUT4 << 16 | 0x4020, gpuXy(24, 12));
    GPU_PACKET(0x7D808080, gpuXy(x + 20, y + 50), GPU_CLUT4 << 16 | 0x5050);
    GPU_PACKET(0x62405060, gpuXy(x + 50, y + 50), gpuXy(17, 9));
    GPU_PACKET(0x40FFFFFF, gpuXy(x, y), gpuXy(x + 50, y + 21));
    GPU_PACKET(0x5A0000FF, gpuXy(x, y + 60), 0x00FF00, gpuXy(x + 30, y + 70), 0xFF0000, gpuXy(x + 3, y + 75), 0x55555555);
}

/* The pixels a game loads: pictures and colours, none of them blank. */
static void gpuPictures(void) {
    for (size_t i = 0; i < sizeof gpuPixels / sizeof gpuPixels[0]; i++) gpuPixels[i] = (uint16_t)(i * 2654435761u >> 13 | 1);
}

/* The buffer of frame n and the one on show meanwhile: 320 x 224 at (0,0) and (0,256). */
static int gpuBack(int n) { return n & 1 ? 256 : 0; }

/* Frame n's environments, as a field sets them. */
static void gpuEnvironments(int n) {
    DISPENV disp;
    DRAWENV draw;
    SetDefDispEnv(&disp, 0, 256 - gpuBack(n), 320, 224);
    disp.screen = (RECT){0, 8, 256, 224};
    PutDispEnv(&disp);
    SetDefDrawEnv(&draw, 0, gpuBack(n), 320, 224);
    draw.isbg = 1;
    draw.g0 = 40;
    PutDrawEnv(&draw);
}

/* Frame n: its environments, an ordering table with one of each kind, the screen kept as a texture, drawn from and put
 * back, an overlay from the CPU, a piece of the screen read back, and the vertical blank. */
static void gpuFrame(int n) {
    int y = gpuBack(n);
    uint32_t piece[16 * 8 / 2];
    gpuEnvironments(n);
    gpuOrderingTable();
    gpuScene(60, 40);
    GPU_PACKET(0x80000000, gpuXy(0, y), gpuXy(704, 256), gpuXy(320, 224)); /* the screen into the 15-bit page */
    GPU_PACKET(0x2D808080, gpuXy(100, 100), 0x0000, gpuXy(164, 100), GPU_PAGE15 << 16 | 0x0040, gpuXy(100, 140), 0x2800,
               gpuXy(164, 140), 0x2840);
    GPU_PACKET(0x02102030, gpuXy(0, y + 200), gpuXy(320, 10));
    DrawOTag((OTag*)gpuPackets);
    MoveImage(&(RECT){704, 256, 320, 224}, 0, y);
    LoadImage(&(RECT){150, (s16)(y + 100), 24, 9}, gpuPixels);
    StoreImage(&(RECT){12, (s16)(y + 12), 16, 8}, piece);
    ClearImage(&(RECT){8, (s16)(y + 8), 20, 20}, 1, 2, 3);
    DrawSync(0);
    gpuVBlank();
}

/* The game starts: its GPU, the display and the pictures of its first screen. */
static void gpuStart(void) {
    gpuPictures();
    EXPECT(gpuInit(NULL));
    ResetGraph(0);
    LoadImage(&(RECT){640, 0, 64, 256}, gpuPixels);
    LoadImage(&(RECT){768, 256, 128, 224}, gpuPixels);
    LoadImage(&(RECT){0, 480, 256, 2}, gpuPixels);
    SetDispMask(1);
}

#endif /* PORT_GPU_TEST_HOSTILEGPU_H */
