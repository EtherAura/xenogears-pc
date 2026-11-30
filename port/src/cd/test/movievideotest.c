/* The movies' video from another image (cd/movievideo.c, xg-ga3x.1), run
 * against the player's discs: movievideotest <running image> <source image>.
 *
 * Every movie of the running disc is streamed as the drive streams it: a
 * read run from a place (movieVideoSeek), each sector read from the running
 * image and handed to movieVideoSector. The sectors are put together into
 * frames as cd/stream.c does (a frame whole and in order, else dropped).
 *   - With the running image as its own source, every sector comes through
 *     unchanged.
 *   - A run from the movie's first sector gives the source's frames, then
 *     the running disc's after the source's last one.
 *   - A run from inside the movie (15 places) gives, as its first whole
 *     frame, the source's frame for the running disc's next frame start (or
 *     the one before it, whole within the lead), then the source's frames in
 *     their order.
 *   - A resume within the run (a pause, then ReadS) keeps its sectors.
 * Translation fixtures: the patched copies of xg-ga3x (SadNES cITy's video
 * patches, Romhack Hispano's "con videos", Helsionium's German). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd_internal.h"
#include "cd/movievideo.h"
#include "system/settings.h"
#include "test/env.h"

static CdDisc* running;
static const char* runningPath;
static int checks, failures;
#include "test/check.h"

/* What movievideo.c takes from the rest of the port. */
int cdDiscIsJapanese(void) { return discIsJapanese(running); }
int cdReadRawSector(int lba, uint8_t out[2352]) { return discRead(running, lba, out); }
const char* cdSwapPath(int which) { return which == 0 ? runningPath : NULL; }
int regionalSubtitlesEnabled(void) { return 0; }
void cdSwapBytes(void* a, void* b, size_t n) {
    uint8_t* x = a;
    uint8_t* y = b;
    while (n--) {
        uint8_t t = *x;
        *x++ = *y;
        *y++ = t;
    }
}

static uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* cd/stream.c's frame assembly: whole frames, in order. */
typedef struct {
    int frame, expect, frames[8192], count;
} Frames;
static void feed(Frames* f, const uint8_t* raw) {
    if (raw[15] != 2 || (raw[18] & 0x44) == 0x44) return;
    const uint8_t* h = raw + 24;
    if ((h[0] | h[1] << 8) != 0x0160) return;
    int sector = h[4] | h[5] << 8, sectors = h[6] | h[7] << 8, frame = (int)le32(h + 8);
    if (sector != f->expect || (f->frame && frame != f->frame)) { /* missed: the next frame */
        f->frame = 0;
        f->expect = 0;
        if (sector != 0) return;
    }
    if (sector == 0) f->frame = frame;
    f->expect++;
    if (sector == sectors - 1) {
        if (f->count < 8192) f->frames[f->count++] = f->frame;
        f->frame = 0;
        f->expect = 0;
    }
}
/* The frames while they rise (a lower one is the next file's). */
static int rising(const Frames* f) {
    int n = 0;
    while (n < f->count && (n == 0 || f->frames[n] > f->frames[n - 1])) n++;
    return n;
}

typedef struct {
    CdDisc* image;
    CdImageInfo info;
    int first, count;
    uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES];
} Movies;
static int movies(Movies* m) {
    char why[256];
    if (!cdReadImageIndex(m->image, 1, &m->info, m->table, m->dirs, why, sizeof(why))) return 0;
    m->first = (m->dirs[2 * 0x19] | m->dirs[2 * 0x19 + 1] << 8) - 1;
    m->count = -(int32_t)le32(m->table + 7 * m->first + 3);
    return m->count > 0 && m->count <= 32;
}
static void clip(const Movies* m, int c, int* lba, int* sectors) {
    const uint8_t* e = m->table + 7 * (m->first + 1 + c);
    *lba = e[0] | e[1] << 8 | e[2] << 16;
    *sectors = (int32_t)le32(e + 3) / 2336;
}

/* A read run from `from`, `n` sectors, through movievideo; the frames, and
 * (identity) whether every sector came through unchanged. */
