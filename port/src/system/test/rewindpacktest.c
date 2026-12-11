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
static uint8_t latePayload[4];
static const uint8_t* pendingLatePayload;
static int lateReady = 1;
int stateLateReady(void) { return lateReady; }
int hwSteppedClock(void) { return 0; }
void stateLateFinish(void) {
    if (pendingLatePayload) {
        memcpy(latePayload, pendingLatePayload, sizeof(latePayload));
        pendingLatePayload = NULL;
    }
}
uint8_t* stateCaptureBeside(size_t* size, uint32_t flags) { (void)size; (void)flags; abort(); } /* (XG_TEST_REWIND_CHECK: not here) */
/* Capture fixtures supply live chunks and synthetic metadata. */
static const StateChunkRef* captureChunks;
static int captureCount;
static uint32_t captureVblank;
static int dueCaptureEnabled;
static int durationRestoreEnabled, durationRestoreCalls;
static const uint8_t durationPayload[] = {1, 129, 3, 4};
static const uint8_t durationClock[] = {110, 0, 0, 0};
static struct {
    int enabled, restores, presented, pumps, pausedFrames;
    int pauses, resumes, holdFramesAtResume, notices, oldestNotices;
    uint8_t livePayload[4];
    struct {
        uint8_t payload[4];
        uint32_t vblank;
        int restores;
    } frames[3];
} heldRewind;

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
int cdBootDiscNumber(void) { if (!captureChunks) notReached("cdBootDiscNumber"); return 1; }
uint64_t spuOutputDumpFrames(void) { if (!captureChunks) notReached("spuOutputDumpFrames"); return 0; }
void spuOutputPause(int on) {
    if (!heldRewind.enabled) notReached("spuOutputPause");
    if (on) {
        heldRewind.pauses++;
    } else {
        heldRewind.resumes++;
        heldRewind.holdFramesAtResume = hold.frames;
    }
}
uint32_t hwVSyncCount(void) { if (!captureChunks) notReached("hwVSyncCount"); return captureVblank; }
void hwPausedFrame(void) {
    if (!heldRewind.enabled) notReached("hwPausedFrame");
    heldRewind.pausedFrames++;
}
void gpuPresentMenu(const char* shot) {
    (void)shot;
    if (!heldRewind.enabled || heldRewind.presented == 3) notReached("gpuPresentMenu");
    int i = heldRewind.presented++;
    memcpy(heldRewind.frames[i].payload, heldRewind.livePayload, sizeof(heldRewind.livePayload));
    heldRewind.frames[i].vblank = hwVSyncCount();
    heldRewind.frames[i].restores = heldRewind.restores;
}
void presentNotice(const char* fmt, ...) {
    (void)fmt;
    if (!heldRewind.enabled) notReached("presentNotice");
    heldRewind.notices++;
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    (void)why;
    (void)fmt;
    if (!heldRewind.enabled) notReached("presentNoticeWhy");
}
void presentNoticeText(const char* text, const char* why) {
    (void)why;
    if (!heldRewind.enabled) notReached("presentNoticeText");
    if (!strcmp(text, "Rewind reached its oldest moment")) heldRewind.oldestNotices++;
}
SDL_Scancode padKey(int button, int slot) {
    (void)button;
    (void)slot;
    if (!dueCaptureEnabled && !heldRewind.enabled) notReached("padKey");
    return SDL_SCANCODE_UNKNOWN;
}
void padPumpEvents(void) {
    if (!heldRewind.enabled) notReached("padPumpEvents");
    heldRewind.pumps++;
}
int stateAvailable(const char** why) {
    (void)why;
    if (!dueCaptureEnabled && !heldRewind.enabled) notReached("stateAvailable");
    return 1;
}
int stateListChunks(const StateChunkRef** chunks, int* count, int late) {
    if (!captureChunks || !late) notReached("stateListChunks");
    *chunks = captureChunks;
    *count = captureCount;
    return 1;
}
int stateRestoreChunks(const StateChunkRef* chunks, int count, int disc, uint64_t dumpFrames, char* why,
                       size_t whySize) {
    (void)disc; (void)dumpFrames; (void)why; (void)whySize;
    if (heldRewind.enabled) {
        if (count != 2 || chunks[0].size != sizeof(heldRewind.livePayload) || chunks[1].size != sizeof(uint32_t)) {
            notReached("unexpected held rewind chunks");
        }
        memcpy(heldRewind.livePayload, chunks[0].data, sizeof(heldRewind.livePayload));
        captureVblank = get32(chunks[1].data);
        heldRewind.restores++;
        return 1;
    }
    if (!durationRestoreEnabled) notReached("stateRestoreChunks");
    durationRestoreCalls++;
    if (count != 2 || hwVSyncCount() != 420) notReached("unexpected duration restore count or live clock");
    const uint8_t* expected[] = {durationPayload, durationClock};
    for (int i = 0; i < count; i++) {
        if (chunks[i].tagLen != captureChunks[i].tagLen ||
            memcmp(chunks[i].tag, captureChunks[i].tag, chunks[i].tagLen) ||
            chunks[i].size != sizeof(durationClock) || memcmp(chunks[i].data, expected[i], chunks[i].size)) {
            notReached("unexpected duration restore chunk");
        }
    }
    captureVblank = get32(chunks[1].data);
    return 1;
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
    captureChunks = &chunk;
    captureCount = 1;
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
    captureChunks = NULL;
    captureCount = 0;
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

static int checkCaptureAfterReset(void) {
    static const uint8_t frames[][4] = {
        {1, 2, 3, 4},
        {5, 6, 7, 8},
        {9, 10, 11, 12},
        {21, 22, 23, 24},
        {25, 26, 27, 28},
    };
    static const uint32_t vblanks[] = {10, 12, 14, 30, 32};
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .size = sizeof(frames[0]),
    };
    rewindReset();
    CHECK(!packing.thread);
    captureChunks = &chunk;
    captureCount = 1;
    for (int i = 0; i < 3; i++) {
        chunk.data = frames[i];
        captureVblank = vblanks[i];
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK(stepBack());
    CHECK(img.valid && img.count == 1 && img.c[0].size == chunk.size);
    CHECK(!memcmp(img.c[0].data, frames[1], chunk.size));
    CHECK(img.meta.vblank == vblanks[1] && ring.count == 1);

    rewindReset();
    CHECK(!stepBack());
    chunk.data = frames[3];
    captureVblank = vblanks[3];
    rewindServe(REWIND_CAPTURE);
    rewindSettle();
    CHECK(img.valid && img.count == 1 && img.c[0].size == chunk.size);
    CHECK(!memcmp(img.c[0].data, frames[3], chunk.size));
    CHECK(img.meta.vblank == vblanks[3]);
    CHECK(!stepBack());

    chunk.data = frames[4];
    captureVblank = vblanks[4];
    rewindServe(REWIND_CAPTURE);
    rewindSettle();
    captureChunks = NULL;
    captureCount = 0;
    CHECK(stepBack());
    CHECK(img.valid && img.count == 1 && img.c[0].size == chunk.size);
    CHECK(img.c[0].tagLen == chunk.tagLen);
    CHECK(!memcmp(img.c[0].tag, chunk.tag, chunk.tagLen));
    CHECK(!memcmp(img.c[0].data, frames[3], chunk.size));
    CHECK(img.meta.vblank == vblanks[3]);
    CHECK(!stepBack());
    return 0;
}

static int checkSeparatedDeltaRuns(void) {
    /* Leave the middle 64-byte block unchanged and change the final byte. */
    static const uint8_t before[131] = {1, 2, [129] = 3, [130] = 4};
    static const uint8_t after[131] = {5, 6, [129] = 9, [130] = 10};
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .data = before, .size = sizeof(before),
    };
    rewindReset();
    CHECK(!packing.thread);
    captureChunks = &chunk;
    captureCount = 1;
    captureVblank = 10;
    rewindServe(REWIND_CAPTURE);
    rewindSettle();

    chunk.data = after;
    captureVblank = 12;
    rewindServe(REWIND_CAPTURE);
    CHECK(!pend.whole);
    rewindSettle();
    captureChunks = NULL;
    captureCount = 0;

    CHECK(ring.count == 1);
    CHECK(img.valid && img.count == 1 && img.c[0].size == sizeof(after));
    CHECK(!memcmp(img.c[0].data, after, sizeof(after)));
    CHECK(img.meta.vblank == 12);

    CHECK(stepBack());
    CHECK(img.valid && img.count == 1 && img.c[0].size == sizeof(before));
    CHECK(img.c[0].tagLen == chunk.tagLen);
    CHECK(!memcmp(img.c[0].tag, chunk.tag, chunk.tagLen));
    CHECK(!memcmp(img.c[0].data, before, sizeof(before)));
    CHECK(img.meta.vblank == 10);
    return 0;
}

