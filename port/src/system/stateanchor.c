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
 * behind the frame (xgStateLate) and in place by the next one, the clock going on. It costs a
 * few milliseconds of the game thread, so it is taken only after a frame that had that much
 * idle time (hwIdleSeconds), and at the latest every ANCHOR_LATEST vblanks. A load takes the
 * loaded slot's own (the game may be put back between safe points); a rewind keeps it while
 * it is still in the past; a restart drops it. Without one (before the first safe point of a
 * run) a slot save waits for a safe point as it always did. XG_STATE_ANCHOR=0 turns it off.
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

static int anchorOn(void) {
#ifdef XG_PORTABLE_SLOTS_OFF
    return 0;
#else
    if (anchor.on == 0) {
        anchor.on = !envFlagOr("XG_STATE_ANCHOR", 1) || envText("XG_SLOWDOWN") != NULL || !statePortableOn() ? -1 : 1;
    }
    return anchor.on > 0;
#endif
}

/* The latest anchor made whole. */
static void anchorSettle(void) {
    if (anchor.next.valid && !stateLateBodyOwed()) {
        Anchor was = anchor.ready;
        anchor.ready = anchor.next;
        anchor.next = was; /* its buffer, for the next one */
        anchor.next.valid = 0;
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
    return anchorOn() && (anchor.ready.valid || anchor.next.valid);
}

/* At a safe point: whether to take the anchor now. */
static int anchorDue(void) {
    double idle = hwIdleSeconds();
    double had = idle - anchor.idleAt; /* the frame before's idle time */
    anchor.idleAt = idle;
    if (!anchorOn() || !stateAvailable(NULL)) {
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

#if XG_TEST_HOOKS
/* XG_TEST_STATE_ANCHOR_CHECK: each anchor against a capture made the plain way at the same park (every byte copied
 * where it is listed, the device read on the spot): the anchor's own way (its chunks copied together after the
 * walk, the device's pixels put in later) must give the same body. A line for each, and the count at the end. */
static int anchorChecked, anchorDiffered;
static void anchorCheckSay(void) {
    fprintf(stderr, "state: anchor check: %d anchors, %d differ from a plain capture\n", anchorChecked, anchorDiffered);
}
static void anchorCheck(const Anchor* a, int wideFull) {
    size_t n = 0;
    uint8_t* plain = stateCapture(&n, wideFull ? STATE_FLAG_WIDE_FULL : 0); /* (the anchor's pixels land first: stateLateFinish) */
    if (plain == NULL) return;
    if (anchorChecked++ == 0) atexit(anchorCheckSay);
    StateChunkIter ia, ib;
    StateChunk ca, cb;
    stateChunkBegin(&ia, a->body, a->size);
    stateChunkBegin(&ib, plain, n);
    int differ = a->size != n, said = 0;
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
                fprintf(stderr, "state: anchor check at vblank %u: %.*s differs (%zu and %zu bytes)\n", a->header.vblank,
                        ca.tagLen, (const char*)ca.tag, ca.size, cb.size);
            }
        }
    }
    anchorDiffered += differ;
    free(plain);
}
#endif

void stateAnchorTake(void) {
    uint64_t t0 = SDL_GetTicksNS();
    rewindSettle();    /* rewind's worker off its last capture's pixels: the device's copies go by turns */
    stateLateFinish(); /* the anchor before's */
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
    if (envTestFlag("XG_TEST_STATE_ANCHOR_CHECK")) anchorCheck(a, wideFull);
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
    if (!anchorOn() || !file->trusted || !(file->header.flags & STATE_FLAG_PORTABLE) ||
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

