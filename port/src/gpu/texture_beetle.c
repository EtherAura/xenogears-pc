/* Beetle PSX HW replacement packs: the community's HD packs (made for
 * the Beetle PSX HW core, texture replacement on) drawn through the
 * texture pack path (texture_pack.c finds and decodes the files).
 *
 * The naming scheme was measured black-box (no emulator
 * source read: tools/beetle_front.c ran the core as a libretro frontend,
 * our own GPU test programs drew known uploads, standard hashes were tried
 * on the dumped names; docs/BEETLE_PACKS.md has the method and results):
 *
 * - Every CPU-to-VRAM transfer is an "upload", named by the CRC-32 (IEEE,
 *   zlib's) of its halfwords as sent, little-endian, row by row.
 * - VRAM keeps, per halfword, the upload that last wrote it and the place
 *   in that upload: an upload takes its rectangle, a fill lets go of it, a
 *   drawing keeps it, a VRAM copy copies it (with the source's places).
 * - A 4/8-bit draw's palette is named by the CRC-32 of its 16/256 entries
 *   as their owning upload sent them, when one upload owns them all
 *   ("missing" otherwise: then nothing is replaced). 15-bit: palette 0.
 * - A replacement is "<upload>-<palette>.png" in lowercase hex without
 *   leading zeros: the whole upload as the draw's depth sees it (an upload
 *   w halfwords wide is 4w texels at 4-bit, 2w at 8-bit, w at 15-bit) at a
 *   power-of-two scale. Each texel is drawn from the replacement of the
 *   upload that owns it (a primitive across two uploads shows both), so a
 *   texel no upload owns, or whose upload has no file for the palette,
 *   stays native. Alpha 0 is clear, 255 opaque, anything between STP.
 *
 * Tracking runs only while a Beetle pack is chosen (texture_pack.c turns it
 * on). After a state load, a texel keeps its owner only where VRAM still
 * holds what the owner sent (a load into the same room keeps its
 * replacements). The rest of the state's VRAM, like all of it when a pack is
 * chosen in the middle of play, came before anyone watched: its palettes are
 * named from what VRAM holds, and the pack's uploads are looked for in it by
 * their names, in the background ("what VRAM held before", below).
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system/cores.h"
#include "texture.h"
#include "texture_beetle_find.h"

#define SLOTS 8192 /* uploads owning texels at once (slot 0: none) */
#define SLOT_BITS 13
#define OWN(slot, x, y) ((uint32_t)(slot) | (uint32_t)(x) << SLOT_BITS | (uint32_t)(y) << (SLOT_BITS + 10))
#define OWN_SLOT(o) ((o) & (SLOTS - 1))
#define OWN_X(o) (((o) >> SLOT_BITS) & 1023)
#define OWN_Y(o) ((o) >> (SLOT_BITS + 10))

typedef struct {
    uint32_t crc, refs;
    int w, h;
    uint16_t* data; /* the upload as sent (palettes are named from it) */
    uint64_t packGen;
    uint8_t hasPack;
    uint8_t unseen; /* no upload: VRAM as it was before anyone watched (adopt) */
} Slot;

#define STASH_SLOTS 8
#define STASH_MAX_WORDS (320u * 256u)
typedef struct {
    int w, h;
    uint32_t crc;
    uint64_t age;
    uint16_t* px;
    uint32_t* savedOwn;
} StoreStash;

static int tracking, held;
static uint32_t* own;     /* [VRAM_H][VRAM_W] */
static uint32_t* scratch; /* a copy's source ownership */
static Slot slots[SLOTS];
static StoreStash stash[STASH_SLOTS];
static uint64_t stashClock;
static int freeList[SLOTS], freeCount = -1;
static int full; /* slots ran out: logged once */
static BeetleStats stats;

uint32_t hwVSyncCount(void) __attribute__((weak)); /* port/src/system/hw.c; standalone tests have none */
static FILE* nameLog; /* beetle_pack_log */
static void beetleNameLogUpload(uint32_t crc, int x, int y, int w, int h);

/* ---- ownership ---- */

static void slotsInit(void) {
    freeCount = 0;
    for (int i = SLOTS - 1; i >= 1; --i) freeList[freeCount++] = i;
}

static int before; /* the slot of what VRAM held before anyone watched, 0 none */

static void letGo(int s, uint32_t refs) {
    if (!s || (slots[s].refs -= refs) != 0) return;
    if (s == before) before = 0;
    if (!slots[s].unseen) --stats.slots;
    free(slots[s].data);
    memset(&slots[s], 0, sizeof(slots[s]));
    freeList[freeCount++] = s;
}

static void release(uint32_t o) {
    letGo((int)OWN_SLOT(o), 1);
}

/* The palettes a small upload brings (a CLUT begins at a multiple of 16): the pack's pictures for them load first. */
static void palettesArrived(int x, int w, int h, const uint16_t* src) {
    if (w > 256 || h > 32) return;
    for (int j = 0; j < h; ++j, src += w) {
        for (int i = -x & 15; i + 16 <= w; i += 16) texturePackBeetlePalette(beetleCrc(src + i, 16));
        if (w == 256 && !(x & 15)) texturePackBeetlePalette(beetleCrc(src, 256));
    }
}

/* A free slot holding a w x h upload's halfwords (rows `pitch` apart), no texel its own yet; 0 none left. */
static int slotNew(uint32_t crc, int w, int h, const uint16_t* src, int pitch) {
    if (freeCount < 0) slotsInit();
    if (freeCount == 0) return 0;
    uint16_t* data = malloc((size_t)w * (size_t)h * 2);
    if (!data) return 0;
    for (int y = 0; y < h; ++y) memcpy(data + (size_t)y * (size_t)w, src + (size_t)y * (size_t)pitch, (size_t)w * 2);
    int s = freeList[--freeCount];
    slots[s] = (Slot){.crc = crc, .w = w, .h = h, .data = data};
    return s;
}

static void stashDrop(StoreStash* st) {
    if (st->savedOwn) {
        size_t n = (size_t)st->w * (size_t)st->h;
        for (size_t i = 0; i < n; ++i) release(st->savedOwn[i]);
        free(st->savedOwn);
    }
    free(st->px);
    memset(st, 0, sizeof(*st));
}

static void stashReset(void) {
    for (int i = 0; i < STASH_SLOTS; ++i) stashDrop(&stash[i]);
}