static int checkChangedChunkSet(void) {
    static const uint8_t live[][4] = {
        {1, 2, 3, 4},
        {7, 8, 9, 10},
        {13, 14, 15, 16},
    };
    static const uint8_t extra[][2] = {{5, 6}, {11, 12}};
    static const uint32_t vblanks[] = {10, 12, 14};
    static const int counts[] = {2, 2, 1};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .size = sizeof(live[0])},
        {.tag = "test.extra", .tagLen = sizeof("test.extra") - 1, .size = sizeof(extra[0])},
    };
    rewindReset();
    imageFree(); /* Discard the earlier budget fixture's synthetic image charge. */
    CHECK(!packing.thread);
    captureChunks = chunks;
    for (int i = 0; i < 3; i++) {
        chunks[0].data = live[i];
        chunks[1].data = i < 2 ? extra[i] : NULL;
        captureCount = counts[i];
        captureVblank = vblanks[i];
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    captureChunks = NULL;
    captureCount = 0;

    /* The whole-image step restores the dropped chunk before the older
     * same-layout delta restores both chunks' earlier bytes. */
    for (int i = 2; i >= 0; i--) {
        if (i < 2) {
            CHECK(stepBack());
        }
        CHECK(img.valid && img.count == counts[i]);
        CHECK(img.meta.vblank == vblanks[i]);
        for (int j = 0; j < counts[i]; j++) {
            CHECK(img.c[j].tagLen == chunks[j].tagLen);
            CHECK(!memcmp(img.c[j].tag, chunks[j].tag, chunks[j].tagLen));
            CHECK(img.c[j].size == chunks[j].size);
            CHECK(!memcmp(img.c[j].data, j == 0 ? live[i] : extra[i], chunks[j].size));
        }
    }
    CHECK(!stepBack());
    return 0;
}