static int stream(int from, int n, Frames* out, int* changed) {
    memset(out, 0, sizeof(*out));
    *changed = 0;
    movieVideoSeek(from);
    uint8_t raw[2352], orig[2352];
    for (int lba = from; lba < from + n; lba++) {
        if (!discRead(running, lba, raw)) return 0;
        memcpy(orig, raw, sizeof(raw));
        movieVideoSector(lba, raw);
        if (memcmp(raw, orig, sizeof(raw))) (*changed)++;
        feed(out, raw);
    }
    return 1;
}
static void direct(CdDisc* image, int lba, int n, Frames* out) {
    memset(out, 0, sizeof(*out));
    uint8_t raw[2352];
    for (int p = lba; p < lba + n; p++)
        if (discRead(image, p, raw)) feed(out, raw);
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: movievideotest <running image> <source image>\n");
        return 2;
    }
    testSetEnv("XG_SETTINGS", "none");
    runningPath = argv[1];
    running = discOpen(argv[1]);
    CdDisc* source = discOpen(argv[2]);
    CHECK(running && source);
    Movies a = {running}, b = {source};
    CHECK(movies(&a) && movies(&b));
    CHECK(a.info.disc == b.info.disc && !strcmp(a.info.region, b.info.region) && a.count == b.count);
    const int disc = a.info.disc, identity = !strcmp(argv[1], argv[2]);
    char key[32];
    snprintf(key, sizeof(key), "movie_image%d", disc);
    settingsSet("movie_video", "image");
    settingsSet(key, argv[2]);
    CHECK(movieVideoSource(disc) && !strcmp(movieVideoSource(disc), argv[2]));
    static Frames got, src, ret;
    for (int c = 0; c < a.count; c++) {
        int base, sectors, sbase, ssectors, changed;
        clip(&a, c, &base, &sectors);
        clip(&b, c, &sbase, &ssectors);
        direct(source, sbase, ssectors, &src);
        direct(running, base, sectors, &ret);
        int last = src.count ? src.frames[src.count - 1] : 0;
        /* From the movie's start: the source's frames, then the running
         * disc's after the source's last. */
        movieVideoBegin(disc, c, base, sectors, a.count);
        CHECK(stream(base, sectors + 64, &got, &changed));
        if (identity) EXPECTF(changed == 0, "clip %d: %d sectors changed", c, changed);
        int n = rising(&got), want = src.count;
        for (int i = 0; i < ret.count; i++) if (ret.frames[i] > last) want++;
        EXPECTF(n == want, "clip %d: %d frames, expected %d (source %d, last %d)", c, n, want, src.count, last);
        for (int i = 0; i < n && i < src.count; i++)
            if (got.frames[i] != src.frames[i]) {
                EXPECTF(0, "clip %d: frame %d is %d, the source's %d", c, i, got.frames[i], src.frames[i]);
                break;
            }
        /* From inside the movie. */
        int seeksOk = 0;
        for (int k = 1; k < 16; k++) {
            int from = base + (int)((long)sectors * k / 16);
            movieVideoBegin(disc, c, base, sectors, a.count);
            CHECK(stream(from, 240, &got, &changed));
            if (identity) EXPECTF(changed == 0, "clip %d from %d: %d sectors changed", c, from, changed);
            /* The running disc's next frame start from there. */
            int next = 0;
            uint8_t raw[2352];
            for (int p = from; p < from + 64 && !next; p++)
                if (discRead(running, p, raw) && raw[15] == 2 && (raw[18] & 0x44) != 0x44 &&
                    (raw[24] | raw[25] << 8) == 0x0160 && (raw[28] | raw[29] << 8) == 0)
                    next = (int)le32(raw + 32);
            if (!next || !got.count) continue; /* the movie's tail: nothing whole to show */
            int first = got.frames[0], ok = first == next || first == next - 1 || (first > next && first > last);
            /* A frame the source lacks: its next one. */
            if (!ok) {
                int i = 0;
                while (i < src.count && src.frames[i] < next) i++;
                ok = i < src.count && first == src.frames[i];
            }
            EXPECTF(ok, "clip %d from sector %d: first frame %d, the running disc's next %d", c, from - base, first, next);
            seeksOk += ok;
        }
        /* A resume within the run keeps its sectors. */
        if (sectors > 200) {
            uint8_t x[2352], y[2352];
            movieVideoBegin(disc, c, base, sectors, a.count);
            movieVideoSeek(base);
            for (int lba = base; lba < base + 100; lba++) {
                discRead(running, lba, x);
                movieVideoSector(lba, x);
            }
            discRead(running, base + 60, x);
            movieVideoSector(base + 60, x);
            movieVideoSeek(base + 60);
            discRead(running, base + 60, y);
            movieVideoSector(base + 60, y);
            EXPECTF(!memcmp(x, y, sizeof(x)), "clip %d: a resume changed its sector", c);
        }
        printf("clip %2d: %4d frames (source %4d, running %4d, last %4d), %d of 15 inner starts\n", c, n, src.count,
               ret.count, last, seeksOk);
        movieVideoEnd();
    }
    printf("movievideotest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
