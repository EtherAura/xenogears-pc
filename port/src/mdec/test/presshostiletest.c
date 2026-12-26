/* LIBPRESS's saved transfers (libpress.c) from a hostile state (system/test/statehostile.h), with the MDEC's and the
 * bitstream decoder's: a movie's slices go on from them, the queued interrupts with any argument. */
#include "../libpress.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
static uint64_t seed;
#include "test/check.h"

/* ---- the platform libpress.c calls: one clock, one queue ------------------------------------------------------- */

static double now;
static struct {
    double at;
    HwEvent fn;
    void* arg;
} events[64];
static int eventCount, waits;

double hwNow(void) { return now; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void ResetCallback(void) {}
void hwBusy(double seconds) { now += seconds; }

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    EXPECT(isfinite(at));
    if (eventCount < 64) {
        events[eventCount].at = at;
        events[eventCount].fn = fn;
        events[eventCount++].arg = arg;
    }
}

void hwSafePoint(void) {
    for (int i = 0; i < eventCount; i++) {
        if (events[i].at > now) continue;
        HwEvent fn = events[i].fn;
        void* arg = events[i].arg;
        events[i] = events[--eventCount];
        i = -1;
        fn(arg);
    }
}

void hwYield(void) {
    now += 1e-3;
    waits++;
    hwSafePoint();
}

/* ---- the movie player's use of it ------------------------------------------------------------------------------ */

static u32 memory[16384];
static u32 slices;
static u8* const pictures = (u8*)(memory + 4096);
enum { SLICE = 16 * 48 * 14 };

static void nextSlice(void) {
    if (++slices < 4) DecDCTout(pictures, SLICE / 4);
}

static void frame(void) {
    memory[0] = 0x38000000u | 2048;
    for (u32 i = 1; i < 2049; i++) memory[i] = 0xFE000400u + i % 16;
    slices = 0;
    DecDCToutCallback(nextSlice);
    DecDCTin(memory, 1);
    DecDCTout(pictures, SLICE / 4);
}

static void io(XgState* s) {
    pressStateIo(s);
    mdecStateIo(s);
    vlcStateIo(s);
}

int main(void) {
    hostileMemory(memory, sizeof memory);
    hostilePlace(dctCommand, sizeof dctCommand, 0);
    hostilePointer("outDst", 0, 0);
    hostilePointer("inAddr", 0, 0);
    hostilePointer("outAddr", 0, 0);
    hostilePointer("feed", 0, 0);
    hostilePointer("state1", offsetof(VlcState, src), 0);
    hostilePointer("state1", offsetof(VlcState, dst), 0);
    hostilePointer("state2", offsetof(VlcState, src), 0);
    hostilePointer("state2", offsetof(VlcState, dst), 0);
    hostileFunction("inCallback", 0, 0);
    hostileFunction("outCallback", 0, 0);
    now = 100;
    DecDCTReset(0);
    now += 1;
    frame();
    now += 3e-3; /* a slice or so in: DMA1 running, part of a macroblock left over */
    hwSafePoint();
    EXPECT(stateSame(io));
    hostileTake(io);
    EXPECT(hostileLoad(io, 0));
    double was = now;

    /* Targeted check: incomplete stage + finite outEndAt must not leak 0x5A heap bytes,
     * and NaN schedules must be clamped before reaching hwScheduleAt. */
    {
        seed = 0;
        now = was;
        eventCount = 0;
        if (stage != NULL && stageCap >= 4096) memset(stage, 0x5A, 4096);
        memset(pictures, 0, 4096);
        int one = 1;
        u32 z32 = 0, outB = 4096;
        u8* dst = pictures;
        double zeroD = 0.0, nanD = NAN;
        statePut("outBusy", 0, &one, NULL, sizeof one);
        statePut("outDst", 0, &dst, NULL, sizeof dst);
        statePut("outBytes", 0, &outB, NULL, sizeof outB);
        statePut("outEndAt", 0, &zeroD, NULL, sizeof zeroD);
        statePut("stageFill", 0, &z32, NULL, sizeof z32);
        statePut("decodeAt", 0, &nanD, NULL, sizeof nanD);
        statePut("cmdActive", 0, &one, NULL, sizeof one);
        statePut("cmdEndAt", 0, &nanD, NULL, sizeof nanD);
        /* Adjust saved stage chunk size to match stageFill = 0. */
        for (int c = 0; c < hostileCount; c++) {
            if (strcmp(hostileSaved[c].tag, "stage") == 0) hostileSaved[c].size = 0;
        }
        EXPECT(hostileLoad(io, 0));
        EXPECT(!outBusy && isfinite(decodeAt));
        EXPECT(cmdEndAt == INFINITY || isfinite(cmdEndAt));
        DecDCToutSync(1);
        int leaked = 0;
        for (u32 k = 0; k < 4096; k++) leaked += pictures[k] == 0x5A;
        EXPECT(leaked == 0);
        frame();
        DecDCTReset(0);
        now = was;
        frame();
        now += 3e-3;
        hwSafePoint();
        hostileTake(io);
        was = now;
    }

    for (int i = 0; i < 4000; i++) {
        seed = (uint64_t)i + 1;
        now = was;
        eventCount = 0;
        if (!hostileLoad(io, seed)) continue;
        EXPECT(spillLen <= sizeof spill && spillPos <= spillLen && stageFill <= outBytes && outBytes <= stageCap);
        EXPECT(!outBusy || xgStateMemory(outDst, outBytes));
        EXPECT(isfinite(decodeAt) && decodeAt >= 0.0 && decodeAt <= now + 60.0);
        EXPECT(cmdEndAt == INFINITY || (isfinite(cmdEndAt) && cmdEndAt >= 0.0 && cmdEndAt <= now + 60.0));
        EXPECT(outEndAt == INFINITY || (isfinite(outEndAt) && outEndAt >= 0.0 && outEndAt <= now + 60.0));
        EXPECT(!outBusy || outEndAt == INFINITY || stageFill == outBytes);
        hwScheduleAt(now, completed, (void*)(uintptr_t)hostileRandom());
        hwScheduleAt(now, interrupt, (void*)(uintptr_t)(i & 1 ? hostileRandom() : (uint64_t)generation << 2 | 3));
        hwSafePoint();
        DecDCToutSync(1);
        waits = 0;
        DecDCToutSync(0);
        DecDCTinSync(0);
        EXPECT(waits < 5000);
        frame();
        for (int k = 0; k < 40; k++) hwYield();
        DecDCTReset(1);
    }
    printf("presshostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