static int checkGrowingChunk(void) {
    static const uint8_t before[] = {1, 2, 3, 4};
    static const uint8_t grown[] = {1, 9, 3, 4, 5, 6};
    static const uint8_t after[] = {1, 9, 8, 4, 5, 7};
    static const uint8_t extra[] = {21, 22};
    const uint8_t* live[] = {before, grown, after};
    const size_t sizes[] = {sizeof(before), sizeof(grown), sizeof(after)};
    const uint32_t vblanks[] = {10, 12, 14};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1},
        {.tag = "test.extra", .tagLen = sizeof("test.extra") - 1, .data = extra, .size = sizeof(extra)},
    };
    rewindReset();
    CHECK(!packing.thread);
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i < 3; i++) {
        chunks[0].data = live[i];
        chunks[0].size = sizes[i];
        captureVblank = vblanks[i];
        rewindServe(REWIND_CAPTURE);
        if (i > 0) {
            CHECK(pend.active && !pend.whole);
        }
        rewindSettle();
        CHECK(ring.count == i);
    }
    captureChunks = NULL;
    captureCount = 0;

    /* Growth XORs the common prefix and records the old size with no tail.
     * The next capture compares all six bytes at the new size. */
    enum { recordHeader = 1 + 3 * 4, resizeOffset = recordHeader + sizeof(before) };
    static const uint8_t prefixXor[] = {0, 11, 0, 0};
    static const uint8_t grownXor[] = {0, 0, 11, 0, 0, 1};
    uint8_t raw[resizeOffset + recordHeader];
    const Step* growth = &ring.s[ring.head];
    CHECK(growth->rawSize == sizeof(raw));
    CHECK(stateUnpack(growth->packed, growth->packedSize, raw, growth->rawSize));
    CHECK(raw[0] == REC_XOR && get32(raw + 1) == 0 && get32(raw + 5) == 0);
    CHECK(get32(raw + 9) == sizeof(prefixXor));
    CHECK(!memcmp(raw + recordHeader, prefixXor, sizeof(prefixXor)));
    CHECK(raw[resizeOffset] == REC_RESIZE && get32(raw + resizeOffset + 1) == 0);
    CHECK(get32(raw + resizeOffset + 5) == sizeof(before) && get32(raw + resizeOffset + 9) == 0);

    const Step* latest = &ring.s[(ring.head + 1) % ring.cap];
    CHECK(latest->rawSize == recordHeader + sizeof(grownXor));
    CHECK(stateUnpack(latest->packed, latest->packedSize, raw, latest->rawSize));
    CHECK(raw[0] == REC_XOR && get32(raw + 1) == 0 && get32(raw + 5) == 0);
    CHECK(get32(raw + 9) == sizeof(grownXor));
    CHECK(!memcmp(raw + recordHeader, grownXor, sizeof(grownXor)));

    const int restored[] = {1, 0, 0};
    for (int i = 0; i < 3; i++) {
        CHECK(stepBack() == (i < 2));
        int frame = restored[i];
        CHECK(img.valid && img.count == 2 && img.meta.vblank == vblanks[frame]);
        for (int j = 0; j < 2; j++) {
            CHECK(img.c[j].tagLen == chunks[j].tagLen);
            CHECK(!memcmp(img.c[j].tag, chunks[j].tag, chunks[j].tagLen));
        }
        CHECK(img.c[0].size == sizes[frame] && img.c[1].size == sizeof(extra));
        CHECK(!memcmp(img.c[0].data, live[frame], sizes[frame]));
        CHECK(!memcmp(img.c[1].data, extra, sizeof(extra)));
    }
    CHECK(ring.count == 0 && ring.bytes == 0);
    return 0;
}

