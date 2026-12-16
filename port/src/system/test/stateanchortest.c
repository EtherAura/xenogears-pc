/* Exact saves use the newest usable anchor after a rewind or a raw load. */
#include "../env.h"

/* Keep the anchor settings independent of the process environment. */
#define envFlagOr(name, def) (def)
#define envText(name) NULL
#undef envTestFlag
#define envTestFlag(name) 0
#include "../stateanchor.c"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static const uint8_t readyBody[] = {0xa1, 0xa2, 0xa3};
static const uint8_t pendingBody[] = {0xb1, 0, 0};
static const uint8_t completedBody[] = {0xb1, 0xb2, 0xb3};
static const uint8_t postWrapBody[] = {0xd1, 0xd2, 0xd3};
static uint8_t storedBody[] = {0xc1, 0xc2};
static uint32_t vblank;
static int storedReads;
static uint8_t* owedBody;
static int captureFails; /* checkFailedCapture makes stateCaptureLate fail */
static int wideFallback;
static int capturedWideFull;
static int overwriteWrittenBody;
static struct {
    int calls;
    StateHeader header;
    size_t size;
    uint8_t bytes[sizeof readyBody];
    uint8_t* body;
} written;

int stateCaptureLate(uint8_t** body, size_t* cap, size_t* size, int wideFull, char* why, size_t whySize) {
    capturedWideFull = wideFull;
    if (captureFails) { /* (before the vblank 200 branch: no body is left owed) */
        snprintf(why, whySize, "forced failure");
        return 0;
    }
    if (*cap < sizeof readyBody) {
        uint8_t* buffer = realloc(*body, sizeof readyBody);
        if (buffer == NULL) {
            snprintf(why, whySize, "out of memory");
            return 0;
        }
        *body = buffer;
        *cap = sizeof readyBody;
    }
    *size = sizeof readyBody;
    const uint8_t* captured = readyBody;
    if (vblank == 200) captured = pendingBody;
    if (vblank == 2) captured = postWrapBody;
    memcpy(*body, captured, *size);
    owedBody = vblank == 200 ? *body : NULL;
    return 1;
}

int stateLateBodyOwed(void) { return owedBody != NULL; }

void stateLateBodyFinish(void) {
    if (owedBody != NULL) {
        memcpy(owedBody, completedBody, sizeof completedBody);
        owedBody = NULL;
    }
}

void stateLateFinish(void) { stateLateBodyFinish(); }

void stateFillHeader(StateHeader* h, size_t bodySize, const uint8_t* body) {
    *h = (StateHeader){.vblank = vblank, .bodySize = bodySize};
}

void stateWriteExact(const char* path, int slot, int sync, const StateHeader* safe, uint8_t* body, size_t size,
                     uint64_t t0) {
    written.calls++;
    written.header = *safe;
    written.size = size;
    CHECK(body != NULL);
    if (overwriteWrittenBody) {
        written.body = body;
        CHECK(written.body != anchor.ready.body);
        if (body == anchor.ready.body) return;
    }
    if (body != NULL && size <= sizeof written.bytes) memcpy(written.bytes, body, size);
    if (overwriteWrittenBody && body != NULL) {
        /* Keep the overwrite observable even when the compiler sees the free. */
        volatile uint8_t* bytes = body;
        for (size_t i = 0; i < size; i++) bytes[i] = 0xEE;
    }
    free(body);
}

unsigned int hwVSyncCount(void) { return vblank; }
static double idleSeconds = 1.0; /* the cadence checks advance it between safe points */
double hwIdleSeconds(void) { return idleSeconds; }
int hwSteppedClock(void) { return 1; }
int stateAvailable(const char** why) { return 1; }
int wideStateNeedsFallback(void) { return wideFallback; }
static int portableOn = 1; /* checkPortableOff turns it off */
int statePortableOn(void) { return portableOn; }
int stateLogOn(void) { return 0; }

const uint8_t* stateBuildId(void) {
    static const uint8_t id[16] = {0};
    return id;
}

int stateFileImageStored(const StateFileImage* f, StateHeader* h, uint8_t** body, char* why, size_t whySize) {
    storedReads++;
    if (f->bytes == NULL || (*body = malloc(f->size)) == NULL) {
        snprintf(why, whySize, "stored body unavailable");
        return 0;
    }
    memcpy(*body, f->bytes, f->size);
    *h = f->header;
    h->bodySize = f->size;
    return 1;
}

#if XG_TEST_HOOKS
uint8_t* stateCaptureBeside(size_t* size, uint32_t flags) {
    *size = 0;
    return NULL;
}
#endif

