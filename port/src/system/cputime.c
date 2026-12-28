/*
 * XG_CPU_TIMING (xg-htn.41.1): where the game thread's time goes, vblank by
 * vblank. Instrumentation only: nothing the game sees changes.
 *
 *   XG_CPU_TIMING=1        a line per vblank on stderr, and the summary at exit
 *   XG_CPU_TIMING=summary  the summary, and the line of each slow vblank: over
 *                          two frames, or with an audio gap (dry, cut, starved)
 *
 * A line: "cpu: vb <n> wall <ms> cpu <ms> | game <ms> gp0 .. spans .. cache ..
 * spu .. present .. gpuwait .. state .. spin .. load .. bkeep .. bmem .. bdraw ..
 * bput .. bmemb <bytes> vramb <bytes> vkcopymax <ms> vksubmitmax .. vkallocmax ..
 * vkreusemax .. vksyncmax .. vkidlemax .. vkuploadmax .. vkuploadb <bytes>
 * runq <ms> idle .. | late <ms> dry <n> cut <n> starved <n>", the times since
 * the last vblank:
 *   wall     the time between this vblank and the last (the host's clock)
 *   cpu      the game thread's CPU time (the operating system's count)
 *   gp0 ...  the parts the hooks time (cputime.h), each exclusive
 *   game     cpu less the hooks' time outside gpuwait and marked waits:
 *            the game's own code, LIBGPU/LIBCD/the GTE, the rest
 *   state    save-state and rewind captures (savestate.c, rewind.c)
 *   spin     vsync_wait=spin: the busy wait for the next event (hw.c)
 *   load     pack images (texture, sprite pose, portrait, Cel) read and decoded
 *            on the game thread, or a page waited for there while a loader
 *            decodes it (texture_pack.c)
 *   bkeep .. the 60 Hz Battling's picture between (between.c): its VRAM
 *            keep, memory records, sandbox render and draw, VRAM put back,
 *            and the bytes its memory records (bmemb) and VRAM keep and put
 *            back (vramb) copied
 *   vk..max  the longest single host call since the last vblank of each kind
 *            vk.c times, not a sum and not GPU time: an image copy recorded
 *            (copy), a frame's queue submit (submit), a 32-bit image's memory
 *            allocated (alloc), the fence wait before a frame context is
 *            recorded again (reuse), its other fence waits (sync: readbacks,
 *            dumps), the wait for an idle device with the submit and drain
 *            before it (idle), an upload's copy recorded (upload). They overlap
 *            the parts above, and are measured only with XG_CPU_TIMING set
 *   vkuploadb  the size of that longest upload
 *   runq     the time the game thread waited runnable for a CPU (Linux only; 0
 *            elsewhere, or when it cannot be read)
 *   idle     wall less cpu less gpuwait less runq: sleeping for the next vblank
 *            (the frame was ready early), or blocked (disk, locks); where runq
 *            is not read, waiting for a CPU too. 0 when cpu cannot be read
 *   late     how long after its due time the vblank was delivered (hw.c's
 *            clock; real time: a game thread that reached no safe point)
 *   dry      audio pushes since the last vblank that found the device's queue
 *            empty (port/src/spu/output.c: an audible gap, real time only)
 *   cut      times since the last vblank that output.c dropped sound: a queue
 *            over its limit emptied, or a long arrival trimmed (an audible skip)
 *   starved  device requests since the last vblank that the queue could not
 *            fill, outside pauses and the prefill: underruns, padded with
 *            silence (dry misses one that a later push refills)
 * The summary at exit: the mean and the worst of wall, cpu, game, idle and each
 * part the hooks time; the vblanks delivered late by more than 1 ms and by more
 * than a frame, with the worst lateness; and the counts of dry pushes, audio
 * cuts and device underruns. It leaves out runq, the bytes and the vk fields.
 *
 * Without the variable the settings menu's performance overlay and log
 * (port/src/ui/diagnostics.cpp) run the same timing (cpuTimingRequest) and
 * take each vblank's numbers (cpuTimingSetListener): nothing on stderr then.
 */

#define _GNU_SOURCE 1 /* pread, syscall, O_CLOEXEC (a thread's run-queue wait) */
#include "cputime.h"
#include "engine.h"
#include "env.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif

/* Weak: the GPU layer's test programs have neither the system clock (their
 * test clock) nor the audio output. */