static int checkShrinkingChunk(void) {
    static const uint8_t before[] = {1, 2, 3, 4, 0xA5, 0x5A};
    static const uint8_t after[] = {1, 9, 3, 4};
    static const uint8_t extra[] = {21, 22};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .data = before, .size = sizeof(before)},
        {.tag = "test.extra", .tagLen = sizeof("test.extra") - 1, .data = extra, .size = sizeof(extra)},
    };
    rewindReset();
    CHECK(!packing.thread);
    captureChunks = chunks;
    captureCount = 2;
    captureVblank = 10;
    rewindServe(REWIND_CAPTURE);
    rewindSettle();

    chunks[0].data = after;
    chunks[0].size = sizeof(after);
    captureVblank = 12;
    rewindServe(REWIND_CAPTURE);
    CHECK(pend.active && !pend.whole);
    rewindSettle();
    captureChunks = NULL;
    captureCount = 0;

    CHECK(ring.count == 1);
    CHECK(img.valid && img.count == 2 && img.c[0].size == sizeof(after));
    CHECK(!memcmp(img.c[0].data, after, sizeof(after)));
    CHECK(img.meta.vblank == 12);

    /* Shrinking XORs the common prefix, then records the old size and the
     * removed tail bytes. */
    enum { recordHeader = 1 + 3 * 4, resizeOffset = recordHeader + sizeof(after), tail = 2 };
    static const uint8_t prefixXor[] = {0, 11, 0, 0};
    uint8_t raw[resizeOffset + recordHeader + tail];
    CHECK(sizeof(raw) == 32);
    const Step* shrink = &ring.s[ring.head];
    CHECK(shrink->rawSize == sizeof(raw));
    CHECK(stateUnpack(shrink->packed, shrink->packedSize, raw, shrink->rawSize));
    CHECK(raw[0] == REC_XOR && get32(raw + 1) == 0 && get32(raw + 5) == 0);
    CHECK(get32(raw + 9) == sizeof(prefixXor));
    CHECK(!memcmp(raw + recordHeader, prefixXor, sizeof(prefixXor)));
    CHECK(raw[resizeOffset] == REC_RESIZE && get32(raw + resizeOffset + 1) == 0);
    CHECK(get32(raw + resizeOffset + 5) == sizeof(before) && get32(raw + resizeOffset + 9) == tail);
    CHECK(raw[30] == 0xA5 && raw[31] == 0x5A);

    CHECK(stepBack());
    CHECK(img.valid && img.count == 2);
    for (int j = 0; j < 2; j++) {
        CHECK(img.c[j].tagLen == chunks[j].tagLen);
        CHECK(!memcmp(img.c[j].tag, chunks[j].tag, chunks[j].tagLen));
    }
    CHECK(img.c[0].size == sizeof(before));
    CHECK(!memcmp(img.c[0].data, before, sizeof(before)));
    CHECK(img.c[0].data[4] == 0xA5 && img.c[0].data[5] == 0x5A);
    CHECK(img.c[1].size == sizeof(extra));
    CHECK(!memcmp(img.c[1].data, extra, sizeof(extra)));
    CHECK(img.meta.vblank == 10);
    CHECK(ring.count == 0 && ring.bytes == 0);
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