static void findEnd(void);
static void findBegin(void);
static void adopt(void);
static void memosForget(void);

void beetleTrackReset(void) {
    findEnd();
    before = 0;
    stashReset();
    if (own) {
        memset(own, 0, (size_t)VRAM_W * VRAM_H * sizeof(*own));
    }
    for (int i = 1; i < SLOTS; ++i) free(slots[i].data);
    memset(slots, 0, sizeof(slots));
    slotsInit();
    stats.slots = 0;
    full = 0;
}

void beetleTrackEnable(int on) {
    if (on && !own) {
        own = calloc((size_t)VRAM_W * VRAM_H, sizeof(*own));
        scratch = malloc((size_t)VRAM_W * VRAM_H * sizeof(*scratch));
        if (!own || !scratch) {
            free(own);
            free(scratch);
            own = scratch = NULL;
            fprintf(stderr, "beetle pack: no memory for upload tracking\n");
            on = 0;
        }
    }
    if (!on) {
        findEnd();
        stashReset();
    }
    int began = on && !tracking;
    if (began) beetleTrackReset();
    tracking = on && own != NULL;
    if (began) adopt(); /* a pack chosen in the middle of play: VRAM is not empty then */
    else if (on) findBegin(); /* another pack: what it holds of the old pictures */
}

int beetleTrackEnabled(void) {
    return tracking;
}

void beetleTrackHold(int on) {
    held = on;
}

void beetleTrackStore(int x, int y, int w, int h, const uint16_t* data) {
    if (!tracking || held || !data || w < 1 || h < 1 || w > VRAM_W || h > VRAM_H) return;
    size_t n = (size_t)w * (size_t)h;
    if (n > STASH_MAX_WORDS) return;
    int any = 0;
    for (int j = 0; j < h && !any; ++j) {
        const uint32_t* row = own + (size_t)((y + j) & (VRAM_H - 1)) * VRAM_W;
        for (int i = 0; i < w; ++i)
            if (OWN_SLOT(row[(x + i) & (VRAM_W - 1)])) {
                any = 1;
                break;
            }
    }
    if (!any) return;
    uint32_t crc = beetleCrc(data, n);
    StoreStash* dst = NULL;
    for (int i = 0; i < STASH_SLOTS; ++i) {
        StoreStash* st = &stash[i];
        if (st->savedOwn && st->w == w && st->h == h && st->crc == crc && !memcmp(st->px, data, n * 2)) {
            dst = st;
            break;
        }
    }
    if (!dst) {
        dst = &stash[0];
        for (int i = 0; i < STASH_SLOTS; ++i) {
            if (!stash[i].savedOwn) {
                dst = &stash[i];
                break;
            }
            if (stash[i].age < dst->age) dst = &stash[i];
        }
    }
    stashDrop(dst);
    dst->px = malloc(n * 2);
    dst->savedOwn = malloc(n * sizeof(*dst->savedOwn));
    if (!dst->px || !dst->savedOwn) {
        free(dst->px);
        free(dst->savedOwn);
        memset(dst, 0, sizeof(*dst));
        return;
    }
    memcpy(dst->px, data, n * 2);
    for (int j = 0; j < h; ++j) {
        const uint32_t* row = own + (size_t)((y + j) & (VRAM_H - 1)) * VRAM_W;
        for (int i = 0; i < w; ++i) {
            uint32_t o = row[(x + i) & (VRAM_W - 1)];
            dst->savedOwn[(size_t)j * (size_t)w + (size_t)i] = o;
            if (OWN_SLOT(o)) ++slots[OWN_SLOT(o)].refs;
        }
    }
    dst->w = w;
    dst->h = h;
    dst->crc = crc;
    dst->age = ++stashClock;
}

void beetleTrackLoad(int x, int y, int w, int h, const uint16_t* src) {
    if (!tracking || held || w < 1 || h < 1 || w > VRAM_W || h > VRAM_H) return;
    if (freeCount < 0) slotsInit();
    size_t n = (size_t)w * (size_t)h;
    uint32_t crc = beetleCrc(src, n);
    if (n <= STASH_MAX_WORDS) {
        for (int k = 0; k < STASH_SLOTS; ++k) {
            StoreStash* st = &stash[k];
            if (st->savedOwn && st->w == w && st->h == h && st->crc == crc && !memcmp(st->px, src, n * 2)) {
                st->age = ++stashClock;
                for (size_t i = 0; i < n; ++i)
                    if (OWN_SLOT(st->savedOwn[i])) ++slots[OWN_SLOT(st->savedOwn[i])].refs;
                for (int j = 0; j < h; ++j) {
                    uint32_t* row = own + (size_t)((y + j) & (VRAM_H - 1)) * VRAM_W;
                    for (int i = 0; i < w; ++i) {
                        uint32_t* at = &row[(x + i) & (VRAM_W - 1)];
                        uint32_t o = *at;
                        *at = st->savedOwn[(size_t)j * (size_t)w + (size_t)i];
                        release(o);
                    }
                }
                return;
            }
        }
    }
    int s = slotNew(crc, w, h, src, w);
    if (s) {
        beetleNameLogUpload(crc, x, y, w, h);
        ++stats.slots;
        ++stats.uploads;
    }
    if (!s && !full) {
        full = 1;
        fprintf(stderr, "beetle pack: %d uploads tracked at once; later ones stay native\n", SLOTS - 1);
    }
    for (int j = 0; j < h; ++j) {
        uint32_t* row = own + (size_t)((y + j) & (VRAM_H - 1)) * VRAM_W;
        for (int i = 0; i < w; ++i) {
            uint32_t* at = &row[(x + i) & (VRAM_W - 1)];
            uint32_t o = *at;
            *at = s ? OWN(s, i, j) : 0;
            if (s) ++slots[s].refs;
            release(o);
        }
    }
    palettesArrived(x, w, h, src);
    if (s) texturePackBeetleArrived(crc, w, h);
}

void beetleTrackFill(int x, int y, int w, int h) {
    if (!tracking || held) return;
    for (int j = 0; j < h; ++j) {
        uint32_t* row = own + (size_t)((y + j) & (VRAM_H - 1)) * VRAM_W;
        for (int i = 0; i < w; ++i) {
            uint32_t* at = &row[(x + i) & (VRAM_W - 1)];
            uint32_t o = *at;
            *at = 0;
            release(o);
        }
    }
}