static void takeRewindAnchors(uint32_t first, uint32_t second, int bodyOwed) {
    stateAnchorDrop();
    owedBody = NULL;
    memset(&written, 0, sizeof written);

    vblank = first;
    stateAnchorTake();
    CHECK(!stateLateBodyOwed());
    vblank = second;
    /* Taking B promotes A to ready. B can still owe its body. */
    stateAnchorTake();
    CHECK(stateLateBodyOwed() == bodyOwed);
}

static void rewindTo(uint32_t destination) {
    takeRewindAnchors(100, 200, 1);
    vblank = destination;
    stateAnchorRewound(vblank);
}

static void checkWraparoundRewinds(void) {
    const uint32_t preWrap = UINT32_MAX - 2;
    const uint32_t postWrap = 2;

    takeRewindAnchors(preWrap, postWrap, 0);
    vblank = UINT32_MAX - 1;
    stateAnchorRewound(vblank);
    CHECK(anchor.ready.valid);
    CHECK(!anchor.next.valid);
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == preWrap);
    CHECK(written.header.bodySize == sizeof readyBody);
    CHECK(written.size == sizeof readyBody);
    CHECK(memcmp(written.bytes, readyBody, sizeof readyBody) == 0);

    takeRewindAnchors(preWrap, postWrap, 0);
    vblank = 3;
    stateAnchorRewound(vblank);
    CHECK(anchor.ready.valid);
    CHECK(anchor.next.valid);
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == postWrap);
    CHECK(written.header.bodySize == sizeof postWrapBody);
    CHECK(written.size == sizeof postWrapBody);
    CHECK(memcmp(written.bytes, postWrapBody, sizeof postWrapBody) == 0);
}

static void checkWideFallback(void) {
    const uint32_t captureVblank = 100;

    for (int fallback = 0; fallback <= 1; fallback++) {
        stateAnchorDrop();
        memset(&written, 0, sizeof written);
        wideFallback = fallback;
        capturedWideFull = -1;
        vblank = captureVblank;
        stateAnchorTake();
        CHECK(capturedWideFull == fallback);

        /* An exact save must use the fallback value from the capture. */
        wideFallback = !fallback;
        vblank++;
        CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
        CHECK(written.calls == 1);
        CHECK(written.header.flags == (STATE_FLAG_PORTABLE | (fallback ? STATE_FLAG_WIDE_FULL : 0)));
        CHECK(written.header.vblank == captureVblank);
        CHECK(written.header.bodySize == sizeof readyBody);
        CHECK(written.size == sizeof readyBody);
        CHECK(memcmp(written.bytes, readyBody, sizeof readyBody) == 0);
    }

    stateAnchorDrop();
    wideFallback = 0;
    capturedWideFull = 0;
    memset(&written, 0, sizeof written);
}

static void checkConsecutiveExactSaves(void) {
    const uint32_t captureVblank = 100;
    const uint32_t previousVblank = vblank;

    stateAnchorDrop();
    owedBody = NULL;
    memset(&written, 0, sizeof written);

    vblank = captureVblank;
    stateAnchorTake();
    CHECK(!stateLateBodyOwed());
    vblank++;
    overwriteWrittenBody = 1;
    for (int save = 1; save <= 2; save++) {
        CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
        CHECK(written.calls == save);
        CHECK(written.size == sizeof readyBody);
        CHECK(memcmp(written.bytes, readyBody, sizeof readyBody) == 0);
        CHECK(written.header.vblank == captureVblank);
        CHECK(written.header.bodySize == sizeof readyBody);
        CHECK(anchor.ready.valid);
        CHECK(anchor.ready.body != NULL && anchor.ready.size == sizeof readyBody &&
              memcmp(anchor.ready.body, readyBody, sizeof readyBody) == 0);
    }

    overwriteWrittenBody = 0;
    stateAnchorDrop();
    owedBody = NULL;
    memset(&written, 0, sizeof written);
    vblank = previousVblank;
}

