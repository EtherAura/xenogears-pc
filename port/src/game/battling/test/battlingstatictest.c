/* Battling arena statics (game/battling/resume.c, wide.c, ground.c): hostile saved values for arena.thread,
 * pause.m, fire double-buffer index, and ground span ends stay within their buffers. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gte.h"
#include "battling/battling.h"

u8 pcScratchpad[0x400];
static u8 fakeHeap[0x1000];
static u32 fakeHeightWords[128 * 128];
static s16 fakeFireHeat[0x30 * 0x70];

unsigned char* portHeapStart(void) { return fakeHeap; }
unsigned char* portHeapEnd(void) { return fakeHeap + sizeof fakeHeap; }

int pcWideView;
int pcWideCull;
s32 fieldPolyCount;
s32 fieldPolyCount2;
const char* gteCaller;
void gteCommand(u32 op) { (void)op; }
u8 battlingBufferIndex;
POLY_FT3* battlingGroundPolys[2];
struct BattlingMapCell* battlingHeightMap = (struct BattlingMapCell*)fakeHeightWords;
u8 battlingArenaRowStarts[0x80];
u8 battlingArenaRowEnds[0x80];
MATRIX battlingAspectMatrix;
u16 battlingFirePalette[256];
s16* battlingFireHeat = fakeFireHeat;
SPRT battlingDemoBlurSprites[6];
BattlingPrim28 battlingHudSprites[8][2];
BattlingHudPrims battlingHudPrims[2];
POLY_FT4* battlingGlyphPolys[2];

static int restarts, captures, blurs;
static BattlingThread* lastRestarted;
void pcBattlingThreadRestart(BattlingThread* t) { restarts++; lastRestarted = t; }
void pcSafePoint(s32 where) { (void)where; }
s32 pcResumeAt(void) { return 0; }
void pcResumeDone(void) {}
s32 getAngleCos(s32 angle) { (void)angle; return 4096; }
s32 getAngleSin(s32 angle) { (void)angle; return 0; }
s32 libgteRatan2(s32 y, s32 x) { (void)y, (void)x; return 0x200; }
const char* portOption(const char* name) { (void)name; return NULL; }
void* pcWideAlloc(int bytes) { (void)bytes; return NULL; }
void pcWidePrim(void* prim, int dx, unsigned int flags) { (void)prim, (void)dx, (void)flags; }
void pcWidePrimTex(void* prim, int dx, unsigned int flags, int texDx) { (void)prim, (void)dx, (void)flags, (void)texDx; }
int pcWideCaptureRead(const void* r, void* dst, int max) { (void)r, (void)dst, (void)max; return 0; }
void pcWideCaptureLoad(const void* r, const void* src, int m, int cover) { (void)r, (void)src, (void)m, (void)cover; }
void pcHiresBattlingCapture(const void* r) { (void)r; captures++; }
void pcHiresBattlingBlur(const void* r) { (void)r; blurs++; }
void copyBattlingWords(void* dst, void* src, s32 bytes) { memcpy(dst, src, (size_t)bytes); }
int pcGeometryActive(void) { return 0; }
int pcGeometrySlivers(void) { return 0; }
void* pcGeometryAlloc(const void* base, int size) { (void)base, (void)size; return NULL; }
void gteSave(GteState* s) { memset(s, 0, sizeof *s); }
void gteLoad(const GteState* s) { (void)s; }
void gteMtc2(int r, u32 v) { (void)r, (void)v; }
void gteLwc2(int r, const void* p) { (void)r, (void)p; }
u32 gteMfc2(int r) { (void)r; return 0; }
u32 gteCfc2(int r) { (void)r; return 0; }
void gteSwc2(int r, void* p) { (void)r; *(u32*)p = 0; }
void gteCmd(u32 op) { (void)op; }
void SetDrawTPage(DR_TPAGE* p, s32 dfe, s32 dtd, s32 page) { (void)dfe, (void)dtd; p->code[0] = 0xE1000000u | (u32)page; setlen(p, 1); }
void AddPrim(void* entry, void* p) { OTag* o = (OTag*)entry; *(OTag*)p = (*o & OT_LINK_MASK) | (*(OTag*)p & ~OT_LINK_MASK); *o = OT_LINK(p); }

#include "../resume.c"
#include "../ground.c"
#include "../wide.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static u16 gameBlur[320 * PAUSE_H];
    static OTag ot[16];
    u32 prev = 0;
    s32 i;

    /* resume.c: NULL or out-of-heap / truncated arena.thread must return fallbackThread (never NULL). */
    arena.thread = NULL;
    arena.prev = 77;
    restarts = 0;
    CHECK(pcBattlingRestart(&prev) == &fallbackThread && prev == 77 && restarts == 1 && lastRestarted == &fallbackThread);

    arena.thread = (BattlingThread*)(fakeHeap + sizeof fakeHeap - 8);
    CHECK(pcBattlingRestart(&prev) == &fallbackThread && lastRestarted == &fallbackThread);

    arena.thread = (BattlingThread*)(fakeHeap + sizeof fakeHeap);
    CHECK(pcBattlingRestart(&prev) == &fallbackThread && lastRestarted == &fallbackThread);

    arena.thread = (BattlingThread*)(fakeHeap + 1);
    CHECK(pcBattlingRestart(&prev) == &fallbackThread && lastRestarted == &fallbackThread);

    {
        BattlingThread* t = (BattlingThread*)fakeHeap;
        memset(t, 0, sizeof *t);
        arena.thread = t;
        restarts = 0;
        CHECK(pcBattlingRestart(&prev) == t && restarts == 1 && lastRestarted == t);
    }

    /* wide.c: hostile pause.m values must not overflow pause.buf. */
    memset(gameBlur, 0, sizeof gameBlur);
    {
        static const s32 badM[] = {INT_MIN, -50, -1, 0, (PAUSE_W - 320) / 2 + 1, 10000, INT_MAX};
        for (i = 0; i < (s32)(sizeof badM / sizeof badM[0]); i++) {
            pause.m = badM[i];
            pcWideView = badM[i];
            pcWideBattlingBlur(gameBlur);
        }
        CHECK(blurs == (s32)(sizeof badM / sizeof badM[0]));
    }

    /* wide.c: fire double-buffer index always stays in 0..1. */
    pcWideView = 80;
    pcWideBattlingFireReset();
    memset(ot, 0, sizeof ot);
    memset(battlingFirePalette, 0, sizeof battlingFirePalette);
    pcWideBattlingFire(ot, 0x80, 0);
    CHECK(ot[0] != 0);

    /* ground.c: hostile cone.end and SCRATCH row ends (255) clamp to 0x7F without reading past 128x128 height map. */
    pcWideCull = 1;
    memset(pcScratchpad, 0, sizeof pcScratchpad);
    for (i = 0; i < 0x80; i++) {
        cone.start[i] = 120;
        cone.end[i] = 255;
        pcScratchpad[i] = 255;
        pcScratchpad[0x80 + i] = 124;
    }
    cone.valid = 1;
    pcWideBattlingGround(ot, 0, 0);
    CHECK(cone.valid == 0);

    printf("battlingstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
