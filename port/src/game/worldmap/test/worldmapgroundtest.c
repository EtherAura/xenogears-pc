/* World map ground chunk index (game/worldmap/ground.c): out-of-range groundChunk values from a hostile save state
 * must not index worldmapChunks[256] out of bounds. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gte.h"

u8 pcScratchpad[0x400];
s32 renderWorldmapGroundVar1;
s16 worldmapBillboardPolyCount;
VECTOR worldmapRadarPosition3;
s32 worldmapSizeX = 8, worldmapSizeY = 8;
u8* worldmapChunks[256];
void* worldmapFile1Buffer_14;
int pcWideView, pcVerticalCull;

static int interpCalls;
static const void* lastObj;
void pcInterpolationKeyType(const void* o, const void* r, unsigned part, void* p, int kind) {
    (void)r, (void)part, (void)p, (void)kind;
    interpCalls++;
    lastObj = o;
}
int pcGeometryActive(void) { return 0; }
int pcGeometrySlivers(void) { return 0; }
void* pcGeometryAlloc(const void* base, int size) { (void)base, (void)size; return NULL; }
void gteMtc2(int r, u32 v) { (void)r, (void)v; }
void gteCtc2(int r, u32 v) { (void)r, (void)v; }
void gteLwc2(int r, const void* p) { (void)r, (void)p; }
u32 gteMfc2(int r) {
    if (r == 24) return 100; /* MAC0 > 0 (front-facing) */
    if (r >= 17 && r <= 19) return 0x100; /* SZ < 0xF00 */
    return 0;
}
u32 gteCfc2(int r) { (void)r; return 0; }
void gteSwc2(int r, void* p) { (void)r; *(u32*)p = (10u << 16) | 10u; }
void gteCmd(u32 op) { (void)op; }
const char* gteCaller;
void gteCommand(u32 op) { (void)op; }
void gteCopySxy(void* dst, const void* sxy) { memcpy(dst, sxy, 4); }

#include "../ground.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static const s32 bad[] = {INT_MIN, -100, -1, 256, 257, 10000, INT_MAX};
    static OTag ot[256];
    POLY_FT3 tris[16];
    u32 i;

    memset(pcScratchpad, 0, sizeof pcScratchpad);
    memset(ot, 0, sizeof ot);
    memset(tris, 0, sizeof tris);

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        POLY_FT3* p = tris;
        interpCalls = 0;
        groundChunk = bad[i];
        CHECK(groundTri(&p, ot, 0, 0, 0, 0, 0) == 0);
        CHECK(interpCalls == 0);
    }

    /* Valid chunk index still records interpolation key. */
    {
        POLY_FT3* p = tris;
        interpCalls = 0;
        lastObj = NULL;
        pcWorldmapGroundChunk(42, NULL);
        CHECK(groundTri(&p, ot, 0, 0, 0, 0, 0) == 0);
        CHECK(interpCalls == 1 && lastObj == &worldmapChunks[42]);
    }

    printf("worldmapgroundtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