static void checkRawLoads(void) {
    StateFileImage file = {
        .bytes = storedBody,
        .size = sizeof storedBody,
        .header = {.flags = STATE_FLAG_PORTABLE | STATE_FLAG_WIDE_FULL, .vblank = 250},
        .trusted = 1,
    };
    memcpy(file.header.buildId, stateBuildId(), sizeof file.header.buildId);

    rewindTo(200);
    vblank = file.header.vblank + 1;
    stateAnchorSafePoint();
    CHECK(!stateAnchorBetween());
    stateAnchorFromFile(&file, 1);
    CHECK(stateAnchorBetween());
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == file.header.vblank);
    CHECK(written.header.flags == (STATE_FLAG_PORTABLE | STATE_FLAG_WIDE_FULL));
    CHECK(written.size == sizeof storedBody);
    CHECK(memcmp(written.bytes, storedBody, sizeof storedBody) == 0);

    vblank = file.header.vblank;
    stateAnchorFromFile(&file, 0);
    for (uint32_t elapsed = 0; elapsed <= SAFE_NEAR; elapsed++, vblank++) {
        CHECK(!stateAnchorBetween());
    }
    CHECK(stateAnchorBetween());

    StateFileImage untrusted = file, foreign = file, nonportable = file, unreadable = file;
    untrusted.trusted = 0;
    foreign.header.buildId[0] ^= 1;
    nonportable.header.flags &= ~STATE_FLAG_PORTABLE;
    unreadable.bytes = NULL;
    const StateFileImage* rejected[] = {&untrusted, &foreign, &nonportable, &unreadable};
    for (size_t i = 0; i < sizeof rejected / sizeof rejected[0]; i++) {
        stateAnchorFromFile(&file, 1);
        CHECK(stateAnchorBetween());
        CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
        int previousWrites = written.calls;
        int previousReads = storedReads;
        stateAnchorFromFile(rejected[i], 1);
        CHECK(storedReads - previousReads == (rejected[i] == &unreadable));
        CHECK(!stateAnchorBetween());
        CHECK(stateAnchorSaveExact("unused", 0, 1) == 0);
        CHECK(written.calls == previousWrites);
    }
}

/* anchorDue through stateAnchorSafePoint. The idle gate compares the idle time gained since the previous safe point
 * (anchorDue keeps hwIdleSeconds at each one), so each check sets the idle clock before the safe point it judges.
 * hwSteppedClock is 1 here: the anchor's cost counts as 0 and the threshold is 0.001 s. */
static void checkCadence(void) {
    const uint32_t take = 1000; /* (not 200, where stateCaptureLate leaves the body owed) */

    /* No anchor yet (stateAnchorDrop clears anchor.any): due at once, with or without idle time. */
    stateAnchorDrop();
    CHECK(!anchor.any);
    idleSeconds = 0.0;
    vblank = take;
    CHECK(stateAnchorSafePoint() == 1);
    CHECK(stateAnchorSafePoint() == 1);

    stateAnchorTake();
    CHECK(anchor.any && anchor.tried == take);

    /* Within ANCHOR_EVERY of the take: never, however much idle time a frame had. */
    for (vblank = take; vblank < take + ANCHOR_EVERY; vblank++) {
        idleSeconds += 1.0;
        CHECK(stateAnchorSafePoint() == 0);
    }

    /* From ANCHOR_EVERY to ANCHOR_LATEST: held back by frames with too little idle time, none or 0.0009 s. The
     * idle time gained before ANCHOR_EVERY (above) does not count: only the gain since the previous safe point. */
    for (vblank = take + ANCHOR_EVERY; vblank < take + ANCHOR_LATEST; vblank++) {
        CHECK(stateAnchorSafePoint() == 0);
    }
    vblank = take + ANCHOR_EVERY;
    idleSeconds = 0.0;
    CHECK(stateAnchorSafePoint() == 0); /* (idle went back: a negative gain) */
    idleSeconds = 0.0009;
    CHECK(stateAnchorSafePoint() == 0);
    vblank = take + ANCHOR_LATEST - 1;
    CHECK(stateAnchorSafePoint() == 0);

    /* ANCHOR_LATEST: due with no idle time at all. */
    vblank = take + ANCHOR_LATEST;
    CHECK(stateAnchorSafePoint() == 1);
    vblank = take + ANCHOR_LATEST + 1;
    CHECK(stateAnchorSafePoint() == 1);

    /* ANCHOR_EVERY with 0.001 s gained since the previous safe point (exact in binary from 0.0): due. */
    vblank = take + ANCHOR_EVERY;
    idleSeconds = 0.0;
    CHECK(stateAnchorSafePoint() == 0);
    idleSeconds = 0.001;
    CHECK(stateAnchorSafePoint() == 1);
    /* ... and once the gain is spent, the next safe point with none holds it back again. */
    CHECK(stateAnchorSafePoint() == 0);
    idleSeconds += 1.0;
    vblank = take + ANCHOR_LATEST - 1;
    CHECK(stateAnchorSafePoint() == 1);

    /* A new take restarts the count. */
    vblank = take + 700;
    stateAnchorTake();
    vblank = take + 700 + ANCHOR_EVERY - 1;
    idleSeconds += 1.0;
    CHECK(stateAnchorSafePoint() == 0);
    vblank = take + 700 + ANCHOR_EVERY;
    idleSeconds += 1.0;
    CHECK(stateAnchorSafePoint() == 1);

    stateAnchorDrop();
    idleSeconds = 1.0; /* the other checks' constant */
}

