/* Address-validated projection metadata. No value-only vertex cache: a HUD
 * word equal to a projected point is not evidence that it is that vertex. */
#include "gte_pc.h"
#include "../system/savestate.h"
#include <stdint.h>
#include <string.h>

#define SLOTS 65536
#define PROBES 32
#define MAX_AGE 2 /* packets can be constructed across a vblank */
/* Split hot probe tags (addr/epoch) from the 48-byte GtePrecise payload so
 * misses stay in L2 cache without touching cold vertex records. */
static struct {
    const void* addr[SLOTS];
    unsigned epoch[SLOTS];
    GtePrecise vertex[SLOTS];
} entries;
static unsigned epoch = 1;
static int enabled;
static unsigned pendingDraws;

/* The original logical index is ((word ^ (word >> 16)) * 0x9e3779b1)
 * modulo 65536, followed by linear probes. Permute storage by the inverse
 * of that multiplier: adjacent packet words now normally share cache lines
 * and each probe visits precisely the same logical candidate as before. */
#define PROBE_STEP 0x2f51u
_Static_assert(((0x9e3779b1u * PROBE_STEP) & (SLOTS - 1)) == 1, "precision probe permutation");
static unsigned hash(const void* addr) {
    uintptr_t word = (uintptr_t)addr >> 2;
    return (unsigned)(word ^ (word >> 16)) & (SLOTS - 1);
}

void gtePrecisionEnable(int on) {
    on = on != 0;
    if (enabled != on) {
        memset(entries.addr, 0, sizeof(entries.addr));
        epoch = 1;
        enabled = on;
    }
}
int gtePrecisionEnabled(void) { return enabled; }
void gtePrecisionNewFrame(void) {
    /* A slow host can deliver several vblanks while the field constructs
     * and submits one ordering table. Its pending vertices still belong
     * to that draw, regardless of elapsed display refreshes. */
    if (pendingDraws) return;
    if (++epoch == 0) {
        memset(entries.addr, 0, sizeof(entries.addr));
        epoch = 1;
    }
}

void gtePrecisionBeginDraw(void) {
    if (!pendingDraws) gtePrecisionNewFrame();
    pendingDraws++;
}

void gtePrecisionEndDraw(void) {
    if (pendingDraws) pendingDraws--;
}

/* The slot to record an address in: its own, even past a stale one; else the
 * first stale or empty one of its sequence. -1 when none can be taken. */
static int recordSlot(const void* addr) {
    unsigned first = hash(addr);
    int stale = -1;
    for (unsigned i = 0; i < PROBES; i++) {
        unsigned slot = (first + i * PROBE_STEP) & (SLOTS - 1);
        const void* a = entries.addr[slot];
        if (a == addr) return (int)slot;
        if (!a) return stale < 0 ? (int)slot : stale;
        if (stale < 0 && epoch - entries.epoch[slot] > MAX_AGE) stale = (int)slot;
    }
    return stale;
}

static void record(const void* addr, const GtePrecise* vertex) {
    int slot = recordSlot(addr);
    if (slot < 0) return;
    entries.addr[slot] = addr;
    entries.epoch[slot] = epoch;
    entries.vertex[slot] = *vertex;
}

/* The slot that holds an address, -1 when none does. */
static int ownSlot(const void* addr) {
    unsigned first = hash(addr);
    for (unsigned i = 0; i < PROBES; i++) {
        unsigned slot = (first + i * PROBE_STEP) & (SLOTS - 1);
        const void* a = entries.addr[slot];
        /* An empty slot ends the probe: recordSlot gives an address the first
         * empty or stale slot of its sequence and no slot is ever emptied
         * (only the whole table is cleared), so an address recorded past an
         * empty slot cannot exist. */
        if (!a) return -1;
        if (a == addr) return (int)slot;
    }
    return -1;
}

/* An address's vertex in the table, NULL when it has none for this word. */
static const GtePrecise* findVertex(const void* addr, u32 word) {
    int slot = ownSlot(addr);
    if (slot < 0 || epoch - entries.epoch[slot] > MAX_AGE) return NULL;
    const GtePrecise* p = &entries.vertex[slot];
    return p->valid && p->word == word ? p : NULL;
}

/* The address keeps its slot and its age, and one without a slot takes none. */
static void forget(const void* addr) {
    int slot = ownSlot(addr);
    if (slot >= 0) entries.vertex[slot].valid = 0;
}

/* A found vertex is copied within the table: its slot is not stale, so only
 * its own address (dst == src) can be recorded over it. */