static int checkIntervalResetAndDisable(void) {
    static const uint8_t frames[][4] = {{1, 2, 3, 4}, {1, 9, 3, 4}, {1, 9, 8, 4}};
    StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .data = frames[0], .size = sizeof(frames[0]),
    };
    RewindStats stats;
    rewindReset();
    imageFree();
    CHECK(cfg.interval == 2);
    buf.size = 0;
    put32(1);
    packStart((Meta){10, 0, 1});
    rewindStats(&stats);
    CHECK(ring.count == 1 && ring.bytes > 0 && stats.kept == 2 / 60.0);

    put32(2);
    packStart((Meta){12, 0, 1});
    /* The worker cannot collect its result into the ring. In sync mode,
     * leave the pack queued so the setter drains it synchronously. */
    if (packing.thread) {
        packKick();
        CHECK(packing.active);
    }
    CHECK(packing.hasDelta && ring.count == 1);
    rewindSetInterval(5);
    CHECK(ring.count == 0 && ring.bytes == 0);
    rewindStats(&stats); /* Drain anything the setter left behind. */
    CHECK(!packing.active && !packing.hasDelta);
    CHECK(ring.count == 0 && ring.bytes == 0 && stats.kept == 0);

    captureChunks = &chunk;
    captureCount = 1;
    captureVblank = 20;
    rewindServe(REWIND_CAPTURE);
    rewindSettle();
    CHECK(img.valid && img.meta.vblank == 20 && ring.count == 0);
    chunk.data = frames[1];
    captureVblank = 25;
    rewindServe(REWIND_CAPTURE);
    rewindSettle();
    captureChunks = NULL;
    captureCount = 0;
    rewindStats(&stats);
    CHECK(stats.interval == 5 && stats.kept == 5 / 60.0);
    CHECK(ring.count == 1 && ring.s[ring.head].meta.vblank == 20);

    rewindSetOn(1);
    captureChunks = &chunk;
    captureCount = 1;
    chunk.data = frames[2];
    captureVblank = 30;
    rewindServe(REWIND_CAPTURE);
    settlePixels(1); /* Settle the capture and queue its delta for packing. */
    CHECK(img.valid && img.count == 1 && img.bytes > 0 && img.c && img.refs);
    CHECK(img.meta.vblank == 30 && img.c[0].size == sizeof(frames[2]));
    CHECK(!memcmp(img.c[0].data, frames[2], sizeof(frames[2])));
    CHECK(ring.count == 1 && ring.bytes > 0);
    CHECK(packing.hasDelta && packing.d.size > 0 && !packing.active);
    /* Only the main thread collects the result. Sync mode leaves the delta
     * queued for the setter, while the worker may finish before it runs. */
    if (packing.thread) {
        packKick();
        CHECK(packing.active && packing.hasDelta);
    }
    rewindSetOn(0);
    CHECK(!cfg.on && !packing.active && !packing.hasDelta && !packing.step.packed);
    CHECK(!pend.active && !run.haveCapture && ring.count == 0 && ring.bytes == 0);
    CHECK(!img.valid && !img.count && !img.bytes && !img.c && !img.refs);

    rewindSetOn(1);
    CHECK(cfg.on && ring.count == 0 && ring.bytes == 0 && !img.valid);
    CHECK(!stepBack());
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

static int checkDurationCapRestore(void) {
    uint8_t payload[] = {0, 128, 3, 4};
    uint8_t clock[4] = {0};
    const StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .data = payload, .size = sizeof(payload)},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .data = clock, .size = sizeof(clock)},
    };
    rewindReset();
    CHECK(!packing.thread);
    rewindSetSeconds(5);
    rewindSetInterval(10);
    rewindSetLanes(1);
    rewindSetBudget(32);
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i <= 32; i++) {
        captureVblank = 100 + 10 * i;
        payload[0] = (uint8_t)i;
        payload[1] = (uint8_t)(128 + i);
        clock[0] = (uint8_t)captureVblank;
        clock[1] = (uint8_t)(captureVblank >> 8);
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
        if (i == 31) {
            CHECK(ring.count == 31 && ring.s[ring.head].meta.vblank == 100);
        }
    }
    CHECK(ring.count == 31 && ring.s[ring.head].meta.vblank == 110);
    CHECK(img.bytes + ring.bytes < (32u << 20));
    harness.parsed = 1;
    harness.count = 1;
    harness.next = 0;
    harness.at[0] = 420;
    harness.steps[0] = 32;
    durationRestoreEnabled = 1;
    durationRestoreCalls = 0;
    /* The live clock stays at 420 until the restore applies the clock chunk. */
    rewindServe(REWIND_BACK);
    durationRestoreEnabled = 0;
    CHECK(durationRestoreCalls == 1);
    CHECK(img.meta.vblank == 110 && hwVSyncCount() == 110 && run.lastCapture == 110);
    CHECK(ring.count == 0 && ring.bytes == 0);
    Meta boundary = img.meta;
    CHECK(!stepBack());
    CHECK(img.valid && img.count == 2 && img.meta.vblank == boundary.vblank);
    CHECK(img.meta.disc == boundary.disc && img.meta.dumpFrames == boundary.dumpFrames);
    CHECK(img.c[0].size == sizeof(durationPayload) && img.c[1].size == sizeof(durationClock));
    CHECK(!memcmp(img.c[0].data, durationPayload, sizeof(durationPayload)));
    CHECK(!memcmp(img.c[1].data, durationClock, sizeof(durationClock)));
    memset(&harness, 0, sizeof(harness));
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

/* Shortening the duration trims the oldest steps at once, without a capture;
 * the kept steps restore newest to oldest and the trimmed ones are gone. */
