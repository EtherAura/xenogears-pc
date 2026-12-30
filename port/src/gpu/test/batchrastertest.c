#include "../gp0.c"

static int checks, ordered, barriers, failures;
#include "test/check.h"

int gvkOrderedWrites(void) { return ordered; }
int gvkHiScale(void) { return 4; }
int hiresPrecision(void) { return 1; }
int gvkNativeBarrier(void) { ++barriers; return 1; }
void gvkBarrier(void) { ++barriers; }

/* Exercise the line decoder without a device. Each output pixel is a quad
 * of six vertices. The wide target has eight extra columns on each side. */
typedef struct {
    int wide, nativePixels, widePixels;
} LineOutput;
static LineOutput lineOutput;
void gvkDraw(const GpuVertex* v, int n) { lineOutput.nativePixels += n / 6; }
void gvkDrawWide(const GpuVertex* v, int n) { lineOutput.widePixels += n / 6; }
int wideActive(void) { return lineOutput.wide; }
int wideDrawTarget(int x0, int y0, int x1, int y1, WideDraw* out) {
    *out = (WideDraw){.shift = 8, .clipX0 = x0, .clipY0 = y0, .clipX1 = x1 + 16, .clipY1 = y1};
    return 1;
}
int wideSlotsLive;
void wideNoteWrite(VRect r) {}
void wideNoteDraw(VRect r) {}
void wideNoteScene(const WideDraw* wd, VRect r) {}
void wideNoteShifted(const WideDraw* wd, VRect r) {}
void wideSceneClip(const WideDraw* wd, int* x0, int* y0, int* x1, int* y1) {}
void gvkWideTouch(int x1) {}
void gpuDrawIssued(void) {}
int gpuHdrActive(void) { return 0; }
uint32_t texturePreModeBits(int kind) { return (void)kind, 0; }
void hiresMarkDetail(VRect r) {}
void gvkHiDrawCaptured(const HiVertex* v, int n, int wide) {}
void gvkHiDrawTexture(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter) {}
void gvkReadback(VRect r, uint16_t* dst, int pitch) {}
int interpolationRecording(int wide) { return 0; }
void interpolationDraw(const HiVertex* v, int n, int kind, int wide, int dx, int dy, unsigned piece) {}
void interpolationSampleDraw(const HiVertex* v, int n, int kind, int wide, int dx, int dy,
                             const DecodedTexture* palette, const TextureSample* sample) {}
void interpolationSourceChanging(VRect r) {}
const WideHostImage* wideHostImage(unsigned idx) { return (void)idx, NULL; }

static uint32_t xy(int x, int y) {
    return (uint16_t)x | (uint32_t)(uint16_t)y << 16;
}

/* Feed the command as execute does, leaving any polyline words to follow. */
static int startLine(const uint32_t* words) {
    ps1timeGpu = (Ps1timeGpu){0};
    lineOutput.nativePixels = lineOutput.widePixels = 0;
    uint32_t op = words[0] >> 24;
    int len = commandLength(op);
    memcpy(gp.cmd, words, len * sizeof(*words));
    if (ps1timeGpuOn) ps1timeCommand(op);
    lineCommand();
    return len;
}

static void linePacket(const uint32_t* words, int n) {
    for (int i = startLine(words); i < n; ++i) polylineWord(words[i]);
    EXPECT(!gp.polyline);
}

static int lineCounts(int segments, int pixels, int semi) {
    for (int k = 0; k < PT_KINDS; ++k) {
        if (k != PT_LINE && (ps1timeGpu.count[k] || ps1timeGpu.pixels[k])) return 0;
    }
    return ps1timeGpu.count[PT_LINE] == segments && ps1timeGpu.pixels[PT_LINE] == pixels &&
           ps1timeGpu.semiPixels == semi && ps1timeGpu.shadedTexPixels == 0;
}

