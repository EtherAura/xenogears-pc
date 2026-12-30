/* Game-main module statics (game/main/statetypes.c, retailheap.c, text_image.c, arena.c, gauntlet.c, render.c):
 * hostile saved counts, indices, sizes, and shifts must not access memory out of bounds or trigger UB. */
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gte.h"
#include "main/game_state.h"

/* Shared globals and stubs for the six main/ files. */
GameState gameState;
u8 overlayStateSaveBlock[0x8000];
s32 savedPartyIsOnGear[3];
u8 battleConfigs[0x220];
u8 requestedBattleConfig, battleTransitionEffect, battleInitVar0, battleInitVar1;
u16 D_8006F94E;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel, battlingResult;
u8 battlingProgress[12];
SVECTOR* currentModelBlockVertices;
SVECTOR* currentModelBlockNormals;
u8* currentModelInstanceDrawPrims;
u8* currentModeBlock18;
OTag* currentOTEntry;
s32 fieldPolyCount, fieldPolyCount2, screenClippingX, screenClippingY, gDepthDivider;
CVECTOR fogNearColor;
s32 objectClippingMask;
u8* g_currentModelBlockSubBlocks;
int pcWideView, pcWideCull, pcVerticalCull, pcWideOnlyScope, pcMirrorScope;

static u8 fakeHeap[0x4000];
static int fakeGauntletCfg = -1;
static int fadedPrims;