static int checkDurationShrinkRestore(void) {
    uint8_t payload[] = {0, 128, 3, 4};
    uint8_t clock[4] = {0};
    const StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .data = payload, .size = sizeof(payload)},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .data = clock, .size = sizeof(clock)},
    };
    rewindReset();
    CHECK(!packing.thread);
    rewindSetInterval(10);
    rewindSetSeconds(6);
    rewindSetLanes(1);
    rewindSetBudget(32);
    CHECK(maxSteps() == 37);
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i <= 34; i++) {
        captureVblank = 100 + 10 * i;
        payload[0] = (uint8_t)i;
        payload[1] = (uint8_t)(128 + i);
        clock[0] = (uint8_t)captureVblank;
        clock[1] = (uint8_t)(captureVblank >> 8);
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK(ring.count == 34 && ring.s[ring.head].meta.vblank == 100);
    CHECK(img.valid && img.count == 2 && img.meta.vblank == 440);
    CHECK(img.bytes + ring.bytes < (32u << 20));
    const uint8_t newestPayload[] = {34, 162, 3, 4};
    const uint8_t newestClock[] = {440 & 0xff, 440 >> 8, 0, 0};

    durationRestoreCalls = 0;
    rewindSetSeconds(5); /* stateRestoreChunks aborts here: durationRestoreEnabled is 0. */
    CHECK(durationRestoreCalls == 0);
    CHECK(maxSteps() == 31);
    CHECK(ring.count == 31 && ring.s[ring.head].meta.vblank == 130 && ring.bytes > 0);
    CHECK(img.valid && img.count == 2 && img.meta.vblank == 440);
    CHECK(img.c[0].size == sizeof(newestPayload) && !memcmp(img.c[0].data, newestPayload, sizeof(newestPayload)));
    CHECK(img.c[1].size == sizeof(newestClock) && !memcmp(img.c[1].data, newestClock, sizeof(newestClock)));

    for (int i = 33; i >= 3; i--) {
        uint32_t vblank = 100 + 10 * i;
        const uint8_t wantPayload[] = {(uint8_t)i, (uint8_t)(128 + i), 3, 4};
        const uint8_t wantClock[] = {(uint8_t)vblank, (uint8_t)(vblank >> 8), 0, 0};
        CHECK(stepBack());
        CHECK(img.valid && img.count == 2 && img.meta.vblank == vblank);
        CHECK(img.c[0].size == sizeof(wantPayload) && !memcmp(img.c[0].data, wantPayload, sizeof(wantPayload)));
        CHECK(img.c[1].size == sizeof(wantClock) && !memcmp(img.c[1].data, wantClock, sizeof(wantClock)));
    }
    /* 100, 110 and 120 were trimmed: the oldest reachable image is 130. */
    CHECK(ring.count == 0 && ring.bytes == 0);
    CHECK(!stepBack());
    CHECK(img.valid && img.count == 2 && img.meta.vblank == 130);
    CHECK(durationRestoreCalls == 0);
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

static int checkHeldRewindAtOldest(void) {
    static const uint8_t payloads[][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}};
    static const uint8_t clocks[][4] = {{100, 0, 0, 0}, {110, 0, 0, 0}};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .size = sizeof(payloads[0])},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .size = sizeof(clocks[0])},
    };
    rewindReset();
    CHECK(!packing.thread);
    rewindSetOn(1);
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i < 2; i++) {
        chunks[0].data = payloads[i];
        chunks[1].data = clocks[i];
        captureVblank = get32(clocks[i]);
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK(ring.count == 1);

    harness.parsed = 1; /* Keep XG_REWIND_AT inactive. */
    hold.read = 1;
    hold.at = captureVblank;
    hold.frames = 3;
    heldRewind.enabled = 1;
    captureVblank++;
    int request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_BACK);
    rewindServe(request);
    heldRewind.enabled = 0;

    CHECK(heldRewind.presented == 3 && heldRewind.pumps == 3 && heldRewind.pausedFrames == 3);
    CHECK(heldRewind.restores == 2 && ring.count == 0);
    static const int image[] = {1, 0, 0};
    static const int restores[] = {1, 2, 2};
    for (int i = 0; i < 3; i++) {
        CHECK(!memcmp(heldRewind.frames[i].payload, payloads[image[i]], sizeof(payloads[0])));
        CHECK(heldRewind.frames[i].vblank == get32(clocks[image[i]]));
        CHECK(heldRewind.frames[i].restores == restores[i]);
    }
    memset(&hold, 0, sizeof(hold));
    memset(&harness, 0, sizeof(harness));
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