static int lineTiming(void) {
    static unsigned char savedGp[sizeof(gp)];
    memcpy(savedGp, &gp, sizeof(gp));
    Ps1timeGpu savedGpu = ps1timeGpu;
    int savedOn = ps1timeGpuOn, savedOrdered = ordered;
    LineOutput savedOutput = lineOutput;
    memset(&gp, 0, sizeof(gp));
    gp.clipX1 = 319;
    gp.clipY1 = 223;
    ordered = 1;
    ps1timeGpuOn = 1;
    lineOutput.wide = 0;

    /* SetLineF3 name entry corners. Both segments include the bend. */
    const uint32_t us[] = {0x48000000, xy(68, 46), xy(76, 46), xy(76, 58), 0x55555555};
    const uint32_t jp[] = {0x48000000, xy(20, 14), xy(32, 14), xy(32, 26), 0x55555555};
    linePacket(us, 5);
    EXPECT(lineCounts(2, 22, 0));
    linePacket(jp, 5);
    EXPECT(lineCounts(2, 26, 0));
    linePacket((uint32_t[]){0x42000000, xy(-2, 0), xy(2, 0)}, 3);
    EXPECT(lineCounts(1, 3, 3));

    startLine((uint32_t[]){0x580000ff, xy(2, 1)});
    EXPECT(lineCounts(0, 0, 0));
    polylineWord(0x00ff00);
    EXPECT(lineCounts(0, 0, 0));
    polylineWord(xy(2, 4));
    EXPECT(lineCounts(1, 4, 0));
    polylineWord(0xff0000);
    EXPECT(lineCounts(1, 4, 0));
    polylineWord(xy(0, 4));
    EXPECT(lineCounts(2, 7, 0));
    polylineWord(0x55555555);
    EXPECT(!gp.polyline);
    EXPECT(lineCounts(2, 7, 0));

    /* Half steps round away from the left endpoint on the shallow line,
     * towards the smaller x on the steep one. */
    linePacket((uint32_t[]){0x500000ff, xy(4, 1), 0xff0000, xy(0, -1)}, 4);
    EXPECT(lineCounts(1, 4, 0));
    linePacket((uint32_t[]){0x40000000, xy(-1, 4), xy(1, 0)}, 3);
    EXPECT(lineCounts(1, 3, 0));
    gp.offY = 2;
    linePacket((uint32_t[]){0x40000000, xy(319, 220), xy(319, 223)}, 3);
    EXPECT(lineCounts(1, 2, 0));
    gp.offY = 0;
    gp.offX = -1024;
    linePacket((uint32_t[]){0x40000000, xy(-1024, 0), xy(-1022, 0)}, 3);
    EXPECT(lineCounts(1, 3, 0));
    gp.offX = 0;
    linePacket((uint32_t[]){0x40000000, xy(0, 0), xy(0, 0)}, 3);
    EXPECT(lineCounts(1, 1, 0));
    linePacket((uint32_t[]){0x40000000, xy(-1024, 0), xy(0, 0)}, 3);
    EXPECT(lineCounts(1, 0, 0));
    linePacket((uint32_t[]){0x40000000, xy(0, -512), xy(0, 0)}, 3);
    EXPECT(lineCounts(1, 0, 0));
    linePacket((uint32_t[]){0x40000000, xy(320, 2), xy(323, 2)}, 3);
    EXPECT(lineCounts(1, 0, 0));

    lineOutput.wide = 1;
    const uint32_t wide[] = {0x4a000000, xy(-2, 0), xy(2, 0), 0x55555555};
    linePacket(wide, 4);
    EXPECT(lineOutput.widePixels == 5 && lineOutput.nativePixels == 3);
    EXPECT(lineCounts(1, 3, 3));
    gp.pkt = &(WidePacket){.flags = PC_WIDE_ONLY};
    linePacket(wide, 4);
    EXPECT(lineCounts(0, 0, 0));
    gp.pkt = &(WidePacket){.geometry = PC_GEOMETRY_ONLY};
    linePacket(wide, 4);
    EXPECT(lineCounts(0, 0, 0));
    gp.pkt = NULL;
    ps1timeGpuOn = 0;
    linePacket(wide, 4);
    EXPECT(lineOutput.widePixels == 5 && lineOutput.nativePixels == 3);
    EXPECT(lineCounts(0, 0, 0));

    memcpy(&gp, savedGp, sizeof(gp));
    ps1timeGpu = savedGpu;
    ps1timeGpuOn = savedOn;
    ordered = savedOrdered;
    lineOutput = savedOutput;
    return failures != 0;
}

