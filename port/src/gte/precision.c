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

void gtePrecisionRecord(void* addr, const GtePrecise* vertex) {
    if (!enabled) return;
    unsigned first = hash(addr);
    int freeSlot = -1;
    for (unsigned i = 0; i < PROBES; i++) {
        unsigned slot = (first + i * PROBE_STEP) & (SLOTS - 1);
        const void* a = entries.addr[slot];
        if (a == addr) {
            freeSlot = (int)slot;
            break;
        }
        if (!a) {
            if (freeSlot < 0) freeSlot = (int)slot;
            break;
        }
        if (freeSlot < 0 && epoch - entries.epoch[slot] > MAX_AGE) freeSlot = (int)slot;
    }
    if (freeSlot >= 0) {
        entries.addr[freeSlot] = addr;
        entries.epoch[freeSlot] = epoch;
        entries.vertex[freeSlot] = *vertex;
    }
}

int gtePrecisionLookup(const void* addr, u32 word, GtePrecise* out) {
    if (!enabled) return 0;
    unsigned first = hash(addr);
    for (unsigned i = 0; i < PROBES; i++) {
        unsigned slot = (first + i * PROBE_STEP) & (SLOTS - 1);
        const void* a = entries.addr[slot];
        /* An empty slot ends the probe: gtePrecisionRecord puts an address in
         * the first empty or stale slot of its sequence and never empties one
         * (only the whole table is cleared), so an address recorded past an
         * empty slot cannot exist. */
        if (!a) return 0;
        if (a == addr) {
            if (epoch - entries.epoch[slot] <= MAX_AGE) {
                const GtePrecise* p = &entries.vertex[slot];
                if (p->valid && p->word == word) {
                    *out = *p;
                    return 1;
                }
            }
            return 0;
        }
    }
    return 0;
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
    if (!enabled) return;
    unsigned first = hash(addr);
    for (unsigned i = 0; i < PROBES; i++) {
        unsigned slot = (first + i * PROBE_STEP) & (SLOTS - 1);
        const void* a = entries.addr[slot];
        if (!a) return;
        if (a == addr) {
            entries.vertex[slot].valid = 0;
            return;
        }
    }
}

void gteCopyPrecision(void* dst, const void* src) {
    if (!enabled) return;
    u32 a, b;
    GtePrecise p = {0};
    memcpy(&a, src, 4);
    memcpy(&b, dst, 4);
    if (a == b && gtePrecisionLookup(src, a, &p)) {
        gtePrecisionRecord(dst, &p);
    } else {
        gtePrecisionForget(dst);
    }
}

void gteCopySxy(void* dst, const void* src) {
    u32 word;
    memcpy(&word, src, sizeof word);
    memcpy(dst, &word, sizeof word);
    if (enabled) {
        GtePrecise p = {0};
        if (gtePrecisionLookup(src, word, &p)) {
            gtePrecisionRecord(dst, &p);
        } else {
            gtePrecisionForget(dst);
        }
    }
}

/* The field's drawn view's fraction (xg-ugy.9; include/gte_pc.h): the camera's translation
 * past its matrix's whole units, added to the shadow positions of what the field draws from the
 * camera, so the upscaled picture follows a camera that moves by fractions evenly. */
static double viewOffset[3];
static int viewOffsetOn;
void gtePrecisionViewOffset(const double* offset) {
    viewOffsetOn = offset != NULL;
    for (int k = 0; k < 3; k++) viewOffset[k] = offset ? offset[k] : 0;
}
int gtePrecisionViewOffsetGet(double offset[3]) {
    if (!viewOffsetOn) return 0;
    for (int k = 0; k < 3; k++) offset[k] = viewOffset[k];
    return 1;
}

/* Save states (system/savestate.h): discard projections and preserve lit
 * colour marks from the loading run for the first scene after load. */
void precisionStateLoaded(void) {
    memset(entries.addr, 0, sizeof(entries.addr));
    epoch = 1;
    pendingDraws = 0;
    viewOffsetOn = 0;
}