static int checkHeldRewindPendingLateChunk(void) {
    static const uint8_t payloads[][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}};
    static const uint8_t clocks[][4] = {{100, 0, 0, 0}, {110, 0, 0, 0}};
    StateChunkRef chunks[] = {
        {.tag = "test.late", .tagLen = sizeof("test.late") - 1,
         .data = latePayload, .size = sizeof(latePayload), .late = 1},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .size = sizeof(clocks[0])},
    };
    rewindReset();
    rewindSetOn(1);
    memset(&heldRewind, 0, sizeof(heldRewind));
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i < 2; i++) {
        memset(latePayload, 0, sizeof(latePayload));
        pendingLatePayload = payloads[i];
        chunks[1].data = clocks[i];
        captureVblank = get32(clocks[i]);
        rewindServe(REWIND_CAPTURE);
        if (i == 0) rewindSettle();
    }
    CHECK(pend.active && pendingLatePayload == payloads[1]);

    /* A new capture cannot overwrite pixels that are still on the GPU.
     * An explicit rewind can wait for them and restore both images. */
    lateReady = 0;
    uint64_t captures = run.captures;
    captureVblank = 112;
    rewindServe(REWIND_CAPTURE);
    CHECK(pend.active && pendingLatePayload == payloads[1]);
    CHECK(run.captures == captures && run.lastCapture == 110);

    harness.parsed = 1;
    hold.read = 1;
    hold.at = ++captureVblank;
    hold.frames = 2;
    heldRewind.enabled = 1;
    int request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_BACK);
    rewindServe(request);
    heldRewind.enabled = 0;

    CHECK(heldRewind.presented == 2);
    CHECK(!memcmp(heldRewind.frames[0].payload, payloads[1], sizeof(latePayload)));
    CHECK(!memcmp(heldRewind.frames[1].payload, payloads[0], sizeof(latePayload)));
    CHECK(heldRewind.frames[0].restores == 1 && heldRewind.frames[1].restores == 2);
    CHECK(heldRewind.frames[0].vblank == 110 && heldRewind.frames[1].vblank == 100);
    CHECK(!pend.active && !pendingLatePayload);

    lateReady = 1;
    memset(&hold, 0, sizeof(hold));
    memset(&harness, 0, sizeof(harness));
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

static int checkHeldRewindDamagedStep(void) {
    static const uint8_t payloads[][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}};
    static const uint8_t clocks[][4] = {{100, 0, 0, 0}, {110, 0, 0, 0}};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .size = sizeof(payloads[0])},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .size = sizeof(clocks[0])},
    };
    rewindReset();
    rewindSetOn(1);
    memset(&heldRewind, 0, sizeof(heldRewind));
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i < 2; i++) {
        chunks[0].data = payloads[i];
        chunks[1].data = clocks[i];
        captureVblank = get32(clocks[i]);
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK((packing.thread != NULL) == !envTestFlag("XG_REWIND_PACK_SYNC"));
    CHECK(ring.count == 1 && !packing.active);
    Step* newest = &ring.s[ring.head];
    CHECK(newest->packedSize >= 8);
    memset(newest->packed, 0xff, 4); /* Invalid uncompressed block length. */

    harness.parsed = 1;
    hold.read = 1;
    hold.at = ++captureVblank;
    hold.frames = 3;
    heldRewind.enabled = 1;
    int request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_BACK);
    rewindServe(request);
    heldRewind.enabled = 0;

    CHECK(heldRewind.presented == 1 && heldRewind.restores == 1);
    CHECK(heldRewind.pumps == 1 && heldRewind.pausedFrames == 1);
    CHECK(heldRewind.notices == 1 && heldRewind.oldestNotices == 0);
    CHECK(!memcmp(heldRewind.frames[0].payload, payloads[1], sizeof(payloads[1])));
    CHECK(heldRewind.frames[0].vblank == get32(clocks[1]));
    CHECK(heldRewind.frames[0].restores == 1);
    CHECK(heldRewind.pauses == 1 && heldRewind.resumes == 1);
    CHECK(heldRewind.holdFramesAtResume == 1);
    CHECK(!run.active && run.lastCapture == get32(clocks[1]));
    CHECK(!img.valid && ring.count == 0);

    memset(&hold, 0, sizeof(hold));
    memset(&harness, 0, sizeof(harness));
    captureChunks = NULL;
    captureCount = 0;
    return 0;
}