void beetleTrackMove(int sx, int sy, int dx, int dy, int w, int h) {
    if (!tracking || held || w < 1 || h < 1 || w > VRAM_W || h > VRAM_H) return;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            uint32_t o = own[(size_t)((sy + j) & (VRAM_H - 1)) * VRAM_W + ((sx + i) & (VRAM_W - 1))];
            scratch[(size_t)j * w + i] = o;
            if (OWN_SLOT(o)) ++slots[OWN_SLOT(o)].refs; /* held across the writes below */
        }
    for (int j = 0; j < h; ++j) {
        uint32_t* row = own + (size_t)((dy + j) & (VRAM_H - 1)) * VRAM_W;
        for (int i = 0; i < w; ++i) {
            uint32_t* at = &row[(dx + i) & (VRAM_W - 1)];
            uint32_t o = *at;
            *at = scratch[(size_t)j * w + i];
            release(o);
        }
    }
}

void beetleTrackStateLoaded(void) {
    if (!tracking) return;
    stashReset();
    for (int y = 0; y < VRAM_H; ++y)
        for (int x = 0; x < VRAM_W; ++x) {
            uint32_t* at = &own[(size_t)y * VRAM_W + x];
            uint32_t o = *at;
            if (!o) continue;
            const Slot* s = &slots[OWN_SLOT(o)];
            if (vramShadow[y][x] != s->data[OWN_Y(o) * s->w + OWN_X(o)]) {
                *at = 0;
                release(o);
            }
        }
    adopt();
    textureBeetleReset();
}

/* ---- what VRAM held before ----
 *
 * The texels of a loaded state that nobody saw arrive, and all of VRAM when a
 * pack is chosen in the middle of play, belong to one slot of their own: VRAM
 * as it was then, each texel at its own place. It is no upload and has no
 * replacement, but a palette in it has its name (that of its entries). A
 * thread looks for the pack's uploads in it (texture_beetle_find.c); what it
 * finds takes its texels over, wherever a VRAM copy has put them since, unless
 * something newer has. An upload the game has drawn or written over since it
 * arrived is not found: it stays native until it is uploaded again.
 */

#define FIND_AGAIN_MS 250 /* loads in quick succession (rewind, photo mode): the search waits for the last */
#define FIND_PLACES 4096

typedef struct {
    BeetlePlace* places; /* what was found, the likelier first */
    int count;
    uint16_t* map;       /* [VRAM_H * VRAM_W]: the place owning a texel, + 1 */
    uint32_t* palettes;  /* the pack's palettes VRAM holds */
    int paletteCount;
    uint64_t ns;
} Finds;

static SDL_Thread* finder;
static SDL_AtomicInt findStop, findDone;
static Finds finds;            /* the thread's until findDone */
static const uint16_t* findIn; /* the thread's: findSlot's data, held by one reference */
static int findSlot;           /* the slot being searched, 0 none */
static int findWanted;
static uint64_t findAt, adoptedAt;

static int byArea(const void* a, const void* b) {
    const BeetlePlace *p = a, *q = b;
    int64_t d = (int64_t)q->w * q->h - (int64_t)p->w * p->h;
    if (d) return d < 0 ? -1 : 1;
    if (p->crc != q->crc) return p->crc < q->crc ? -1 : 1;
    return p->y != q->y ? p->y - q->y : p->x - q->x;
}

static int byName(const void* a, const void* b) {
    uint32_t p = *(const uint32_t*)a, q = *(const uint32_t*)b;
    return p < q ? -1 : p > q;
}

static int findRun(void* unused) {
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    uint64_t t0 = SDL_GetTicksNS();
    BeetleShape *uploads = NULL, *palettes = NULL;
    BeetlePlace* at = malloc(FIND_PLACES * sizeof(*at));
    int uploadCount = 0, paletteCount = 0;
    Finds f = {0};
    if (at && texturePackBeetleShapes(&uploads, &uploadCount, &palettes, &paletteCount, &findStop)) {
        /* the palettes first (a CLUT begins at a multiple of 16) */
        int n = beetleFind(findIn, palettes, paletteCount, 16, at, FIND_PLACES, &findStop);
        f.palettes = n > 0 ? malloc((size_t)n * sizeof(*f.palettes)) : NULL;
        if (f.palettes) {
            for (int i = 0; i < n; ++i) f.palettes[i] = at[i].crc;
            qsort(f.palettes, (size_t)n, sizeof(*f.palettes), byName);
            for (int i = 0; i < n; ++i)
                if (!i || f.palettes[i] != f.palettes[i - 1]) f.palettes[f.paletteCount++] = f.palettes[i];
        }
        n = beetleFind(findIn, uploads, uploadCount, 1, at, FIND_PLACES, &findStop);
        f.map = n > 0 ? calloc((size_t)VRAM_W * VRAM_H, sizeof(*f.map)) : NULL;
        if (f.map) {
            /* A 32-bit name can fit a rectangle by chance. One with a palette of its own beside it is the
             * real one, so those choose first, then the larger. */
            int likely = 0;
            for (int i = 0; i < n; ++i)
                if (texturePackBeetleAnyPalette(at[i].crc, f.palettes, f.paletteCount)) {
                    BeetlePlace p = at[i];
                    at[i] = at[likely];
                    at[likely++] = p;
                }
            qsort(at, (size_t)likely, sizeof(*at), byArea);
            qsort(at + likely, (size_t)(n - likely), sizeof(*at), byArea);
            for (int i = 0; i < n; ++i)
                for (int y = 0; y < at[i].h; ++y) {
                    uint16_t* row = f.map + (size_t)(at[i].y + y) * VRAM_W + at[i].x;
                    for (int x = 0; x < at[i].w; ++x)
                        if (!row[x]) row[x] = (uint16_t)(i + 1);
                }
            f.places = at;
            f.count = n;
            at = NULL;
        }
    }
    free(at);
    free(uploads);
    free(palettes);
    f.ns = SDL_GetTicksNS() - t0;
    finds = f;
    SDL_SetAtomicInt(&findDone, 1);
    return 0;
}

/* The thread's end (soon: it looks at findStop between two sizes) and its answer dropped. */
static void findCollect(void) {
    if (!finder) return;
    SDL_WaitThread(finder, NULL);
    finder = NULL;
    letGo(findSlot, 1);
    findSlot = 0;
}

static void findsFree(void) {
    free(finds.places);
    free(finds.map);
    free(finds.palettes);
    memset(&finds, 0, sizeof(finds));
}

