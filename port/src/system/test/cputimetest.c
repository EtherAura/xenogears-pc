/* cputime.c on deterministic wall and thread clocks with no device: the host Vulkan calls and the
 * thread deltas, then the parts' accounting, every bucket to the nanosecond. */
#define _GNU_SOURCE 1
#include <SDL3/SDL.h>
static int checks, reads, cpuReads;
static Uint64 ticks, cpuTicks;
static Uint64 testNow(void) { reads++; return ticks; }
static Uint64 threadCpu(void) { cpuReads++; return cpuTicks; }
static Uint64 threadRunq(void) { return 0; }
#define XG_CPUTIME_TEST 1
#define SDL_GetTicksNS testNow
#include "../cputime.c"
#include "test/check.h"

int engineThis(void) { return ENGINE_ORIGINAL; }
const char* engineName(int e) { (void)e; return "original"; }

static CpuTimingFrame frame;
static int frames;
static void capture(const CpuTimingFrame* sample) { frame = *sample; frames++; }

static double inMs(uint64_t ns) { return (double)ns * 1e-6; }

/* Every bucket of the last frame against its ns; says which one is wrong. */
static int buckets(const uint64_t ns[CPU_KINDS]) {
    for (int k = 0; k < CPU_KINDS; k++) {
        if (frame.ms[k] != inMs(ns[k])) {
            fprintf(stderr, "vblank %u: %s %.6f ms, not %.6f: ", frame.vblank, cpuTimingKindName(k), frame.ms[k],
                    inMs(ns[k]));
            return 0;
        }
    }
    return 1;
}

