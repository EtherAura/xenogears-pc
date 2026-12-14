#include "../gp0.c"

static int checks, ordered, barriers;
#include "test/check.h"

int gvkOrderedWrites(void) { return ordered; }
int gvkHiScale(void) { return 4; }
int hiresPrecision(void) { return 1; }
int gvkNativeBarrier(void) { ++barriers; return 1; }
void gvkBarrier(void) { ++barriers; }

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
    if (batchRegions() || horizontalRows() || neutralRows() || tintedRows() || solidRects()) return 1;
    printf("Batch bounds and CPU shading: %d checks passed\n", checks);
    return 0;
}