static void findEnd(void) {
    findWanted = 0;
    if (!finder) return;
    SDL_SetAtomicInt(&findStop, 1);
    findCollect();
    findsFree();
}

void beetleFindStop(void) {
    findEnd();
}

static void findBegin(void) {
    if (!before) return;
    uint64_t now = SDL_GetTicksNS();
    findWanted = 1;
    findAt = adoptedAt && now - adoptedAt < 1000000000ull ? now + FIND_AGAIN_MS * 1000000ull : now;
    adoptedAt = now;
    if (finder && findSlot != before) SDL_SetAtomicInt(&findStop, 1); /* its picture of VRAM is an older one */
}

/* Every texel without an owner, and those a load before this one left to `before`: the slot is made
 * anew, VRAM as it is now. Nothing when VRAM holds nothing unknown. */
static void adopt(void) {
    int unknown = 0;
    for (int i = 0; i < VRAM_W * VRAM_H && !unknown; ++i) unknown = !own[i] && (&vramShadow[0][0])[i];
    if (!unknown) return;
    int s = slotNew(0, VRAM_W, VRAM_H, &vramShadow[0][0], VRAM_W);
    if (!s) return;
    slots[s].unseen = 1;
    uint32_t taken = 0, moved = 0;
    for (int y = 0; y < VRAM_H; ++y)
        for (int x = 0; x < VRAM_W; ++x) {
            uint32_t* at = &own[(size_t)y * VRAM_W + x];
            int was = (int)OWN_SLOT(*at);
            if (was && was != before) continue;
            moved += was != 0;
            ++taken;
            *at = OWN(s, x, y);
        }
    slots[s].refs = taken;
    if (moved) letGo(before, moved);
    before = s;
    findBegin();
}

/* The pack's uploads found in `before` take their texels over; their pictures begin to load. */
static void findApply(void) {
    int s = findSlot, *slot = calloc((size_t)finds.count + 1, sizeof(*slot));
    if (!slot) return;
    uint32_t moved = 0;
    for (int k = -1; k < STASH_SLOTS; ++k) { /* VRAM's own texels, then the areas the game keeps in memory */
        uint32_t* at = k < 0 ? own : stash[k].savedOwn;
        size_t n = k < 0 ? (size_t)VRAM_W * VRAM_H : (size_t)stash[k].w * (size_t)stash[k].h;
        for (size_t i = 0; at && i < n; ++i) {
            if ((int)OWN_SLOT(at[i]) != s) continue;
            int m = finds.map[at[i] >> SLOT_BITS];
            if (!m) continue;
            const BeetlePlace* p = &finds.places[m - 1];
            if (!slot[m]) {
                slot[m] = slotNew(p->crc, p->w, p->h, slots[s].data + (size_t)p->y * VRAM_W + p->x, VRAM_W);
                if (!slot[m]) continue;
                ++stats.slots;
                ++stats.found;
            }
            at[i] = OWN(slot[m], (int)OWN_X(at[i]) - p->x, (int)OWN_Y(at[i]) - p->y);
            ++slots[slot[m]].refs;
            ++moved;
        }
    }
    if (moved) {
        letGo(s, moved);
        memosForget(); /* what a request shows depends on its owners */
    }
    for (int i = 0; i < finds.paletteCount; ++i) texturePackBeetlePalette(finds.palettes[i]);
    for (int i = 0; i < finds.count; ++i)
        if (slot[i + 1]) texturePackBeetleArrived(finds.places[i].crc, finds.places[i].w, finds.places[i].h);
    free(slot);
}

/* The game thread, before it asks whose a texel is: begins a search, takes its answer. */
static void findPoll(void) {
    if (finder && SDL_GetAtomicInt(&findDone)) {
        int stopped = SDL_GetAtomicInt(&findStop);
        SDL_WaitThread(finder, NULL);
        finder = NULL;
        if (!stopped) {
            ++stats.searches;
            stats.searchNs += finds.ns;
            if (finds.map) findApply();
        }
        findsFree();
        letGo(findSlot, 1);
        findSlot = 0;
    }
    if (!findWanted || finder || SDL_GetTicksNS() < findAt) return;
    findWanted = 0;
    if (!before) return;
    SDL_SetAtomicInt(&findStop, 0);
    SDL_SetAtomicInt(&findDone, 0);
    findSlot = before;
    findIn = slots[before].data;
    ++slots[before].refs; /* the data stays while the thread reads it */
    finder = hostThreadCreate(findRun, "texture-pack-find", NULL);
    if (!finder) {
        letGo(findSlot, 1);
        findSlot = 0;
    }
}

int beetleFindPending(void) {
    if (tracking && (finder || findWanted)) findPoll();
    return finder != NULL || findWanted;
}

int beetleOwner(int x, int y, uint32_t* crc, int* w, int* h, int* ux, int* uy) {
    if (!tracking) return 0;
    uint32_t o = own[(size_t)(y & (VRAM_H - 1)) * VRAM_W + (x & (VRAM_W - 1))];
    if (!o || slots[OWN_SLOT(o)].unseen) return 0;
    const Slot* s = &slots[OWN_SLOT(o)];
    *crc = s->crc;
    *w = s->w;
    *h = s->h;
    *ux = (int)OWN_X(o);
    *uy = (int)OWN_Y(o);
    return (int)OWN_SLOT(o);
}

int beetlePaletteName(uint16_t clut, int entries, uint32_t* crc) {
    if (!tracking || entries < 1 || entries > 256) return 0;
    int cx = (clut & 63) * 16, cy = (clut >> 6) & 511;
    uint16_t words[256];
    for (int i = 0; i < entries; ++i) {
        uint32_t o = own[(size_t)cy * VRAM_W + ((cx + i) & (VRAM_W - 1))];
        int s = (int)OWN_SLOT(o);
        if (!s) return 0;
        words[i] = slots[s].data[OWN_Y(o) * slots[s].w + OWN_X(o)];
    }
    *crc = beetleCrc(words, (size_t)entries);
    return 1;
}

/* ---- drawing: a texture request's replaced texels ----
 *
 * A request (texture.c: a covering upload, a field page's stable region or
 * the sampled patch) is walked once per decode revision (which moves with
 * every upload, fill or copy under its texels or palette, hence with their
 * ownership) and pack image arrival: either one upload's replacement covers
 * it with a plain offset (the image itself is the sample, kept on the GPU
 * as it is), or a composite at the largest scale met is made, native texels
 * enlarged where nothing replaces them. */

