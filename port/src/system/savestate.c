/*
 * Save states (savestate.h): a state's contents, capture and restore, the
 * requests and their serving at the park. Whether a state loads here is
 * stateusable.c's, the files written in the background and the slots
 * stateslots.c's, the last safe point's state kept in memory stateanchor.c's,
 * the headless harness stateharness.c's (savestate_internal.h between them).
 *
 * A state's body is a series of chunks, each a tag (a byte of length, the
 * text), a u32 size and the bytes:
 *   mem.<module>.data/.bss  every game module's sections (portModules[])
 *   mem.heap                the heap arena
 *   mem.scratchpad          the PS1 scratchpad's 1 KB at 0x1F800000
 *   mem.stack.sp, .low,     the game's stack pointer at the park, the deepest
 *   mem.stack               page the stack ever reached, and the stack from
 *                           there to its top (the frames and what lies below)
 *   mem.guard               the stack protector's value in the saved frames
 *   <part>.<variable>...    each platform file's xxxStateIo, in parts[]'s order
 * A save writes them (SAVE); a load first walks the whole body checking
 * every tag and size (VERIFY: nothing is touched, so a damaged or foreign
 * state leaves the game as it was), then writes it back (LOAD) and runs the
 * files' load hooks. The game is parked meanwhile (gamestack.h): this runs
 * on the host side, the game stack free to be rewritten.
 */

#define XG_STATE_DEFINE /* this file defines them: not weak here (savestate.h) */
#include "engine.h"
#include "l10n.h" /* N_: the notices (gpu.h presentNotice) */
#include "savestate.h"
#include "savestate_internal.h"
#include "env.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__linux__) && !defined(__ANDROID__)
#include <sys/personality.h>
#endif

#include "common.h"
#include "field/field.h"
#include "main/game_state.h"
#include "../card/card.h"
#include "../cd/cd.h"
#include "../cd/cd_internal.h"
#include "../gpu/gpu.h"
#include "../gpu/gpu_internal.h"
#include "battlespeed.h"
#include "cputime.h"
#include "gamedata.h"
#include "gamestack.h"
#include "gametext.h"
#include "matchwait.h"
#include "release.h"
#include "statecodec.h"
#include "statefile.h"
#include "stateimage.h"
#include "start.h"
#include "parcopy.h"
#include "photo.h"
#include "rewind.h"
#include "stateportable.h"
#include "retailmem.h"
#include "system.h"
#include "wide_room_note.h"
#include "world.h"
#include "cores.h"

