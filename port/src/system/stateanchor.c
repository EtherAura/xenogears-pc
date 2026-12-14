/*
 * Save states: the anchor (savestate_internal.h).
 *
 * A slot must load in other builds, and another build can only take a state up at a safe point
 * (it has no use for this build's stack). Between safe points (a movie, a battle event, a
 * prompt: seconds to minutes) a save would have to wait for the next one. Instead the game
 * keeps the state of the last safe point it passed, the anchor, and a slot saved between safe
 * points is written at once as two states (statefile.h STATE_FLAG_EXACT): the anchor, portable
 * as any slot, and the moment of the save, which this build loads. Another build loads the
 * anchor: a little earlier, never later than the save, so nothing the player did after asking
 * is in it.
 *
 * The anchor is taken at a safe point (stateSafePark) about once a second, as a rewind
 * capture is: the game parked for a copy of its memory, the pixels only the device has copied
 * behind the frame (xgStateLate) and in place by the next one, the clock going on. It is taken
 * beside rewind's captures, neither waiting for the other (stateAnchorTake). It costs a
 * few milliseconds of the game thread, so it is taken only after a frame that had that much
 * idle time (hwIdleSeconds), and at the latest every ANCHOR_LATEST vblanks. A raw load takes
 * the loaded slot's own (the game may be put back between safe points); a converted load
 * leaves none; a rewind keeps it while it is still in the past; a restart drops it. Without
 * one (before the first safe point of a run, or after a converted load until the next) a slot
 * save waits for a safe point as it always did. XG_STATE_ANCHOR=0 turns it off.
 */

#include "savestate.h"
#include "savestate_internal.h"
#include "env.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "statecodec.h"
#include "stateimage.h"
#include "stateportable.h"
#include "system.h"

#define ANCHOR_EVERY 60   /* vblanks between two */
#define ANCHOR_LATEST 600 /* ... at most, when no frame has had the room */
#define SAFE_NEAR 6       /* a safe point within this many vblanks: a save waits for the next one */

/* The last safe point's state, as a portable save takes it. */
typedef struct {
    uint8_t* body;
    size_t size, cap;
    StateHeader header; /* without the body's hash: the save that writes it hashes its copy */
    uint32_t flags;     /* STATE_FLAG_PORTABLE, and STATE_FLAG_WIDE_FULL as taken */
    int valid;
} Anchor;

static struct {
    Anchor ready; /* whole */
    Anchor next;  /* the latest, perhaps still owed its device pixels (stateLateBodyOwed); then ready
                   * (anchorSettle) */
    int any;      /* one was taken or tried at vblank `tried` */
    uint32_t tried;
    int safeSeen; /* a safe point was passed at vblank lastSafe, in the timeline the game is in */
    uint32_t lastSafe;
    double idleAt; /* hwIdleSeconds at the last safe point */
    double cost;   /* taking one, seconds of the game thread (a running mean) */
    int on;        /* 0 unknown, 1 on, -1 off */
} anchor = {.cost = 0.003};

int stateAnchorEnabled(void) {
#ifdef XG_PORTABLE_SLOTS_OFF
    return 0;
#else
    if (anchor.on == 0) {
        anchor.on = !envFlagOr("XG_STATE_ANCHOR", 1) || envText("XG_SLOWDOWN") != NULL || !statePortableOn() ? -1 : 1;
    }
    return anchor.on > 0;
#endif
}

#if XG_TEST_HOOKS
/* XG_TEST_STATE_ANCHOR_CHECK: each anchor against a capture made the plain way at the same park (every byte copied
 * where it is listed, the device read on the spot), which leaves what is still in flight as it is, the anchor's own
 * pixels and a rewind capture's (stateCaptureBeside). The anchor's own way (its chunks copied together after the
 * walk, the device's pixels put in later, beside rewind's) must give the same body. They are compared once the
 * anchor is whole (anchorSettle: when the next one is taken, or a save takes it), as a run without the check
 * has it. A line for each that differs, and the count at the end. */
