/*
 * The safe-point audit (XG_SAFE_AUDIT=<file>; docs/CANONICAL_STATES.md, safe
 * points at every wait): where the game waits for a vblank with no safe point
 * near.
 *
 * Another build resumes a slot at a safe point (stateportable.h). If a slot
 * save is still waiting SAFE_WAIT vblanks after the request, stateVBlankPoint
 * (savestate.c) shows a waiting notice. Without an anchor the save keeps
 * waiting for a safe point. With one the game can save between safe points
 * and include the last captured safe point's state for other builds
 * (stateanchor.c).
 *
 * The goal is a safe point at every wait. This audit lists the waits that
 * still have none and will later be the gate that keeps the count at zero.
 *
 * At each vblank park (savestate.c stateVBlankPoint) a vblank counts as
 * covered when a safe point (savestate.c stateSafePark: pcSafePoint with a
 * real id) ran within GRACE vblanks: a mode that draws every 2nd or 3rd vblank
 * reaches its loop top less often than the vblanks come. Otherwise the game
 * thread's backtrace is taken there and counted by its frames: each distinct
 * wait is one entry, with how often it was seen and the longest stretch
 * without a safe point it was part of. A stretch is measured in vblanks since
 * the last safe point (before the first one, since the first park). Each
 * stretch longer than SAFE_WAIT counts once, at the first park past that
 * threshold, since parks may come every few vblanks. The audit measures only
 * elapsed vblanks and cannot tell whether a slot save would be portable.
 *
 * The report (sorted by vblanks seen, symbols by stall.c stallNameOf) is
 * rewritten every DUMP_VBLANKS and at exit. XG_SAFE_AUDIT=- or 1: stderr.
 * Linux (glibc) only: elsewhere it says so once and does nothing.
 * Diagnostics only: it changes no state and nothing a state holds.
 */

#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hw.h"
#include "env.h"

void safeAuditSafePoint(void);
void safeAuditVBlank(void);

#if defined(__linux__) && defined(__GLIBC__)
#include <execinfo.h>

void stallNameOf(void* p, char* out, size_t size); /* stall.c */

#define GRACE 6          /* vblanks: a frame's longest wait at a loop top */
#define SAFE_WAIT 120    /* savestate.c: when a pending slot save shows a notice */
#define DUMP_VBLANKS 1200
#define KEY_FRAMES 16    /* frames that tell two waits apart */
#define SKIP_FRAMES 1    /* this function's own frame */
#define ENTRIES 1024

typedef struct {
    uint64_t hash;
    void* frames[KEY_FRAMES];
    int n;
    uint32_t seen;
    uint32_t longest; /* the longest stretch without a safe point this wait was in */
    uint32_t missed;  /* stretches past SAFE_WAIT that reached it */
    char** names;     /* symbolised once, at the first report that prints it */
} Entry;

static struct {
    int state; /* 0 not read, 1 on, -1 off */
    char path[1024];
    uint32_t lastSafe, run; /* run: vblanks since the last safe point, or since the first park before any */
    uint32_t firstPark;
    int haveSafe, parked;
    uint64_t vblanks, covered, uncovered, stretches, longest;
    uint32_t sinceDump;
    Entry e[ENTRIES];
    int used, dropped;
} au;

static void dump(void);

static int on(void) {
    if (au.state == 0) {
        const char* p = envText("XG_SAFE_AUDIT");
        if (p == NULL || strcmp(p, "0") == 0) {
            au.state = -1;
        } else if (strlen(p) >= sizeof au.path) {
            au.state = -1;
            fprintf(stderr, "safe-audit: XG_SAFE_AUDIT path too long, audit off\n");
        } else {
            au.state = 1;
            snprintf(au.path, sizeof au.path, "%s", strcmp(p, "1") == 0 ? "-" : p);
            atexit(dump);
            fprintf(stderr, "safe-audit: on, report to %s\n", strcmp(au.path, "-") == 0 ? "stderr" : au.path);
        }
    }
    return au.state > 0;
}

void safeAuditSafePoint(void) {
    if (!on()) return;
    au.lastSafe = hwVSyncCount();
    au.haveSafe = 1;
}

static Entry* find(void* const* frames, int n) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < n; i++) {
        h = (h ^ (uint64_t)(uintptr_t)frames[i]) * 1099511628211ull;
    }
    for (int k = 0; k < ENTRIES; k++) {
        Entry* e = &au.e[(h + (uint64_t)k) % ENTRIES];
        if (e->n == 0) {
            if (au.used >= ENTRIES * 3 / 4) {
                au.dropped++;
                return NULL;
            }
            au.used++;
            e->hash = h;
            e->n = n;
            memcpy(e->frames, frames, (size_t)n * sizeof(void*));
            return e;
        }
        if (e->hash == h && e->n == n && memcmp(e->frames, frames, (size_t)n * sizeof(void*)) == 0) {
            return e;
        }
    }
    au.dropped++;
    return NULL;
}