#define MEMO_SLOTS 4096
#define COMPOSITES 512
#define COMPOSITE_BYTES (256u << 20)
#define BEETLE_CROP_FROM (1024u * 1024u) /* sheets over 1M pixels crop to the drawn patch for the GPU */
#define BEETLE_CROPS 2048
#define BEETLE_CROP_HASH 4096
#define BEETLE_CROP_BYTES (192u << 20)

typedef struct {
    TextureRequest request;
    uint64_t revision, images;
    int kind; /* 0 empty, 1 nothing replaced, 2 one image, 3 composite */
    uint32_t upload, palette;
    int iw, ih;    /* the image's texels (kind 2) */
    int ou, ov;    /* the image's origin in the request's UV space (kind 2) */
    int composite; /* index + 1 (kind 3) */
    uint64_t compositeSerial;
    int waiting; /* a native fallback may expire even without another image arriving */
    uint32_t vblank;
} Memo;

typedef struct {
    uint8_t* rgba;
    size_t bytes;
    TextureRequest request;
    int scale;
    uint64_t revision, serial, touched;
    uint64_t sig; /* what it shows: each texel's image place or native colour (walk) */
} Composite;

typedef struct {
    uint64_t loaded, revision, touched;
    int u, v, w, h;
    size_t bytes;
    uint8_t* rgba;
} BeetleCrop;

static Memo memos[MEMO_SLOTS];
static Composite composites[COMPOSITES];
static size_t compositeBytes;
static BeetleCrop crops[BEETLE_CROPS];
static int32_t cropBucket[BEETLE_CROP_HASH], cropChain[BEETLE_CROPS];
static size_t cropBytes;
static uint64_t memoClock, compositeSerials;
static uint64_t sampleRevision = UINT64_C(0x4000000000000000);

static void memosForget(void) {
    memset(memos, 0, sizeof(memos));
}

static unsigned cropHash(uint64_t loaded, int u, int v, int w, int h) {
    uint64_t k = loaded ^ ((uint64_t)(uint16_t)u | (uint64_t)(uint16_t)v << 16 |
                           (uint64_t)(uint16_t)w << 32 | (uint64_t)(uint16_t)h << 48) * 0x9E3779B97F4A7C15ull;
    k ^= k >> 31;
    return (unsigned)((k * 0xBF58476D1CE4E5B9ull) >> 52) & (BEETLE_CROP_HASH - 1);
}

static void cropDrop(int idx) {
    BeetleCrop* c = &crops[idx];
    if (!c->rgba) return;
    unsigned h = cropHash(c->loaded, c->u, c->v, c->w, c->h);
    int32_t* at = &cropBucket[h];
    while (*at && *at != idx + 1) at = &cropChain[*at - 1];
    if (*at == idx + 1) *at = cropChain[idx];
    cropBytes -= c->bytes;
    free(c->rgba);
    memset(c, 0, sizeof(*c));
}

static const BeetleCrop* cropFor(const TexturePackImage* im, int ou, int ov, TextureRequest patch) {
    unsigned h = cropHash(im->revision, patch.u, patch.v, patch.w, patch.h);
    for (int32_t i = cropBucket[h]; i; i = cropChain[i - 1]) {
        BeetleCrop* c = &crops[i - 1];
        if (c->loaded == im->revision && c->u == patch.u && c->v == patch.v &&
            c->w == patch.w && c->h == patch.h) {
            c->touched = ++memoClock;
            return c;
        }
    }
    int s = im->scale, cw = patch.w * s, ch = patch.h * s;
    size_t bytes = (size_t)cw * (size_t)ch * 4;
    if (bytes > BEETLE_CROP_BYTES) return NULL;
    int victim = 0;
    for (int i = 0; i < BEETLE_CROPS; ++i) {
        if (!crops[i].rgba) {
            victim = i;
            break;
        }
        if (crops[i].touched < crops[victim].touched) victim = i;
    }
    if (crops[victim].rgba) cropDrop(victim);
    while (cropBytes + bytes > BEETLE_CROP_BYTES) {
        int old = -1;
        for (int i = 0; i < BEETLE_CROPS; ++i)
            if (crops[i].rgba && (old < 0 || crops[i].touched < crops[old].touched)) old = i;
        if (old < 0) break;
        cropDrop(old);
    }
    BeetleCrop* c = &crops[victim];
    c->rgba = malloc(bytes);
    if (!c->rgba) return NULL;
    int x0 = (patch.u - ou) * s, y0 = (patch.v - ov) * s, stride = im->w * s;
    for (int y = 0; y < ch; ++y) {
        memcpy(c->rgba + (size_t)y * (size_t)cw * 4,
               im->rgba + ((size_t)(y0 + y) * (size_t)stride + (size_t)x0) * 4, (size_t)cw * 4);
    }
    c->loaded = im->revision;
    c->u = patch.u;
    c->v = patch.v;
    c->w = patch.w;
    c->h = patch.h;
    c->bytes = bytes;
    c->revision = ++sampleRevision;
    c->touched = ++memoClock;
    cropChain[victim] = cropBucket[h];
    cropBucket[h] = victim + 1;
    cropBytes += bytes;
    return c;
}

void textureBeetleReset(void) {
    memosForget();
    for (int i = 0; i < COMPOSITES; ++i) free(composites[i].rgba);
    memset(composites, 0, sizeof(composites));
    compositeBytes = 0;
    for (int i = 0; i < BEETLE_CROPS; ++i) free(crops[i].rgba);
    memset(crops, 0, sizeof(crops));
    memset(cropBucket, 0, sizeof(cropBucket));
    memset(cropChain, 0, sizeof(cropChain));
    cropBytes = 0;
}

void beetleStats(BeetleStats* out) {
    *out = stats;
    out->compositeBytes = compositeBytes;
    out->tracking = tracking;
}

static int sameRequest(TextureRequest a, TextureRequest b) {
    return a.tpage == b.tpage && a.clut == b.clut && a.window == b.window && a.u == b.u && a.v == b.v &&
           a.w == b.w && a.h == b.h && a.stableFrom == b.stableFrom && a.stableTo == b.stableTo;
}