static int polygonTiming(void) {
    static unsigned char savedGp[sizeof(gp)];
    memcpy(savedGp, &gp, sizeof(gp));
    Ps1timeGpu savedGpu = ps1timeGpu;
    int savedOn = ps1timeGpuOn;
    ps1timeGpuOn = 1;

    const struct {
        uint32_t words[9];
        int kind, pixels, semi, shaded;
    } cases[] = {
        /* Only the first half fits, then only the second. */
        {{0x28000000, xy(0, -1), xy(8, -1), xy(0, 7), xy(8, 511)}, PT_POLY_FLAT, 32, 0, 0},
        {{0x28000000, xy(8, 511), xy(0, 7), xy(8, -1), xy(0, -1)}, PT_POLY_FLAT, 32, 0, 0},
        /* Both fit at a height of 511. A shared edge of 512 rejects both. */
        {{0x28000000, xy(0, -1), xy(8, -1), xy(0, 7), xy(8, 510)}, PT_POLY_FLAT, 2076, 0, 0},
        {{0x28000000, xy(0, -1), xy(8, -1), xy(0, 511), xy(8, 511)}, PT_POLY_FLAT, 0, 0, 0},
        {{0x2e000000, xy(0, -1), 0, xy(8, -1), 0, xy(0, 7), 0, xy(8, 511), 0}, PT_POLY_TEX4, 32, 32, 32},
        /* The triangle spans 1024 pixels before clipping. */
        {{0x20000000, xy(-512, -1), xy(512, -1), xy(0, 7)}, PT_POLY_FLAT, 0, 0, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        memset(&gp, 0, sizeof(gp));
        ps1timeGpu = (Ps1timeGpu){0};
        gp.clipX1 = VRAM_W - 1;
        gp.clipY1 = VRAM_H - 1;
        gp.offY = 1;
        memcpy(gp.cmd, cases[i].words, sizeof(cases[i].words));
        ps1timeCommand(gp.cmd[0] >> 24);

        for (int k = 0; k < PT_KINDS; ++k) {
            int pixels = k == cases[i].kind ? cases[i].pixels : 0;
            EXPECT(ps1timeGpu.count[k] == (k == cases[i].kind));
            EXPECTF(ps1timeGpu.pixels[k] == pixels, "case %zu kind %d got %g, expected %d",
                    i, k, ps1timeGpu.pixels[k], pixels);
        }
        EXPECTF(ps1timeGpu.semiPixels == cases[i].semi, "case %zu got %g, expected %d",
                i, ps1timeGpu.semiPixels, cases[i].semi);
        EXPECTF(ps1timeGpu.shadedTexPixels == cases[i].shaded, "case %zu got %g, expected %d",
                i, ps1timeGpu.shadedTexPixels, cases[i].shaded);
    }

    memcpy(&gp, savedGp, sizeof(gp));
    ps1timeGpu = savedGpu;
    ps1timeGpuOn = savedOn;
    return failures != 0;
}

static int batchRegions(void) {
    exactOn = 1;
    VRect left = wideTiles((VRect){0, 0, 15, 15});
    VRect right = wideTiles((VRect){16, 0, 31, 15});
    VRect shared = wideTiles((VRect){15, 0, 16, 15});
    gp.wide = 1;
    batchClear(0);
    batchTrack(&gp.wideBatch, left, NULL, NULL);
    CHECK(tilesHit(&gp.wideBatch.written.tiles, right));
    CHECK(!regionHit(&gp.wideBatch.written, right));
    CHECK(regionHit(&gp.wideBatch.written, shared));
    batchTrack(&gp.wideBatch, right, NULL, NULL);
    CHECK(barriers == 0);
    batchTrack(&gp.wideBatch, shared, NULL, NULL);
    CHECK(barriers == 1);
    ordered = 1;
    batchTrack(&gp.wideBatch, shared, NULL, NULL);
    CHECK(barriers == 1);
    batchTrack(&gp.wideBatch, left, NULL, &right);
    CHECK(barriers == 2);
    batchTrack(&gp.wideBatch, right, NULL, NULL);
    CHECK(barriers == 3);
    gp.wide = 0;
    batchTrack(&gp.nativeBatch, left, NULL, NULL);
    batchBreak();
    CHECK(!regionHit(&gp.nativeBatch.written, left));
    CHECK(regionHit(&gp.wideBatch.written, right));
    batchClear(0);
    CHECK(!regionHit(&gp.wideBatch.written, right));
    for (int index = 0; index < EXACT_RECTS; index++) regionAdd(&gp.wideBatch.read, left);
    CHECK(!regionHit(&gp.wideBatch.read, right));
    regionAdd(&gp.wideBatch.read, left);
    CHECK(regionHit(&gp.wideBatch.read, right));
    CHECK(!regionHit(&gp.wideBatch.read, (VRect){0, 16, 7, 31}));
    batchClear(0);
    CHECK(!gp.wideBatch.read.overflow && !gp.wideBatch.read.count);
    gp.wide = 1;
    gp.clipX1 = WIDE_FRAME_W - 1;
    gp.clipY1 = VRAM_H - 1;
    gp.wideTex = 40u | (10u << 16);
    ReadSet reads = {.r = {{20, 30, 22, 32}}, .n = 1};
    batchRetrack((VRect){112, 40, 127, 55}, &reads);
    CHECK(regionHit(&gp.wideBatch.read, wideTiles((VRect){60, 40, 60, 40})));
    CHECK(regionHit(&gp.wideBatch.written, wideTiles((VRect){106, 34, 106, 34})));
    CHECK(!regionHit(&gp.wideBatch.written, wideTiles((VRect){104, 34, 104, 34})));
    CHECK(regionHit(&gp.nativeBatch.read, reads.r[0]));

    /* The right edge of a mapped page can wrap back to native VRAM. */
    gp.e1 = 0x10f;
    gp.wideTex = 40u;
    ReadSet wrapped = {0};
    textureReads(&wrapped, gp.e1, 0, 48, 79, 0, 15);
    CHECK(wrapped.n == 2 && wideReadsNative(&wrapped));
    CHECK(wrapped.r[1].x0 == 0 && wrapped.r[1].x1 == 15);
    VRect translated;
    CHECK(wideReadRect(&wrapped, &translated));
    CHECK(translated.x0 == 524 && translated.x1 == 531);
    batchClear(0);
    regionAdd(&gp.nativeBatch.written, left);
    int before = barriers;
    batchTrack(&gp.wideBatch, right, &wrapped, &translated);
    CHECK(barriers == before + 1 && !regionHit(&gp.nativeBatch.written, left));
    CHECK(regionHit(&gp.nativeBatch.read, left));
    CHECK(regionHit(&gp.wideBatch.read, translated));
    exactOn = 0;
    CHECK(regionHit(&gp.wideBatch.written, left));
    return 0;
}

static int neutralRows(void) {
    PVertex color = {.r = 128, .g = 128, .b = 128};
    SelfDraw draw = {.mode = DRAW_TEXTURED, .color = &color};
    CHECK(cacheNeutral(&draw));
    color.r = 127;
    CHECK(!cacheNeutral(&draw));
    color.r = 128;
    const unsigned excluded[] = {0, DRAW_RAW, DRAW_TEXTURED | DRAW_SEMI, DRAW_TEXTURED | DRAW_GOURAUD};
    for (size_t index = 0; index < sizeof(excluded) / sizeof(*excluded); ++index) {
        draw.mode = excluded[index];
        CHECK(!cacheNeutral(&draw));
    }
    for (int flags = 0; flags < 16; flags++) {
        color.r = flags & 8 ? 1 : 128;
        draw.mode = DRAW_TEXTURED | (flags & 8 ? DRAW_RAW : 0) | (flags & 1 ? DRAW_DITHER : 0) | (flags & 2 ? DRAW_CHECK_MASK : 0) |
                    (flags & 4 ? DRAW_SET_MASK : 0);
        CHECK(cacheNeutral(&draw));
        for (int line = 0; line < 4; line++) {
            for (int mask = 0; mask < 2; mask++) {
                uint16_t original = 0x5465 | (mask << 15);
                for (int32_t texel = 0; texel < 65536; texel++) {
                    int32_t row[4] = {texel, texel, texel, texel};
                    for (int column = 1; column <= 4; column++) {
                        vramShadow[line][column] = vramShadow[line][column + 4] = original;
                        cacheShade(&draw, NULL, column + 4, line, texel);
                    }
                    cacheNeutralRow(draw.mode, line, 1, 4, row);
                    for (int column = 1; column <= 4; column++)
                        CHECK(vramShadow[line][column] == vramShadow[line][column + 4]);
                }
            }
        }
    }
    return 0;
}

/* Check a horizontal span against single-pixel fetches. A resident stale
 * line must survive hits, then be replaced on a conflicting access. */
static int horizontalRows(void) {
    SelfDraw draw = {.spans = spanBuf, .mode = DRAW_TEXTURED};
    int32_t* row = spanBuf + SPAN_HEADER;
    int32_t words[320];
    const int steps[] = {0, 37104, 65536, -65536, 5 * 65536};
    gp.wide = 0;
    spanBuf[0] = 0; spanBuf[3] = 0;
    row[0] = 3; row[1] = 322; row[2] = 253 * 65536 + 123; row[3] = -65536;
    for (int depth = 2; depth <= 3; ++depth) {
        draw.tpage = 31 | (unsigned)depth << 7;
        for (int window = 0; window < 2; ++window) {
            gp.texWindow = window ? 0x6abe5 : 0;
            int ax, ay;
            CHECK(selfTexel(&draw, 3, 0, &ax, &ay));
            for (int x = 0; x < VRAM_W; ++x) vramShadow[ay][x] = (uint16_t)(x * 37);
            for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); ++i) {
                spanBuf[2] = steps[i];
                for (int dirty = 0; dirty < 2; ++dirty) {
                    int found = 0;
                    for (int reference = 0; reference <= 1; ++reference) {
                        for (int k = 0; k < 256; ++k) gp.tex[k].tag = -1;
                        memset(cacheMaybeStale, 0, sizeof(cacheMaybeStale));
                        cacheMaybeStaleCount = 0;
                        if (dirty) {
                            vramShadow[ay][ax] ^= 1;
                            cacheWord(depth, ax, ay);
                            vramShadow[ay][ax] ^= 1;
                            cacheMarkStale((VRect){ax, ay, ax, ay});
                        }
                        if (!reference) {
                            CHECK(cacheRow(&draw, row, 1, words) == dirty);
                        } else {
                            for (int x = row[0]; x <= row[1]; ++x)
                                CHECK(words[x - row[0]] == cacheTexel(&draw, x, 0, &found));
                            CHECK(found == dirty);
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static int tintedRows(void) {
    PVertex color = {0};
    SelfDraw draw = {.color = &color};
    int32_t texels[256];
    /* A complete rotation through source words, with and without STP.
     * Both halves of the reference row have the same dither phase. */
    for (int flags = 0; flags < 16; ++flags) {
        draw.mode = DRAW_TEXTURED | (flags & 8 ? DRAW_RAW : 0) | (flags & 1 ? DRAW_DITHER : 0) | (flags & 2 ? DRAW_SET_MASK : 0) |
                    (flags & 4 ? DRAW_SEMI | (1u << DRAW_SEMI_SHIFT) : 0);
        CHECK(cacheTint(&draw));
        for (int i = 0; i < 256; ++i) {
            color.r = i; color.g = 255 - i; color.b = (i * 83) & 255;
            int y = i & 3;
            for (int x = 0; x < 256; ++x) {
                texels[x] = (uint16_t)((i * 256 + x) * 137);
                vramShadow[y][x] = vramShadow[y][256 + x] = (uint16_t)(x * 317 + i);
                cacheShade(&draw, NULL, 256 + x, y, texels[x]);
            }
            cacheTintRow(&draw, y, 0, 255, texels);
            CHECK(!memcmp(vramShadow[y], vramShadow[y] + 256, 256 * sizeof(uint16_t)));
        }
    }
    const unsigned excluded[] = {DRAW_CHECK_MASK, DRAW_GOURAUD, DRAW_SEMI,
                                 DRAW_SEMI | (2u << DRAW_SEMI_SHIFT), DRAW_SEMI | (3u << DRAW_SEMI_SHIFT)};
    for (size_t i = 0; i < sizeof(excluded) / sizeof(*excluded); ++i) {
        draw.mode = DRAW_TEXTURED | excluded[i];
        CHECK(!cacheTint(&draw));
    }
    return 0;
}

static int solidRects(void) {
    PVertex color = {0};
    SelfDraw draw = {.color = &color, .box = {3, 1, 258, 4}};
    for (int flags = 0; flags < 8; ++flags) {
        draw.mode = DRAW_SEMI | (2u << DRAW_SEMI_SHIFT) | (flags & 1 ? DRAW_SET_MASK : 0) |
                    (flags & 2 ? DRAW_CHECK_MASK : 0) | (flags & 4 ? DRAW_DITHER : 0);
        for (int i = 0; i < 256; ++i) {
            color.r = i; color.g = 255 - i; color.b = (i * 83) & 255;
            for (int y = 1; y <= 4; ++y) {
                for (int x = 2; x <= 259; ++x) {
                    vramShadow[y][x] = vramShadow[y][512 + x] = (uint16_t)(i * 256 + x - 3 + y * 41);
                    if (x >= 3 && x <= 258) cacheShade(&draw, NULL, 512 + x, y, 0);
                }
            }
            cacheSolidRect(&draw);
            for (int y = 1; y <= 4; ++y)
                CHECK(!memcmp(vramShadow[y] + 2, vramShadow[y] + 514, 258 * sizeof(uint16_t)));
        }
    }
    return 0;
}

int main(void) {
    if (batchRegions() || horizontalRows() || neutralRows() || tintedRows() || solidRects() || lineTiming() ||
        polygonTiming()) return 1;
    printf("Batch bounds and CPU shading: %d checks passed\n", checks);
    return 0;
}
