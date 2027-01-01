/* Native capture identity, upload footprints and bounded save-state data,
 * without a display copy. Device readback and tagged state IO are test
 * transports; the provenance, texture protection and state part are real. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu/texture.h"
#include "system/savestate.h"

static int checks, readbacks;
#include "test/check.h"
static uint16_t device[VRAM_H][VRAM_W];
void gp0VramChanging(VRect r) { (void)r; }
/* No GPU-side draw is queued by this CPU texture fixture. */
void gvkUpload(VRect r,const uint16_t* src,int pitch) { (void)r;(void)src;(void)pitch; }
void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    for (int y = r.y0; y <= r.y1; ++y)
        memcpy(dst + (y-r.y0)*pitch, &device[y][r.x0], (size_t)(r.x1-r.x0+1)*2);
    ++readbacks;
}

struct XgState {
    int mode, next, used, errors; /* 0 save, 1 verify, 2 load */
    struct { char tag[32]; size_t size; void* data; } chunk[32];
};
int xgStateLoading(const XgState* s) { return s->mode == 2; }
int xgStateSaving(const XgState* s) { return s->mode == 0; }
int xgStateListing(const XgState* s) { (void)s; return 0; }
int xgStateAtEnd(const XgState* s) { return s->mode != 0 && s->next >= s->used; }
void xgStateRefuse(XgState* s, const char* why) { (void)why; s->errors++; }
int xgStateLate(XgState* s, int wide, int x, int y, int w, int h, uint16_t* dst, int pitch) { (void)s; (void)wide; (void)x; (void)y; (void)w; (void)h; (void)dst; (void)pitch; return 0; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n);
void xgStateIoAside(XgState* s, const char* tag, void* p, size_t n) { xgStateIo(s, tag, p, n); }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (s->errors) return;
    int i = s->next++;
    if (i >= 32) { s->errors++; return; }
    if (!s->mode) {
        s->used = s->next;
        snprintf(s->chunk[i].tag, sizeof(s->chunk[i].tag), "%s", tag);
        s->chunk[i].size = n;
        s->chunk[i].data = malloc(n ? n : 1);
        if (!s->chunk[i].data) { s->errors++; return; }
        if (n) memcpy(s->chunk[i].data, p, n);
    } else if (i >= s->used || strcmp(s->chunk[i].tag,tag) || s->chunk[i].size != n) {
        s->errors++;
    } else if (s->mode == 2 && n) memcpy(p, s->chunk[i].data, n);
}
size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    uint64_t value = n;
    int mode = s->mode;
    if (mode == 1) s->mode = 2; /* lengths are read in the checking pass too */
    xgStateIo(s, tag, &value, sizeof(value));
    s->mode = mode;
    return s->errors ? 0 : (size_t)value;
}
static int chunk(const XgState* s, const char* tag) {
    for (int i = 0; i < s->used; ++i) if (!strcmp(s->chunk[i].tag,tag)) return i;
    return -1;
}
static void freeState(XgState* s) {
    for (int i = 0; i < s->used; ++i) free(s->chunk[i].data);
    memset(s, 0, sizeof(*s));
}
static void pass(XgState* s, int mode) {
    s->mode = mode; s->next = s->errors = 0; vramStateIo(s); vramStampsStateIo(s);
}
static void saveLegacy(XgState* s) {
    s->mode = 0; s->next = s->errors = 0; vramStateIo(s);
}
static void reset(void) {
    textureCacheReset(); vramReset(); memset(device,0,sizeof(device)); readbacks = 0;
}
static void pixels(uint16_t* p, int n, int seed) {
    for (int i = 0; i < n; ++i) p[i] = (uint16_t)((i*73+seed) & 0x7fff);
}
static void draw(int x, int y, int w, int h, const uint16_t* p) {
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i)
        device[(y+j)&511][(x+i)&1023] = p[j*w+i];
    VPiece pc[4]; int n = vramWrap(x,y,w,h,pc);
    for (int i = 0; i < n; ++i) vramMarkDrawn(pc[i].r);
}
static void upload(int x, int y, int w, int h, const uint16_t* p) {
    int rendered = vramLoadRendered(x,y,w,h,p,0,0);
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i)
        vramShadow[(y+j)&511][(x+i)&1023] = device[(y+j)&511][(x+i)&1023] = p[j*w+i];
    VPiece pc[4]; int n = vramWrap(x,y,w,h,pc);
    for (int i = 0; i < n; ++i) vramMarkCopied(pc[i].r,rendered);
}

