/* Record host Vulkan calls with a deterministic clock and no device. */
#define _GNU_SOURCE 1
#include <SDL3/SDL.h>
static int checks, reads;
static Uint64 ticks;
static Uint64 testNow(void) { reads++; return ticks; }
#define SDL_GetTicksNS testNow
#include "../cputime.c"
#include "test/check.h"

int engineThis(void) { return ENGINE_ORIGINAL; }
const char* engineName(int e) { (void)e; return "original"; }

static CpuTimingFrame frame;
static void capture(const CpuTimingFrame* sample) { frame = *sample; }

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
    printf("Vulkan host timing: %d checks passed\n", checks);
    return 0;
}