static int digestEqual32(const uint8_t a[STATE_MAC_SIZE], const uint8_t b[STATE_MAC_SIZE]) {
    uint8_t diff = 0;
    for (int i = 0; i < STATE_MAC_SIZE; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

#ifdef VERSION_JP
#define REGION "JP"
#else
#define REGION "US"
#endif

#include "portmodules.h" /* gen/modules.c: the module table */
#include "pc_gameplay.h"
#include "pc_host.h"

unsigned char* portHeapStart(void);
unsigned char* portHeapEnd(void);
int portSavedModuleOnHeap(void);
int portModuleTouched(int index) __attribute__((weak));
void portModuleTouchAll(void) __attribute__((weak));
#pragma weak matchWaitFrame /* matchwait.h (this file's tests have no matches) */
int32_t portOverlayCd(void);
void cardImageStateIo(XgState* s);
extern u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;
extern s32 fieldMapNumber;
extern u8 kernelAndFieldStatesSynced; /* src/field: 1 while gameState holds the next/loaded field before initField */
extern s16 musicStatusFlag; /* the sound driver's (src/main/sound.c): 0 before initSoundSystem and after its shutdown */

extern unsigned char pcScratchpad[]; /* system/memory.c: the PS1 scratchpad (include/common.h PSX_SCRATCH) */
#define SCRATCHPAD pcScratchpad
#define SCRATCHPAD_SIZE 0x400

/* ---- the chunks ----------------------------------------------------------------------- */

/* SAVE writes a body; LIST lists the chunks for a rewind capture (rewind.c);
 * VERIFY and LOAD read a body or a list of chunks. */
enum { MODE_SAVE, MODE_LIST, MODE_VERIFY, MODE_LOAD };

typedef struct {
    size_t tagOff;
    int tagLen;
    const uint8_t* data; /* the game's static memory, or NULL: a copy at dataOff */
    size_t dataOff, size;
    int late; /* device pixels still on their way (xgStateLate) */
    int direct; /* a complete late read: data is bound to its mapping after the wait */
    int aside; /* in place, in a copy the module keeps until its next snapshot (xgStateIoAside) */
    int unchanged; /* untouched overlay section guaranteed unchanged since startup */
} ListEntry;

struct XgState {
    int mode;
    uint8_t* out; /* SAVE: the body; LIST: tags and the copied chunks */
    size_t size, cap;
    ListEntry* list; /* LIST */
    int listCount, listCap;
    StateChunkIter in; /* VERIFY, LOAD: a body ... */
    const StateChunkRef* chunks; /* ... or a list */
    int chunkCount, chunk;
    const char* part;
    int failed;
    char why[256];
    int late; /* LIST, or a SAVE into the anchor: device reads may be queued (xgStateLate) */
    int wideFull; /* SAVE: include a compatible wide snapshot for older readers */
    int converted; /* LOAD: restored from a converted state (not a raw same-build load or rewind) */
    /* SAVE, a whole capture (copyLater): the large chunks of static memory, whose bytes are put into out
     * after the walk by several threads at once (copiesFinish) */
    int later;
    struct LaterCopy {
        size_t at; /* in out, which may still move */
        const void* src;
        size_t n;
    }* copies;
    int copyCount, copyCap;
};

int xgStateLoading(const XgState* s) {
    return s->mode == MODE_LOAD;
}

int xgStateConverted(const XgState* s) {
    return s->converted;
}

int xgStateSaving(const XgState* s) {
    return s->mode == MODE_SAVE || s->mode == MODE_LIST;
}

int xgStateListing(const XgState* s) {
    return s->mode == MODE_LIST;
}

int xgStateAtEnd(const XgState* s) {
    return !xgStateSaving(s) && (s->chunks ? s->chunk == s->chunkCount : s->in.pos == s->in.size);
}

static void fail(XgState* s, const char* fmt, ...) {
    if (!s->failed) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(s->why, sizeof s->why, fmt, ap);
        va_end(ap);
        s->failed = 1;
    }
    s->in.pos = s->in.size;
    s->chunk = s->chunkCount;
}

/* Room for `more` bytes in out; 0 when memory ran out (the state then fails: "out of memory", out
 * kept as it was). A save or a capture is optional: it reports the failure (a slot's note, rewind
 * switching itself off), never aborts. */
static int grow(XgState* s, size_t more) {
    if (s->failed) {
        return 0;
    }
    if (s->size + more <= s->cap) {
        return 1;
    }
    /* The wide target adds three 2 MiB strips. Leave room for them
     * before writing the first chunk, so the first wide capture doesn't
     * have to relocate a nearly full 24 MiB body. */
    size_t cap = s->cap ? s->cap : (size_t)(s->wideFull ? 32 : 24) << 20;
    while (cap < s->size + more) {
        cap *= 2;
    }
    uint8_t* p = realloc(s->out, cap);
    if (p == NULL && !s->cap && s->wideFull && more <= ((size_t)24 << 20)) {
        cap = (size_t)24 << 20;
        p = realloc(s->out, cap);
    }
    if (p == NULL) {
        fprintf(stderr, "state: out of memory for %zu bytes\n", cap);
        fail(s, "out of memory");
        return 0;
    }
    s->out = p;
    s->cap = cap;
    return 1;
}

/* A capture copies the game's memory while the game is parked: 20 to 30 MB, nearly all of it in a few
 * dozen chunks of static memory (the heap arena, the modules' data and BSS, the VRAM copy), and one
 * memcpy after another took 4 to 5 ms of the game thread (xg-mnkt). Those chunks are static memory that
 * stays as it is until the game goes on (what a rewind capture lists in place, staticMemory below), so
 * their bytes need not be copied the moment they are listed: a capture notes where each goes and
 * copies them all once the walk is done, the game thread and its helpers together (parcopy.h). The
 * body is the same to the byte. A chunk under STATE_COPY_LATER, one from memory of the moment (a
 * module's own buffer, the stack of the caller) is copied where it is listed, as before. */
#define STATE_COPY_LATER ((size_t)64 << 10)

static int staticMemory(const void* p, size_t n);

static int copyLater(XgState* s, const void* p, size_t n) {
    if (!s->later || n < STATE_COPY_LATER || !staticMemory(p, n)) return 0;
    if (s->copyCount == s->copyCap) {
        int cap = s->copyCap ? s->copyCap * 2 : 64;
        struct LaterCopy* more = realloc(s->copies, (size_t)cap * sizeof(*more));
        if (more == NULL) return 0; /* copied now */
        s->copies = more;
        s->copyCap = cap;
    }
    s->copies[s->copyCount++] = (struct LaterCopy){s->size, p, n};
    return 1;
}

/* The noted chunks' bytes into the body, which no longer moves (the walk is done).
 * XG_STATE_COPY_HELPERS=<n>: at most n helper threads (0: the game thread alone, as before). */
static void copiesFinish(XgState* s) {
    static int limited;
    if (!limited) {
        limited = 1;
        parCopyLimit(envInt("XG_STATE_COPY_HELPERS", PARCOPY_HELPERS));
    }
    if (s->copyCount > 0 && !s->failed) {
        uint64_t t0 = stateLogOn() ? SDL_GetTicksNS() : 0;
        size_t bytes = 0;
        ParCopyJob* jobs = malloc((size_t)s->copyCount * sizeof(*jobs));
        for (int i = 0; i < s->copyCount; i++) {
            ParCopyJob job = {s->out + s->copies[i].at, s->copies[i].src, s->copies[i].n};
            if (jobs != NULL) jobs[i] = job;
            else memcpy(job.dst, job.src, job.n); /* no memory for the list: one after another */
            bytes += job.n;
        }
        if (jobs != NULL) parCopy(jobs, s->copyCount);
        free(jobs);
        if (stateLogOn()) {
            int byCaller = 0, byHelpers = 0;
            parCopyLast(&byCaller, &byHelpers);
            fprintf(stderr, "state: capture copied %zu KB of %d chunks in %.2f ms (%d pieces here, %d by %d helpers)\n",
                    bytes / 1024, s->copyCount, (double)(SDL_GetTicksNS() - t0) * 1e-6, byCaller, byHelpers, parCopyHelpers());
        }
    }
    free(s->copies);
    s->copies = NULL;
    s->copyCount = s->copyCap = 0;
}

/* A chunk's tag: "<part>.<name>". */
static int tagOf(const XgState* s, const char* name, char* out) {
    int n = snprintf(out, 256, "%s.%s", s->part != NULL ? s->part : "", name);
    return n > 255 ? 255 : n;
}

/* Memory that stays where it is while the game is parked: the executable's
 * own data and BSS (modules, the heap arena, the game stack, statics). A
 * rewind capture lists such chunks in place and copies the others. */
#if defined(__linux__)
/* The image's own bounds from the linker (an executable, PIE or not, or a
 * shared library): its ELF header to its end. */
extern const char __ehdr_start[] __attribute__((visibility("hidden")));
extern char _end[] __attribute__((visibility("hidden")));
static int staticMemory(const void* p, size_t n) {
    return (const char*)p >= __ehdr_start && (const char*)p + n <= _end;
}
#elif defined(_WIN32)
/* The executable's image (gamestack.c: its base and size from the PE header). */
void portGameStackBounds(uintptr_t* low, uintptr_t* high);
static int staticMemory(const void* p, size_t n) {
    uintptr_t low, high;
    portGameStackBounds(&low, &high);
    return (uintptr_t)p >= low && (uintptr_t)p + n <= high;
}
#else
static int staticMemory(const void* p, size_t n) {
    (void)p;
    (void)n;
    return 0;
}
#endif

/* ---- late reads: a capture's device pixels, not waited for ------------------------------------ */

/* A copy queued in the device (gvkLateRead) and where its pixels go: into
 * static memory the listing points at, or into the listing's copy of the
 * chunk that held dst (an offset: the listing's buffer may still move), or
 * into a body. */
typedef struct {
    ptrdiff_t at;
    int w, h, pitch;
    uint16_t* dst;
    size_t off;
    int bound; /* 0: unbound, 1: dst, 2: listing.out + off, 3: complete chunk at index off,
                * 4: lateBody + off (a body: the anchor's) */
} LateRead;

/* Two queues, as the device keeps two sets of copies (gpu_internal.h): a list's (a rewind capture:
 * bound 1 to 3) and a body's (the anchor: bound 4). Each is queued, waited for and put in
 * place without the other. One queue made the anchor complete rewind's last capture before it could
 * queue its own reads: the pack worker's whole job for that capture (its device pixels compared, its
 * delta packed), waited for by the game thread, 4 ms once a second at 8x on an RTX 3070 Ti with
 * rewind on (xg-x0kf). Now the anchor leaves that capture as it is, and rewind completes it at its
 * next capture as if no anchor had been taken. */
static struct {
    LateRead* r;
    int count, cap;
} lateq[GVK_LATE_SETS];
static XgState listing; /* the last list (its buffers reused) */
/* The list before's copies, reused by turns: rewind's pack worker may still
 * be comparing its late chunks while the next list is made. */
static struct {
    uint8_t* out;
    size_t cap;
} listingSpare;

/* The body the late reads of a save go into (bound 4): the anchor being taken (stateCaptureLate),
 * owed them until stateLateBodyFinish. */
static uint8_t* lateBody;
static int lateBodyOwed;

int xgStateLate(XgState* s, int wide, int x, int y, int w, int h, uint16_t* dst, int pitch) {
    if ((s->mode != MODE_LIST && s->mode != MODE_SAVE) || !s->late) {
        return 0;
    }
    int set = s->mode == MODE_LIST ? GVK_LATE_LIST : GVK_LATE_BODY;
    if (lateq[set].count == lateq[set].cap) {
        int cap = lateq[set].cap ? lateq[set].cap * 2 : 64;
        LateRead* more = realloc(lateq[set].r, (size_t)cap * sizeof(*more));
        if (more == NULL) {
            return 0; /* not queued: the caller reads the pixels itself */
        }
        lateq[set].r = more;
        lateq[set].cap = cap;
    }
    ptrdiff_t at = gvkLateRead(set, wide, (VRect){x, y, x + w - 1, y + h - 1});
    if (at < 0) {
        return 0;
    }
    lateq[set].r[lateq[set].count++] = (LateRead){at, w, h, pitch, dst, 0, 0};
    return 1;
}

/* A chunk listed from p (in place, or copied to `off`) as entry `entry` of
 * the list being made: the late reads whose pixels lie in it now go there. */
static int lateBind(const void* p, size_t n, int keep, size_t off, int entry, int* complete) {
    LateRead* lates = lateq[GVK_LATE_LIST].r;
    int lateCount = lateq[GVK_LATE_LIST].count;
    int any = 0, full = -1;
    *complete = 0;
    for (int i = 0; i < lateCount; i++) {
        const LateRead* l = &lates[i];
        uintptr_t start = (uintptr_t)p, d = (uintptr_t)l->dst;
        size_t span = ((size_t)(l->h - 1) * (size_t)l->pitch + (size_t)l->w) * 2;
        if (!l->bound && d >= start && d - start <= n && span <= n - (d - start)) {
            any++;
            if (d == start && l->pitch == l->w && span == n) full = i;
        }
    }
    /* Exactly one contiguous read covers every byte. Its immutable mapping
     * is valid until the next list, after rewind has compared this one. */
    *complete = !keep && any == 1 && full >= 0;
    for (int i = 0; i < lateCount; i++) {
        LateRead* l = &lates[i];
        uintptr_t start = (uintptr_t)p, d = (uintptr_t)l->dst;
        size_t span = ((size_t)(l->h - 1) * (size_t)l->pitch + (size_t)l->w) * 2;
        if (!l->bound && d >= start && d - start <= n && span <= n - (d - start)) {
            l->bound = *complete ? 3 : keep ? 1 : 2;
            l->off = *complete ? (size_t)entry : off + (size_t)(d - start);
        }
    }
    return any;
}

/* A chunk of a body saved from p, its bytes at `off`: the late reads whose pixels lie in it
 * go into the body (a body is packed bytes: no alignment, so they are copied as bytes).
 * 1 when one of them is the whole chunk: every byte of it comes from the device, so what p
 * holds now (the caller's buffer, not yet read into) need not be copied first: the wide
 * target's strips were 6 MB of that in each anchor (xg-mnkt). */
static int lateBindBody(const void* p, size_t n, size_t off) {
    LateRead* lates = lateq[GVK_LATE_BODY].r;
    int lateCount = lateq[GVK_LATE_BODY].count;
    int whole = 0;
    for (int i = 0; i < lateCount; i++) {
        LateRead* l = &lates[i];
        uintptr_t start = (uintptr_t)p, d = (uintptr_t)l->dst;
        size_t span = ((size_t)(l->h - 1) * (size_t)l->pitch + (size_t)l->w) * 2;
        if (!l->bound && d >= start && d - start <= n && span <= n - (d - start)) {
            l->bound = 4;
            l->off = off + (size_t)(d - start);
            whole |= d == start && l->pitch == l->w && span == n;
        }
    }
    return whole;
}

static StateChunkRef* listed;

/* The last list's device pixels where its chunks have them. */
static void lateFinishList(void) {
    const LateRead* lates = lateq[GVK_LATE_LIST].r;
    int lateCount = lateq[GVK_LATE_LIST].count;
    if (lateCount == 0) {
        return;
    }
    const uint16_t* px = gvkLateWait(GVK_LATE_LIST);
    for (int i = 0; px != NULL && i < lateCount; i++) {
        const LateRead* l = &lates[i];
        if (l->bound == 0) {
            continue;
        }
        if (l->bound == 3) {
            listing.list[l->off].data = (const uint8_t*)(px + l->at);
            listed[l->off].data = listing.list[l->off].data;
            continue;
        }
        uint16_t* d = l->bound == 1 ? l->dst : (uint16_t*)(void*)(listing.out + l->off);
        if (l->pitch == l->w) {
            memcpy(d, px + l->at, (size_t)l->w * l->h * 2);
            continue;
        }
        for (int y = 0; y < l->h; y++) {
            memcpy(d + (size_t)y * (size_t)l->pitch, px + l->at + (ptrdiff_t)y * l->w, (size_t)l->w * 2);
        }
    }
    lateq[GVK_LATE_LIST].count = 0;
}

void stateLateBodyFinish(void) {
    const LateRead* lates = lateq[GVK_LATE_BODY].r;
    int lateCount = lateq[GVK_LATE_BODY].count;
    if (lateCount == 0) {
        return;
    }
    const uint16_t* px = gvkLateWait(GVK_LATE_BODY);
    /* A body's whole strips (the anchor's wide target, megabytes) go in together (parcopy.h). */
    ParCopyJob* whole = px != NULL && lateBody != NULL ? malloc((size_t)lateCount * sizeof(*whole)) : NULL;
    int wholeCount = 0;
    for (int i = 0; px != NULL && lateBody != NULL && i < lateCount; i++) {
        const LateRead* l = &lates[i];
        if (l->bound != 4) {
            continue; /* (0: a failed capture's, put nowhere) */
        }
        if (whole != NULL && l->pitch == l->w) {
            whole[wholeCount++] = (ParCopyJob){lateBody + l->off, px + l->at, (size_t)l->w * (size_t)l->h * 2};
            continue;
        }
        for (int y = 0; y < l->h; y++) {
            memcpy(lateBody + l->off + (size_t)y * (size_t)l->pitch * 2, px + l->at + (ptrdiff_t)y * l->w,
                   (size_t)l->w * 2);
        }
    }
    if (wholeCount > 0) parCopy(whole, wholeCount);
    free(whole);
    lateq[GVK_LATE_BODY].count = 0;
    lateBodyOwed = 0;
}

int stateLateReady(void) {
    return gvkLateReady(GVK_LATE_LIST) && gvkLateReady(GVK_LATE_BODY);
}

void stateLateFinish(void) {
    lateFinishList();
    stateLateBodyFinish();
}

/* A failed capture's queued reads: waited for (the device's copies end) and put nowhere. */
static void lateDrop(int set) {
    for (int i = 0; i < lateq[set].count; i++) {
        lateq[set].r[i].bound = 0;
    }
    if (set == GVK_LATE_LIST) {
        lateFinishList();
    } else {
        stateLateBodyFinish();
    }
}

void xgStateIoAside(XgState* s, const char* name, void* p, size_t n) {
    xgStateIo(s, name, p, n);
    if (s->mode == MODE_LIST && s->listCount > 0 && s->list[s->listCount - 1].data != NULL) {
        s->list[s->listCount - 1].aside = 1;
    }
}

void xgStateIo(XgState* s, const char* name, void* p, size_t n) {
    char tag[256];
    int len = tagOf(s, name, tag);
    if (s->mode == MODE_LIST) {
        if (s->failed) {
            return;
        }
        if (s->listCount == s->listCap) {
            int cap = s->listCap ? s->listCap * 2 : 512;
            ListEntry* list = realloc(s->list, (size_t)cap * sizeof(*s->list));
            if (list == NULL) {
                fail(s, "out of memory");
                return;
            }
            s->list = list;
            s->listCap = cap;
        }
        int keep = n >= 4096 && staticMemory(p, n);
        if (!grow(s, (size_t)len + (keep ? 0 : n) + 16)) {
            return; /* (before any late read is bound to this entry) */
        }
        ListEntry* e = &s->list[s->listCount++];
        int complete;
        size_t dataOff = s->size + (((size_t)len + 15) & ~(size_t)15);
        int owed = lateBind(p, n, keep, dataOff, s->listCount - 1, &complete);
        e->tagOff = s->size;
        e->tagLen = len;
        memcpy(s->out + s->size, tag, (size_t)len);
        s->size += ((size_t)len + 15) & ~(size_t)15;
        e->size = n;
        e->data = keep ? p : NULL;
        e->dataOff = s->size;
        e->late = owed;
        e->direct = complete;
        e->aside = 0;
        e->unchanged = 0;
        if (!keep && !complete && n > 0) {
            memcpy(s->out + s->size, p, n);
            s->size += (n + 15) & ~(size_t)15;
        }
        return;
    }
    if (s->mode == MODE_SAVE) {
        if (!grow(s, STATE_CHUNK_HEAD(len) + n)) {
            return;
        }
        s->size += stateChunkHead(s->out + s->size, (const uint8_t*)tag, len, n);
        int owed = s->late && lateq[GVK_LATE_BODY].count > 0 && lateBindBody(p, n, s->size);
        if (n > 0 && !owed && !copyLater(s, p, n)) {
            memcpy(s->out + s->size, p, n);
        }
        s->size += n;
        return;
    }
    if (s->failed) {
        return;
    }
    if (s->chunks != NULL) {
        const StateChunkRef* c = s->chunk < s->chunkCount ? &s->chunks[s->chunk] : NULL;
        if (c == NULL || c->tagLen != len || memcmp(c->tag, tag, (size_t)len) != 0) {
            fail(s, "the capture has %.*s where this build has %s", c != NULL ? c->tagLen : 3,
                 c != NULL ? c->tag : "end", tag);
            return;
        }
        if (c->size != n) {
            fail(s, "%s: %zu bytes in the capture, %zu now", tag, c->size, n);
            return;
        }
        if (s->mode == MODE_LOAD && n > 0) {
            memcpy(p, c->data, n);
        }
        s->chunk++;
        return;
    }
    StateChunk c;
    if (!stateChunkNext(&s->in, &c)) {
        fail(s, "the state ends before %s", tag);
        return;
    }
    if (c.tagLen != len || memcmp(c.tag, tag, (size_t)len) != 0) {
        fail(s, "the state has %.*s where this build has %s", c.tagLen, (const char*)c.tag, tag);
        return;
    }
    if (c.size != n) {
        fail(s, "%s: %zu bytes in the state, %zu in this build", tag, c.size, n);
        return;
    }
    if (s->mode == MODE_LOAD && n > 0) {
        memcpy(p, c.data, n);
    }
}

size_t xgStateLen(XgState* s, const char* name, size_t n) {
    uint64_t v = n;
    if (s->mode == MODE_SAVE || s->mode == MODE_LIST) {
        xgStateIo(s, name, &v, sizeof v);
        return n;
    }
    uint64_t saved = 0;
    int was = s->mode;
    s->mode = was == MODE_VERIFY ? MODE_LOAD : was; /* a length is read in both passes */
    xgStateIo(s, name, &saved, sizeof saved);
    s->mode = was;
    return s->failed ? 0 : (size_t)saved;
}

void xgStateRefuse(XgState* s, const char* why) {
    fail(s, "%s.%s: more than this build has room for", s->part, why);
}

static int inside(const void* p, size_t n, const void* from, const void* to) {
    uintptr_t at = (uintptr_t)p, lo = (uintptr_t)from, hi = (uintptr_t)to;
    return at >= lo && at <= hi && n <= hi - at;
}

int xgStateMemory(const void* p, size_t n) {
    for (int i = 0; i < portModuleCount; i++) {
        const PortModule* m = &portModules[i];
        if (inside(p, n, m->dataStart, m->dataEnd) || inside(p, n, m->bssStart, m->bssEnd)) return 1;
    }
    return inside(p, n, portHeapStart(), portHeapEnd()) || inside(p, n, SCRATCHPAD, SCRATCHPAD + SCRATCHPAD_SIZE);
}

int xgStateOptionalIo(XgState* s, const char* name, const void* saveData, size_t saveSize, size_t maxSize,
                      uint8_t** loadData, size_t* loadSize) {
    if (loadData != NULL) *loadData = NULL;
    if (loadSize != NULL) *loadSize = 0;
    if (s == NULL || s->failed) return 0;

    if (s->mode == MODE_SAVE || s->mode == MODE_LIST) {
        if (saveData == NULL || saveSize == 0) return 1;
        xgStateIo(s, name, (void*)saveData, saveSize);
        return !s->failed;
    }

    char tag[256];
    int len = tagOf(s, name, tag);
    if (s->chunks != NULL) {
        if (s->chunk >= s->chunkCount) return 1;
        const StateChunkRef* c = &s->chunks[s->chunk];
        if (c->tagLen != len || memcmp(c->tag, tag, (size_t)len) != 0) return 1;
        if (c->size > maxSize) {
            fail(s, "%s: %zu bytes exceeds limit %zu", tag, c->size, maxSize);
            return 0;
        }
        if (s->mode == MODE_LOAD && loadData != NULL && c->size > 0) {
            uint8_t* copy = (uint8_t*)malloc(c->size);
            if (copy == NULL) {
                fail(s, "out of memory");
                return 0;
            }
            memcpy(copy, c->data, c->size);
            *loadData = copy;
        }
        if (loadSize != NULL) *loadSize = c->size;
        s->chunk++;
        return 1;
    }

    if (s->in.pos >= s->in.size) return 1;
    size_t savedPos = s->in.pos;
    int savedDamaged = s->in.damaged;
    StateChunk c;
    if (!stateChunkNext(&s->in, &c)) {
        if (s->in.damaged) {
            fail(s, "the state is damaged at %s", tag);
            return 0;
        }
        return 1;
    }
    if (c.tagLen != len || memcmp(c.tag, tag, (size_t)len) != 0) {
        s->in.pos = savedPos;
        s->in.damaged = savedDamaged;
        return 1;
    }
    if (c.size > maxSize) {
        fail(s, "%s: %zu bytes exceeds limit %zu", tag, c.size, maxSize);
        return 0;
    }
    if (s->mode == MODE_LOAD && loadData != NULL && c.size > 0) {
        uint8_t* copy = (uint8_t*)malloc(c.size);
        if (copy == NULL) {
            fail(s, "out of memory");
            return 0;
        }
        memcpy(copy, c.data, c.size);
        *loadData = copy;
    }
    if (loadSize != NULL) *loadSize = c.size;
    return 1;
}

/* ---- the contents ----------------------------------------------------------------------- */

typedef struct {
    const char* name;
    void (*io)(XgState* s);
} Part;

static const Part parts[] = {
    {"hw", hwStateIo},           {"api", apiStateIo},         {"etc", etcStateIo},
    {"libc", libcStateIo},       {"pad", padStateIo},         {"memory", memoryStateIo},
    {"gameplay", gameplayStateIo}, {"gauntlet", gauntletStateIo}, {"bosslevel", bossLevelStateIo},
    {"gameid", gameIdStateIo},   {"arena", arenaStateIo},
    {"options", optionsStateIo}, {"gte", gteStateIo},         {"libgte", libgteStateIo},
    {"card", cardStateIo},       {"cardimage", cardImageStateIo}, {"spu", spuStateIo},
    {"spucore", spuCoreStateIo}, {"spucd", spuCdStateIo},     {"drive", driveStateIo},
    {"libcd", libcdStateIo},     {"stream", streamStateIo},   {"swap", swapStateIo},
    {"xa", xaStateIo},           {"boot", bootStateIo},       {"regional", regionalStateIo}, {"movievideo", movieVideoStateIo},
    {"press", pressStateIo},     {"mdec", mdecStateIo},       {"vlc", vlcStateIo},
    {"gpu", gpuStateIo},         {"vram", vramStateIo},       {"gp0", gp0StateIo},
    {"wide", wideStateIo},       {"prim", primStateIo},       {"quitat", quitAtStateIo},
    {"gametext", gametextStateIo}, {"gametextfont", gametextFontStateIo}, {"moviepack", moviePackStateIo},
    {"battlespeed", battleSpeedStateIo}, {"achievements", achievementsStateIo},
    {"storyend", storyEndStateIo}, {"gametextlines", gametextLinesStateIo},
    {"vramstamps", vramStampsStateIo},
};

/* The stack protector's guard value: random per process. Linux's C libraries
 * keep it in the thread block at %fs:0x28 on x86-64 (glibc, musl, Android's
 * bionic); on AArch64 bionic keeps it in the thread block's guard slot
 * (TPIDR_EL0 + 0x28) and glibc in the global __stack_chk_guard. The compilers
 * read that global everywhere else: MinGW-w64's C runtime (or GCC's libssp)
 * sets it when the process starts, macOS's and FreeBSD's C libraries likewise.
 * The saved frames hold the saving process's value, so a load from another
 * run puts this run's value in their place (relocateGuard), or the first
 * restored function to return would stop the program. 0 where no frame holds
 * one: a Windows build without the stack protector has no such global to read
 * (GCC's __SSP*__ macros say the protector is on, and then the C runtime or
 * libssp defines it; port/CMakeLists.txt XG_HARDEN gives the game C and the
 * platform layer the same setting). */
#if defined(__x86_64__) && defined(__linux__)
#define STACK_GUARD_TLS 1
#elif defined(__aarch64__) && defined(__ANDROID__)
#define STACK_GUARD_TLS 1
#elif (defined(__aarch64__) && defined(__linux__)) || defined(__APPLE__) || defined(__FreeBSD__) || \
    (defined(_WIN32) && (defined(__SSP__) || defined(__SSP_STRONG__) || defined(__SSP_ALL__) || defined(__SSP_EXPLICIT__)))
#define STACK_GUARD_GLOBAL 1
extern uintptr_t __stack_chk_guard;
#endif
static uint64_t stackGuard(void) {
#if defined(STACK_GUARD_TLS) && defined(__x86_64__)
    uint64_t v;
    __asm__ volatile("movq %%fs:0x28, %0" : "=r"(v));
    return v;
#elif defined(STACK_GUARD_TLS)
    uint64_t* tls;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(tls));
    return tls[5];
#elif defined(STACK_GUARD_GLOBAL)
    return (uint64_t)__stack_chk_guard;
#else
    return 0;
#endif
}