static unsigned memoHash(TextureRequest r) {
    uint64_t k = (uint64_t)r.tpage | (uint64_t)r.clut << 16 | (uint64_t)r.window << 32;
    k ^= ((uint64_t)(uint16_t)r.u | (uint64_t)(uint16_t)r.v << 16 | (uint64_t)r.w << 32 | (uint64_t)r.h << 48) *
         0x9E3779B97F4A7C15ull;
    k ^= (uint64_t)r.stableTo * 0xBF58476D1CE4E5B9ull;
    k ^= k >> 29;
    return (unsigned)((k * 0x94D049BB133111EBull) >> 52) & (MEMO_SLOTS - 1);
}

/* A texel of the request at (x, y): its VRAM halfword and the texel's index
 * inside it, through the texture window and the page's wrap (psx-spx, GPU
 * Texture Window: (t AND NOT(mask*8)) OR ((offset AND mask)*8)). */
static void address(TextureRequest r, int x, int y, int* vx, int* vy, int* sub) {
    int u = (r.u + x) & 255, v = (r.v + y) & 255;
    int mx = (int)(r.window & 31) * 8, my = (int)((r.window >> 5) & 31) * 8;
    u = (u & ~mx) | ((int)((r.window >> 10) & 31) * 8 & mx);
    v = (v & ~my) | ((int)((r.window >> 15) & 31) * 8 & my);
    int depth = (r.tpage >> 7) & 3, shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
    *sub = u & ((1 << shift) - 1);
    *vx = ((r.tpage & 15) * 64 + (u >> shift)) & (VRAM_W - 1);
    *vy = (((r.tpage >> 4) & 1) * 256 + v) & (VRAM_H - 1);
}

static void native(uint8_t* dst, uint16_t c) {
    for (int k = 0; k < 3; ++k) {
        int a = (c >> (k * 5)) & 31;
        dst[k] = (uint8_t)((a << 3) | (a >> 2));
    }
    dst[3] = c == 0 ? 0 : (c & 0x8000) ? 128 : 255;
}

/* The images met in one walk, by slot (a request meets few uploads). */
#define WALK_SEEN 64
typedef struct {
    int slot;
    int status; /* 1 image, 0 none, -1 loading */
    TexturePackImage image;
} Seen;

static const Seen* seenFor(Seen* seen, int* count, int slot, uint32_t palette, int tph) {
    for (int i = 0; i < *count; ++i)
        if (seen[i].slot == slot) return &seen[i];
    Seen s = {slot, 0, {0}};
    s.status = texturePackBeetleImage(slots[slot].crc, palette, slots[slot].w * tph, slots[slot].h, &s.image);
    if (*count < WALK_SEEN) {
        seen[(*count)++] = s;
        return &seen[*count - 1];
    }
    seen[WALK_SEEN - 1] = s; /* rare: keep the newest */
    return &seen[WALK_SEEN - 1];
}

static Composite* compositeNew(size_t bytes) {
    Composite* victim = &composites[0];
    for (int i = 0; i < COMPOSITES; ++i) {
        Composite* c = &composites[i];
        if (!c->rgba) {
            victim = c;
            break;
        }
        if (c->touched < victim->touched) victim = c;
    }
    if (victim->rgba) {
        compositeBytes -= victim->bytes;
        free(victim->rgba);
        victim->rgba = NULL;
    }
    while (compositeBytes + bytes > COMPOSITE_BYTES) {
        Composite* old = NULL;
        for (int i = 0; i < COMPOSITES; ++i)
            if (composites[i].rgba && (!old || composites[i].touched < old->touched)) old = &composites[i];
        if (!old) break;
        compositeBytes -= old->bytes;
        free(old->rgba);
        old->rgba = NULL;
        ++stats.compositeEvictions;
    }
    victim->rgba = malloc(bytes);
    if (!victim->rgba) return NULL;
    victim->bytes = bytes;
    compositeBytes += bytes;
    victim->serial = ++compositeSerials;
    return victim;
}

static uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 0x100000001B3ull;
    return h ^ (h >> 29);
}

/* The native colour word of a request's texel (its live palette's entry at 4/8 bits). */
static uint16_t nativeWord(const DecodedTexture* d, int depth, int vx, int vy, int sub) {
    uint16_t c = vramShadow[vy][vx];
    if (depth == 0) return d->palette[(c >> (sub * 4)) & 15];
    if (depth == 1) return d->palette[(c >> (sub * 8)) & 255];
    return c;
}

static int slotHasPack(int s, uint64_t images) {
    Slot* sl = &slots[s];
    if (sl->packGen != images) {
        sl->packGen = images;
        sl->hasPack = (uint8_t)(!sl->unseen && texturePackBeetleHasUpload(sl->crc) != 0);
    }
    return sl->hasPack;
}

/* Walk the request: kind 1 (nothing replaced), 2 (one image with an offset)
 * or 3 (a composite, made here unless one showing the same is kept: a
 * request's decode revision moves with every palette upload in its page,
 * though what the composite shows mostly stays). */
