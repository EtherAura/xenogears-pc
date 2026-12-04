/* Packing owns its delta while the next capture changes its spare buffer.
 * Compare exact encoded bytes, restored bytes and the history budget. */
#include "../rewind.c"
static int checks;
#include "test/check.h"
/* UI settings are isolated; these fixtures exercise history transitions. */
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }
void settingsSetInt(const char* key, int value) { (void)key; (void)value; }
int settingsSave(void) { return 1; }
void stateLateFinish(void) {}
/* The branch-capture fixture supplies one live chunk and synthetic metadata. */
static const StateChunkRef* captureChunk;
static uint32_t captureVblank;

/* Define rewind.c's callees here, even when the fixtures never reach them, not
 * left to --gc-sections, because MinGW's ld resolves references from the
 * sections it collects too (port/CMakeLists.txt). */
static void notReached(const char* name) {
    fprintf(stderr, "rewindpacktest: %s reached\n", name);
    abort();
}
int cpuTimingOn;
void cpuTimeBegin(int kind) { (void)kind; notReached("cpuTimeBegin"); }
void cpuTimeEnd(int kind) { (void)kind; notReached("cpuTimeEnd"); }
int cdBootDiscNumber(void) { if (!captureChunk) notReached("cdBootDiscNumber"); return 1; }
uint64_t spuOutputDumpFrames(void) { if (!captureChunk) notReached("spuOutputDumpFrames"); return 0; }
void spuOutputPause(int on) { (void)on; notReached("spuOutputPause"); }
uint32_t hwVSyncCount(void) { if (!captureChunk) notReached("hwVSyncCount"); return captureVblank; }
void hwPausedFrame(void) { notReached("hwPausedFrame"); }
void gpuPresentMenu(const char* shot) { (void)shot; notReached("gpuPresentMenu"); }
void presentShowNote(const char* text) { (void)text; notReached("presentShowNote"); }
SDL_Scancode padKey(int button, int slot) { (void)button; (void)slot; notReached("padKey"); return SDL_SCANCODE_UNKNOWN; }
void padPumpEvents(void) { notReached("padPumpEvents"); }
int stateAvailable(const char** why) { (void)why; notReached("stateAvailable"); return 0; }
int stateListChunks(const StateChunkRef** chunks, int* count, int late) {
    if (!captureChunk || !late) notReached("stateListChunks");
    *chunks = captureChunk;
    *count = 1;
    return 1;
}
int stateRestoreChunks(const StateChunkRef* chunks, int count, int disc, uint64_t dumpFrames, char* why,
                       size_t whySize) {
    (void)chunks; (void)count; (void)disc; (void)dumpFrames; (void)why; (void)whySize;
    notReached("stateRestoreChunks");
    return 0;
}

static int checkUnchangedCapture(void) {
    static const uint8_t frames[][4] = {
        {1, 2, 3, 4},
        {1, 9, 3, 4},
        {1, 9, 3, 4},
        {1, 9, 8, 4},
    };
    static const uint32_t vblanks[] = {10, 12, 14, 16};
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .data = frames[0], .size = sizeof(frames[0]),
    };
    cfg.lanes = 1;
    imageFrom(&chunk, 1);
    img.meta = (Meta){vblanks[0], 0, 1};
    CHECK(img.valid && img.count == 1);
    for (int i = 1; i < 4; i++) {
        chunk.data = frames[i];
        compareChunks(&chunk, 1);
        packFinish(); /* Assemble the live lane's delta into buf. */
        packStart(img.meta);
        packFinish(); /* Collect the step before reusing its buffers. */
        img.meta = (Meta){vblanks[i], 0, 1};
    }
    CHECK(lanes.count == 1 && ring.count == 3);
    const Step* middle = &ring.s[(ring.head + 1) % ring.cap];
    CHECK(middle->rawSize == 0 && middle->packedSize == 8);
    CHECK(img.c[0].size == sizeof(frames[3]));
    CHECK(!memcmp(img.c[0].data, frames[3], sizeof(frames[3])));
    for (int i = 2; i >= 0; i--) {
        CHECK(stepBack());
        CHECK(img.count == 1 && img.c[0].size == sizeof(frames[i]));
        CHECK(!memcmp(img.c[0].data, frames[i], sizeof(frames[i])));
        CHECK(img.meta.vblank == vblanks[i]);
    }
    CHECK(ring.count == 0 && ring.bytes == 0);
    CHECK(!stepBack());
    return 0;
}