/* Every word equal to the old guard, in [from, to), becomes the new one
 * (the guard is 64 random bits: nothing else matches it). */
static void relocateGuard(unsigned char* from, unsigned char* to, uint64_t old, uint64_t now) {
    uint64_t* p = (uint64_t*)(((uintptr_t)from + 7) & ~(uintptr_t)7);
    uint64_t* end = (uint64_t*)((uintptr_t)to & ~(uintptr_t)7);
    for (; p < end; p++) {
        if (*p == old) {
            *p = now;
        }
    }
}

/* The last load's state had no stack: the game starts again at its safe point (serveLoad). */
static int stackless;

/* port/src/game/main/statetypes.c: the saved mode's loop, taken up at its safe point. */
void pcResumeGame(void);

static int moduleTouchedCheck(int i) {
    return portModuleTouched == NULL || portModuleTouched(i);
}

static void moduleTouchAllHook(void) {
    if (portModuleTouchAll != NULL) portModuleTouchAll();
}

static void memoryRegions(XgState* s) {
    char name[96];
    s->part = "mem";
    if (s->mode == MODE_LOAD && s->chunks == NULL) {
        moduleTouchAllHook();
    }
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        int untouched = s->mode == MODE_LIST && !moduleTouchedCheck(i);
        snprintf(name, sizeof name, "%s.data", m->name);
        xgStateIo(s, name, m->dataStart, m->dataEnd > m->dataStart ? (size_t)(m->dataEnd - m->dataStart) : 0);
        if (untouched && !s->failed && s->listCount > 0) s->list[s->listCount - 1].unchanged = 1;
        snprintf(name, sizeof name, "%s.bss", m->name);
        xgStateIo(s, name, m->bssStart, m->bssEnd > m->bssStart ? (size_t)(m->bssEnd - m->bssStart) : 0);
        if (untouched && !s->failed && s->listCount > 0) s->list[s->listCount - 1].unchanged = 1;
    }
    xgStateIo(s, "heap", portHeapStart(), (size_t)(portHeapEnd() - portHeapStart()));
    xgStateIo(s, "scratchpad", SCRATCHPAD, SCRATCHPAD_SIZE);

    /* The stack from the deepest page its frames ever reached to the top:
     * the live frames (the switch's saved registers at the parked stack
     * pointer) and what lies below them, which an uninitialised local in a
     * later call reads (pages lower down were never written: zero). */
    unsigned char* base = gameStackBase();
    unsigned char* top = base + gameStackSize();
    unsigned char* at = (unsigned char*)(uintptr_t)xgStateLen(s, "stack.sp", (size_t)(uintptr_t)gameStackParkedSp());
    if (at == NULL) {
        /* A state without the game's frames (a canonical state decoded for this build, which
         * cannot carry them): the game starts again from the safe point it was saved at
         * (serveLoad: gameStackRestart, kernel.c pcResumeGame). */
        (void)xgStateLen(s, "stack.low", 0);
        xgStateIo(s, "stack", NULL, 0);
        (void)xgStateLen(s, "guard", 0);
        if (s->mode == MODE_LOAD && !s->failed) {
            stackless = 1;
        }
        return;
    }
    unsigned char* low = xgStateSaving(s) ? gameStackLowWater() : NULL;
    if (low != NULL && low > at) {
        low = (unsigned char*)((uintptr_t)at & ~(uintptr_t)4095);
    }
    low = (unsigned char*)(uintptr_t)xgStateLen(s, "stack.low", (size_t)(uintptr_t)low);
    if (!xgStateSaving(s) && !s->failed && (at < base || at >= top || low < base || low > at)) {
        fail(s, "the state's stack is not on this build's game stack");
    }
    if (s->failed) {
        return;
    }
    if (s->mode == MODE_LOAD) {
        unsigned char* now = gameStackLowWater();
        if (now < low) {
            memset(now, 0, (size_t)(low - now)); /* deeper than the state's frames went: never written there */
        }
        gameStackSetLowWater(low);
    }
    xgStateIo(s, "stack", low, (size_t)(top - low));
    uint64_t guard = (uint64_t)xgStateLen(s, "guard", (size_t)stackGuard());
    if (s->mode == MODE_LOAD && !s->failed) {
        gameStackSetParkedSp(at);
        uint64_t now = stackGuard();
        if (guard != now) {
            /* The game stack and Battling's (in its module's BSS). */
            relocateGuard(low, top, guard, now);
            for (int i = 0; i < portModuleCount; i++) {
                relocateGuard((unsigned char*)portModules[i].bssStart, (unsigned char*)portModules[i].bssEnd, guard, now);
                relocateGuard((unsigned char*)portModules[i].dataStart, (unsigned char*)portModules[i].dataEnd, guard,
                              now);
            }
        }
    }
}

static void walk(XgState* s) {
    memoryRegions(s);
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]) && !s->failed; i++) {
        s->part = parts[i].name;
        if (s->wideFull && parts[i].io == wideStateIo) {
            /* Older readers need the fallback first. Write wide.full's
             * nested chunks straight into the body, leaving room for its
             * fixed-size header. Offsets survive a grow and the late GPU
             * reads now fill their final slots without an interim copy. */
            wideStateIoFallback(s);
            char tag[256];
            int len = tagOf(s, STATE_WIDE_FULL_CHUNK, tag);
            if (!grow(s, STATE_CHUNK_HEAD(len))) break;
            size_t head = s->size;
            s->size += STATE_CHUNK_HEAD(len);
            size_t data = s->size;
            wideStateIo(s);
            if (!s->failed) stateChunkHead(s->out + head, (const uint8_t*)tag, len, s->size - data);
        } else {
            parts[i].io(s);
        }
    }
    s->part = NULL;
}

/* ---- notes ------------------------------------------------------------------------------ */