extern double hwNow(void) __attribute__((weak));
extern double hwVBlankToTime(double vblank) __attribute__((weak));
extern uint32_t hwVSyncCount(void) __attribute__((weak));
extern int spuOutputDryPushes(void) __attribute__((weak));
extern int spuOutputCuts(void) __attribute__((weak));
extern int spuOutputStarved(void) __attribute__((weak));

int cpuTimingOn;
static int requests;                                  /* cpuTimingRequest's users */
static void (*listener)(const CpuTimingFrame* frame); /* cpuTimingSetListener */

static const char* const names[CPU_KINDS] = {"gp0",   "spans", "cache", "spu",  "present", "gpuwait", "state",
                                             "spin",  "load",  "bkeep", "bmem", "bdraw",   "bput"};

typedef struct {
    int kind, blocked;
} TimedPart;

static struct {
    int checked, lines, env;
    uint64_t acc[CPU_KINDS]; /* ns since the last vblank */
    uint64_t vkMax[CPU_VK_CALLS]; /* host time in one call, not GPU execution */
    uint64_t uploadMax, uploadBytes;
    uint64_t bytes[2];       /* the between's memory and VRAM bytes copied since the last vblank */
    TimedPart stack[16];
    int depth;
    uint64_t onCpu;          /* parts' ns outside gpuwait and marked waits this frame */
    uint64_t since;          /* when the innermost running part last started or resumed */
    uint64_t lastWall, lastCpu, lastRunq;
    int lastDry, lastCut, lastStarved;
    /* the run */
    uint32_t vblanks;
    double sum[CPU_KINDS + 4], worst[CPU_KINDS + 4]; /* the kinds, then wall, cpu, game, idle */
    uint32_t late1ms, lateFrame;
    double lateWorst;
    int dry, cut, starved;
} t;

static uint64_t now(void) {
    return SDL_GetTicksNS();
}

/* A failed read must not look like a real zero at the start of a thread.
 * Skip intervals crossing a missing reading or a counter that went backwards.
 * The next vblank still takes the latest reading as its baseline. */
static int threadDeltaMs(uint64_t previous, uint64_t current, double* ms) {
    int valid = current != UINT64_MAX && current >= previous;
    *ms = valid ? (double)(current - previous) * 1e-6 : 0;
    return valid;
}

#ifndef XG_CPUTIME_TEST /* cputimetest.c supplies deterministic thread counters */
/* Nanoseconds the game thread has waited runnable for a CPU (Linux schedstat: its second
 * field), so 'idle' splits into waiting to run (other processes held the cores: runq) and
 * blocked (disk, locks, the device). 0 elsewhere. */
static uint64_t threadRunq(void) {
#ifdef __linux__
    static int fd = -2;
    if (fd == -2) {
        char path[64];
        snprintf(path, sizeof path, "/proc/self/task/%ld/schedstat", (long)syscall(SYS_gettid));
        fd = open(path, O_RDONLY | O_CLOEXEC);
    }
    char buf[96];
    ssize_t n = fd >= 0 ? pread(fd, buf, sizeof buf - 1, 0) : -1;
    if (n <= 0) return UINT64_MAX;
    buf[n] = 0;
    unsigned long long run = 0, wait = 0;
    return sscanf(buf, "%llu %llu", &run, &wait) == 2 ? wait : UINT64_MAX;
#else
    return 0;
#endif
}

/* The calling thread's CPU time, in ns. */
static uint64_t threadCpu(void) {
#ifdef _WIN32
    FILETIME c, e, k, u;
    if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) {
        return UINT64_MAX;
    }
    uint64_t kernel = (uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime;
    uint64_t user = (uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime;
    return (kernel + user) * 100;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
        return UINT64_MAX;
    }
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}
#endif

/* Close the current interval at a part boundary, a wait boundary or a vblank.
 * Only the innermost part runs. The thread clock can be too coarse for these
 * intervals on Windows, so keep sampling it once per frame. */
static TimedPart* accountPart(uint64_t at) {
    uint64_t elapsed = at - t.since;
    t.since = at;
    if (!t.depth || t.depth > (int)(sizeof(t.stack) / sizeof(t.stack[0]))) return NULL;
    TimedPart* part = &t.stack[t.depth - 1];
    t.acc[part->kind] += elapsed;
    if (!part->blocked && part->kind != CPU_GPUWAIT) t.onCpu += elapsed;
    return part;
}

void cpuTimeBegin(int kind) {
    accountPart(now()); /* the outer part pauses */
    if (t.depth < (int)(sizeof(t.stack) / sizeof(t.stack[0]))) {
        t.stack[t.depth] = (TimedPart){kind, 0};
    }
    t.depth++;
}