static void walk(const DecodedTexture* d, Memo* m, uint64_t images) {
    TextureRequest r = d->request;
    int depth = (r.tpage >> 7) & 3, tph = depth == 0 ? 4 : depth == 1 ? 2 : 1;
    uint32_t palette = 0;
    m->kind = 1;
    if (depth < 2 && !beetlePaletteName(r.clut, depth == 0 ? 16 : 256, &palette)) {
        ++stats.paletteMissing;
        return;
    }
    Seen seen[WALK_SEEN];
    int seenCount = 0, replaced = 0, single = 1, scale = 1, firstSlot = -1, du = 0, dv = 0;
    int shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
    int tx = (r.tpage & 15) * 64, ty = ((r.tpage >> 4) & 1) * 256;
    int hx0 = tx + (r.u >> shift), hx1 = tx + ((r.u + r.w - 1) >> shift);
    int plain = r.window == 0 && r.u >= 0 && r.v >= 0 && r.u + r.w <= 256 && r.v + r.h <= 256 && hx1 < VRAM_W;
    if (plain) {
        /* Pass 1: find whether any upload has a replacement (and whether one covers it),
         * skipping native colour hashing unless a composite is actually needed. */
        int lastSlot = -1, firstX = 0, firstY = 0;
        const Seen* e = NULL;
        uint32_t firstOwn = 0;
        for (int y = 0; y < r.h; ++y) {
            int vy = ty + r.v + y;
            const uint32_t* row = own + (size_t)vy * VRAM_W;
            for (int vx = hx0; vx <= hx1; ++vx) {
                uint32_t o = row[vx];
                int s = (int)OWN_SLOT(o);
                if (s != lastSlot) {
                    lastSlot = s;
                    e = (s && slotHasPack(s, images)) ? seenFor(seen, &seenCount, s, palette, tph) : NULL;
                }
                if (!e || e->status != 1) {
                    if (e && e->status < 0) m->waiting = 1;
                    single = 0;
                    continue;
                }
                ++replaced;
                if (e->image.scale > scale) scale = e->image.scale;
                if (firstSlot < 0) {
                    firstSlot = s;
                    firstOwn = o;
                    firstX = vx;
                    firstY = y;
                    du = ((vx - tx) << shift) - (int)OWN_X(o) * tph;
                    dv = r.v + y - (int)OWN_Y(o);
                } else if (single) {
                    int ux = (int)OWN_X(firstOwn) + vx - firstX, uy = (int)OWN_Y(firstOwn) + y - firstY;
                    if (ux < 0 || uy < 0 || ux >= slots[firstSlot].w || uy >= slots[firstSlot].h ||
                        o != OWN(firstSlot, ux, uy))
                        single = 0;
                }
            }
        }
    } else {
        for (int y = 0; y < r.h; ++y)
            for (int x = 0; x < r.w; ++x) {
                int vx, vy, sub;
                address(r, x, y, &vx, &vy, &sub);
                uint32_t o = own[(size_t)vy * VRAM_W + vx];
                int s = (int)OWN_SLOT(o);
                const Seen* e = (s && slotHasPack(s, images)) ? seenFor(seen, &seenCount, s, palette, tph) : NULL;
                if (!e || e->status != 1) {
                    if (e && e->status < 0) m->waiting = 1;
                    single = 0;
                    continue;
                }
                ++replaced;
                if (e->image.scale > scale) scale = e->image.scale;
                int tu = (int)OWN_X(o) * tph + sub, tv = (int)OWN_Y(o);
                if (firstSlot < 0) {
                    firstSlot = s;
                    du = r.u + x - tu;
                    dv = r.v + y - tv;
                } else if (s != firstSlot || r.u + x - tu != du || r.v + y - tv != dv) {
                    single = 0;
                }
            }
    }
    if (!replaced) return;
    if (single) {
        m->kind = 2;
        m->upload = slots[firstSlot].crc;
        m->palette = palette;
        m->iw = slots[firstSlot].w * tph;
        m->ih = slots[firstSlot].h;
        m->ou = du;
        m->ov = dv;
        ++stats.singles;
        return;
    }
    uint64_t sig = 0xCBF29CE484222325ull;
    if (plain) {
        int lastSlot = -1;
        const Seen* e = NULL;
        for (int y = 0; y < r.h; ++y) {
            int vy = ty + r.v + y;
            const uint32_t* row = own + (size_t)vy * VRAM_W;
            for (int vx = hx0; vx <= hx1; ++vx) {
                uint32_t o = row[vx];
                int s = (int)OWN_SLOT(o);
                if (s != lastSlot) {
                    lastSlot = s;
                    e = (s && slotHasPack(s, images)) ? seenFor(seen, &seenCount, s, palette, tph) : NULL;
                    if (e && e->status == 1) sig = mix(sig, e->image.revision);
                }
                if (!e || e->status != 1) {
                    uint64_t c = 0;
                    for (int k = 0; k < tph; ++k) c = c << 16 | nativeWord(d, depth, vx, vy, k);
                    sig = mix(sig, c ^ 0xFFFF000000000000ull);
                    continue;
                }
                sig = mix(sig, o >> SLOT_BITS);
            }
        }
    } else {
        for (int y = 0; y < r.h; ++y)
            for (int x = 0; x < r.w; ++x) {
                int vx, vy, sub;
                address(r, x, y, &vx, &vy, &sub);
                uint32_t o = own[(size_t)vy * VRAM_W + vx];
                int s = (int)OWN_SLOT(o);
                const Seen* e = (s && slotHasPack(s, images)) ? seenFor(seen, &seenCount, s, palette, tph) : NULL;
                if (!e || e->status != 1) {
                    sig = mix(sig, 0xFFFF0000u | nativeWord(d, depth, vx, vy, sub));
                    continue;
                }
                int tu = (int)OWN_X(o) * tph + sub, tv = (int)OWN_Y(o);
                sig = mix(mix(sig, e->image.revision), (uint64_t)tu << 32 | (uint32_t)tv);
            }
    }
    sig = mix(sig, (uint64_t)scale);
    for (int i = 0; i < COMPOSITES; ++i) {
        Composite* k = &composites[i];
        if (k->rgba && k->sig == sig && sameRequest(k->request, r)) {
            m->kind = 3;
            m->composite = i + 1;
            m->compositeSerial = k->serial;
            ++stats.compositeReuses;
            return;
        }
    }
    size_t bytes = (size_t)r.w * r.h * scale * scale * 4;
    Composite* c = compositeNew(bytes);
    if (!c) return;
    uint8_t* out = c->rgba;
    int stride = r.w * scale;
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            int vx, vy, sub;
            address(r, x, y, &vx, &vy, &sub);
            uint32_t o = own[(size_t)vy * VRAM_W + vx];
            int s = (int)OWN_SLOT(o);
            const Seen* e = (s && slotHasPack(s, images)) ? seenFor(seen, &seenCount, s, palette, tph) : NULL;
            uint8_t* block = out + ((size_t)y * scale * stride + (size_t)x * scale) * 4;
            if (e && e->status == 1) {
                const TexturePackImage* im = &e->image;
                int k = scale / im->scale, iw = im->w * im->scale;
                int tu = (int)OWN_X(o) * tph + sub, tv = (int)OWN_Y(o);
                for (int py = 0; py < scale; ++py)
                    for (int px = 0; px < scale; ++px) {
                        const uint8_t* p = im->rgba + ((size_t)(tv * im->scale + py / k) * iw + tu * im->scale + px / k) * 4;
                        memcpy(block + ((size_t)py * stride + px) * 4, p, 4);
                    }
            } else {
                uint8_t px4[4];
                native(px4, nativeWord(d, depth, vx, vy, sub));
                for (int py = 0; py < scale; ++py)
                    for (int px = 0; px < scale; ++px) memcpy(block + ((size_t)py * stride + px) * 4, px4, 4);
            }
        }
    c->request = r;
    c->sig = sig;
    c->scale = scale;
    c->revision = ++sampleRevision;
    m->kind = 3;
    m->composite = (int)(c - composites) + 1;
    m->compositeSerial = c->serial;
    ++stats.composites;
}