void stateLog(const char* fmt, ...) {
    char text[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    fprintf(stderr, "state: %s\n", text);
}

int stateLogOn(void) {
    static int on = -1;
    if (on < 0) {
        on = envFlag("XG_STATE_LOG");
    }
    return on;
}

/* ---- the header, the thumbnail ----------------------------------------------------- */

static const char* const modeNames[7] = {"Kernel menu", "Field", "Battle", "World map", "Battling", "Menu", "Movie"};

static const char* serialOf(int disc) {
#ifdef VERSION_JP
    return disc == 2 ? "SLPS_011.61" : "SLPS_011.60";
#else
    return disc == 2 ? "SLUS_006.69" : "SLUS_006.64";
#endif
}

#ifndef XG_STATE_RESTART_TEST /* loadsavetest.c supplies the parked game's disc, header, picture and bytes. */
/* The disc a state is made on (StateHeader.discId, xg-mrj.4.10): FNV-1a 64 of the disc's file and directory
 * tables (16 sectors at LBA 0x18, one at 0x28: the same on every copy of one release's disc, another wherever a mod
 * moved or resized a file) and the session's module fingerprint (gamedata.h: a mod that changed a module in place).
 * path NULL: the disc in the drive. 0 when it cannot be read. Kept per disc in the drive and per path: a slot list
 * asks for each slot, and the anchor at each safe point. */
uint64_t stateDiscIdentity(const char* path) {
    static struct {
        int disc, sectors;
        uint64_t id;
    } drive;
    static char lastPath[1024];
    static uint64_t lastId;
    uint64_t print = portDataReport()->fingerprint;
    if (path == NULL) {
        int disc = cdBootDiscNumber(), sectors = cdDiscSectorCount();
        if (drive.id != 0 && drive.disc == disc && drive.sectors == sectors) return drive.id ^ print;
        uint8_t raw[CD_RAW_SECTOR];
        uint64_t h = 0xCBF29CE484222325ull;
        for (int lba = 0x18; lba <= 0x28; lba++) {
            if (!cdReadRawSector(lba, raw)) return 0;
            for (int i = 0; i < 2048; i++) h = (h ^ raw[24 + i]) * 0x100000001B3ull;
        }
        drive.disc = disc;
        drive.sectors = sectors;
        drive.id = h;
        return h ^ print;
    }
    if (lastId != 0 && strcmp(lastPath, path) == 0) return lastId ^ print;
    CdDisc* d = discOpen(path);
    if (d == NULL) return 0;
    uint8_t raw[CD_RAW_SECTOR];
    uint64_t h = 0xCBF29CE484222325ull;
    for (int lba = 0x18; lba <= 0x28 && h != 0; lba++) {
        if (!discRead(d, lba, raw)) h = 0;
        for (int i = 0; h != 0 && i < 2048; i++) h = (h ^ raw[24 + i]) * 0x100000001B3ull;
    }
    discClose(d);
    if (h == 0) return 0;
    snprintf(lastPath, sizeof lastPath, "%s", path);
    lastId = h;
    return h ^ print;
}

void stateFillHeader(StateHeader* h, size_t bodySize, const uint8_t* body) {
    memset(h, 0, sizeof(*h));
    memcpy(h->buildId, stateBuildId(), 16);
    snprintf(h->appVersion, sizeof h->appVersion, "%s", stateAppVersion());
    h->engine = (uint32_t)engineThis();
    snprintf(h->region, sizeof h->region, "%s", REGION);
    h->disc = (uint32_t)cdBootDiscNumber();
    snprintf(h->serial, sizeof h->serial, "%s", serialOf((int)h->disc));
    h->sectors = (uint32_t)cdDiscSectorCount();
    h->vblank = hwVSyncCount();
    h->savedAt = (int64_t)time(NULL);
    h->playTime = (uint32_t)g_playTimeHours * 3600u + (uint32_t)g_playTimeMinutes * 60u + g_playTimeSeconds;
    h->mode = portGameMode();
    h->place = h->mode == 1 ? (int32_t)gameState.m231A_fieldID : -1;
    const char* mode = h->mode >= 0 && h->mode < 7 ? modeNames[h->mode] : "Starting";
    if (h->place >= 0) {
        snprintf(h->label, STATE_LABEL_SHOWN + 1, "%s %d", mode, h->place);
    } else {
        snprintf(h->label, STATE_LABEL_SHOWN + 1, "%s", mode);
    }
    h->discId = stateDiscIdentity(NULL);
    snprintf(h->discName, sizeof h->discName, "%s", portDataDiscName());
    const char* clock = envText("XG_CLOCK");
    h->flags = clock != NULL && strcmp(clock, "step") == 0 ? STATE_FLAG_STEPPED : 0;
    h->dumpFrames = spuOutputDumpFrames();
    h->thumbW = STATE_THUMB_W;
    h->thumbH = STATE_THUMB_H;
    h->bodySize = bodySize;
    h->bodyHash = body != NULL ? stateHash(body, bodySize, 0) : 0;
}

void stateFillAbout(StateAbout* about) {
    /* Even outside the field, its id still says which room or world map
     * the game left. The field copies its variables back on leaving,
     * but Continue can still be displaying Finished in the title field
     * after the card has replaced gameState, before the sync flag changes.
     * Use live variables only for the field that owns them. The high two
     * bits are flags. During a change the sync flag also guards the copy.
     *
     * portResetGameMode(1) zeroes fieldVars, kernelAndFieldStatesSynced and
     * rawFieldScriptData until initFieldData finishes that copy. */
    int mode;
    stateMadeIn(1, gameState.m231A_fieldID, &mode, &about->room);
    int live = portGameMode() == 1 && rawFieldScriptData != NULL && kernelAndFieldStatesSynced != 1 &&
               (fieldMapNumber & 0x3FFF) == (gameState.m231A_fieldID & 0x3FFF);
    about->step = live ? fieldVars[0] : gameState.m1930_fieldVarsBackup[0];
    unsigned mask = gameState.m1D30_partyMemberBitField & gameState.m1D32_partyFrameMask & 0x7FFu;
    for (int i = 0; i < 3; i++) {
        unsigned member = gameState.m1D34_currentParty[i];
        int level = member < 11 && ((mask >> member) & 1u) ? gameState.m26C_party[member].m62_Level : 0;
        int present = level >= 1 && level <= 99;
        about->party[i] = present ? (int)member : -1;
        about->level[i] = present ? level : 0;
    }
}

static uint8_t expand5(unsigned v) {
    return (uint8_t)(v << 3 | v >> 2);
}

/* The display area of the saved VRAM as 8-bit RGB. */
static void displayRgb(const GpuDisplay* d, const uint16_t* vram, uint8_t* out) {
    for (int y = 0; y < d->h; y++) {
        const uint16_t* row = vram + (size_t)((d->y + y) & (VRAM_H - 1)) * VRAM_W;
        uint8_t* o = out + (size_t)y * d->w * 3;
        for (int x = 0; x < d->w; x++, o += 3) {
            if (!d->enabled) {
                o[0] = o[1] = o[2] = 0;
            } else if (d->rgb24) {
                for (int k = 0; k < 3; k++) {
                    int n = x * 3 + k;
                    uint16_t w = row[(d->x + (n >> 1)) & (VRAM_W - 1)];
                    o[k] = (uint8_t)(n & 1 ? w >> 8 : w);
                }
            } else {
                uint16_t c = row[(d->x + x) & (VRAM_W - 1)];
                o[0] = expand5(c & 31);
                o[1] = expand5((c >> 5) & 31);
                o[2] = expand5((c >> 10) & 31);
            }
        }
    }
}

uint8_t* stateThumbnail(void) {
    const GpuDisplay* d = gpuDisplay();
    uint8_t* thumb = calloc((size_t)STATE_THUMB_W * STATE_THUMB_H, 3);
    if (thumb == NULL || d == NULL || d->w <= 0 || d->h <= 0 || d->w > 1024 || d->h > 512) {
        return thumb;
    }
    uint8_t* rgb = malloc((size_t)d->w * d->h * 3);
    if (rgb == NULL) {
        return thumb;
    }
    displayRgb(d, vramSaved(), rgb);
    for (int ty = 0; ty < STATE_THUMB_H; ty++) {
        int y0 = ty * d->h / STATE_THUMB_H, y1 = (ty + 1) * d->h / STATE_THUMB_H;
        for (int tx = 0; tx < STATE_THUMB_W; tx++) {
            int x0 = tx * d->w / STATE_THUMB_W, x1 = (tx + 1) * d->w / STATE_THUMB_W;
            unsigned sum[3] = {0, 0, 0}, n = 0;
            for (int y = y0; y < (y1 > y0 ? y1 : y0 + 1); y++) {
                for (int x = x0; x < (x1 > x0 ? x1 : x0 + 1); x++) {
                    const uint8_t* p = rgb + ((size_t)y * d->w + x) * 3;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    n++;
                }
            }
            uint8_t* o = thumb + ((size_t)ty * STATE_THUMB_W + tx) * 3;
            for (int k = 0; k < 3; k++) {
                o[k] = (uint8_t)(sum[k] / (n ? n : 1));
            }
        }
    }
    free(rgb);
    return thumb;
}

/* ---- capture and restore -------------------------------------------------------------- */

static uint8_t* capturePlain(size_t* size, uint32_t flags, int beside) {
    XgState s;
    memset(&s, 0, sizeof s);
    s.mode = MODE_SAVE;
    s.wideFull = (flags & STATE_FLAG_WIDE_FULL) != 0;
    s.later = 1;
    CPU_TIME_BEGIN(CPU_STATE);
    if (!beside) stateLateFinish(); /* an anchor's pixels still on their way: this one reads the device itself */
    gp0StateFlush(); /* the batch ended: what the device drew can be read back */
    walk(&s);
    copiesFinish(&s);
    CPU_TIME_END(CPU_STATE);
    if (s.failed) {
        fprintf(stderr, "state: capture failed: %s\n", s.why);
        free(s.out);
        *size = 0;
        return NULL;
    }
    *size = s.size;
    return s.out;
}

uint8_t* stateCapture(size_t* size, uint32_t flags) {
    return capturePlain(size, flags, 0);
}

#if XG_TEST_HOOKS
uint8_t* stateCaptureBeside(size_t* size, uint32_t flags) {
    return capturePlain(size, flags, 1);
}
#endif
#endif

int stateCaptureLate(uint8_t** body, size_t* cap, size_t* size, int wideFull, char* why, size_t whySize) {
    XgState s;
    memset(&s, 0, sizeof s);
    s.mode = MODE_SAVE;
    s.out = *body;
    s.cap = *cap;
    s.late = 1;
    s.wideFull = wideFull;
    s.later = 1;
    CPU_TIME_BEGIN(CPU_STATE);
    stateLateBodyFinish(); /* (the body before's, were it still owed: their set has one buffer) */
    gp0StateFlush();
    walk(&s);
    /* The copies are already recorded before any subsequent drawing.
     * Normally let the frame submit them. A separate submission uses an
     * extra frame context and can make this vblank wait on two fences.
     * Rewind can need the pixels one vblank later. An immediate save
     * without rewind can still submit them itself through gvkLateWait. */
    if (rewindEnabled()) gvkLateSubmit(GVK_LATE_BODY);
    copiesFinish(&s);
    CPU_TIME_END(CPU_STATE);
    *body = s.out; /* (on a failure the buffer as it was, kept for the next) */
    *cap = s.cap;
    if (s.failed) {
        lateDrop(GVK_LATE_BODY);
        snprintf(why, whySize, "%s", s.why);
        return 0;
    }
    *size = s.size;
    lateBody = s.out;
    lateBodyOwed = lateq[GVK_LATE_BODY].count > 0;
    return 1;
}

int stateLateBodyOwed(void) {
    return lateBodyOwed;
}

static void loadedHooks(uint64_t dumpFrames) {
    precisionStateLoaded();
    etcStateLoaded();
    /* The field frame a load interrupts never reaches the end that switches the sprites' extra precision off,
     * and another mode's state would run with it until the next field frame. A field state keeps it as it is:
     * it may go on inside a frame, from a script's wait (OPX_DF) before that frame's sprite steps, and
     * nothing in it says whether it does. The field sets it again at each frame's start. */
    if (portGameMode() != 1) { /* the loaded state's mode, kernel.c's numbers: 1 is the field */
        pcGameplaySetSpritePrecise(0);
    }
    mouseStateLoaded();
    mouseBattleStateLoaded();
    rumbleGameStateLoaded();
    if (!photoActive()) wideRoomClear(); /* a photo keeps the same room, even as it fades out */
    spuOutputStateLoaded(dumpFrames);
    gpuStateLoaded();
    dumpStateLoaded();
    retailMemForget();
    achievementsStateLoaded();
}

static int putDiscIn(int disc) {
    if (cdBootDiscNumber() == disc) {
        return 1;
    }
    if (!cdSwapForReset() || cdBootDiscNumber() != disc) {
        return 0;
    }
    fprintf(stderr, "state: disc %d put in for the state\n", disc);
    return 1;
}

int stateVerified(const StateHeader* h, const uint8_t* body, char* why, size_t size) {
    XgState s;
    memset(&s, 0, sizeof s);
    s.mode = MODE_VERIFY;
    stateChunkBegin(&s.in, body, (size_t)h->bodySize);
#ifdef XG_STATE_RESTART_TEST
    s.part = "test";
    parkedGameIo(&s);
#else
    walk(&s);
#endif
    if (!s.failed && s.in.pos != s.in.size) {
        fail(&s, "the state has more than this build reads");
    }
    if (s.failed) {
        snprintf(why, size, "%s", s.why);
        return 0;
    }
    return 1;
}

/* ---- the chunk lists of rewind.c (stateimage.h) -------------------------------------- */

static int listedCap;

int stateListChunks(const StateChunkRef** chunks, int* count, int late) {
    stateLateFinish(); /* the last list's, if still owed (its buffers are reused) */
    uint8_t* out = listingSpare.out;
    size_t cap = listingSpare.cap;
    listingSpare.out = listing.out;
    listingSpare.cap = listing.cap;
    ListEntry* list = listing.list;
    int listCap = listing.listCap;
    memset(&listing, 0, sizeof listing);
    listing.mode = MODE_LIST;
    listing.out = out;
    listing.cap = cap;
    listing.list = list;
    listing.listCap = listCap;
    listing.late = late;
    gp0StateFlush();
    walk(&listing);
    /* Scripted capture may need the pixels at its very next park. During
     * play, carry the copies in the frame's submission and defer a capture
     * if the previous one is still in flight. */
    if (late && hwSteppedClock()) gvkLateSubmit(GVK_LATE_LIST);
    if (listing.failed) {
        fprintf(stderr, "state: a capture's chunk list failed: %s\n", listing.why);
        lateDrop(GVK_LATE_LIST);
        return 0;
    }
    if (listedCap < listing.listCount) {
        StateChunkRef* more = realloc(listed, (size_t)listing.listCount * sizeof(*listed));
        if (more == NULL) {
            fprintf(stderr, "state: out of memory for a capture's chunk list\n");
            lateDrop(GVK_LATE_LIST);
            return 0;
        }
        listed = more;
        listedCap = listing.listCount;
    }
    for (int i = 0; i < listing.listCount; i++) {
        const ListEntry* e = &listing.list[i];
        listed[i].tag = (const char*)listing.out + e->tagOff;
        listed[i].tagLen = e->tagLen;
        listed[i].data = e->data != NULL ? e->data : e->direct ? NULL : listing.out + e->dataOff;
        listed[i].size = e->size;
        listed[i].late = e->late;
        /* the listing's copies and the device's mappings stay until the list after next;
         * a module's snapshot aside too (its next snapshot comes after that compare) */
        listed[i].stable = e->data == NULL || e->aside;
        listed[i].unchanged = e->unchanged;
    }
    *chunks = listed;
    *count = listing.listCount;
    return 1;
}

int stateRestoreChunks(const StateChunkRef* chunks, int count, int disc, uint64_t dumpFrames, char* why,
                       size_t whySize) {
    XgState s;
    memset(&s, 0, sizeof s);
    s.mode = MODE_VERIFY;
    s.chunks = chunks;
    s.chunkCount = count;
    walk(&s);
    if (!s.failed && s.chunk != count) {
        fail(&s, "the capture has more than this build reads");
    }
    if (s.failed) {
        snprintf(why, whySize, "%s", s.why);
        return 0;
    }
    putDiscIn(disc);
    memset(&s, 0, sizeof s);
    s.mode = MODE_LOAD;
    s.chunks = chunks;
    s.chunkCount = count;
    walk(&s);
    if (s.failed) {
        fprintf(stderr, "state: restore failed half way (%s)\n", s.why);
        abort();
    }
    loadedHooks(dumpFrames);
    return 1;
}

#ifndef XG_STATE_RESTART_TEST /* loadsavetest.c restores its own parked game. */
static void restore(const StateHeader* h, const uint8_t* body, int converted) {
    XgState s;
    stateLateFinish();
    /* A picture returns to the same moment with the same anchor. A raw
     * load takes the slot's own, a converted one none (serveLoad). */
    if (!photoActive()) stateAnchorDrop();
    memset(&s, 0, sizeof s);
    s.mode = MODE_LOAD;
    s.converted = converted;
    stateChunkBegin(&s.in, body, (size_t)h->bodySize);
    putDiscIn((int)h->disc);
    walk(&s);
    if (s.failed) {
        /* Verified just before: cannot happen short of memory corruption. */
        fprintf(stderr, "state: load failed half way (%s)\n", s.why);
        abort();
    }
    loadedHooks(h->dumpFrames);
}
#endif

/* A stackless power-on image for online play. The local timelines can be
 * different when their menus open. Start both from the untouched machine
 * and keep the caller's parked stack separately for the return trip. */
static uint8_t* bootPacked;
static size_t bootPackedSize, bootRawSize;
static StateHeader bootHeader;
static SDL_Thread* bootPackThread;
static uint8_t* bootRawPending;
static size_t bootRawPendingSize;

static int SDLCALL bootPackRun(void* unused) {
    (void)unused;
    uint8_t* raw = bootRawPending;
    size_t size = bootRawPendingSize;
    bootRawPending = NULL;
    bootRawPendingSize = 0;
    uint8_t* out = malloc(statePackBound(size));
    if (out != NULL) {
        size_t packedSize = statePack(raw, size, out);
        uint8_t* fit = realloc(out, packedSize ? packedSize : 1);
        bootPacked = fit ? fit : out;
        bootPackedSize = packedSize;
        bootRawSize = size;
        bootHeader.bodySize = size;
    }
    free(raw);
    return 0;
}

static void bootPackFinish(void) {
    if (bootPackThread != NULL) {
        SDL_WaitThread(bootPackThread, NULL);
        bootPackThread = NULL;
    }
}

void stateRememberBoot(void) {
    if (stateAnchorEnabled()) gvkPrepareAnchorReadback();
    bootPackFinish();
    size_t size;
    uint8_t* raw = stateCapture(&size, 0);
    if (raw == NULL) {
        return; /* (no boot image: online play says it is not available) */
    }
    bootHeader.disc = cdBootDiscNumber();
    bootRawPending = raw;
    bootRawPendingSize = size;
    bootPackThread = hostThreadCreate(bootPackRun, "boot state pack", NULL);
    if (bootPackThread == NULL) {
        bootPackRun(NULL);
    } else {
        static int registered;
        if (!registered) {
            registered = 1;
            atexit(bootPackFinish);
        }
    }
}

int stateBootAvailable(void) {
    bootPackFinish();
    return bootPacked != NULL && bootPackedSize != 0;
}

static uint8_t* bootImage(size_t* size) {
    if (!stateBootAvailable()) return NULL;
    uint8_t* raw = malloc(bootRawSize);
    if (!raw || !stateUnpack(bootPacked, bootPackedSize, raw, bootRawSize)) {
        free(raw);
        return NULL;
    }
    if (size) *size = bootRawSize;
    return raw;
}

void stateRestoreBoot(void) {
    uint8_t* raw = bootImage(NULL);
    if (!raw) abort();
    restore(&bootHeader, raw, 0);
    free(raw);
    stackless = 0; /* the caller starts kernelMain on its fresh stack */
}

/* ---- requests ----------------------------------------------------------------------------- */

enum { REQ_NONE, REQ_SAVE, REQ_LOAD, REQ_REWIND, REQ_RESTART, REQ_RETURN, REQ_ANCHOR, REQ_PHOTO };

static struct {
    int kind;
    int slot;            /* 1..STATE_SLOTS, STATE_UNDO, -1: path */
    char path[1100];
    int sync;            /* write before going on (the harness) */
    int followSymlink;   /* 1 ONLY for explicit CLI --state FILE */
    int fromDebug;       /* keep the load isolated even if the menu exits while a card is busy */
    int rewind;          /* REQ_REWIND: REWIND_CAPTURE or REWIND_BACK */
    int safe;            /* REQ_SAVE: only at a safe point (stateSafePark: a canonical state's) */
    int exact;           /* ... a slot's, taken now between safe points with the anchor (stateVBlankPoint) */
    uint32_t notifyAt;   /* tell the player if a slot is still waiting at this vblank */
    int notifyPending;
    int keep;            /* REQ_RESTART: discard, keep in memory or write undo (stateimage.h) */
    void (*entry)(void); /* REQ_RESTART: where the game starts again */
} req;

/* One-shot load approval pinned to exact raw file BLAKE2b-256 (from pending-load.bin at startup,
 * or from the UI trust prompt). Consumed once by serveLoad(). */
static struct {
    int active;
    uint8_t fileDigest[STATE_MAC_SIZE];
    int cacheSchema; /* 1 when "Always accept this device" was chosen */
    int rememberFile; /* unsigned only, after rechecking the bytes */
} approvedLoad;

/* Pending interactive modal prompt raised by serveLoad() and drawn by uiVBlank(). */
static struct {
    StatePrompt info;
    uint8_t rawDigest[STATE_MAC_SIZE];
    int followSymlink;
    int fromDebug;
    uint8_t* ownedThumb;
} promptState;

static void clearPrompt(void) {
    free(promptState.ownedThumb);
    memset(&promptState, 0, sizeof promptState);
}

int statePromptPending(StatePrompt* out) {
    if (promptState.info.kind == STATE_PROMPT_NONE) {
        return 0;
    }
    if (out != NULL) {
        *out = promptState.info;
    }
    return 1;
}

static int request(int kind, int slot, const char* path);

void statePromptDecide(int accept, int alwaysAccept) {
    if (promptState.info.kind == STATE_PROMPT_NONE) {
        return;
    }
    int kind = promptState.info.kind;
    int slot = promptState.info.slot;
    int follow = promptState.followSymlink;
    int fromDebug = promptState.fromDebug;
    int targetEngine = promptState.info.targetEngine;
    char path[1100];
    snprintf(path, sizeof path, "%s", promptState.info.path);
    uint8_t rawDigest[STATE_MAC_SIZE];
    memcpy(rawDigest, promptState.rawDigest, STATE_MAC_SIZE);
    uint32_t deviceKind = promptState.info.deviceKind;
    uint8_t devicePk[STATE_PK_SIZE];
    memcpy(devicePk, promptState.info.devicePk, STATE_PK_SIZE);
    char appVersion[16];
    snprintf(appVersion, sizeof appVersion, "%s", promptState.info.appVersion);
    clearPrompt();

    if (!accept || kind == STATE_PROMPT_DAMAGED) {
        if (kind == STATE_PROMPT_SIGNED || kind == STATE_PROMPT_UNSIGNED) {
            stateLog("Not loaded (%s): player chose not to load the untrusted save state", path);
        } else if (kind == STATE_PROMPT_OTHER_ENGINE) {
            stateLog("Not loaded (%s): player cancelled switching to the %s engine", path, engineTitle(targetEngine));
        }
        return;
    }
    if (kind == STATE_PROMPT_OTHER_ENGINE) {
        char why[256];
        uint32_t pendingSlot = (slot >= 1 && slot <= STATE_SLOTS) ? (uint32_t)slot : 0u;
        if (!statePendingWrite((uint32_t)targetEngine, pendingSlot, path, rawDigest, why, sizeof why)) {
            stateLog("Cannot prepare restart to load %s: %s", path, why);
            presentNoticeWhy(N_("The file cannot be written"), N_("Cannot load the state"));
            return;
        }
        if (!engineRestart(targetEngine)) {
            statePendingClear();
            stateLog("Cannot switch to the %s engine to load %s", engineTitle(targetEngine), path);
            presentNoticeWhy(N_("Saved by the other engine"), N_("Cannot load the state"));
        }
        return;
    }
    /* Trust prompt accepted (STATE_PROMPT_SIGNED or STATE_PROMPT_UNSIGNED). */
    int cacheSchema = 0;
    if (kind == STATE_PROMPT_SIGNED && alwaysAccept) {
        if (stateDevicesAdd(devicePk, deviceKind, appVersion)) {
            stateSlotsInvalidateTrust();
            cacheSchema = 1;
        } else {
            fprintf(stderr, "state: could not save accepted device; loading once\n");
        }
    }
    int queued = 0;
    if (slot >= 0 && slot <= STATE_SLOTS) {
        queued = request(REQ_LOAD, slot, NULL);
    } else if (follow) {
        queued = request(REQ_LOAD, -1, path);
        if (queued) req.followSymlink = 1;
    } else {
        queued = request(REQ_LOAD, -1, path);
    }
    if (queued) {
        req.fromDebug |= fromDebug;
        approvedLoad.active = 1;
        memcpy(approvedLoad.fileDigest, rawDigest, STATE_MAC_SIZE);
        approvedLoad.cacheSchema = cacheSchema;
        approvedLoad.rememberFile = kind == STATE_PROMPT_UNSIGNED && alwaysAccept;
    }
}

/* An extra mode suspends the whole game. Keep its temporary battle speed
 * alongside the state, outside the bytes a save writes. */
typedef struct {
    uint8_t* body;
    StateHeader header;
    BattleSpeedKept battleSpeed;
} KeptGame;
static KeptGame kept;

/* A picture of a match must leave the game kept for its return alone. */
static struct {
    uint8_t* body;
    StateHeader header;
} photoCopy;

int statePhotoTake(void) {
    size_t size;
    rewindSettle(); /* finish the previous capture's reads before using its scratch space */
    photoCopy.body = stateCapture(&size, 0);
    if (!photoCopy.body) return 0;
    stateFillHeader(&photoCopy.header, size, photoCopy.body);
    gameTextNotesKeep();
    return 1;
}

void statePhotoPutBack(void) {
    restore(&photoCopy.header, photoCopy.body, 0);
    gameTextNotesBack();
}

void statePhotoDrop(void) {
    free(photoCopy.body);
    photoCopy.body = NULL;
    rewindPhotoEnd();
}

/* Show a note after two seconds of waiting for a safe point. */
#define SAFE_WAIT 120

int netplayWaiting(void) __attribute__((weak)); /* netplay.c, absent from standalone tools */
int portDebugMenuActive(void) __attribute__((weak)); /* options.c, absent from standalone tools */
void portDebugMenuClear(void) __attribute__((weak)); /* options.c, absent from standalone tools */
int portStartWaiting(void) __attribute__((weak));
void loadSaveCancel(void) __attribute__((weak));
void loadSaveVBlank(uint32_t vblank) __attribute__((weak));

static int sessionBusy(void) {
    return (netplayActive && netplayActive()) || (netplayWaiting && netplayWaiting());
}

static int available(int loadSlot, const char** why) {
    if (req.kind == REQ_PHOTO) {
        if (why) *why = "Save states are off";
        return 0;
    }
    if (sessionBusy()) {
        /* Both players' games must stay the same: neither side jumps alone. */
        if (why) *why = "Save states are off during an online session";
        return 0;
    }
    if (kept.body != NULL) {
        /* The game the match came from waits in memory; a state of the match loaded later would have
         * no game to go back to, a state of before it would leave the match without it. */
        if (why) *why = "Save states are off while your game is suspended for an extra mode";
        return 0;
    }
    if ((!loadSlot || !portDebugMenuClear) && portDebugMenuActive && portDebugMenuActive()) {
        if (why) *why = "In the Debug menu, you can only load a slot";
        return 0;
    }
#if defined(__x86_64__) || defined(__aarch64__)
    if (!gameStackActive() && gameStackBase() == NULL) {
        if (why) *why = "Save states need the game on its own stack (not in this build)";
        return 0;
    }
    if (why) *why = NULL;
    return 1;
#else
    if (why) *why = "Save states are not available on this platform yet";
    return 0;
#endif
}

int stateAvailable(const char** why) {
    return available(0, why);
}

int stateLoadAvailable(const char** why) {
    return available(1, why);
}

int stateBusy(void) {
    return req.kind != REQ_NONE;
}

/* ---- the Battle arena's restart and return (stateimage.h) ----------------------------------- */

int stateRestartAvailable(const char** why) {
    if (why) *why = NULL;
    if (portStartWaiting && portStartWaiting()) {
        if (why) *why = PORT_START_WAITING;
        return 0;
    }
    if (sessionBusy()) {
        if (why) *why = "Not in an online session's window.";
        return 0;
    }
    if (stateKept()) {
        if (why) *why = "Return to your game before starting another extra mode.";
        return 0;
    }
    if (stateBusy()) {
        if (why) *why = "Please wait for the current save, load or mode change.";
        return 0;
    }
    if (envText("XG_SLOWDOWN") != NULL || portOverlayCd()) {
        if (why) *why = "Not during the slowdown replay or with XG_OVERLAY_CD";
        return 0;
    }
#if defined(__x86_64__) || defined(__aarch64__)
    if (!gameStackActive() && gameStackBase() == NULL) {
        if (why) *why = "Needs the game on its own stack (not in this build)";
        return 0;
    }
    return 1;
#else
    if (why) *why = "Not available on this platform yet";
    return 0;
#endif
}

/* What a pending request is, for the notes. */
static const char* pendingWhat(void);

void stateRequestRestart(int keep, void (*entry)(void)) {
    if (req.kind == REQ_PHOTO) return;
    /* A restart or the return to the kept game already pending is never replaced (its caller
     * waits for it: netplay.c's startingMenuBattle, the arena's launch); a save or load the
     * player asked for gives way to it, with a note. */
    if (req.kind == REQ_RESTART || req.kind == REQ_RETURN) {
        fprintf(stderr, "state: a restart asked while %s is pending: the first goes on\n", pendingWhat());
        return;
    }
    if (req.kind == REQ_SAVE || req.kind == REQ_LOAD) {
        if (req.kind == REQ_LOAD) {
            approvedLoad.active = 0;
            approvedLoad.cacheSchema = 0;
        }
        stateLog("%s dropped: the game is changing mode", pendingWhat());
        presentNoticeWhy(N_("The game is changing mode"), req.kind == REQ_SAVE ? N_("Not saved") : N_("Not loaded"));
    }
    req.kind = REQ_RESTART;
    req.keep = keep;
    req.entry = entry;
}

void stateRequestReturn(void) {
    if (req.kind == REQ_PHOTO) return;
    if (kept.body == NULL) {
        return;
    }
    if (req.kind == REQ_RESTART || req.kind == REQ_RETURN) {
        fprintf(stderr, "state: the return asked while %s is pending: the first goes on\n", pendingWhat());
        return;
    }
    if (req.kind == REQ_SAVE || req.kind == REQ_LOAD) {
        if (req.kind == REQ_LOAD) {
            approvedLoad.active = 0;
            approvedLoad.cacheSchema = 0;
        }
        stateLog("%s dropped: the game is changing mode", pendingWhat());
        presentNoticeWhy(N_("The game is changing mode"), req.kind == REQ_SAVE ? N_("Not saved") : N_("Not loaded"));
    }
    req.kind = REQ_RETURN;
}

int stateKept(void) {
    return kept.body != NULL;
}

int stateLoadingFile(void) {
    return req.kind == REQ_LOAD;
}

int stateRestartPending(void) {
    return req.kind == REQ_RESTART || req.kind == REQ_RETURN;
}

void stateDropCardRestart(void) {
    /* The restart's own reset runs after stateServe clears req.kind. */
    if (req.kind != REQ_RESTART || req.keep != STATE_KEEP_UNDO) return;
    req.kind = REQ_NONE;
    if (loadSaveCancel) loadSaveCancel();
}

void stateKeptDrop(void) {
    free(kept.body);
    kept = (KeptGame){0};
}

#ifndef XG_STATE_SERVE_TEST /* outputtest.c supplies the work done with the game parked. */
static void serveRestart(void) {
    if (req.keep == STATE_KEEP_UNDO) {
        /* A Debug menu run must not come back as a normal game via Undo.
         * Otherwise capture before the disc changes, as in serveLoad. */
        char undo[1100];
        if ((!portDebugMenuActive || !portDebugMenuActive()) && stateSlotPath(STATE_UNDO, undo, sizeof undo)) {
            size_t size;
            uint8_t* body = stateCapture(&size, 0);
            if (body) stateWrite(undo, "undo", body, size, 0, 0, 0);
        }
    } else if (req.keep) {
        size_t size;
        stateKeptDrop();
        kept.body = stateCapture(&size, 0);
        if (kept.body == NULL) {
            /* Not optional: the restart would lose the player's game. */
            fprintf(stderr, "state: out of memory for the game kept while an extra mode runs\n");
            abort();
        }
        stateFillHeader(&kept.header, size, kept.body);
        kept.battleSpeed = battleSpeedKeep();
        fprintf(stderr, "state: the game kept in memory (%zu bytes) at vblank %u\n", size, kept.header.vblank);
    }
    rewindReset(); /* the history is the timeline left behind */
    stateAnchorDrop();
    gameStackRestart(req.entry); /* the game's frames are dropped: it starts at entry when the host switches back */
}

static void serveReturn(void) {
    KeptGame game = kept;
    kept = (KeptGame){0}; /* stateAvailable while the hooks run */
    stackless = 0;
    restore(&game.header, game.body, 0);
    battleSpeedReturn(game.battleSpeed); /* after the ordinary load reset */
    free(game.body);
    if (stackless) {
        gameStackRestart(pcResumeGame); /* (cannot happen: the kept game has its frames) */
        stackless = 0;
    }
    rewindReset();
    fprintf(stderr, "state: the kept game is back (vblank %u)\n", game.header.vblank);
}
#endif

static const char* pendingWhat(void) {
    static char text[80];
    switch (req.kind) {
    case REQ_SAVE:
        if (req.slot > 0) snprintf(text, sizeof text, "The save to slot %d", req.slot);
        else snprintf(text, sizeof text, "A save");
        return text;
    case REQ_LOAD:
        if (req.slot > 0) snprintf(text, sizeof text, "The load of slot %d", req.slot);
        else snprintf(text, sizeof text, "A load");
        return text;
    case REQ_RESTART:
        return "a mode change";
    case REQ_RETURN:
        return "the return to your game";
    default:
        return "nothing";
    }
}

/* One request at a time (xg-89ft.31): a save, load, restart or return pending is never replaced by
 * another save or load, which is refused with a note; a rewind capture or an anchor (nothing the
 * player asked for) gives way. 0 when refused. */
static int requestFree(int kind, int slot) {
    if (req.kind == REQ_NONE || req.kind == REQ_REWIND || req.kind == REQ_ANCHOR) {
        return 1;
    }
    const char* what = kind == REQ_SAVE ? "Not saved" : "Not loaded";
    char slotText[24] = "";
    if (slot > 0) snprintf(slotText, sizeof slotText, " (slot %d)", slot);
    const char* shown = kind == REQ_SAVE ? N_("Not saved") : N_("Not loaded");
    if (req.kind == REQ_SAVE && req.safe && req.slot > 0) {
        stateLog("%s%s: slot %d is still waiting for a safe point to save", what, slotText, req.slot);
        presentNoticeText(shown, N_("Another save waits for a safe point"));
    } else if (req.kind == REQ_RESTART || req.kind == REQ_RETURN) {
        stateLog("%s%s: the game is changing mode", what, slotText);
        presentNoticeText(shown, N_("The game is changing mode"));
    } else {
        stateLog("%s%s: %s is still going on", what, slotText, pendingWhat());
        presentNoticeText(shown, N_("Another save or load is under way"));
    }
    return 0;
}

/* 1 when the request is taken (req holds it), 0 when refused (with a note). */
static int request(int kind, int slot, const char* path) {
    if (path != NULL && strlen(path) >= sizeof req.path) {
        const char* what = kind == REQ_SAVE ? "Not saved" : "Not loaded";
        const char* shown = kind == REQ_SAVE ? N_("Not saved") : N_("Not loaded");
        stateLog("%s: file path is too long", what);
        presentNoticeText(shown, N_("The file's path is too long"));
        return 0;
    }
    const char* why;
    if (!available(kind == REQ_LOAD && slot >= 1 && slot <= STATE_SLOTS, &why)) {
        stateLog("%s", why);
        presentNoticeText(why, NULL); /* (ui/states.cpp offReasons has them for the catalogs) */
        return 0;
    }
    if (!requestFree(kind, slot)) {
        return 0;
    }
    stateSlotsRecover(); /* (a slot's file a crash left beside it, before it is saved or loaded) */
    req.kind = kind;
    req.slot = slot;
    req.sync = 0;
    req.followSymlink = 0;
    req.fromDebug = kind == REQ_LOAD && portDebugMenuActive && portDebugMenuActive();
    req.safe = 0;
    req.exact = 0;
    req.notifyPending = 0;
    if (path != NULL) {
        snprintf(req.path, sizeof req.path, "%s", path);
    } else if (!stateSlotPath(slot, req.path, sizeof req.path)) {
        if (errno == ENAMETOOLONG) {
            stateLog("The slot's file path is too long");
            presentNotice(N_("The file's path is too long"));
        } else {
            stateLog("No folder for save states (XG_SETTINGS=none): set XG_STATE_DIR");
            presentNotice(N_("No folder for save states"));
        }
        if (req.kind == REQ_LOAD) {
            approvedLoad.active = 0;
            approvedLoad.cacheSchema = 0;
        }
        req.kind = REQ_NONE;
        return 0;
    }
    return 1;
}

void stateRequestSave(int slot) {
    if (slot < 1 || slot > STATE_SLOTS) {
        return;
    }
    if (!request(REQ_SAVE, slot, NULL)) {
        return;
    }
#ifndef XG_PORTABLE_SLOTS_OFF
    {
        if (!statePortableOn()) {
            req.kind = REQ_NONE;
            stateLog("State not saved (slot %d): this build has no state schema", slot);
            presentNoticeWhy(N_("This build has no state schema"), N_("Cannot save to slot %d"), slot);
            return;
        }
        req.safe = 1;
        req.notifyAt = hwVSyncCount() + SAFE_WAIT;
        req.notifyPending = 1;
    }
#endif
}

int stateSlotsPortable(void) {
#ifdef XG_PORTABLE_SLOTS_OFF
    return 0;
#else
    return 1;
#endif
}

int stateAddressesMove(void) {
    static SDL_AtomicInt known; /* 0 not yet, 1 fixed, 2 moving: the same for the whole run (the menu asks per frame) */
    int k = SDL_GetAtomicInt(&known);
    if (k == 0) {
        k = 2;
        if (stateImageBias() == 0) {
            k = 1; /* at its link addresses: a fixed executable (a build without XG_PIE), or a Windows release
                      at its preferred base (Windows moves an image once per boot, not per run) */
        }
#if defined(__linux__) && !defined(__ANDROID__)
        int now = personality(0xffffffff);
        if (now != -1 && (now & ADDR_NO_RANDOMIZE)) {
            k = 1; /* randomisation off for this process: XG_FIXED_ADDRESSES (main.c) */
        }
#endif
        SDL_SetAtomicInt(&known, k);
    }
    return k == 2;
}

void stateRequestLoad(int slot) {
    if (slot < 0 || slot > STATE_SLOTS) {
        return;
    }
    request(REQ_LOAD, slot, NULL);
}

void stateRequestLoadFile(const char* path) {
    request(REQ_LOAD, -1, path);
}

void stateRequestLoadFileCli(const char* path) {
    if (request(REQ_LOAD, -1, path)) {
        req.followSymlink = 1;
    }
}

void stateRequestApprovedLoad(const StatePendingLoad* pending) {
    if (pending == NULL || pending->path[0] == '\0') return;
    int slot = (pending->slot >= 1 && pending->slot <= STATE_SLOTS) ? (int)pending->slot : -1;
    int queued = slot > 0 ? request(REQ_LOAD, slot, pending->path) : request(REQ_LOAD, -1, pending->path);
    if (!queued) return;
    if (slot <= 0) {
        req.followSymlink = 1;
    }
    approvedLoad.active = 1;
    memcpy(approvedLoad.fileDigest, pending->fileDigest, STATE_MAC_SIZE);
    approvedLoad.cacheSchema = 0;
    approvedLoad.rememberFile = 0;
}

/* The harness's (stateharness.c): written or loaded before the game goes on. */
int stateRequestFile(int load, const char* path, int safe) {
    if (!request(load ? REQ_LOAD : REQ_SAVE, -1, path)) {
        return 0;
    }
    req.sync = 1;
    req.safe = safe;
    return 1;
}

void stateRequestDropSave(int slot) {
    if (req.kind == REQ_SAVE && req.slot == slot) {
        req.kind = REQ_NONE;
    }
}

void stateSoftReset(void) {
    /* A waiting host still plays locally. Once both sides agree, REQ_RESTART
     * protects the handoff until the match starts. */
    if ((netplayActive && netplayActive()) || req.kind == REQ_LOAD || req.kind == REQ_RESTART ||
        req.kind == REQ_RETURN || req.kind == REQ_PHOTO) {
        return;
    }
    if (req.kind == REQ_SAVE || req.kind == REQ_ANCHOR || req.kind == REQ_REWIND) {
        if (req.kind == REQ_SAVE) {
            stateLog("%s dropped: the game restarted", pendingWhat());
        }
        req.kind = REQ_NONE;
        req.safe = 0;
        req.exact = 0;
        req.notifyPending = 0;
    }
    rewindReset(); /* the history is the timeline left behind */
    stateAnchorDrop();
}

/* ---- the park and the serve ----------------------------------------------------------- */

static int parkAllowed(void);

void safeAuditVBlank(void);       /* safeaudit.c: XG_SAFE_AUDIT */
void safeAuditSafePoint(void);

void stateVBlankPoint(void) {
    if (req.kind == REQ_PHOTO) return;
    safeAuditVBlank();
    stateWriteFinish(0);
    stateHarnessCheck(hwVSyncCount());
    if (loadSaveVBlank) loadSaveVBlank(hwVSyncCount());
    if (req.kind == REQ_SAVE && req.safe) {
        /* A slot, and no safe point lately: the game is between safe points (a movie, an event, a
         * prompt). Saved now, with the last safe point's state for other builds (the anchor). */
        if (req.slot > 0 && stateAnchorBetween()) {
            if (parkAllowed()) {
                req.exact = 1;
                gameStackPark();
            }
            return;
        }
        if (req.notifyPending && (int32_t)(hwVSyncCount() - req.notifyAt) >= 0) {
            stateLog("Slot %d is waiting for a safe point to save", req.slot);
            presentNoticeWhy(N_("Waiting for a safe point"), N_("Saving to slot %d"), req.slot);
            req.notifyPending = 0;
        }
        return;
    }
    if (req.kind == REQ_NONE) {
        /* Rewind (rewind.c): a capture due, or the rewind input held. */
        int r = rewindWanted(hwVSyncCount());
        if (r == 0) {
            return;
        }
        req.kind = REQ_REWIND;
        req.rewind = r;
    }
    if (parkAllowed()) {
        gameStackPark();
    }
}

/* Whether the game may park for the request now (the request may be dropped). */
static int parkAllowed(void) {
    if (hwWorldCurrent() != NULL || !gameStackActive()) {
        return 0; /* not the game's own world: later */
    }
    /* A photo gives its own notice, including for a busy card. */
    int quiet = req.kind == REQ_REWIND || req.kind == REQ_ANCHOR || req.kind == REQ_PHOTO;
    /* While connecting, only the session's own restart may take the
     * game. A local request made just before the connection gives way. */
    int sessionRestart = req.kind == REQ_RESTART && req.keep != STATE_KEEP_UNDO;
    int online = (netplayActive && netplayActive()) ||
                 (!sessionRestart && req.kind != REQ_RETURN && netplayWaiting && netplayWaiting());
    if (envText("XG_SLOWDOWN") != NULL || portOverlayCd() || online) {
        if (!quiet) {
            stateLog("Save states are off during the slowdown replay, XG_OVERLAY_CD and online sessions");
            if (online) {
                presentNotice(N_("Save states are off during an online session"));
            } else {
                presentNoticeWhy(N_("Not during the slowdown replay or with XG_OVERLAY_CD"), N_("Save states are off"));
            }
        }
        if (req.kind == REQ_LOAD) {
            approvedLoad.active = 0;
            approvedLoad.cacheSchema = 0;
        }
        stateDropCardRestart();
        req.kind = REQ_NONE;
        return 0;
    }
    /* Battling's picture between drawn and not yet put back (its VRAM and bookkeeping go back
     * after the wait, from host memory no state carries: between.c pcBattling60WaitDone): a state
     * taken now would hold the picture's tile generations and wide arena, and one put back now
     * would be undone by that put-back (xg-9mlq). Later, as for a card access. */
    if (cardBusy(0) || cardBusy(1) || portSavedModuleOnHeap() ||
        vramBookkeepingHeld()) {
        if (quiet) {
            req.kind = REQ_NONE; /* no capture now (the next park tries again) */
        }
        return 0; /* a memory card access or file in progress, or a picture between: at its end */
    }
    /* A restart begins by shutting down what kernelMain set up (the game's softReboot), the sound driver the
     * last of it. In a boot not that far yet (an online session over at its first vblanks) the driver's
     * shutdown would write through memory only its set-up takes (xg-eifpv): at the first park after that. */
    if (req.kind == REQ_RESTART && musicStatusFlag == 0) {
        return 0;
    }
    return 1;
}

int statePhotoPark(void) {
    /* Keep the wish outside req until its own park. A held rewind may
     * already be due even before the next stateVBlankPoint sees it,
     * only while save states and rewind are available. */
    if (req.kind != REQ_NONE || (stateAvailable(NULL) && rewindWanted(hwVSyncCount()) == REWIND_BACK)) {
        return STATE_PHOTO_BUSY;
    }
    req.kind = REQ_PHOTO;
    if (!parkAllowed()) {
        req.kind = REQ_NONE;
        return STATE_PHOTO_REFUSED;
    }
    gameStackPark();
    return STATE_PHOTO_PARKED;
}

void stateSafePark(void) {
    if (req.kind == REQ_PHOTO) return;
    if (matchWaitFrame) matchWaitFrame();
    safeAuditSafePoint();
    int due = stateAnchorSafePoint();
    if (req.kind == REQ_SAVE && req.safe) {
        if (parkAllowed()) {
            gameStackPark();
        }
    } else if (req.kind == REQ_NONE && due) {
        req.kind = REQ_ANCHOR;
        if (parkAllowed()) {
            gameStackPark();
        }
        if (req.kind == REQ_ANCHOR) {
            req.kind = REQ_NONE; /* (not now: the next safe point) */
        }
    }
}

#if !defined(XG_STATE_SERVE_TEST) && !defined(XG_STATE_RESTART_TEST)
static int serveSave(void) {
    if (req.exact) {
        req.exact = 0;
        return stateAnchorSaveExact(req.path, req.slot, req.sync);
    }
    size_t size;
    uint64_t t0 = SDL_GetTicksNS();
    uint32_t flags = req.safe && req.slot > 0 ? STATE_FLAG_PORTABLE : 0;
    if (flags && wideStateNeedsFallback()) flags |= STATE_FLAG_WIDE_FULL;
    uint8_t* body = stateCapture(&size, flags);
    char what[64];
    if (req.slot > 0) {
        snprintf(what, sizeof what, "slot %d", req.slot);
    } else {
        const char* name = strrchr(req.path, '/');
        snprintf(what, sizeof what, "%.60s", name != NULL ? name + 1 : req.path);
    }
    if (stateLogOn()) {
        fprintf(stderr, "state: captured %zu bytes in %.2f ms\n", size, (double)(SDL_GetTicksNS() - t0) * 1e-6);
    }
    stateWrite(req.path, what, body, size, req.sync, flags, req.slot > 0 ? req.slot : 0);
    return 1;
}

#endif

#ifndef XG_STATE_SERVE_TEST
/* A load refused (serveLoad): its notice, reason a few words marked N_(). */
static void loadRefused(const char* reason) {
    if (req.slot > 0) {
        presentNoticeWhy(reason, N_("Cannot load slot %d"), req.slot);
    } else if (req.slot == STATE_UNDO) {
        presentNoticeWhy(reason, N_("Cannot undo the load"));
    } else {
        presentNoticeWhy(reason, N_("Cannot load the state"));
    }
}

/* A slot's state loaded (serveLoad), how as stateUsable said: its log line and
 * notice. ownMoved: this build's own state from an earlier run at another load
 * address (same schema and this installation's MAC, converted only because the
 * image moved): plain note and plain log line, as on a fixed-address build.
 * Another version keeps both its notice and "converted from version ...";
 * another build of the same version keeps "converted from another build of the
 * port" in the log (and its notice when unversioned: no other version made a
 * same-version state). */
static void loadedSlotLog(char* out, size_t size, int slot, const StateHeader* h, int how, int ownMoved,
                          const char* writer, int earlier, int64_t dropped) {
    char from[64] = "";
    if (how == LOADS_CONVERTED && earlier >= 0) {
        snprintf(from, sizeof from, ", %d s before it was saved", earlier);
    }
    int noteConverted = how == LOADS_CONVERTED && !ownMoved;
    if (noteConverted && dropped > 0) {
        snprintf(out, size, "Loaded slot %d (%s), converted from %s%s: %lld values not carried (the log lists them)",
                 slot, h->label, writer, from, (long long)dropped);
    } else if (noteConverted) {
        snprintf(out, size, "Loaded slot %d (%s), converted from %s%s", slot, h->label, writer, from);
    } else if (how == LOADS_CONVERTED && dropped > 0) {
        snprintf(out, size, "Loaded slot %d (%s)%s: %lld values not carried (the log lists them)", slot, h->label,
                 from, (long long)dropped);
    } else if (how == LOADS_CONVERTED && from[0] != '\0') {
        snprintf(out, size, "Loaded slot %d (%s)%s", slot, h->label, from);
    } else {
        snprintf(out, size, "Loaded slot %d (%s)", slot, h->label);
    }
}

static void loadedNotice(const StateHeader* h, int how, int ownMoved) {
    if (how == LOADS_CONVERTED && !ownMoved && !stateThisVersions(h)) {
        presentNoticeWhy(N_("Converted from another version"), N_("Loaded slot %d"), req.slot);
    } else {
        presentNotice(N_("Loaded slot %d"), req.slot);
    }
}

/* Exact 6-step load pipeline (SHARING.md §3.4):
 * 1. Bounded single read & framing check (refuse malformed STATE_FLAG_SIGNED immediately).
 * 2. Region check & cryptographic auth (own XGMAC vs strict Ed25519 XGSIGN vs unsigned).
 * 3. Offline trust check (one-shot digest approval -> MAC'd devices -> interactive prompt; fail closed headless).
 * 4. Engine check & restart handoff (strictly AFTER trust).
 * 5. Unpack body & XGCANON trailer from memory; schema resolution in strict priority order.
 * 6. Convert, guard, stateVerified, restore & pcResumeGame. */
static void serveLoad(void) {
    StateHeader h;
    uint8_t* body = NULL;
    char why[400];
    uint64_t t0 = SDL_GetTicksNS();
    const char* what = req.slot == STATE_UNDO ? "the game before the last load" : req.path;
    int fromDebug = req.fromDebug || (portDebugMenuActive && portDebugMenuActive());

    /* A save still being written finishes first (xg-89ft.31): F7 then F8 loads what F7 saved. */
    const char* writing = stateWritePending();
    if (writing != NULL) {
        fprintf(stderr, "state: the load waits for the save being written (%s)\n", writing);
    }
    stateWriteFinish(1);
    char name[64];
    if (req.slot > 0) {
        snprintf(name, sizeof name, "slot %d", req.slot);
        what = name;
    }

    /* Step 1: Bounded single read & framing check. */
    StateFileImage file;
    int readOk = req.followSymlink ? stateFileImageReadFollow(req.path, &file, why, sizeof why)
                                   : stateFileImageRead(req.path, &file, why, sizeof why);
    if (!readOk) {
        approvedLoad.active = 0;
        if (req.slot > 0 && strcmp(why, "there is no such file") == 0) {
            stateLog("Slot %d is empty", req.slot);
            presentNotice(N_("Slot %d: Empty"), req.slot);
        } else if (req.slot == STATE_UNDO && strcmp(why, "there is no such file") == 0) {
            stateLog("No load to undo");
            presentNotice(N_("No load to undo"));
        } else {
            stateLog("Cannot load %s: %s", what, why);
            loadRefused(stateUnreadable(why));
        }
        return;
    }

    int headless = envFlag("XG_HEADLESS") || presentWindow() == NULL;

    /* Step 1b & Step 2: Refuse malformed/invalid XGSIGN immediately (never prompt, never unpack body/thumb). */
    if (file.signMalformed || file.signStatus == STATE_SIGN_INVALID) {
        approvedLoad.active = 0;
        stateLog("Cannot load %s: damaged or invalid signature", what);
        if (headless) {
            loadRefused(N_("The file is damaged"));
        } else {
            clearPrompt();
            promptState.info.kind = STATE_PROMPT_DAMAGED;
            promptState.info.slot = req.slot;
            snprintf(promptState.info.path, sizeof promptState.info.path, "%s", req.path);
        }
        stateFileImageFree(&file);
        return;
    }

    /* Step 1c: Framing bounds check before any trust prompt. */
    if (!stateFileImageBoundsOk(&file)) {
        approvedLoad.active = 0;
        stateLog("Cannot load %s: the file is cut short", what);
        loadRefused(N_("The file is damaged"));
        stateFileImageFree(&file);
        return;
    }

    /* Step 2b: Region check before any trust prompt. */
    if (strcmp(file.header.region, REGION) != 0) {
        approvedLoad.active = 0;
        stateLog("Cannot load %s: a %s state; this is the %s build", what, file.header.region, REGION);
        loadRefused(strcmp(file.header.region, "JP") == 0 ? N_("Saved by the Japanese version")
                                                          : N_("Saved by the US version"));
        stateFileImageFree(&file);
        return;
    }

    /* Step 3: Trust decision BEFORE any XGCANON, schema, or body decompression. */
    int trusted = file.trusted;
    int cacheSchema = 0;
    int accepted = trusted;
    if (approvedLoad.active) {
        int match = digestEqual32(approvedLoad.fileDigest, file.rawDigest);
        int wantCache = approvedLoad.cacheSchema;
        approvedLoad.active = 0;
        approvedLoad.cacheSchema = 0;
        if (!match) {
            stateLog("Cannot load %s: file changed since confirmation", what);
            loadRefused(N_("The file is damaged"));
            stateFileImageFree(&file);
            return;
        }
        accepted = 1;
        cacheSchema = wantCache;
        if (approvedLoad.rememberFile && file.signStatus == STATE_SIGN_NONE) {
            if (stateRememberFile(file.rawDigest)) {
                stateSlotsInvalidateTrust();
            } else {
                stateLog("Could not remember this unsigned save state; loading once");
            }
        }
    }
    if (!accepted && file.signStatus == STATE_SIGN_VALID && stateSignerAccepted(file.signPk)) {
        accepted = 1;
        cacheSchema = 1;
    }
    if (!accepted && file.signStatus == STATE_SIGN_NONE && stateAcceptedFile(file.rawDigest)) {
        accepted = 1;
    }
    if (!accepted) {
        if (headless) {
            stateLog("Cannot load %s: untrusted %s refused in headless mode", what,
                     file.signStatus == STATE_SIGN_NONE ? "unsigned save state" : "save state from another device");
            loadRefused(file.signStatus == STATE_SIGN_NONE ? N_("Unsigned save state") : N_("From another device"));
            stateFileImageFree(&file);
            return;
        }
        clearPrompt();
        promptState.info.kind = file.signStatus == STATE_SIGN_VALID ? STATE_PROMPT_SIGNED : STATE_PROMPT_UNSIGNED;
        promptState.info.slot = req.slot;
        snprintf(promptState.info.path, sizeof promptState.info.path, "%s", req.path);
        promptState.followSymlink = req.followSymlink;
        promptState.fromDebug = fromDebug;
        memcpy(promptState.rawDigest, file.rawDigest, STATE_MAC_SIZE);
        promptState.info.deviceKind = file.signStatus == STATE_SIGN_VALID ? file.signKind : STATE_DEVICE_OTHER;
        if (file.signStatus == STATE_SIGN_VALID) {
            memcpy(promptState.info.devicePk, file.signPk, STATE_PK_SIZE);
        }
        if (file.header.appVersion[0] != '\0' && releaseVersionValid(file.header.appVersion)) {
            snprintf(promptState.info.appVersion, sizeof promptState.info.appVersion, "%s", file.header.appVersion);
        }
        stateFormatSafePlace(file.header.mode, file.header.place, promptState.info.safePlace,
                             sizeof promptState.info.safePlace);
        stateMadeIn(file.header.mode, file.header.place, &promptState.info.mode, &promptState.info.room);
        promptState.info.playTime = file.header.playTime;
        uint8_t* thumb = NULL;
        if (stateFileImageThumb(&file, &thumb)) {
            promptState.ownedThumb = thumb;
            promptState.info.thumb = thumb;
            promptState.info.thumbW = (int)file.header.thumbW;
            promptState.info.thumbH = (int)file.header.thumbH;
        }
        stateFileImageFree(&file);
        return;
    }

    /* Step 4: Engine check & restart handoff (STRICTLY AFTER trust acceptance). */
    if (file.header.engine != (uint32_t)engineThis()) {
        int other = file.header.engine <= 1 ? (int)file.header.engine : -1;
        if (other < 0 || engineExecutable(other) == NULL || !(file.header.flags & STATE_FLAG_PORTABLE) || headless) {
            stateLog("Cannot load %s: saved by the %s engine: load it there (F1 > System > Engine)", what,
                     other >= 0 ? engineTitle(other) : "unknown");
            loadRefused(N_("Saved by the other engine"));
            stateFileImageFree(&file);
            return;
        }
        clearPrompt();
        promptState.info.kind = STATE_PROMPT_OTHER_ENGINE;
        promptState.info.slot = req.slot;
        promptState.info.targetEngine = other;
        snprintf(promptState.info.path, sizeof promptState.info.path, "%s", req.path);
        promptState.followSymlink = req.followSymlink;
        memcpy(promptState.rawDigest, file.rawDigest, STATE_MAC_SIZE);
        stateFileImageFree(&file);
        return;
    }

    /* Step 5: Unpack body & XGCANON trailer from memory; check usability. */
    /* A slot saved between safe points: this installation's own loads the moment of the save, any
     * other build or installation the safe point before it (the file's state). */
    int exact = 0, earlier = -1;
    if (file.hasExact) {
        earlier = file.exact.vblank > file.header.vblank
                      ? (int)(((uint64_t)(file.exact.vblank - file.header.vblank) + 59) / 60)
                      : 0;
        if (trusted && memcmp(file.exact.buildId, stateBuildId(), 16) == 0 &&
            stateFileImageBody(&file, 1, &h, &body, why, sizeof why)) {
            if (stateUsableImage(&h, body, &file, req.path, 1, why, sizeof why) == LOADS_RAW) {
                exact = 1;
            } else {
                free(body);
                body = NULL;
            }
        }
    }
    if (!exact && !stateFileImageBody(&file, 0, &h, &body, why, sizeof why)) {
        stateLog("Cannot load %s: %s", what, why);
        loadRefused(stateUnreadable(why));
        stateFileImageFree(&file);
        return;
    }
    int how = exact ? LOADS_RAW : stateUsableImage(&h, body, &file, req.path, trusted, why, sizeof why);
    if (how == LOADS_NOT) {
        stateLog("Cannot load %s: %s", what, why);
        loadRefused(stateUsableRefusal());
        free(body);
        stateFileImageFree(&file);
        return;
    }
    int sameBuild = memcmp(h.buildId, stateBuildId(), 16) == 0;
    if (!sameBuild && how == LOADS_CONVERTED) {
        uint64_t schemaHash = 0;
        char ignored[64];
        if (stateFileImagePortableHeader(&file, &schemaHash, NULL, ignored, sizeof ignored)) {
            sameBuild = statePortableOwnSchema(schemaHash);
        }
    }
    int ownMoved = how == LOADS_CONVERTED && sameBuild && trusted;
    if (how == LOADS_RAW) {
        fprintf(stderr, "state: %s carries this installation's MAC: loaded as it is\n", req.path);
    } else if (sameBuild && !trusted) {
        fprintf(stderr, "state: %s is this build's without this installation's MAC: converted\n", req.path);
    }
    /* Normally the current game becomes Undo and supplies the layout for
     * conversion. A Debug menu run must never be captured for either use.
     * Only the clean boot can supply a template then. Keep the existing
     * Undo file and leave Debug active until the load has been verified. */
    char undo[1100];
    int keepUndo = !fromDebug && stateSlotPath(STATE_UNDO, undo, sizeof undo);
    uint8_t* now = NULL;
    size_t nowSize = 0;
    StateConvertResult conv;
    memset(&conv, 0, sizeof conv);
    char writer[64];
    statePortableWriter(&h, writer, sizeof writer);
    if (how == LOADS_CONVERTED && sameBuild && !trusted) {
        snprintf(writer, sizeof writer, "this version, not saved by this installation");
    } else if (ownMoved) {
        snprintf(writer, sizeof writer, "this build");
    }
    /* Step 6: Convert, guard, stateVerified, restore & pcResumeGame. */
    if (how == LOADS_CONVERTED) {
        now = fromDebug ? bootImage(&nowSize) : stateCapture(&nowSize, 0);
        if (now == NULL) {
            stateLog("Cannot load %s: %s", what, fromDebug ? "no clean boot image" : "out of memory");
            loadRefused(fromDebug ? N_("This version cannot convert it") : N_("Out of memory"));
            free(body);
            stateFileImageFree(&file);
            return;
        }
        if (!statePortableConvertEx(&h, body, &file, req.path, now, nowSize, cacheSchema, &conv, why, sizeof why)) {
            stateLog("Cannot load %s: %s", what, why);
            loadRefused(strcmp(why, "out of memory") == 0 ? N_("Out of memory") : N_("This version cannot convert it"));
            free(now);
            free(body);
            stateFileImageFree(&file);
            return;
        }
        free(body);
        body = conv.body; /* the converted state, with the writer's header: its label, disc, vblank, play time */
        conv.body = NULL;
        memcpy(h.buildId, stateBuildId(), 16);
        h.bodySize = conv.size;
        if (!stateVerified(&h, body, why, sizeof why)) {
            stateLog("Cannot load %s: saved by %s; converted, it does not fit this build: %s", what, writer, why);
            loadRefused(N_("This version cannot convert it"));
            stateConvertResultFree(&conv);
            free(now);
            free(body);
            stateFileImageFree(&file);
            return;
        }
    } else if (keepUndo) {
        now = stateCapture(&nowSize, 0);
    }
    if (keepUndo && now != NULL) {
        stateWrite(undo, "undo", now, nowSize, req.sync, 0, 0);
    } else {
        free(now);
    }
    stackless = 0;
    if (portDebugMenuClear != NULL) {
        portDebugMenuClear();
    }
    restore(&h, body, how == LOADS_CONVERTED);
    free(body);
    if (stackless) {
        gameStackRestart(pcResumeGame); /* a state without the game's frames: from its safe point */
        stackless = 0;
    }
    rewindReset(); /* the history belongs to the timeline left behind */
    if (how == LOADS_RAW) {
        stateAnchorFromFile(&file, exact);
    }
    stateFileImageFree(&file);
    int64_t dropped = 0; /* values the converter left zero or could not place in this build */
    for (int32_t i = 0; i < conv.decodeWarningCount; i++) {
        dropped += conv.decodeWarnings[i].count;
    }
    stateConvertResultFree(&conv);
    if (req.slot > 0) {
        char line[384];
        loadedSlotLog(line, sizeof line, req.slot, &h, how, ownMoved, writer, earlier, dropped);
        stateLog("%s", line);
        loadedNotice(&h, how, ownMoved);
    } else if (req.slot == STATE_UNDO) {
        stateLog("Back to the game before the last load (Shift+F8 again: forward)");
        presentNotice(N_("Load undone"));
    } else {
        fprintf(stderr, "state: loaded %s%s: vblank %u (audio dump frame %llu)\n", req.path,
                how == LOADS_CONVERTED ? " (converted)" : "", h.vblank, (unsigned long long)h.dumpFrames);
        /* That number is the file's header's. This one is the counter the game goes on with, restored from the
         * body: the same after a whole load (stateFillHeader reads this counter with the game parked). */
        fprintf(stderr, "state: live vblank count after the load: %u\n", hwVSyncCount());
    }
    if (stateLogOn()) {
        fprintf(stderr, "state: load took %.2f ms\n", (double)(SDL_GetTicksNS() - t0) * 1e-6);
    }
}
#endif

void spuOutputStatePause(int on); /* spu/output.c */

void stateServe(void) {
    if (req.kind == REQ_NONE) {
        return;
    }
    if (req.kind == REQ_PHOTO) {
        /* This request owns the pause across all its parks. A close
         * reaches shutdown only after the original game is back. */
        photoServe();
        if (!photoActive()) {
            req.kind = REQ_NONE;
            hwPausedFrame();
        }
        return;
    }
    if (req.kind == REQ_ANCHOR) {
        stateAnchorTake(); /* as a rewind capture: in the frame's idle time, the clock going on */
        req.kind = REQ_NONE;
        return;
    }
    if (req.kind == REQ_REWIND && req.rewind == REWIND_CAPTURE) {
        /* About a millisecond, in the frame's idle time: the clock goes on
         * (paused, every capture would put the game that much behind). */
        rewindServe(REWIND_CAPTURE);
        req.kind = REQ_NONE;
        return;
    }
    int served = 1;
    spuOutputStatePause(1);
    hwPause(1);
    hwPausedFrame();
    if (req.kind == REQ_REWIND) {
        stateLateFinish(); /* (an anchor's pixels: not into a game put back) */
        rewindServe(req.rewind);
        stateAnchorRewound(hwVSyncCount());
    } else if (req.kind == REQ_RESTART) {
        rewindSettle();
        serveRestart();
    } else if (req.kind == REQ_RETURN) {
        rewindSettle();
        serveReturn();
    } else if (req.kind == REQ_SAVE) {
        rewindSettle(); /* a capture's late pixels first: they land where a save's snapshot goes */
        served = serveSave(); /* If the anchor went meanwhile, keep waiting for a safe point. */
        if (served && req.sync && stateHarnessReload()) {
            serveLoad(); /* the harness: put back what was just saved (a load must change nothing) */
        }
    } else {
        rewindSettle();
        serveLoad();
    }
    if (served) req.kind = REQ_NONE;
    hwPausedFrame();
    hwPause(0);
    spuOutputStatePause(0);
}