int main(void) {
    uint16_t p[256], edit[256], other[256];
    pixels(p,256,17); pixels(other,256,888);
    reset();
    CHECK(!vramLoadRendered(640,0,16,16,p,0,0) && readbacks == 0);
    upload(640,0,16,16,p);
    VRect cover, r = {640,0,655,15};
    TextureRequest tex = {10 | (2<<7),0,0,0,0,16,16,0,0};
    CHECK(vramUploadCover(r,&cover) && !memcmp(&r,&cover,sizeof(r)));
    CHECK(textureCacheGet(tex));
    draw(640,0,16,16,p);
    CHECK(!textureCacheGet(tex));
    CHECK(vramLoadRendered(640,0,16,16,p,0,0) && readbacks == 1);
    uint64_t gen = vramTileGeneration(40,0);
    memcpy(edit,p,sizeof(p));
    for (int i = 0; i < 25; ++i) edit[i] ^= 1;
    CHECK(vramLoadRendered(640,0,16,16,edit,1,0)); /* ceil(90%): 231 pixels */
    edit[25] ^= 1;
    CHECK(!vramLoadRendered(640,0,16,16,edit,0,0));
    CHECK(vramTileGeneration(40,0) == gen && readbacks == 1);
    for (int i = 0; i < 256; ++i) device[i/16][640+i%16] = p[i] | 0x8000;
    vramMarkDrawn(r);
    CHECK(vramLoadRendered(640,0,16,16,other,0,1)); /* all writes rejected */
    CHECK(!vramLoadRendered(640,0,16,16,other,0,0));
    upload(640,0,16,16,p);
    CHECK(!textureCacheGet(tex));
    upload(640,0,16,16,other);
    CHECK(textureCacheGet(tex) && vramUploadCover(r,&cover));

    /* A texture read is not a rendered capture. Wrapped rendered reads are
     * one rectangle, so the same output can be loaded at another origin. */
    reset(); upload(640,0,16,16,p); vramStoreCapture(640,0,16,16,p);
    CHECK(!vramLoadRendered(704,32,16,16,p,0,0));
    draw(1016,504,16,16,p);
    vramStoreCapture(1016,504,16,16,p);
    CHECK(vramLoadRendered(704,32,16,16,p,0,0));
    upload(704,32,16,16,p);
    TileSet target = {0}; tilesAdd(&target,(VRect){704,32,719,47});
    CHECK(vramWasRendered(&target));
    CHECK(!vramUploadCover((VRect){704,32,719,47},&cover));
    CHECK(vramLoadRendered(1016,504,16,16,p,0,0));
    memcpy(edit,p,sizeof(p)); for (int i = 0; i < 25; ++i) edit[i] ^= 1;
    CHECK(vramLoadRendered(768,64,16,16,edit,0,0));
    edit[25] ^= 1; CHECK(!vramLoadRendered(768,64,16,16,edit,0,0));
    for (int i = 0; i < 256; ++i) vramShadow[64+i/16][768+i%16] = other[i] | 0x8000;
    CHECK(vramLoadRendered(768,64,16,16,p,1,0));
    CHECK(!vramLoadRendered(768,64,16,16,p,0,1)); /* rejected writes differ from the capture */
    CHECK(!vramLoadRendered(768,64,16,15,p,0,0));
    CHECK(!vramLoadRendered(0,0,1025,1,p,0,0));
    CHECK(!vramLoadRendered(0,0,1,513,p,0,0));
    CHECK(!vramLoadRendered(0,0,0,1,p,0,0));
    CHECK(!vramLoadRendered(0,0,16,16,NULL,0,0));

    /* Restore the real native state part into a deliberately unrelated
     * history. Saving itself must not mutate native upload tracking. */
    XgState s = {0}, again = {0};
    pass(&s,0); CHECK(!s.errors);
    int cap = chunk(&s,"capture0Pixels"), empty = chunk(&s,"capture1Pixels");
    CHECK(cap >= 0 && empty >= 0 && s.chunk[cap].size == sizeof(p) && s.chunk[empty].size == 0);
    CHECK(!vramUploadCover((VRect){704,32,719,47},&cover));
    pass(&again,0); CHECK(!again.errors && again.used == s.used);
    for (int i = 0; i < s.used; ++i)
        CHECK(s.chunk[i].size == again.chunk[i].size && !memcmp(s.chunk[i].data,again.chunk[i].data,s.chunk[i].size));
    freeState(&again);
    reset(); upload(640,0,16,16,other);
    pass(&s,1); CHECK(!s.errors); /* checking must leave the current run alone */
    CHECK(!vramLoadRendered(768,64,16,16,p,0,0));
    pass(&s,2); CHECK(!s.errors);
    CHECK(vramLoadRendered(768,64,16,16,p,0,0));
    CHECK(vramLoadRendered(704,32,16,16,p,0,0));
    CHECK(!vramUploadCover((VRect){704,32,719,47},&cover));
    int len = chunk(&s,"capture0Size");
    uint64_t saved; memcpy(&saved,s.chunk[len].data,sizeof(saved));
    uint64_t invalid = UINT64_MAX; memcpy(s.chunk[len].data,&invalid,sizeof(invalid));
    pass(&s,1); CHECK(s.errors == 1); /* bounded before copying, including verification */
    memcpy(s.chunk[len].data,&saved,sizeof(saved));
    freeState(&s);

    /* Two recent distinct captures, refreshing a rectangle and evicting
     * the older one. Large transfers stay bounded by native VRAM. */
    reset(); draw(0,0,16,16,p); vramStoreCapture(0,0,16,16,p);
    draw(16,0,16,16,other); vramStoreCapture(16,0,16,16,other);
    vramStoreCapture(0,0,16,16,p);
    pixels(edit,256,2222); draw(32,0,16,16,edit); vramStoreCapture(32,0,16,16,edit);
    CHECK(vramLoadRendered(640,0,16,16,p,0,0));
    CHECK(vramLoadRendered(640,0,16,16,edit,0,0));
    CHECK(!vramLoadRendered(640,0,16,16,other,0,0));
    uint16_t* full = malloc(VRAM_W*VRAM_H*2); CHECK(full);
    pixels(full,VRAM_W*VRAM_H,42); draw(1,1,VRAM_W,VRAM_H,full);
    vramStoreCapture(1,1,VRAM_W,VRAM_H,full);
    CHECK(vramLoadRendered(0,0,VRAM_W,VRAM_H,full,0,0));
    vramStoreCapture(0,0,VRAM_W+1,1,p); vramStoreCapture(0,0,1,VRAM_H+1,p);
    pass(&s,0); CHECK(!s.errors);
    CHECK(s.chunk[chunk(&s,"capture0Pixels")].size == VRAM_W*VRAM_H*2 ||
          s.chunk[chunk(&s,"capture1Pixels")].size == VRAM_W*VRAM_H*2);
    freeState(&s); free(full);

    /* Streamed uploads narrower than a 16x16 tile (such as the title screen's
     * 320x3 strips over cleared VRAM) clear rendered provenance once every pixel
     * of a tile has been cleanly uploaded, and uniform-colour strips matching a
     * uniform cleared region are not misclassified as rendered frame captures. */
    reset();
    uint16_t black[256] = {0};
    draw(512, 0, 16, 16, black);
    TextureRequest stripTex = {8 | (2 << 7), 0, 0, 0, 0, 16, 16, 0, 0};
    CHECK(!textureCacheGet(stripTex));
    CHECK(!vramLoadRendered(512, 0, 16, 3, black, 0, 0));
    for (int y = 0; y < 16; y += 3) {
        int h = y + 3 <= 16 ? 3 : 16 - y;
        upload(512, y, 16, h, y == 0 ? black : p);
        if (y + h < 16) CHECK(!textureCacheGet(stripTex));
    }
    CHECK(textureCacheGet(stripTex));

    /* Multi-strip field texture uploads (too many strips for the 64-entry upload
     * ring) snap via vramStableRegion() and must survive a state save + load. */
    reset();
    {
        uint16_t strip[64 * 4];
        pixels(strip, 64 * 4, 1234);
        for (int i = 0; i < 64 * 4; ++i) if (!strip[i]) strip[i] = 1;
        for (int y = 0; y < 256; y += 4) {
            vramStampClock((uint32_t)(500 + y / 4));
            upload(512, y, 64, 4, strip);
        }
        /* Push 64 unrelated uploads elsewhere so the upload ring no longer covers (512, 0). */
        for (int i = 0; i < 64; ++i) {
            vramStampClock((uint32_t)(600 + i));
            upload(640, i * 2, 16, 2, p);
        }
        VRect page = {512, 0, 575, 255}, sample = {520, 40, 535, 55};
        VRect regBefore = {0}, regAfter = {0};
        uint32_t fromBefore = 0, toBefore = 0, fromAfter = 0, toAfter = 0;
        CHECK(vramStableRegion(sample, page, &regBefore, &fromBefore, &toBefore));
        CHECK(regBefore.x0 == 512 && regBefore.y0 == 0 && regBefore.x1 == 575 && regBefore.y1 == 255);
        TextureRequest patch = {8 | (0 << 7), 0, 0, 32, 40, 64, 16, 0, 0};
        TextureRequest snapBefore = textureRequestSnapStable(patch);
        const DecodedTexture* decBefore = textureCacheGet(snapBefore);
        CHECK(decBefore != NULL && snapBefore.u == 0 && snapBefore.v == 0 && snapBefore.w == 256 && snapBefore.h == 256);
        uint64_t keyBefore = decBefore->texelKey;

        pass(&s, 0); CHECK(!s.errors);
        int runsIdx = chunk(&s, "runs"), countIdx = chunk(&s, "runCount"), clockIdx = chunk(&s, "clock");
        CHECK(runsIdx >= 0 && countIdx >= 0 && clockIdx >= 0);
        CHECK(s.chunk[runsIdx].size > 0 && s.chunk[runsIdx].size < 16384); /* RLE far smaller than 2 MiB raw */
        /* Saving twice must be identical and leave live stability untouched. */
        pass(&again, 0); CHECK(!again.errors && again.used == s.used);
        for (int i = 0; i < s.used; ++i)
            CHECK(s.chunk[i].size == again.chunk[i].size && !memcmp(s.chunk[i].data, again.chunk[i].data, s.chunk[i].size));
        freeState(&again);

        /* Restore into a freshly reset state and verify stability, texture key, and clock continuity. */
        reset();
        CHECK(!vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter));
        pass(&s, 1); CHECK(!s.errors);
        CHECK(!vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter)); /* verify does not mutate */
        pass(&s, 2); CHECK(!s.errors);
        CHECK(vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter));
        CHECK(!memcmp(&regBefore, &regAfter, sizeof(regBefore)));
        CHECK(fromBefore == fromAfter && toBefore == toAfter);
        TextureRequest snapAfter = textureRequestSnapStable(patch);
        const DecodedTexture* decAfter = textureCacheGet(snapAfter);
        CHECK(decAfter != NULL && decAfter->texelKey == keyBefore);
        CHECK(snapAfter.u == snapBefore.u && snapAfter.v == snapBefore.v &&
              snapAfter.w == snapBefore.w && snapAfter.h == snapBefore.h &&
              snapAfter.stableFrom == snapBefore.stableFrom && snapAfter.stableTo == snapBefore.stableTo);
        /* Subsequent upload inherits the restored stampClock (663 + 1 = 664). */
        upload(704, 0, 16, 16, p);
        CHECK(vramStamp(704, 0) == 664);

        /* Legacy save state without trailing vramstamps chunks loads cleanly and clears stale stamps. */
        XgState legacy = {0};
        saveLegacy(&legacy); CHECK(!legacy.errors && chunk(&legacy, "runs") < 0);
        pass(&legacy, 1); CHECK(!legacy.errors);
        CHECK(vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter)); /* verify leaves live state alone */
        pass(&legacy, 2); CHECK(!legacy.errors);
        CHECK(!vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter));
        CHECK(vramStamp(512, 0) == 0 && vramStamp(704, 0) == 0);
        freeState(&legacy);

        /* Empty (all-zero) stamps round-trip with 0 runs. */
        XgState zeroed = {0};
        pass(&zeroed, 0); CHECK(!zeroed.errors);
        int zRuns = chunk(&zeroed, "runs");
        CHECK(zRuns >= 0 && zeroed.chunk[zRuns].size == 0);
        pass(&s, 2); CHECK(!s.errors); /* put stamps back first */
        CHECK(vramStamp(512, 0) != 0);
        pass(&zeroed, 1); CHECK(!zeroed.errors);
        pass(&zeroed, 2); CHECK(!zeroed.errors);
        CHECK(vramStamp(512, 0) == 0);
        freeState(&zeroed);

        /* Hostile / corrupt / truncated stamp payloads:
         * 1) Oversized runCount is refused in VERIFY before touching live state. */
        pass(&s, 2); CHECK(!s.errors && vramStamp(512, 0) != 0);
        uint64_t savedCount; memcpy(&savedCount, s.chunk[countIdx].data, sizeof(savedCount));
        uint64_t badCounts[] = {(uint64_t)VRAM_W * VRAM_H + 1, UINT64_MAX};
        for (size_t k = 0; k < 2; ++k) {
            memcpy(s.chunk[countIdx].data, &badCounts[k], sizeof(badCounts[k]));
            pass(&s, 1); CHECK(s.errors == 1);
            CHECK(vramStamp(512, 0) != 0);
        }
        memcpy(s.chunk[countIdx].data, &savedCount, sizeof(savedCount));

        /* 2) Truncated runs payload fails VERIFY. */
        size_t savedRunBytes = s.chunk[runsIdx].size;
        s.chunk[runsIdx].size = savedRunBytes - 1;
        pass(&s, 1); CHECK(s.errors == 1);
        s.chunk[runsIdx].size = savedRunBytes;

        /* 3) Corrupt run contents (zero count, short total, overflow total) clear stamps safely on load. */
        uint32_t savedFirst[2];
        memcpy(savedFirst, s.chunk[runsIdx].data, sizeof(savedFirst));
        uint32_t badFirst[] = {0, savedFirst[0] > 1 ? savedFirst[0] - 1 : 0, UINT32_MAX, (uint32_t)(VRAM_W * VRAM_H) + 1};
        for (size_t k = 0; k < sizeof(badFirst) / sizeof(badFirst[0]); ++k) {
            pass(&s, 2); CHECK(!s.errors && vramStamp(512, 0) != 0);
            uint32_t mut[2] = {badFirst[k], savedFirst[1]};
            memcpy(s.chunk[runsIdx].data, mut, sizeof(mut));
            pass(&s, 1); CHECK(!s.errors);
            pass(&s, 2); CHECK(!s.errors);
            CHECK(vramStamp(512, 0) == 0);
            CHECK(!vramStableRegion(sample, page, &regAfter, &fromAfter, &toAfter));
            memcpy(s.chunk[runsIdx].data, savedFirst, sizeof(savedFirst));
        }

        /* 4) Hostile clock == 0 is clamped to >= 1 so subsequent uploads remain stamped. */
        uint32_t savedClock, zeroClock = 0;
        memcpy(&savedClock, s.chunk[clockIdx].data, sizeof(savedClock));
        memcpy(s.chunk[clockIdx].data, &zeroClock, sizeof(zeroClock));
        pass(&s, 1); CHECK(!s.errors);
        pass(&s, 2); CHECK(!s.errors);
        upload(768, 0, 16, 16, p);
        CHECK(vramStamp(768, 0) == 1);
        memcpy(s.chunk[clockIdx].data, &savedClock, sizeof(savedClock));

        freeState(&s);
    }

    textureCacheReset();
    printf("Native capture provenance: %d checks passed\n",checks);
    return 0;
}