/* Portable slots off (statePortableOn 0): no anchor, so a slot save between safe points waits for a safe point
 * rather than writing an anchor no other build can use. anchor.on caches the gate; 0 makes anchorOn read it again. */
static void checkPortableOff(void) {
    StateFileImage file = {
        .bytes = storedBody,
        .size = sizeof storedBody,
        .header = {.flags = STATE_FLAG_PORTABLE | STATE_FLAG_WIDE_FULL, .vblank = 250},
        .trusted = 1,
    };
    memcpy(file.header.buildId, stateBuildId(), sizeof file.header.buildId);

    portableOn = 0;
    stateAnchorDrop();
    anchor.on = 0;
    owedBody = NULL;
    memset(&written, 0, sizeof written);

    vblank = 1000; /* (not 200, where stateCaptureLate leaves the body owed) */
    CHECK(stateAnchorSafePoint() == 0);
    CHECK(anchor.on == -1);
    CHECK(!stateAnchorBetween());
    /* An anchor taken all the same (the caller takes one only when stateAnchorSafePoint says so) is not held. */
    stateAnchorTake();
    vblank += SAFE_NEAR + 1;
    CHECK(!stateAnchorBetween());

    int previousReads = storedReads;
    vblank = file.header.vblank + 1;
    stateAnchorFromFile(&file, 1);
    CHECK(storedReads == previousReads);
    CHECK(!stateAnchorBetween());
    stateAnchorFromFile(&file, 0);
    CHECK(storedReads == previousReads);
    vblank = file.header.vblank + SAFE_NEAR + 1;
    CHECK(!stateAnchorBetween());
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 0);
    CHECK(written.calls == 0);

    stateAnchorDrop();
    portableOn = 1;
    anchor.on = 0;
}

/* A failed anchor capture (stateAnchorTake's failure branch): the ready anchor promoted just before stays, so a save
 * between safe points still has one, and the retry waits ANCHOR_EVERY from the failing vblank, not every frame. */
static void checkFailedCapture(void) {
    stateAnchorDrop();
    owedBody = NULL;
    memset(&written, 0, sizeof written);

    vblank = 100;
    stateAnchorTake();
    CHECK(anchor.next.valid && anchor.tried == 100);
    captureFails = 1;
    vblank = 200;
    /* Taking at 200 promotes 100 to ready, then the capture fails. */
    stateAnchorTake();
    captureFails = 0;
    CHECK(!stateLateBodyOwed());
    CHECK(!anchor.next.valid);
    CHECK(anchor.ready.valid && anchor.ready.header.vblank == 100);
    CHECK(anchor.any && anchor.tried == 200);

    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == 100);
    CHECK(written.header.flags & STATE_FLAG_PORTABLE);
    CHECK(written.size == sizeof readyBody);
    CHECK(memcmp(written.bytes, readyBody, sizeof readyBody) == 0);

    /* With idle time each frame: not due before 200 + ANCHOR_EVERY (from 100 it would be due at 160), due at it. */
    for (vblank = 200; vblank < 200 + ANCHOR_EVERY; vblank++) {
        idleSeconds += 1.0;
        CHECK(stateAnchorSafePoint() == 0);
    }
    CHECK(vblank == 260);
    idleSeconds += 1.0;
    CHECK(stateAnchorSafePoint() == 1);

    stateAnchorDrop();
    owedBody = NULL;
    memset(&written, 0, sizeof written);
    idleSeconds = 1.0; /* the other checks' constant */
}

int main(void) {
    checkWideFallback();
    checkConsecutiveExactSaves();
    checkCadence();
    checkFailedCapture();

    rewindTo(150);
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == 100);
    CHECK(written.header.flags & STATE_FLAG_PORTABLE);
    CHECK(written.size == sizeof readyBody);
    CHECK(memcmp(written.bytes, readyBody, sizeof readyBody) == 0);

    rewindTo(200);
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 1);
    CHECK(written.calls == 1);
    CHECK(written.header.vblank == 200);
    CHECK(written.header.flags & STATE_FLAG_PORTABLE);
    CHECK(written.size == sizeof completedBody);
    CHECK(memcmp(written.bytes, completedBody, sizeof completedBody) == 0);

    rewindTo(50);
    CHECK(stateAnchorSaveExact("unused", 0, 1) == 0);
    CHECK(written.calls == 0);

    checkWraparoundRewinds();
    checkRawLoads();
    checkPortableOff();

    stateAnchorDrop();
    free(anchor.ready.body);
    free(anchor.next.body);
    printf(failures ? "stateanchortest: %d FAILED\n" : "stateanchortest: ok\n", failures);
    return failures != 0;
}