static struct {
    uint8_t* plain; /* the plain capture at the park of the anchor not yet whole */
    size_t size;
    uint32_t vblank;
    int said, checked, differed;
} anchorTruth;
static void anchorCheckSay(void) {
    fprintf(stderr, "state: anchor check: %d anchors, %d differ from a plain capture\n", anchorTruth.checked,
            anchorTruth.differed);
}
static void anchorCheckTake(uint32_t vblank, int wideFull) {
    free(anchorTruth.plain); /* (the one of an anchor dropped before it was whole: a load, a rewind) */
    anchorTruth.plain = stateCaptureBeside(&anchorTruth.size, wideFull ? STATE_FLAG_WIDE_FULL : 0);
    anchorTruth.vblank = vblank;
    if (!anchorTruth.said) {
        anchorTruth.said = 1;
        atexit(anchorCheckSay);
    }
}
static void anchorCheckWhole(const uint8_t* body, size_t size, uint32_t vblank) {
    if (anchorTruth.plain == NULL || anchorTruth.vblank != vblank) return;
    StateChunkIter ia, ib;
    StateChunk ca, cb;
    stateChunkBegin(&ia, body, size);
    stateChunkBegin(&ib, anchorTruth.plain, anchorTruth.size);
    int differ = size != anchorTruth.size, said = 0;
    for (;;) {
        int ha = stateChunkNext(&ia, &ca), hb = stateChunkNext(&ib, &cb);
        if (!ha || !hb) {
            differ |= ha != hb;
            break;
        }
        if (ca.tagLen != cb.tagLen || memcmp(ca.tag, cb.tag, (size_t)ca.tagLen) != 0 || ca.size != cb.size ||
            memcmp(ca.data, cb.data, ca.size) != 0) {
            differ = 1;
            if (said++ < 6) {
                fprintf(stderr, "state: anchor check at vblank %u: %.*s differs (%zu and %zu bytes)\n", vblank,
                        ca.tagLen, (const char*)ca.tag, ca.size, cb.size);
            }
        }
    }
    anchorTruth.checked++;
    anchorTruth.differed += differ;
    free(anchorTruth.plain);
    anchorTruth.plain = NULL;
}
#endif

/* The latest anchor made whole. */
static void anchorSettle(void) {
    if (anchor.next.valid && !stateLateBodyOwed()) {
        Anchor was = anchor.ready;
        anchor.ready = anchor.next;
        anchor.next = was; /* its buffer, for the next one */
        anchor.next.valid = 0;
#if XG_TEST_HOOKS
        anchorCheckWhole(anchor.ready.body, anchor.ready.size, anchor.ready.header.vblank);
#endif
    }
}

/* The game is on another timeline (a restart, a load): its anchors are not this one's past. */
void stateAnchorDrop(void) {
    anchor.ready.valid = anchor.next.valid = 0;
    anchor.any = 0;
    anchor.safeSeen = 0;
}

/* The game went back to vblank `now` (a rewind): the anchors taken after it are its future. */
void stateAnchorRewound(uint32_t now) {
    if (anchor.next.valid && (int32_t)(now - anchor.next.header.vblank) < 0) {
        anchor.next.valid = 0;
    }
    if (anchor.ready.valid && (int32_t)(now - anchor.ready.header.vblank) < 0) {
        anchor.ready.valid = 0;
    }
    anchor.any = 0;
    anchor.safeSeen = 0; /* (the game may be between safe points there) */
}

/* Whether an anchor is there. */
static int anchorHeld(void) {
    return stateAnchorEnabled() && (anchor.ready.valid || anchor.next.valid);
}

/* At a safe point: whether to take the anchor now. */
static int anchorDue(void) {
    double idle = hwIdleSeconds();
    double had = idle - anchor.idleAt; /* the frame before's idle time */
    anchor.idleAt = idle;
    if (!stateAnchorEnabled() || !stateAvailable(NULL)) {
        return 0;
    }
    if (anchor.any) {
        int32_t since = (int32_t)(hwVSyncCount() - anchor.tried);
        if (since >= 0 && since < ANCHOR_EVERY) {
            return 0;
        }
        /* Its cost is real time; the stepped clock's frames (the state tools' runs) are judged by their
         * virtual time alone, so the anchor falls on the same vblanks in every run however loaded the host. */
        double cost = hwSteppedClock() ? 0.0 : anchor.cost;
        if (since >= 0 && since < ANCHOR_LATEST && had < 2 * cost + 0.001) {
            return 0; /* a frame with no room for it: a later one */
        }
    }
    return 1;
}

