#ifndef XG_INTERPOLATION_H
#define XG_INTERPOLATION_H
#include "interpolation_core.h"
#include "texture.h"

int interpolationEnabled(void);   /* smoothing in effect now (the setting, unless it stands aside) */
int interpolationSetting(void);   /* the player's setting (with Speedup), for the menus */
int interpolationStandsAside(void); /* the Enhanced engine's 60 Hz modes already draw every vblank */
int interpolationCapturing(void);
void interpolationSetEnabled(int enabled);
void interpolationReset(void);
void interpolationShutdown(void);
void interpolationPacket(const void* packet);
int interpolationGeometryPacket(void);
int interpolationWavePacket(void);
int interpolationTransitionPacket(void); /* a piece of a transition drawn from its frozen capture */
int interpolationWaveFrame(void);
int interpolationCaptureSample(void);
void interpolationPacketsDone(void);
/* Select exactly one authored draw path; expanded snapshots use the wide
 * renderer's coordinates, clipping and HUD treatment. */
int interpolationRecording(int wide);
typedef struct {
    float footprint2;
    uint32_t uvMin, uvMax;
} InterpTextureFootprint;

void interpolationDrawPolygons(const HiVertex* vertices, int count, int texClass,
                              int wide, int shiftX, int shiftY, unsigned piece,
                              const InterpTextureFootprint* footprints, InterpGearVertex* gearVertices);
void interpolationDraw(const HiVertex* vertices, int count, int texClass,
                       int wide, int shiftX, int shiftY, unsigned piece);
/* A field sprite's pose (gp0.c spritePose): this sample (coloured with the
 * palette of `palette`) in place of a lookup, one face per actor. Optional
 * `step` carries the active cel transition phase for >60 Hz sub-vblank replay. */
typedef struct {
    uint64_t from, to, tween;
    uint16_t step, ticks;
    uint8_t active;
    uint8_t filter;
} InterpPoseStep;
void interpolationPoseDraw(const HiVertex* vertices, int count, int wide, int shiftX, int shiftY,
                           const DecodedTexture* palette, const TextureSample* sample,
                           const InterpPoseStep* step);
/* A sample's most texels each way: a texture page, and the clear ones a line of text has round it (gp0.c RUN_MARGIN). */
#define INTERP_SAMPLE_SIDE 260
/* Same as interpolationPoseDraw for an explicit texture class (e.g. host RGBA HUD/portrait). */
void interpolationSampleDraw(const HiVertex* vertices, int count, int texClass, int wide, int shiftX, int shiftY,
                             const DecodedTexture* palette, const TextureSample* sample);
void interpolationClear(VRect rect, uint32_t rgb);
void interpolationTransfer(VRect rect);
void interpolationCopy(int wide, int sx, int sy, int dx, int dy, int w, int h);
void interpolationCacheClear(void);
void interpolationSourceChanging(VRect rect);
void gp0InterpolationCache(uint32_t* words);
/* Private scratch: the native sampler, with no native register/cache writes. */
int gp0InterpolationSpans(const HiVertex* v, int32_t* rows, VRect* box);
void interpolationReject(const char* reason);
void interpolationReport(const char* event, const char* reason, double vblank, double alpha);
/* Select the completed snapshot for the displayed framebuffer. */
const InterpFrame* interpolationPicture(const GpuDisplay* d, double vblank, int* before, int* after, double* alpha);
/* Host deadlines query the last native activation; they never activate a
 * newly built back buffer between native vblanks. */
const InterpFrame* interpolationSample(const GpuDisplay* d, double vblank, int* before, int* after, double* alpha);
int presentationRate(void);
void presentationSetRate(int hz);
void presentationRateDescribe(char* out, size_t size);
/* hw.c presents only in idle waits, outside native interrupt delivery.
 * available is the real time before the next native event, in nanoseconds. */
void gpuHostClock(int realtime);
uint64_t gpuHostDeadline(void);
void gpuHostPoll(uint64_t now, double vblank, uint64_t available);
void gpuHostReset(void);
void gpuHostInvalidate(void);
const InterpFrame* interpolationFrame(int index);
/* The snapshot's page mask keeps this immutable art alive across pack reloads. */
const TextureSample* interpolationPackPage(unsigned index);
const char* interpolationStatus(void);

/* gp0.c: exclude feedback and a stale native cached CLUT. */
const char* gp0InterpolationTextureReason(const DecodedTexture* decoded);
int gp0InterpolationCaptureSafe(void);
void gp0InterpolationTransitionBounds(HiVertex* triangle);

/* vk.c: all writes are to private images, never native/hi-res feedback. */
int gvkInterpolationFreeze(int slot, int version, VRect rect, int wide);
int gvkInterpolationRead(uint32_t* dst, int x, int y, int w, int h);
void gvkInterpolationCapture(int slot, const InterpFrame* frame);
int gvkInterpolationReady(void);

#endif