int main(void) {
    t.checked = 1; /* independent of the caller's environment */
    ticks = 1000;
    CHECK(!cpuTimeVkStart() && !reads);
    cpuTimingRequest(1);
    cpuTimingVBlank(1);
    int before = reads;
    CHECK(cpuTimingOn && !cpuTimeVkStart() && reads == before);
    t.env = t.lines = 1;
    uint64_t startNs = cpuTimeVkStart();
    CHECK(startNs == ticks);
    ticks += 700000;
    cpuTimeVkUpload(startNs, 512);
    cpuTimeVkUpload(ticks - 500000, 1024);
    cpuTimeVkCall(CPU_VK_COPY, ticks - 300000);
    CHECK(t.uploadMax == 700000 && t.uploadBytes == 512);
    CHECK(t.vkMax[CPU_VK_COPY] == 300000);
    cpuTimingVBlank(2);
    CHECK(!t.uploadMax && !t.uploadBytes && !t.vkMax[CPU_VK_COPY]);
    ticks += 100000;
    cpuTimeVkUpload(ticks - 100000, 4);
    CHECK(t.uploadMax == 100000 && t.uploadBytes == 4);
    cpuTimingVBlank(3);

    /* A reading below the previous sample must not wrap in the overlay or summary. */
    cpuTimingSetListener(capture);
    double cpuTotal = t.sum[CPU_KINDS + 1], gameTotal = t.sum[CPU_KINDS + 2];
    t.lastCpu = t.lastRunq = UINT64_C(1) << 63;
    ticks += 1000000;
    cpuTimingVBlank(4);
    CHECK(frame.vblank == 4 && frame.wall == 1.0);
    CHECK(frame.cpu == 0 && frame.game == 0 && frame.runq == 0 && frame.idle == 0);
    CHECK(t.sum[CPU_KINDS + 1] == cpuTotal && t.sum[CPU_KINDS + 2] == gameTotal);
    double ms;
    CHECK(threadDeltaMs(0, 1000000, &ms) && ms == 1.0);
    CHECK(threadDeltaMs(1000000, 1000000, &ms) && ms == 0);
    CHECK(!threadDeltaMs(1000000, 999999, &ms) && ms == 0);
    CHECK(!threadDeltaMs(1000000, UINT64_MAX, &ms) && ms == 0);
    CHECK(!threadDeltaMs(UINT64_MAX, 3000000, &ms) && ms == 0);
    CHECK(threadDeltaMs(3000000, 5000000, &ms) && ms == 2.0);

    CHECK(!strcmp(cpuTimingKindName(CPU_GP0), "gp0") && !strcmp(cpuTimingKindName(CPU_GPUWAIT), "gpuwait"));
    CHECK(!strcmp(cpuTimingKindName(CPU_BPUT), "bput"));
    CHECK(!strcmp(cpuTimingKindName(-1), "?") && !strcmp(cpuTimingKindName(CPU_KINDS), "?"));

    /* Let go, the timing stops at the next vblank; asked for again, it starts at the
     * next one. Neither gives a frame. The clock starts over while it is off. */
    t.env = t.lines = 0;
    frames = 0;
    cpuTimingRequest(0);
    CHECK(cpuTimingOn);
    cpuTimingVBlank(5);
    CHECK(!cpuTimingOn && frames == 0);
    cpuTimingVBlank(6);
    CHECK(!cpuTimingOn && frames == 0);
    cpuTimingRequest(1);
    CHECK(!cpuTimingOn);
    ticks = 1000;
    cpuTimingVBlank(7);
    CHECK(cpuTimingOn && frames == 0);

    /* The cache inside GP0 counts once: gp0 1100-1300 and 1800-1950, cache 1300-1800. */
    ticks = 1100;
    cpuTimeBegin(CPU_GP0);
    ticks = 1300;
    cpuTimeBegin(CPU_CACHE);
    ticks = 1800;
    cpuTimeEnd(CPU_CACHE);
    ticks = 1950;
    cpuTimeEnd(CPU_GP0);
    ticks = 2000;
    cpuTimingVBlank(8);
    CHECK(frames == 1 && frame.vblank == 8 && frame.wall == inMs(1000));
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_GP0] = 350, [CPU_CACHE] = 500}));

    /* A part open at a vblank is split there: 2400-3000, then 3000-3400. */
    ticks = 2400;
    cpuTimeBegin(CPU_SPU);
    ticks = 3000;
    cpuTimingVBlank(9);
    CHECK(frames == 2 && t.depth == 1);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_SPU] = 600}));
    ticks = 3400;
    cpuTimeEnd(CPU_SPU);
    ticks = 4000;
    cpuTimingVBlank(10);
    CHECK(frames == 3 && t.depth == 0);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_SPU] = 400}));

    /* The between's parts 0 to 3 and byte counts 0 and 1; any other is ignored. */
    ticks = 4100;
    cpuTimeBetween(0, 1);
    ticks = 4400;
    cpuTimeBetween(0, 0);
    ticks = 4500;
    cpuTimeBetween(3, 1);
    ticks = 4550;
    cpuTimeBetween(3, 0);
    cpuTimeBetween(4, 1);
    CHECK(t.depth == 0);
    cpuTimeBetween(-1, 1);
    CHECK(t.depth == 0);
    ticks = 4600;
    cpuTimeBetween(-1, 0);
    cpuTimeBetween(4, 0);
    cpuTimeBetweenBytes(0, 7);
    cpuTimeBetweenBytes(0, 5);
    cpuTimeBetweenBytes(1, 1000);
    cpuTimeBetweenBytes(2, 99);
    ticks = 5000;
    cpuTimingVBlank(11);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_BKEEP] = 300, [CPU_BPUT] = 50}));
    CHECK(frame.bytes[0] == 12 && frame.bytes[1] == 1000);
    ticks = 6000;
    cpuTimingVBlank(12);
    CHECK(frames == 5 && buckets((uint64_t[CPU_KINDS]){0}));
    CHECK(frame.bytes[0] == 0 && frame.bytes[1] == 0);

    /* A vblank with 18 parts open, two more than the stack holds. They begin at 6100,
     * 6200 .. 7800. The 2nd to the 17th begin each end 100 ns of a part on the stack (the
     * 1st to the 16th): 1600. The 17th's 100 ns up to the 18th begin and the 18th's up to
     * the vblank at 7900 go to no bucket. The ends come at 8000, 8100 .. 9700: the first
     * two are the 18th's and the 17th's, the other 16 count 100 ns each: 1600 again. */
    for (int i = 0; i < 18; i++) {
        ticks += 100;
        cpuTimeBegin(CPU_GP0);
    }
    ticks += 100;
    CHECK(ticks == 7900 && t.depth == 18);
    cpuTimingVBlank(13);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_GP0] = 1600}));
    for (int i = 0; i < 18; i++) {
        ticks += 100;
        cpuTimeEnd(CPU_GP0);
    }
    CHECK(ticks == 9700 && t.depth == 0);
    ticks = 10000;
    cpuTimingVBlank(14);
    CHECK(frames == 7 && buckets((uint64_t[CPU_KINDS]){[CPU_GP0] = 1600}));

    /* 20 parts, state outside and 19 load inside: begins at 10100 .. 12000, ends at
     * 12100 .. 14000, so 39 steps of 100 ns. State runs in two, up to the 2nd begin and
     * from the 19th end to the 20th: 200. The stack holds 15 of the loads (the 2nd to the
     * 16th part), each running up to the next begin and again up to its own end: 15 * 200
     * = 3000. The other 7 steps, from the 17th begin to the 4th end, go to no bucket. */
    for (int i = 0; i < 20; i++) {
        ticks += 100;
        cpuTimeBegin(i == 0 ? CPU_STATE : CPU_LOAD);
    }
    CHECK(ticks == 12000 && t.depth == 20);
    for (int i = 19; i >= 0; i--) {
        ticks += 100;
        cpuTimeEnd(i == 0 ? CPU_STATE : CPU_LOAD);
    }
    CHECK(ticks == 14000 && t.depth == 0);
    ticks = 14100;
    cpuTimingVBlank(15);
    CHECK(frames == 8 && frame.wall == inMs(4100));
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_STATE] = 200, [CPU_LOAD] = 3000}));
    CHECK(frame.bytes[0] == 0 && frame.bytes[1] == 0);

    /* Six ms of game CPU, then eight waiting for a loader. */
    int beforeCpu = cpuReads;
    ticks += 6000000;
    cpuTicks += 6000000;
    cpuTimeBegin(CPU_LOAD);
    cpuTimeBlocked(1);
    ticks += 8000000;
    cpuTimeBlocked(0);
    cpuTimeEnd(CPU_LOAD);
    CHECK(cpuReads == beforeCpu);
    cpuTimingVBlank(16);
    CHECK(frame.vblank == 16 && frame.wall == 14 && frame.cpu == 6 && frame.idle == 8);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_LOAD] = 8000000}));
    CHECK(frame.game == 6);

    /* Same elapsed time, this time decoding on the game thread. */
    ticks += 6000000;
    cpuTicks += 6000000;
    cpuTimeBegin(CPU_LOAD);
    ticks += 8000000;
    cpuTicks += 8000000;
    cpuTimeEnd(CPU_LOAD);
    CHECK(cpuReads == beforeCpu + 1);
    cpuTimingVBlank(17);
    CHECK(frame.vblank == 17 && frame.wall == 14 && frame.cpu == 14 && frame.idle == 0);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_LOAD] = 8000000}));
    CHECK(frame.game == 6);

    /* A load inside GP0 waits across a vblank, then decodes. The GPU wait
     * still has its own bucket and is excluded from idle. */
    ticks += 2000000;
    cpuTicks += 2000000;
    cpuTimeBegin(CPU_GP0);
    ticks += 1000000;
    cpuTicks += 1000000;
    cpuTimeBegin(CPU_LOAD);
    cpuTimeBlocked(1);
    ticks += 3000000;
    cpuTimingVBlank(18);
    CHECK(frame.cpu == 3 && frame.game == 2 && frame.idle == 3);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_GP0] = 1000000, [CPU_LOAD] = 3000000}));
    ticks += 2000000;
    cpuTimeBlocked(0);
    ticks += 1000000;
    cpuTicks += 1000000;
    cpuTimeEnd(CPU_LOAD);
    cpuTimeBegin(CPU_GPUWAIT);
    ticks += 4000000;
    cpuTimeEnd(CPU_GPUWAIT);
    cpuTimeEnd(CPU_GP0);
    ticks += 3000000;
    cpuTicks += 3000000;
    cpuTimingVBlank(19);
    CHECK(frame.cpu == 4 && frame.game == 3 && frame.idle == 2);
    CHECK(buckets((uint64_t[CPU_KINDS]){[CPU_LOAD] = 3000000, [CPU_GPUWAIT] = 4000000}));

    /* Timing stops with the part still open. Wait hooks read neither clock. */
    cpuTimeBegin(CPU_LOAD);
    cpuTimingRequest(0);
    cpuTimingVBlank(20);
    before = reads;
    beforeCpu = cpuReads;
    cpuTimeBlocked(1);
    cpuTimeBlocked(0);
    CHECK(!cpuTimingOn && reads == before && cpuReads == beforeCpu);
    printf("CPU timing, Vulkan host calls and part accounting: %d checks passed\n", checks);
    return 0;
}