void stateSafePark(void) {}
void pcBootResume(void) {}
void portTodo(const char* func, const char* why) { (void)func, (void)why; }
u8* portHeapStart(void) { return fakeHeap; }
u8* portHeapEnd(void) { return fakeHeap + sizeof fakeHeap; }
void* allocateHeap(s32 size, s32 mode) { (void)size, (void)mode; return fakeHeap; }
void pcGlyphClearRAM(const void* addr, int size, unsigned planes) { (void)addr, (void)size, (void)planes; }
void pcArenaKeyboard(int on) { (void)on; }
int pcArenaMatchOn(void) { return 1; }
int pcArenaMatchSolo(void) { return 0; }
int pcVersusMirrorAsked(void) { return 0; }
s32 isControllerConnected(s32 port) { (void)port; return 1; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
unsigned int hwVSyncCount(void) { return 0; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
int pcGauntletState(void) { return 2; }
int pcGauntletTakeStart(void) { return 0; }
int pcGauntletCurrent(void) { return 0; }
int pcGauntletFight(int idx, unsigned char* table, unsigned char* party, int* gear) {
    (void)idx;
    if (table) memset(table, 0, 0x200);
    if (party) { party[0] = 0; party[1] = 0xFF; party[2] = 0xFF; }
    if (gear) *gear = 0;
    return fakeGauntletCfg;
}
void pcGauntletFinish(int cleared) { (void)cleared; }
void pcGauntletAlone(unsigned char config[0x20]) { (void)config; }
int pcGauntletQuitting(void) { return 0; }
int pcGauntletRecovery(void) { return 0; }
int pcGauntletFitParty(int fight) { (void)fight; return 0; }
int pcGauntletFightLevel(int fight) { (void)fight; return 0; }
void pcGauntletNext(void) {}
void pcGauntletRetried(void) {}
int pcRetryArmed(void) { return 0; }
void gteSave(GteState* s) { memset(s, 0, sizeof *s); }
void gteLoad(const GteState* s) { (void)s; }
void gteMtc2(int r, u32 v) { (void)r, (void)v; }
void gteLwc2(int r, const void* p) { (void)r, (void)p; }
u32 gteMfc2(int r) { (void)r; return 0x12345678u; }
u32 gteCfc2(int r) { (void)r; return 0; }
void gteSwc2(int r, void* p) { (void)r; *(u32*)p = 0; }
void gteCmd(u32 op) { (void)op; }
const char* gteCaller;
void gteCommand(u32 op) { (void)op; }
void gteCopySxy(void* dst, const void* sxy) { memcpy(dst, sxy, 4); }
int gtePrecisionNclip(double* area) { (void)area; return 0; }
void gteLitRecord(const void* p) { (void)p; }
int pcGeometryActive(void) { return 0; }
void pcGeometryPrim(void* p, int kind) { (void)p, (void)kind; }
void pcInterpolationPrim(void* p) { (void)p; }
void pcWidePrim(void* p, int dx, unsigned int flags) { (void)p, (void)dx, (void)flags; }
void pcFadePrim(void* p) { (void)p; fadedPrims++; }
s32 submitModelForRendering(void* b, u8* prims, OTag* ot, s32 mode) { (void)b, (void)prims, (void)ot, (void)mode; return 0; }
s32 isObjectClippedWide(void* b, u8 mask) { (void)b, (void)mask; return 1; }

#include "../statetypes.c"
#include "../retailheap.c"
#include "../text_image.c"
#include "../arena.c"
#include "../gauntlet.c"
#include "../render.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static void testStateTypes(void) {
    static const s32 badCounts[] = {INT_MIN, -100, -1, RANGE_LIMIT + 1, 100000, INT_MAX};
    static const s32 badHosts[] = {INT_MIN, -1, 0x100, 0x1000000, INT_MAX};
    u32 i;
    u8 dummy[8];

    for (i = 0; i < sizeof badCounts / sizeof badCounts[0]; i++) {
        memset(&pcStateRanges, 0, sizeof pcStateRanges);
        pcStateRanges.count = badCounts[i];
        pcStateAt(dummy, "Foo", 1);
        CHECK(pcStateRanges.count == 1 && pcStateRanges.overflow == 1);

        pcStateRanges.count = badCounts[i];
        pcStateRanges.overflow = 0;
        pcStateForget(dummy, dummy + sizeof dummy);
        CHECK(pcStateRanges.count == 0 && pcStateRanges.overflow == 1);
    }
    for (i = 0; i < sizeof badHosts / sizeof badHosts[0]; i++) {
        menuHost = badHosts[i];
        CHECK(pcMenuSafeId(3) == PC_SAFE_NONE);
    }
    menuHost = 2;
    CHECK(pcMenuSafeId(3) == ((2 << 8) | 3));
}

static void testRetailHeap(void) {
    static const s32 badCounts[] = {INT_MIN, -5, 0, 1, BLOCK_LIMIT + 1, INT_MAX};
    u32 i;
    void* p = fakeHeap + 64;

    for (i = 0; i < sizeof badCounts / sizeof badCounts[0]; i++) {
        pcHeapStartRetail(0x8006FAF0u);
        retailHeap.count = badCounts[i];
        CHECK(blockAt(0x8006FAF8u) == -1);
        merge();
        CHECK(retailHeap.synced == 0);

        pcHeapStartRetail(0x8006FAF0u);
        retailHeap.count = badCounts[i];
        CHECK(allocateRetail(16, 0) == 0 && retailHeap.synced == 0);

        pcHeapStartRetail(0x8006FAF0u);
        retailHeap.count = badCounts[i];
        pcHeapResetRetail(0x80070000u);
        CHECK(retailHeap.synced == 0);
    }

    pcHeapStartRetail(0x8006FAF0u);
    CHECK(insert(-1, retailHeap.blocks[0]) == 0);
    pcHeapStartRetail(0x8006FAF0u);
    CHECK(insert(BLOCK_LIMIT + 5, retailHeap.blocks[0]) == 0);

    {
        static const s32 badPins[] = {INT_MIN, -1, BLOCK_LIMIT + 1, INT_MAX};
        for (i = 0; i < sizeof badPins / sizeof badPins[0]; i++) {
            pcHeapStartRetail(0x8006FAF0u);
            retailHeap.unknownPinCount = badPins[i];
            pcHeapPin(p, 1);
            CHECK(retailHeap.unknownPinCount == 0 && retailHeap.synced == 0);
        }
    }
}

static void testTextImage(void) {
    u8* buf = fakeHeap + 0x100;
    memset(records, 0, sizeof records);
    memset(fakeHeap, 0xAA, sizeof fakeHeap);

    /* Hostile pre-existing record with huge/negative size must not overflow r->data[MAX_IMAGE]. */
    records[0].addr = buf;
    records[0].size = 0x100000;
    pcTextImageUploaded(buf, 0x2000);
    CHECK(records[0].size <= MAX_IMAGE && records[0].shadow <= MAX_IMAGE);

    records[0].size = -50;
    pcTextImageUploaded(buf, 64);
    CHECK(records[0].size == 64 && records[0].shadow == 64);

    pcTextImageUploaded(buf, -10); /* negative upload ignored */
    CHECK(records[0].shadow == 64);

    /* Hostile shadow > MAX_IMAGE must not read past records[0].data[MAX_IMAGE]. */
    records[0].addr = fakeHeap;
    records[0].shadow = 0x100000;
    records[0].order = 1;
    keepEarlierImages(fakeHeap, MAX_IMAGE);

    /* Misaligned records[0].addr must not trigger alignment UB in keepEarlierImages. */
    memset(records, 0, sizeof records);
    records[0].addr = fakeHeap + 1;
    records[0].shadow = 64;
    records[0].order = 1;
    memcpy(records[0].data, fakeHeap + 1, 64);
    keepEarlierImages(fakeHeap, 128);
    CHECK(1);
}

static void testArenaAndGauntlet(void) {
    static const s32 badPlayers[] = {INT_MIN, -5, 0, 3, 1000, INT_MAX};
    u8 out[128];
    int pick[2], ready[2], players = -1, sound = 0;
    u32 i;

    for (i = 0; i < sizeof badPlayers / sizeof badPlayers[0]; i++) {
        prompt = 1;
        promptFrames = 100;
        promptPlayers = badPlayers[i];
        promptPick[0] = promptPick[1] = 0;
        promptReady[0] = promptReady[1] = 0;
        (void)pcArenaPromptStep(&sound);
        (void)pcArenaPromptState(pick, ready, &players);
        CHECK(players >= 0 && players <= 2);
        (void)pcArenaPromptLines(out, (int)sizeof out);
    }

    versusTable = -5;
    versusConfig = -5;
    CHECK(pcVersusTable() == 0 && pcVersusConfig() == 0);
    versusTable = 500;
    versusConfig = 500;
    CHECK(pcVersusTable() == 0 && pcVersusConfig() == 0);
    versusTable = 14;
    versusConfig = 3;
    CHECK(pcVersusTable() == 14 && pcVersusConfig() == 3);

    /* main/gauntlet.c: out-of-range config from system side must not write past battleConfigs[0x220]. */
    originTaken = 1;
    fakeGauntletCfg = 100;
    pcGauntletBattleSetup();
    fakeGauntletCfg = -10;
    pcGauntletBattleSetup();
    fakeGauntletCfg = 15;
    pcGauntletBattleSetup();
    CHECK((battleConfigs[15 * 0x20 + 1] & BATTLE_SKIP_RESULTS) != 0);
}

static void testRender(void) {
    static const s32 badCounts[] = {INT_MIN, -10, SCENERY_MAX + 1, 100000, INT_MAX};
    static const s32 badShifts[] = {INT_MIN, -1, 32, 100, INT_MAX};
    u32 i;
    OTag ot[16];
    POLY_F3 tri;
    Loop l;
    u8 u = 0, v = 0;

    memset(&tri, 0, sizeof tri);
    tri.code = 0x20;
    tri.x0 = 0; tri.y0 = 0;
    tri.x1 = 100; tri.y1 = 0;
    tri.x2 = 0; tri.y2 = 100;

    for (i = 0; i < sizeof badCounts / sizeof badCounts[0]; i++) {
        memset(scenery, 0, sizeof scenery);
        scenery[0].prim = NULL;
        scenery[0].ot = 1;
        scenery[1].prim = (u8*)&tri;
        scenery[1].ot = 1;
        sceneryCount = badCounts[i];
        fadedPrims = 0;
        pcSceneryFade(10, 10, 20, 20, 10);
        CHECK(badCounts[i] < 0 ? fadedPrims == 0 : fadedPrims == 1);
    }

    /* linkPrim with negative sceneryCount must not write scenery[negative]. */
    memset(ot, 0, sizeof ot);
    memset(&l, 0, sizeof l);
    l.ot = ot;
    pcSceneryScope = 1;
    sceneryCount = -5;
    linkPrim(&l, 0, (u8*)&tri, 4);
    CHECK(sceneryCount == -5);

    /* envUV with out-of-range shift must mask & 31 without shift UB. */
    for (i = 0; i < sizeof badShifts / sizeof badShifts[0]; i++) {
        envShiftU = badShifts[i];
        envShiftV = badShifts[i];
        envUV(&u, &v);
    }
    CHECK(1);
}

int main(void) {
    testStateTypes();
    testRetailHeap();
    testTextImage();
    testArenaAndGauntlet();
    testRender();
    printf("mainstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