void cpuTimeEnd(int kind) {
    (void)kind;
    accountPart(now());
    if (t.depth > 0) t.depth--; /* the outer part resumes */
}

void cpuTimeBlocked(int blocked) {
    if (!cpuTimingOn || !t.depth) return;
    TimedPart* part = accountPart(now());
    if (part) part->blocked = blocked;
}

void cpuTimeBetween(int part, int on) {
    if (!cpuTimingOn || part < 0 || part > CPU_BPUT - CPU_BKEEP) return;
    if (on) cpuTimeBegin(CPU_BKEEP + part);
    else cpuTimeEnd(CPU_BKEEP + part);
}

void cpuTimeBetweenBytes(int which, unsigned long long n) {
    if (cpuTimingOn && (which == 0 || which == 1)) t.bytes[which] += n;
}

static void note(int i, double ms) {
    t.sum[i] += ms;
    if (ms > t.worst[i]) {
        t.worst[i] = ms;
    }
}

static void summary(void) {
    if (t.vblanks == 0) {
        return;
    }
    double n = t.vblanks;
    static const char* const extra[4] = {"wall", "cpu", "game", "idle"};
    fprintf(stderr, "cpu: %u vblanks, mean/worst ms per vblank:", t.vblanks);
    for (int i = 0; i < 4; i++) {
        fprintf(stderr, " %s %.3f/%.3f", extra[i], t.sum[CPU_KINDS + i] / n, t.worst[CPU_KINDS + i]);
    }
    for (int k = 0; k < CPU_KINDS; k++) {
        fprintf(stderr, " %s %.3f/%.3f", names[k], t.sum[k] / n, t.worst[k]);
    }
    fprintf(stderr, "\ncpu: vblanks delivered late: %u by more than 1 ms, %u by more than a frame (worst %.3f ms); "
                    "%d dry audio pushes, %d audio cuts, %d device underruns\n",
            t.late1ms, t.lateFrame, t.lateWorst, t.dry, t.cut, t.starved);
}

uint64_t cpuTimeVkStart(void) {
    return cpuTimingOn && t.env ? now() : 0;
}

void cpuTimeVkCall(int call, uint64_t startNs) {
    uint64_t elapsed = now() - startNs;
    if (elapsed > t.vkMax[call]) t.vkMax[call] = elapsed;
}

void cpuTimeVkUpload(uint64_t startNs, uint64_t bytes) {
    uint64_t elapsed = now() - startNs;
    if (elapsed > t.uploadMax) {
        t.uploadMax = elapsed;
        t.uploadBytes = bytes;
    }
}

static void resetFrame(void) {
    memset(t.acc, 0, sizeof(t.acc));
    t.onCpu = 0;
    memset(t.bytes, 0, sizeof(t.bytes));
    memset(t.vkMax, 0, sizeof(t.vkMax));
    t.uploadMax = t.uploadBytes = 0;
}

/* The timing starts: the counts from now. */
static void start(void) {
    t.lastWall = now();
    t.lastCpu = threadCpu();
    t.lastRunq = threadRunq();
    t.lastDry = spuOutputDryPushes != NULL ? spuOutputDryPushes() : 0;
    t.lastCut = spuOutputCuts != NULL ? spuOutputCuts() : 0;
    t.lastStarved = spuOutputStarved != NULL ? spuOutputStarved() : 0;
    t.since = t.lastWall;
    t.depth = 0; /* a part stopped mid-way while the timing was off ended unseen */
    resetFrame();
    cpuTimingOn = 1;
}

void cpuTimingRequest(int on) {
    requests += on ? 1 : -1;
    if (requests < 0) requests = 0;
}

int cpuTimingFromEnv(void) {
    return t.env;
}

const char* cpuTimingKindName(int kind) {
    return kind >= 0 && kind < CPU_KINDS ? names[kind] : "?";
}

void cpuTimingSetListener(void (*fn)(const CpuTimingFrame* frame)) {
    listener = fn;
}