int textureBeetleSample(const DecodedTexture* d, TextureRequest patch, TextureSample* out) {
    if (!tracking || !d) return 0;
    if (finder || findWanted) findPoll();
    uint64_t images = texturePackBeetleGeneration();
    unsigned h = memoHash(d->request);
    Memo* m = &memos[h];
    int fresh = !(m->kind && sameRequest(m->request, d->request) && m->revision == d->revision && m->images == images);
    if (!fresh && m->waiting && hwVSyncCount && m->vblank != hwVSyncCount()) fresh = 1;
    if (!fresh && m->kind == 3) {
        Composite* c = &composites[m->composite - 1];
        fresh = !c->rgba || c->serial != m->compositeSerial;
    }
    if (fresh) {
        memset(m, 0, sizeof(*m));
        m->request = d->request;
        m->revision = d->revision;
        m->images = images;
        uint64_t t0 = SDL_GetTicksNS();
        walk(d, m, images);
        if (m->waiting && hwVSyncCount) m->vblank = hwVSyncCount();
        if (!m->kind) m->kind = 1;
        ++stats.walks;
        stats.walkNs += SDL_GetTicksNS() - t0;
    }
    ++memoClock;
    if (m->kind == 2) {
        TexturePackImage im;
        if (texturePackBeetleImage(m->upload, m->palette, m->iw, m->ih, &im) != 1) return 0;
        size_t fullPx = (size_t)im.w * (size_t)im.h * (size_t)im.scale * (size_t)im.scale;
        if (patch.window == 0 && fullPx > BEETLE_CROP_FROM && patch.w >= 1 && patch.h >= 1 &&
            patch.u >= m->ou && patch.v >= m->ov &&
            patch.u + patch.w <= m->ou + im.w && patch.v + patch.h <= m->ov + im.h &&
            (size_t)patch.w * (size_t)patch.h * 2 <= (size_t)im.w * (size_t)im.h) {
            const BeetleCrop* c = cropFor(&im, m->ou, m->ov, patch);
            if (c) {
                *out = (TextureSample){c->rgba, c->revision, c->u, c->v, c->w, c->h, im.scale, NULL, texturePackGpuKeeps()};
                ++stats.draws;
                return 1;
            }
        }
        *out = (TextureSample){im.rgba, im.revision, m->ou, m->ov, im.w, im.h, im.scale, NULL, texturePackGpuKeeps()};
        ++stats.draws;
        return 1;
    }
    if (m->kind == 3) {
        Composite* c = &composites[m->composite - 1];
        c->touched = memoClock;
        *out = (TextureSample){c->rgba, c->revision, c->request.u, c->request.v, c->request.w, c->request.h, c->scale, NULL,
                               texturePackGpuKeeps()};
        ++stats.draws;
        return 1;
    }
    return 0;
}

/* ---- the names a draw meets (beetle_pack_log), as the core would dump them ---- */

static uint64_t* logged;
static size_t loggedCap, loggedCount;

static int loggedAdd(uint64_t k) {
    if (loggedCount * 2 >= loggedCap) {
        size_t cap = loggedCap ? loggedCap * 2 : 4096;
        uint64_t* t = calloc(cap, sizeof(*t));
        if (!t) return 0;
        for (size_t i = 0; i < loggedCap; ++i)
            if (logged[i]) {
                size_t j = (size_t)(logged[i] * 0x9E3779B97F4A7C15ull) & (cap - 1);
                while (t[j]) j = (j + 1) & (cap - 1);
                t[j] = logged[i];
            }
        free(logged);
        logged = t;
        loggedCap = cap;
    }
    size_t j = (size_t)(k * 0x9E3779B97F4A7C15ull) & (loggedCap - 1);
    while (logged[j]) {
        if (logged[j] == k) return 0;
        j = (j + 1) & (loggedCap - 1);
    }
    logged[j] = k;
    ++loggedCount;
    return 1;
}

/* With the name log: every upload too ("upload <crc> <x> <y> <w> <h> <vblank>", halfwords). */
static void beetleNameLogUpload(uint32_t crc, int x, int y, int w, int h) {
    if (nameLog) fprintf(nameLog, "upload %x %d %d %d %d %u\n", crc, x, y, w, h, hwVSyncCount ? hwVSyncCount() : 0);
}

void beetleNameLogOpen(const char* path) {
    if (nameLog) fclose(nameLog);
    nameLog = path && *path ? fopen(path, "a") : NULL;
    if (path && *path && !nameLog) fprintf(stderr, "beetle pack: cannot write the name log %s\n", path);
}

void beetleNameLogPatch(TextureRequest patch, uint32_t vblank) {
    if (!nameLog || !tracking) return;
    int depth = (patch.tpage >> 7) & 3, tph = depth == 0 ? 4 : depth == 1 ? 2 : 1;
    uint32_t palette = 0;
    int owned = depth == 2 || beetlePaletteName(patch.clut, depth == 0 ? 16 : 256, &palette);
    int last = -1;
    for (int y = 0; y < patch.h; ++y)
        for (int x = 0; x < patch.w; ++x) {
            int vx, vy, sub;
            address(patch, x, y, &vx, &vy, &sub);
            int s = (int)OWN_SLOT(own[(size_t)vy * VRAM_W + vx]);
            if (!s || s == last || slots[s].unseen) continue;
            last = s;
            uint64_t key = ((uint64_t)slots[s].crc << 32 | (owned ? palette : 0xFFFFFFFFu)) ^
                           (uint64_t)(depth + 1) * 0x9E3779B97F4A7C15ull;
            if (!key) key = 1;
            if (!loggedAdd(key)) continue;
            /* the dump's name and size (a 15-bit dump has no palette part) */
            if (depth == 2) fprintf(nameLog, "%x.png %d %d %u\n", slots[s].crc, slots[s].w * tph, slots[s].h, vblank);
            else if (owned) fprintf(nameLog, "%x-%x.png %d %d %u\n", slots[s].crc, palette, slots[s].w * tph, slots[s].h, vblank);
            else fprintf(nameLog, "%x-missing.png %d %d %u\n", slots[s].crc, slots[s].w * tph, slots[s].h, vblank);
            fflush(nameLog);
        }
}