static void copyVertex(const void* dst, const GtePrecise* found) {
    if (found) record(dst, found);
    else forget(dst);
}

void gtePrecisionRecord(void* addr, const GtePrecise* vertex) {
    if (enabled) record(addr, vertex);
}

int gtePrecisionLookup(const void* addr, u32 word, GtePrecise* out) {
    const GtePrecise* p = enabled ? findVertex(addr, word) : NULL;
    if (!p) return 0;
    *out = *p;
    return 1;
}

/* Lit colours (metal sheen, xg-rgcf.5.30): the addresses the game stored a
 * lighting command's colour at (gte.c gteSwc2) since the scene before last
 * was drawn: a primitive's colour word among them is one the game lights
 * itself, a Gear's or a ship's, where the room's scenery is painted. */
#define LIT_SLOTS 16384
#define LIT_PROBES 4
static const void* litAddr[LIT_SLOTS];
static u32 litWhen[LIT_SLOTS];
static u32 litEpoch = 2;

static unsigned litHash(const void* addr) {
    uintptr_t word = (uintptr_t)addr >> 2;
    return (unsigned)(word ^ (word >> 14)) & (LIT_SLOTS - 1);
}

void gteLitRecord(const void* addr) {
    unsigned first = litHash(addr), slot = first;
    for (unsigned i = 0; i < LIT_PROBES; i++) {
        unsigned k = (first + i) & (LIT_SLOTS - 1);
        if (litAddr[k] == addr || litWhen[k] + 1 < litEpoch) { slot = k; break; }
    }
    litAddr[slot] = addr;
    litWhen[slot] = litEpoch;
}

int gteLitLookup(const void* addr) {
    unsigned first = litHash(addr);
    for (unsigned i = 0; i < LIT_PROBES; i++) {
        unsigned k = (first + i) & (LIT_SLOTS - 1);
        if (litAddr[k] == addr) return litWhen[k] + 1 >= litEpoch;
    }
    return 0;
}

void gteLitNewScene(void) { litEpoch++; }

void gtePrecisionForget(const void* addr) {
    if (enabled) forget(addr);
}

void gteCopyPrecision(void* dst, const void* src) {
    if (!enabled) return;
    u32 a, b;
    memcpy(&a, src, 4);
    memcpy(&b, dst, 4);
    copyVertex(dst, a == b ? findVertex(src, a) : NULL);
}

void gteCopySxy(void* dst, const void* src) {
    u32 word;
    memcpy(&word, src, sizeof word);
    memcpy(dst, &word, sizeof word);
    if (enabled) copyVertex(dst, findVertex(src, word));
}

/* The field's drawn view's fraction (xg-ugy.9; include/gte_pc.h): the camera's translation
 * past its matrix's whole units, added to the shadow positions of what the field draws from the
 * camera, so the upscaled picture follows a camera that moves by fractions evenly. */
static double viewOffset[3][4];
static int viewOffsetOn;
static double screenDist;
void gtePrecisionViewOffset(const double* offset) {
    viewOffsetOn = offset != NULL;
    for (int k = 0; k < 3; k++) viewOffset[k][3] = offset ? offset[k] : 0;
}
int gtePrecisionViewOffsetGet(double offset[3]) {
    if (!viewOffsetOn) return 0;
    for (int k = 0; k < 3; k++) offset[k] = viewOffset[k][3];
    return 1;
}
void gtePrecisionScreen(double h) { screenDist = h > 0.0 ? h : 0.0; }
double gtePrecisionScreenGet(void) { return screenDist; }

void gtePrecisionObjectOffset(const double delta[3][4]) {
    memcpy(viewOffset, delta, sizeof viewOffset);
    viewOffsetOn = 2;
}
void gtePrecisionOffsetAt(double offset[3], const s32 local[3]) {
    if (viewOffsetOn != 2) {
        gtePrecisionViewOffsetGet(offset);
        return;
    }
    for (int i = 0; i < 3; i++) {
        const double* r = viewOffset[i];
        offset[i] = r[0] * local[0] + r[1] * local[1] + r[2] * local[2] + r[3];
    }
}

/* Save states (system/savestate.h): discard projections and preserve lit
 * colour marks from the loading run for the first scene after load. */
void precisionStateLoaded(void) {
    memset(entries.addr, 0, sizeof(entries.addr));
    epoch = 1;
    pendingDraws = 0;
    viewOffsetOn = 0;
    screenDist = 0.0;
}