static int checkBranchCapture(void) {
    static const uint8_t frames[][4] = {
        {1, 2, 3, 4},
        {5, 6, 7, 8},
        {9, 10, 11, 12},
        {13, 14, 15, 16},
    };
    static const uint32_t vblanks[] = {10, 12, 14, 16};
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .size = sizeof(frames[0]),
    };
    rewindReset();
    CHECK(!packing.thread);
    captureChunk = &chunk;
    for (int i = 0; i < 3; i++) {
        chunk.data = frames[i];
        captureVblank = vblanks[i];
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK(stepBack());
    CHECK(img.valid && img.count == 1 && img.c[0].size == sizeof(frames[1]));
    CHECK(!memcmp(img.c[0].data, frames[1], sizeof(frames[1])));
    CHECK(img.meta.vblank == vblanks[1]);

    chunk.data = frames[3];
    captureVblank = vblanks[3];
    rewindServe(REWIND_CAPTURE);
    rewindSettle();
    captureChunk = NULL;
    CHECK(img.valid && img.count == 1 && img.c[0].size == sizeof(frames[3]));
    CHECK(!memcmp(img.c[0].data, frames[3], sizeof(frames[3])));
    CHECK(img.meta.vblank == vblanks[3]);
    for (int i = 1; i >= 0; i--) {
        CHECK(stepBack());
        CHECK(img.valid && img.count == 1 && img.c[0].size == sizeof(frames[i]));
        CHECK(!memcmp(img.c[0].data, frames[i], sizeof(frames[i])));
        CHECK(img.meta.vblank == vblanks[i]);
    }
    CHECK(!stepBack());
    return 0;
}