static int checkCaptureAtDueVblank(void) {
    uint8_t payload = 0;
    const StateChunkRef chunk = {
        .tag = "test.live", .tagLen = sizeof("test.live") - 1,
        .data = &payload, .size = sizeof(payload),
    };
    rewindReset();
    CHECK(!packing.thread);
    rewindSetOn(1);
    rewindSetInterval(5);
    captureChunks = &chunk;
    captureCount = 1;
    dueCaptureEnabled = 1;
    /* Keep environment-driven rewind input out of the cadence check. */
    harness.parsed = 1;
    hold.read = 1;

    /* Start off the five-vblank grid to measure from the baseline capture. */
    captureVblank = 101;
    int request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_CAPTURE);
    rewindServe(request);
    rewindSettle();
    CHECK(run.lastCapture == 101);

    captureVblank = 105;
    request = rewindWanted(hwVSyncCount());
    CHECK(request == 0);
    CHECK(run.lastCapture == 101);

    captureVblank = 106;
    payload = 1;
    request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_CAPTURE);
    rewindServe(request);
    rewindSettle();
    CHECK(run.lastCapture == 106);

    hold.read = 0;
    harness.parsed = 0;
    dueCaptureEnabled = 0;
    captureChunks = NULL;
    captureCount = 0;
    captureVblank = 0;
    return 0;
}

/* Letting go of a held rewind restarts the capture cadence from the restored
 * clock: nothing at the restored moment itself, nothing early, then the next
 * capture exactly one interval later. */
static int checkCadenceAfterHeldRelease(void) {
    static const uint8_t payloads[][4] = {{11, 12, 13, 14}, {15, 16, 17, 18}, {19, 20, 21, 22}};
    static const uint8_t clocks[][4] = {{101, 0, 0, 0}, {108, 0, 0, 0}, {106, 0, 0, 0}};
    StateChunkRef chunks[] = {
        {.tag = "test.live", .tagLen = sizeof("test.live") - 1, .size = sizeof(payloads[0])},
        {.tag = "test.clock", .tagLen = sizeof("test.clock") - 1, .size = sizeof(clocks[0])},
    };
    rewindReset();
    CHECK(!packing.thread);
    rewindSetOn(1);
    rewindSetInterval(5);
    memset(&heldRewind, 0, sizeof(heldRewind));
    captureChunks = chunks;
    captureCount = 2;
    for (int i = 0; i < 2; i++) {
        chunks[0].data = payloads[i];
        chunks[1].data = clocks[i];
        captureVblank = get32(clocks[i]);
        rewindServe(REWIND_CAPTURE);
        rewindSettle();
    }
    CHECK(ring.count == 1 && run.lastCapture == 108);

    harness.parsed = 1; /* Keep XG_REWIND_AT inactive. */
    hold.read = 1;
    hold.at = 109;
    hold.frames = 2;
    heldRewind.enabled = 1;
    dueCaptureEnabled = 1;
    captureVblank = 109;
    int request = rewindWanted(hwVSyncCount());
    CHECK(request == REWIND_BACK);
    rewindServe(request);
    heldRewind.enabled = 0;

    CHECK(heldRewind.presented == 2 && heldRewind.restores == 2);
    CHECK(heldRewind.frames[0].vblank == 108 && heldRewind.frames[1].vblank == 101);
    CHECK(ring.count == 0 && hold.frames == 0);
    CHECK(hwVSyncCount() == 101 && run.lastCapture == 101);

    /* The release itself requests nothing, and no capture comes early. */
    CHECK(rewindWanted(101) == 0);
    captureVblank = 105;
    CHECK(rewindWanted(105) == 0);
    CHECK(run.lastCapture == 101);

    captureVblank = 106;
    chunks[0].data = payloads[2];
    chunks[1].data = clocks[2];
    request = rewindWanted(106);
    CHECK(request == REWIND_CAPTURE);
    rewindServe(request);
    rewindSettle();
    CHECK(run.lastCapture == 106 && img.meta.vblank == 106);

    memset(&hold, 0, sizeof(hold));
    memset(&harness, 0, sizeof(harness));
    memset(&heldRewind, 0, sizeof(heldRewind));
    dueCaptureEnabled = 0;
    captureChunks = NULL;
    captureCount = 0;
    captureVblank = 0;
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
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkChangedChunkSet()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkGrowingChunk()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkShrinkingChunk()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkCaptureAfterReset()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkSeparatedDeltaRuns()) return 1;
    if (checkIntervalResetAndDisable()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkDurationCapRestore()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkDurationShrinkRestore()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkHeldRewindAtOldest()) return 1;
    if (checkHeldRewindPendingLateChunk()) return 1;
    if (checkHeldRewindDamagedStep()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkCaptureAtDueVblank()) return 1;
    if (envTestFlag("XG_REWIND_PACK_SYNC") && checkCadenceAfterHeldRelease()) return 1;
    rewindReset();
    /* Shutdown may encounter a just-started job and is idempotent before
     * SDL_Quit; the registered exit handler will run once more afterward. */
    packStart((Meta){401, 0, 1});
    rewindShutdown(); rewindShutdown();
    SDL_Quit();
    printf("Rewind packing: %d checks passed\n", checks);
    return 0;
}