void stateAnchorTake(void) {
    uint64_t t0 = SDL_GetTicksNS();
    /* The anchor before's pixels (long done). A rewind capture still owed its own is left as it is: the two
     * kinds' device copies, their queues and VRAM's copies aside are apart (vk.c's late sets, savestate.c's late
     * reads, vram.c's snapshot), so nothing of rewind's is completed or waited for here. With them shared the
     * anchor had that capture completed first, its pack worker's job waited for: 4 ms of the game thread at
     * each anchor, 8x on an RTX 3070 Ti with rewind on, twice the anchor's own capture (xg-x0kf). */
    stateLateBodyFinish();
    anchorSettle();
    Anchor* a = &anchor.next;
    int wideFull = wideStateNeedsFallback() != 0;
    char why[256];
    if (!stateCaptureLate(&a->body, &a->cap, &a->size, wideFull, why, sizeof why)) {
        a->valid = 0;
        anchor.any = 1;
        anchor.tried = hwVSyncCount();
        fprintf(stderr, "state: no anchor at vblank %u: %s\n", hwVSyncCount(), why);
        return;
    }
    stateFillHeader(&a->header, a->size, NULL);
    a->flags = STATE_FLAG_PORTABLE | (wideFull ? STATE_FLAG_WIDE_FULL : 0);
    a->valid = 1;
    anchor.any = 1;
    anchor.tried = a->header.vblank;
    double took = (double)(SDL_GetTicksNS() - t0) * 1e-9;
    anchor.cost += (took - anchor.cost) / 8.0;
#if XG_TEST_HOOKS
    if (envTestFlag("XG_TEST_STATE_ANCHOR_CHECK")) anchorCheckTake(a->header.vblank, wideFull);
#endif
    if (stateLogOn()) {
        fprintf(stderr, "state: anchor at vblank %u: %zu bytes in %.2f ms%s\n", a->header.vblank, a->size, took * 1e3,
                stateLateBodyOwed() ? " (device pixels to come)" : "");
    }
}

void stateAnchorFromFile(const StateFileImage* file, int exact) {
    StateHeader h;
    uint8_t* body = NULL;
    char why[200];
    stateAnchorDrop();
    if (!stateAnchorEnabled() || !file->trusted || !(file->header.flags & STATE_FLAG_PORTABLE) ||
        memcmp(file->header.buildId, stateBuildId(), 16) != 0 ||
        !stateFileImageStored(file, &h, &body, why, sizeof why)) {
        return;
    }
    free(anchor.ready.body);
    memset(&anchor.ready, 0, sizeof anchor.ready);
    anchor.ready.body = body;
    anchor.ready.size = anchor.ready.cap = (size_t)h.bodySize;
    anchor.ready.header = h;
    anchor.ready.flags = h.flags & (STATE_FLAG_PORTABLE | STATE_FLAG_WIDE_FULL);
    anchor.ready.valid = 1;
    if (!exact) {
        anchor.safeSeen = 1; /* the game is at that safe point */
        anchor.lastSafe = h.vblank;
    }
}

/* A safe point passed (stateSafePark): whether to take the anchor at it. */
int stateAnchorSafePoint(void) {
    anchor.safeSeen = 1;
    anchor.lastSafe = hwVSyncCount();
    return anchorDue();
}

int stateAnchorBetween(void) {
    return anchorHeld() && (!anchor.safeSeen || (int32_t)(hwVSyncCount() - anchor.lastSafe) > SAFE_NEAR);
}

int stateAnchorSaveExact(const char* path, int slot, int sync) {
    uint64_t t0 = SDL_GetTicksNS();
    stateLateFinish();
    anchorSettle();
    const Anchor* a = &anchor.ready;
    if (!a->valid || (int32_t)(hwVSyncCount() - a->header.vblank) < 0) {
        return 0;
    }
    uint8_t* copy = malloc(a->size ? a->size : 1); /* the anchor stays: the next save may need it too */
    if (copy != NULL) {
        memcpy(copy, a->body, a->size);
    }
    StateHeader safe = a->header;
    safe.flags |= a->flags;
    stateWriteExact(path, slot, sync, &safe, copy, a->size, t0);
    return 1;
}