void safeAuditVBlank(void) {
    if (!on()) return;
    uint32_t now = hwVSyncCount();
    if (!au.parked) {
        au.parked = 1;
        au.firstPark = now;
    }
    if (++au.sinceDump >= DUMP_VBLANKS) {
        au.sinceDump = 0;
        dump();
    }
    au.vblanks++;
    if (au.haveSafe && now - au.lastSafe <= GRACE) {
        au.covered++;
        au.run = 0;
        return;
    }
    au.uncovered++;
    uint32_t before = au.run;
    au.run = now - (au.haveSafe ? au.lastSafe : au.firstPark);
    /* Parks come every vblank or every few: the run can step over SAFE_WAIT + 1. */
    int crossed = before <= SAFE_WAIT && au.run > SAFE_WAIT;
    if (crossed) au.stretches++;
    if (au.run > au.longest) au.longest = au.run;
    void* frames[KEY_FRAMES + SKIP_FRAMES];
    int n = backtrace(frames, KEY_FRAMES + SKIP_FRAMES) - SKIP_FRAMES;
    if (n <= 0) return;
    Entry* e = find(frames + SKIP_FRAMES, n);
    if (e == NULL) return;
    e->seen++;
    if (au.run > e->longest) e->longest = au.run;
    if (crossed) e->missed++;
}

static int bySeen(const void* a, const void* b) {
    const Entry* x = *(const Entry* const*)a;
    const Entry* y = *(const Entry* const*)b;
    return x->seen < y->seen ? 1 : x->seen > y->seen ? -1 : 0;
}

static void dump(void) {
    if (au.state <= 0) return;
    int toErr = strcmp(au.path, "-") == 0;
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.new", au.path);
    FILE* f = toErr ? stderr : fopen(tmp, "w");
    if (f == NULL) return;
    fprintf(f, "safe-point audit (XG_SAFE_AUDIT): vblanks %llu, near a safe point %llu (%.1f%%), without %llu\n",
            (unsigned long long)au.vblanks, (unsigned long long)au.covered,
            au.vblanks ? 100.0 * (double)au.covered / (double)au.vblanks : 0.0, (unsigned long long)au.uncovered);
    fprintf(f, "stretches longer than %d vblanks without a safe point (slot save notice threshold): %llu, "
               "longest %llu vblanks\n", SAFE_WAIT, (unsigned long long)au.stretches, (unsigned long long)au.longest);
    fprintf(f, "distinct waits: %d%s\n\n", au.used, au.dropped ? " (table full: some not counted)" : "");
    Entry* order[ENTRIES];
    int m = 0;
    for (int i = 0; i < ENTRIES; i++) {
        if (au.e[i].n > 0 && au.e[i].seen > 0) order[m++] = &au.e[i];
    }
    qsort(order, (size_t)m, sizeof(order[0]), bySeen);
    for (int i = 0; i < m; i++) {
        Entry* e = order[i];
        if (e->names == NULL) {
            e->names = calloc((size_t)e->n, sizeof(char*));
            for (int k = 0; e->names != NULL && k < e->n; k++) {
                char name[256];
                stallNameOf(e->frames[k], name, sizeof name);
                e->names[k] = strdup(name);
            }
        }
        fprintf(f, "wait %d: seen %u vblanks, longest stretch %u, missed saves %u\n", i + 1, e->seen, e->longest,
                e->missed);
        for (int k = 0; k < e->n; k++) {
            fprintf(f, "    #%-2d %s\n", k, e->names != NULL && e->names[k] != NULL ? e->names[k] : "?");
        }
    }
    if (!toErr) {
        int writeError = ferror(f);
        int closeError = fclose(f); /* buffered writes can fail here */
        if (writeError || closeError || rename(tmp, au.path) != 0) remove(tmp);
    }
}

#else

static int said;

void safeAuditSafePoint(void) {}

void safeAuditVBlank(void) {
    if (!said) {
        said = 1;
        const char* p = envText("XG_SAFE_AUDIT");
        if (p != NULL && strcmp(p, "0") != 0) {
            fprintf(stderr, "safe-audit: Linux (glibc) builds only\n");
        }
    }
}

#endif