static int checkBudgetEviction(void) {
    static const uint8_t frames[][4] = {
        {1, 1, 3, 4},
        {1, 3, 3, 4},
        {1, 7, 3, 4},
        {1, 15, 3, 4},
    };
    static const uint32_t vblanks[] = {10, 12, 14, 16};
    static const int kept[] = {1, 2, 2};
    const size_t budget = 32u << 20;
    size_t packedSizes[3];
    size_t imageCharge = 0;
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .size = sizeof(frames[0]),
    };
    CHECK(!packing.thread && lanes.count == 1);
    rewindSetBudget(32);
    CHECK(maxSteps() > 3);
    /* Measure the packed steps first, then replay the same captures with a
     * synthetic image charge that leaves exactly enough room for two. */
    for (int measure = 1; measure >= 0; measure--) {
        rewindReset();
        chunk.data = frames[0];
        imageFrom(&chunk, 1);
        CHECK(img.valid && img.count == 1);
        img.bytes = imageCharge;
        img.meta = (Meta){vblanks[0], 0, 1};
        for (int i = 1; i < 4; i++) {
            chunk.data = frames[i];
            compareChunks(&chunk, 1);
            packFinish();
            packStart(img.meta);
            packFinish();
            img.meta = (Meta){vblanks[i], 0, 1};
            CHECK(ring.count == (measure ? i : kept[i - 1]));
            const Step* newest = &ring.s[(ring.head + ring.count - 1) % ring.cap];
            if (measure) {
                packedSizes[i - 1] = newest->packedSize;
            } else {
                CHECK(newest->packedSize == packedSizes[i - 1]);
            }
        }
        if (measure) {
            size_t firstTwo = packedSizes[0] + packedSizes[1];
            CHECK(firstTwo < budget);
            imageCharge = budget - firstTwo;
            CHECK(imageCharge + firstTwo + packedSizes[2] > budget);
            CHECK(imageCharge + packedSizes[1] + packedSizes[2] <= budget);
        }
    }
    CHECK(ring.bytes == packedSizes[1] + packedSizes[2]);
    CHECK(img.c[0].size == sizeof(frames[3]));
    CHECK(!memcmp(img.c[0].data, frames[3], sizeof(frames[3])));
    for (int i = 2; i >= 1; i--) {
        CHECK(stepBack());
        CHECK(img.count == 1 && img.c[0].size == sizeof(frames[i]));
        CHECK(!memcmp(img.c[0].data, frames[i], sizeof(frames[i])));
        CHECK(img.meta.vblank == vblanks[i]);
    }
    CHECK(ring.count == 0 && ring.bytes == 0);
    CHECK(!stepBack());
    CHECK(img.meta.vblank == vblanks[1]);
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "sync")) SDL_setenv_unsafe("XG_REWIND_PACK_SYNC", "1", 1);
    CHECK(SDL_Init(0));
    cfg.loaded = 1; cfg.seconds = 5; cfg.interval = 2; cfg.budget = 32;
    for (unsigned k = 0; k < 400; k++) {
        buf.size = 0;
        for (unsigned i = 0; i < 20000 + k * 10; i++) put32(i * 31 + k);
        size_t n = buf.size;
        uint8_t* expected = malloc(statePackBound(n));
        uint8_t* original = malloc(n);
        CHECK(expected && original);
        memcpy(original, buf.raw, n);
        size_t size = statePack(original, n, expected);
        img.bytes = k % 2 ? (32u << 20) : 0;
        packStart((Meta){k, k * 735, 1});
        /* A later image size must not change the previous push's budget. */
        img.bytes ^= 32u << 20;
        for (unsigned i = 0; i < 10000; i++) put32(i + k);
        packFinish();
        CHECK(ring.count == (k % 2 ? 0 : 1));
        if (!(k % 2)) {
            Step step;
            CHECK(popNewest(&step));
            CHECK(step.meta.vblank == k && step.meta.dumpFrames == k * 735);
            CHECK(step.rawSize == n && step.packedSize == size && !memcmp(step.packed, expected, size));
            CHECK(stateUnpack(step.packed, step.packedSize, expected, n));
            CHECK(!memcmp(original, expected, n));
            free(step.packed);
        }
        free(original); free(expected);
    }
    rewindReset(); img.bytes = 0;
    for (int k = 0; k < maxSteps(); k++) {
        buf.size = 0; put32((uint32_t)k); packStart((Meta){k, 0, 1}); packFinish();
    }
    CHECK(ring.count == 151);
    buf.size = 0; put32(151); packStart((Meta){151, 0, 1});
    /* Expanding the window cannot resurrect a step that the old limit
     * already dropped at this capture's logical completion point. */
    rewindSetSeconds(10);
    RewindStats stats; rewindStats(&stats);
    CHECK(ring.count == 151 && stats.kept == 151 * 2 / 60.0);
    rewindReset(); img.bytes = 32u << 20;
    buf.size = 0; put32(1); packStart((Meta){1, 0, 1});
    rewindSetBudget(64); rewindStats(&stats);
    CHECK(!ring.count); /* it belonged to the earlier 32-MiB budget */
    img.bytes = 0; buf.size = 0; put32(2); packStart((Meta){2, 0, 1});
    rewindStats(&stats); CHECK(ring.count == 1 && stats.kept == 2 / 60.0);
    buf.size = 0; put32(3); packStart((Meta){3, 0, 1});
    rewindReset(); rewindStats(&stats); CHECK(!ring.count && !packing.active);
    /* A capture that finds the worker still packing waits for the next park:
     * it lists nothing (stateListChunks would abort here), settles nothing,
     * leaves the history and the capture clock alone, and never blocks. The
     * worker's delta goes into the history once it is done. */
    if (packing.thread) {
        packing.step = (Step){xrealloc(NULL, 16), 16, 16, {7, 0, 1}};
        packing.imageBytes = 0;
        packing.active = packing.hasDelta = 1; /* as packKick leaves it while the worker runs */
        run.lastCapture = 5; run.haveCapture = 1;
        uint64_t captures = run.captures;
        capture();
        CHECK(packing.active && !ring.count && !pend.active);
        CHECK(run.captures == captures && run.lastCapture == 5);
        CHECK(packBusy() && packing.active);
        SDL_SignalSemaphore(packing.done); /* the worker's end of that job */
        CHECK(!packBusy() && !packing.active && ring.count == 1);
        Step step;
        CHECK(popNewest(&step) && step.meta.vblank == 7 && step.packedSize == 16);
        free(step.packed);
    } else {
        packStart((Meta){8, 0, 1});
        CHECK(!packBusy() && ring.count == 1); /* synchronous: never busy */
    }
    rewindReset();
    if (checkUnchangedCapture()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkBudgetEviction()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkBranchCapture()) return 1;
    rewindReset();
    /* Shutdown may encounter a just-started job and is idempotent before
     * SDL_Quit; the registered exit handler will run once more afterward. */
    packStart((Meta){401, 0, 1});
    rewindShutdown(); rewindShutdown();
    SDL_Quit();
    printf("Rewind packing: %d checks passed\n", checks);
    return 0;
}