void cpuTimingVBlank(uint32_t vblank) {
    if (!t.checked) {
        t.checked = 1;
        const char* v = envText("XG_CPU_TIMING");
        if (v != NULL && strcmp(v, "0") != 0) {
            fprintf(stderr, "engine: active %s\n", engineName(engineThis()));
            t.env = 1;
            t.lines = strcmp(v, "summary") != 0;
            atexit(summary);
        }
    }
    int want = t.env || requests > 0;
    if (want != cpuTimingOn) {
        /* On and off at a vblank: a frame's parts are all counted or none. */
        if (want) start();
        else cpuTimingOn = 0;
        return;
    }
    if (!cpuTimingOn) {
        return;
    }
    uint64_t wall = now(), cpu = threadCpu(), runq = threadRunq();
    accountPart(wall); /* open parts and waits continue into the next frame */
    double ms[CPU_KINDS], wallMs = (double)(wall - t.lastWall) * 1e-6, cpuMs, runqMs;
    int haveCpu = threadDeltaMs(t.lastCpu, cpu, &cpuMs);
    threadDeltaMs(t.lastRunq, runq, &runqMs);
    for (int k = 0; k < CPU_KINDS; k++) {
        ms[k] = (double)t.acc[k] * 1e-6;
        note(k, ms[k]);
    }
    double game = cpuMs - (double)t.onCpu * 1e-6;
    double idle = haveCpu ? wallMs - cpuMs - ms[CPU_GPUWAIT] - runqMs : 0;
    game = game < 0 ? 0 : game;
    idle = idle < 0 ? 0 : idle;
    note(CPU_KINDS, wallMs);
    note(CPU_KINDS + 1, cpuMs);
    note(CPU_KINDS + 2, game);
    note(CPU_KINDS + 3, idle);
    double late = 0;
    if (hwNow != NULL && hwVBlankToTime != NULL && hwVSyncCount != NULL) {
        late = (hwNow() - hwVBlankToTime((double)hwVSyncCount())) * 1e3;
        late = late < 0 ? 0 : late;
        t.late1ms += late > 1.0;
        t.lateFrame += late > 1000.0 / 59.94;
        t.lateWorst = late > t.lateWorst ? late : t.lateWorst;
    }
    int dryNow = spuOutputDryPushes != NULL ? spuOutputDryPushes() : 0, dry = dryNow - t.lastDry;
    t.dry += dry;
    int cutNow = spuOutputCuts != NULL ? spuOutputCuts() : 0, cut = cutNow - t.lastCut;
    t.cut += cut;
    int starvedNow = spuOutputStarved != NULL ? spuOutputStarved() : 0, starved = starvedNow - t.lastStarved;
    t.starved += starved;
    t.vblanks++;
    if (listener != NULL) {
        CpuTimingFrame f = {vblank, wallMs, cpuMs, game, idle, runqMs, late, {0}, {t.bytes[0], t.bytes[1]}, dry, cut,
                            starved};
        memcpy(f.ms, ms, sizeof(f.ms));
        listener(&f);
    }
    if (t.env && (t.lines || wallMs > 2000.0 / 59.94 || dry || cut || starved)) {
        fprintf(stderr,
                "cpu: vb %u wall %.3f cpu %.3f | game %.3f gp0 %.3f spans %.3f cache %.3f spu %.3f present %.3f "
                "gpuwait %.3f state %.3f spin %.3f load %.3f bkeep %.3f bmem %.3f bdraw %.3f bput %.3f bmemb %llu "
                "vramb %llu vkcopymax %.3f vksubmitmax %.3f vkallocmax %.3f "
                "vkreusemax %.3f vksyncmax %.3f vkidlemax %.3f vkuploadmax %.3f vkuploadb %llu runq %.3f idle %.3f | "
                "late %.3f dry %d cut %d starved %d\n",
                vblank, wallMs, cpuMs, game, ms[CPU_GP0], ms[CPU_SPANS], ms[CPU_CACHE], ms[CPU_SPU], ms[CPU_PRESENT],
                ms[CPU_GPUWAIT], ms[CPU_STATE], ms[CPU_SPIN], ms[CPU_LOAD], ms[CPU_BKEEP], ms[CPU_BMEM], ms[CPU_BDRAW],
                ms[CPU_BPUT], (unsigned long long)t.bytes[0], (unsigned long long)t.bytes[1],
                t.vkMax[CPU_VK_COPY] * 1e-6, t.vkMax[CPU_VK_SUBMIT] * 1e-6, t.vkMax[CPU_VK_ALLOC] * 1e-6,
                t.vkMax[CPU_VK_REUSE] * 1e-6, t.vkMax[CPU_VK_SYNC] * 1e-6, t.vkMax[CPU_VK_IDLE] * 1e-6,
                t.uploadMax * 1e-6, (unsigned long long)t.uploadBytes,
                runqMs, idle, late, dry, cut, starved);
    }
    resetFrame();
    t.lastWall = wall;
    t.lastCpu = cpu;
    t.lastRunq = runq;
    t.lastDry = dryNow;
    t.lastCut = cutNow;
    t.lastStarved = starvedNow;
}
