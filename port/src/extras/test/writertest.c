/*
 * The extras' writers (writers.h) on known data, for checking the files with
 * outside tools (an image viewer, a WAV reader, Khronos glTF-Validator or
 * Blender):
 *
 *   cmake --build <build> --target extras_writertest
 *   <build>/extras_writertest <dir>
 *
 * writes <dir>/test.png (a 64 x 48 gradient with a clear corner),
 * <dir>/test.wav (a second of a 440 Hz tone, stereo, 44.1 kHz),
 * <dir>/test.glb (a textured quad and a coloured triangle under a parent node,
 * with a two-second animation of each kind: translation, rotation, scale,
 * plus a STEP scale channel, two morph targets on the triangle and a STEP
 * weights channel; a third child node has a name that needs JSON escapes) and
 * <dir>/test_align.glb (a triangle whose texture is 5 bytes that are no PNG:
 * for this test only, not for a viewer).
 *
 * It reads both GLB files back, in 14 checks: test.glb's header and chunk
 * lengths, and in its JSON the buffer's length, the escaped name, the node
 * hierarchy, the interpolations, the animation times' ranges and the morph
 * targets, weights and channel; test_align.glb's buffer view offsets, padding
 * and positions, and that a morph target without weights is not written.
 * On POSIX a file size limit tests failed PNG, WAV and GLB exports with
 * and without a previous file. We compare the bytes before and after a
 * successful retry. Temporary GIFs are decoded here and removed after the
 * comparison.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#endif

#include "../writers.h"

static int checks, failures;
#include "test/check.h"

/* A GLB file read back. json and bin are its chunks' data, inside `data`: NULL
 * and of size 0 unless the chunk has its type and lies within the file. */
typedef struct {
    uint8_t* data;
    size_t size;
    const uint8_t* json;
    size_t jsonSize;
    const uint8_t* bin;
    size_t binSize;
} Glb;

/* The little-endian u32 at an offset; past the file's end ~0, which no check
 * accepts. */
static uint32_t u32At(const Glb* f, size_t at) {
    if (at > f->size || f->size - at < 4) {
        return 0xFFFFFFFFu;
    }
    const uint8_t* p = f->data + at;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Reads a file whole into a zeroed Glb; what is missing or damaged stays zero. */
static void readGlb(Glb* f, const char* path) {
    FILE* in = fopen(path, "rb");
    long size = 0;
    if (in != NULL && fseek(in, 0, SEEK_END) == 0 && (size = ftell(in)) > 0 && fseek(in, 0, SEEK_SET) == 0) {
        f->data = malloc((size_t)size);
        if (f->data != NULL && fread(f->data, 1, (size_t)size, in) == (size_t)size) {
            f->size = (size_t)size;
        }
    }
    if (in != NULL) {
        fclose(in);
    }
    if (f->size == 0) {
        fprintf(stderr, "glb: cannot read %s back\n", path);
        return;
    }
    uint32_t length = u32At(f, 12);
    if (u32At(f, 16) != 0x4E4F534Au || length > f->size - 20) {
        return;
    }
    f->json = f->data + 20;
    f->jsonSize = length;
    size_t at = 20 + f->jsonSize;
    length = u32At(f, at);
    if (u32At(f, at + 4) != 0x004E4942u || length > f->size - at - 8) {
        return;
    }
    f->bin = f->data + at + 8;
    f->binSize = length;
}

/* How often a text occurs in the JSON chunk, which no NUL ends. */
static int occurrences(const Glb* f, const char* text) {
    size_t length = strlen(text);
    int n = 0;
    for (size_t i = 0; i + length <= f->jsonSize; i++) {
        n += memcmp(f->json + i, text, length) == 0;
    }
    return n;
}

/* One of the read-back checks: 1, with its message, if it failed. */
static int check(int number, int ok, const char* message) {
    checks++;
    if (!ok) {
        fprintf(stderr, "glb: check %d: %s\n", number, message);
    }
    return !ok;
}

/* A GIF reader just for these tests. Read codes across data sub-blocks
 * and expand strings backwards, following the decoder's prefix links. */
enum { Width = 320, Height = 224, Pixels = Width * Height };
typedef struct {
    FILE* file;
    int x, y, w, h, delay, kept, clears;
    uint32_t canvas[Pixels];
} GifReader;

static int decodeIndices(GifReader* r, uint8_t* out) {
    FILE* f = r->file;
    int minimum = fgetc(f);
    if (minimum < 2 || minimum > 8) return 0;
    int clear = 1 << minimum, width = minimum + 1, next = clear + 2;
    uint16_t prefix[4096];
    uint8_t suffix[4096], stack[4096];
    int left = 0, bits = 0, available = 0, previous = -1, first = 0, written = 0;
    r->clears = 0;
    for (;;) {
        while (available < width) {
            if (!left && (left = fgetc(f)) <= 0) return 0;
            int byte = fgetc(f);
            if (byte == EOF) return 0;
            bits |= byte << available;
            available += 8;
            left--;
        }
        int code = bits & ((1 << width) - 1);
        bits >>= width;
        available -= width;
        if (code == clear) {
            if (r->clears && next != 4096) return 0;
            r->clears++;
            previous = -1;
            width = minimum + 1;
            next = clear + 2;
            continue;
        }
        if (code == clear + 1) return written == r->w * r->h && !left && fgetc(f) == 0;
        if (!r->clears || code > next || next == 4096) return 0;
        int entry = code, n = 0;
        if (entry == next) { /* previous string followed by its own first byte */
            if (previous < 0) return 0;
            stack[n++] = (uint8_t)first;
            entry = previous;
        }
        while (entry >= clear) {
            if (entry < clear + 2 || entry >= next || n >= 4095) return 0;
            stack[n++] = suffix[entry];
            entry = prefix[entry];
        }
        first = entry;
        stack[n++] = (uint8_t)first;
        if (written + n > r->w * r->h) return 0;
        while (n) out[written++] = stack[--n];
        if (previous >= 0) {
            prefix[next] = (uint16_t)previous;
            suffix[next++] = (uint8_t)first;
            if (next == (1 << width) && width < 12) width++;
        }
        previous = code;
    }
}

static int little16(const uint8_t* p) {
    return p[0] + 256 * p[1];
}

static int gifHeader(GifReader* r) {
    uint8_t h[13], app[19];
    return r->file && fread(h, 1, sizeof(h), r->file) == sizeof(h) && !memcmp(h, "GIF89a", 6) &&
           little16(h + 6) == Width && little16(h + 8) == Height && !(h[10] & 128) &&
           fread(app, 1, sizeof(app), r->file) == sizeof(app) && app[0] == 0x21 && app[1] == 255 &&
           app[2] == 11 && !memcmp(app + 3, "NETSCAPE2.0", 11) && app[14] == 3 && app[15] == 1 &&
           little16(app + 16) == 0 && !app[18];
}

static int nextPicture(GifReader* r) {
    uint8_t h[18], table[256][3], indices[Pixels];
    if (!r->file || fread(h, 1, sizeof(h), r->file) != sizeof(h) || h[0] != 0x21 || h[1] != 0xf9 ||
        h[2] != 4 || h[3] != 5 || h[7] || h[8] != 0x2c || (h[17] & 0xc0) != 0x80) return 0;
    r->delay = little16(h + 4);
    r->x = little16(h + 9);
    r->y = little16(h + 11);
    r->w = little16(h + 13);
    r->h = little16(h + 15);
    size_t entries = 2u << (h[17] & 7);
    if (!r->w || !r->h || r->x + r->w > Width || r->y + r->h > Height || h[6] >= entries ||
        fread(table, 3, entries, r->file) != entries || !decodeIndices(r, indices)) return 0;
    r->kept = 0;
    for (int i = 0; i < r->w * r->h; i++) {
        int pos = (r->y + i / r->w) * Width + r->x + i % r->w;
        if (indices[i] >= entries) return 0;
        if (indices[i] == h[6]) {
            r->kept++;
        } else {
            const uint8_t* rgb = table[indices[i]];
            r->canvas[pos] = 0xff000000u | rgb[0] | rgb[1] << 8 | rgb[2] << 16;
        }
    }
    return 1;
}

static int gifTrailer(GifReader* r) {
    return r->file && fgetc(r->file) == 0x3b && fgetc(r->file) == EOF && feof(r->file);
}

/* In order, starting from scratch at 0. The two sparse edits also test
 * compositing: untouched pixels within the rectangle must stay untouched. */
static void pattern(uint32_t* pixels, int picture) {
    uint32_t random = 37;
    if (picture == 1) {
        pixels[45 * Width + 73] = 0xff123456;
        return;
    }
    if (picture == 2) {
        pixels[45 * Width + 72] = 0xff003f40;
        pixels[49 * Width + 75] = 0xfffeac31;
        return;
    }
    for (int i = 0; i < Pixels; i++) {
        if (picture == 0) {
            pixels[i] = (i + i / Width) % 2 ? 0xff337fd1 : 0xff796400;
        } else if (picture == 3) { /* all 255 greys in noisy order */
            random = random * 1664525u + 1013904223u;
            pixels[i] = 0xff000000u | 0x010101u * (i < 255 ? (unsigned)i : (random >> 8) % 255);
        } else if (picture == 4) { /* 256 colours */
            pixels[i] = 0xff0000ffu | (uint32_t)(i % 256) << 8;
        } else { /* 16 x 16 x 16 RGB cube */
            pixels[i] = 0xff000000u | 17u * (i % 16) | 17u * (i / 16 % 16) << 8 | 17u * (i / 256 % 16) << 16;
        }
    }
}

static int writeAnimation(const char* path, uint32_t* pixels) {
    XgGif* g = xgGifCreate(path, Width, Height);
    if (!g) return 0;
    for (int i = 0; i < 6; i++) {
        pattern(pixels, i);
        if (!xgGifAdd(g, pixels, i + 3) || (i == 0 && !xgGifAdd(g, pixels, 300))) {
            xgGifCancel(g);
            return 0;
        }
    }
    return xgGifClose(g);
}

static int sameFiles(const char* a, const char* b) {
    FILE* f = fopen(a, "rb");
    FILE* g = fopen(b, "rb");
    int equal = f && g;
    while (equal) {
        int byte = fgetc(f);
        equal = byte == fgetc(g);
        if (byte == EOF) {
            equal = equal && feof(f) && feof(g);
            break;
        }
    }
    if (f) fclose(f);
    if (g) fclose(g);
    return equal;
}

static int exists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

#ifndef _WIN32
typedef struct {
    struct rlimit saved;
    void (*previous)(int);
} FileLimit;

static int limitFileSize(FileLimit* l) {
    if (getrlimit(RLIMIT_FSIZE, &l->saved) != 0) return 0;
    struct rlimit limit = l->saved;
    limit.rlim_cur = 32;
    l->previous = signal(SIGXFSZ, SIG_IGN);
    if (l->previous == SIG_ERR) return 0;
    if (setrlimit(RLIMIT_FSIZE, &limit) == 0) return 1;
    signal(SIGXFSZ, l->previous);
    return 0;
}

static int restoreFileSize(const FileLimit* l) {
    int restored = setrlimit(RLIMIT_FSIZE, &l->saved) == 0;
    return signal(SIGXFSZ, l->previous) != SIG_ERR && restored;
}

/* Leave room for just the header. On buffered streams even a successful
 * trailer write now has to report failure when close flushes the file. */
static int closeWithoutRoom(XgGif* g) {
    FileLimit limit;
    if (!limitFileSize(&limit)) {
        xgGifCancel(g);
        return 0;
    }
    int failed = !xgGifClose(g) && *xgWriterError();
    return restoreFileSize(&limit) && failed;
}

typedef int (*WriteSample)(const char* path, int replacement);

static int writePng(const char* path, int replacement) {
    uint32_t pixel = replacement ? 0xff112233 : 0xff445566;
    return xgPngWrite(path, &pixel, 1, 1);
}

static int writeWav(const char* path, int replacement) {
    /* Enough samples to fill the stream buffer before close. */
    static const int16_t pcm[8192] = {1, -1};
    return xgWavWrite(path, pcm, 8192, 1, replacement ? 44100 : 22050);
}

static int writeGlb(const char* path, int replacement) {
    XgGltf* g = xgGltfCreate();
    int ok = g && xgGltfAddNode(g, replacement ? "new" : "old", -1, -1, NULL, NULL, NULL) >= 0 &&
             xgGltfWriteGlb(g, path);
    xgGltfDestroy(g);
    return ok;
}

static int writeWithoutRoom(const char* path, WriteSample write) {
    FileLimit limit;
    if (!limitFileSize(&limit)) return 0;
    int failed = !write(path, 1) && *xgWriterError();
    return restoreFileSize(&limit) && failed;
}

static void testReplacement(const char* dir, const char* ext, WriteSample write) {
    char path[1024], other[1024], part[1030];
    snprintf(path, sizeof(path), "%s/replace.%s", dir, ext);
    snprintf(other, sizeof(other), "%s/reference.%s", dir, ext);
    snprintf(part, sizeof(part), "%s.part", path);

    remove(path);
    EXPECTF(!exists(path), "%s", path);
    EXPECTF(writeWithoutRoom(path, write), "%s", path);
    EXPECTF(!exists(path), "%s", path);
    EXPECTF(!exists(part), "%s", part);

    EXPECTF(write(path, 0) && write(other, 0) && sameFiles(path, other), "%s", path);
    EXPECTF(writeWithoutRoom(path, write), "%s", path);
    EXPECTF(sameFiles(path, other), "%s", path);
    EXPECTF(!exists(part), "%s", part);

    EXPECTF(write(path, 1) && exists(path) && !sameFiles(path, other), "%s", path);
    EXPECTF(write(other, 1) && sameFiles(path, other), "%s", path);
    EXPECTF(!exists(part), "%s", part);
    remove(other);
    remove(path);
}
#endif

static void testGif(const char* dir) {
    char path[1024], other[1024], part[1030];
    snprintf(path, sizeof(path), "%s/test.gif", dir);
    snprintf(other, sizeof(other), "%s/test-repeat.gif", dir);
    snprintf(part, sizeof(part), "%s.part", path);
    static uint32_t pixels[Pixels];
    GifReader r = {0};
    EXPECTF(writeAnimation(path, pixels), "%s", xgWriterError());
    EXPECT(!exists(part));
    EXPECTF(writeAnimation(other, pixels), "%s", xgWriterError());
    EXPECT(sameFiles(path, other));
#ifndef _WIN32
    XgGif* shortFile = xgGifCreate(path, 1, 1);
    EXPECT(shortFile && xgGifAdd(shortFile, pixels, 3));
    EXPECT(closeWithoutRoom(shortFile));
    EXPECT(!exists(part) && sameFiles(path, other));
#endif
    r.file = fopen(path, "rb");
    EXPECT(gifHeader(&r));
    for (int frame = 0; frame < 6; frame++) {
        pattern(pixels, frame);
        EXPECTF(nextPicture(&r), "could not decode GIF picture %d", frame);
        EXPECT(r.delay == (frame ? frame + 3 : 303));
        if (!frame) EXPECT(!r.kept && r.w == Width && r.h == Height);
        if (frame == 1) EXPECT(r.x == 73 && r.y == 45 && r.w == 1 && r.h == 1);
        if (frame == 2) EXPECT(r.x == 72 && r.y == 45 && r.w == 4 && r.h == 5 && r.kept == 18);
        if (frame == 3) EXPECT(r.clears >= 3); /* initial clear and at least two full dictionaries */
        int maximum = 0;
        for (int i = 0; i < Pixels; i++) {
            for (int shift = 0; shift <= 16; shift += 8) {
                int delta = abs((int)((pixels[i] >> shift) & 255) - (int)((r.canvas[i] >> shift) & 255));
                if (delta > maximum) maximum = delta;
            }
        }
        int allowed = frame < 4 ? 0 : frame == 4 ? 1 : 34;
        EXPECTF(maximum <= allowed, "picture %d: maximum channel error %d (limit %d)", frame, maximum, allowed);
    }
    EXPECT(gifTrailer(&r));
    if (r.file) fclose(r.file);

    /* Replace the animation with a single unchanging picture. */
    pattern(pixels, 0);
    XgGif* g = xgGifCreate(path, Width, Height);
    EXPECT(g && xgGifAdd(g, pixels, 3) && xgGifAdd(g, pixels, 50));
    EXPECT(xgGifClose(g) && !exists(part));
    r.file = fopen(path, "rb");
    EXPECT(gifHeader(&r) && nextPicture(&r) && r.delay == 53 && !memcmp(pixels, r.canvas, sizeof(pixels)));
    EXPECT(gifTrailer(&r));
    if (r.file) fclose(r.file);
    g = xgGifCreate(path, Width, Height);
    EXPECT(g && !xgGifAdd(g, NULL, 3) && *xgWriterError());
    EXPECT(!exists(part) && exists(path));
    xgGifCancel(g);
    g = xgGifCreate(path, Width, Height);
    EXPECT(g && !xgGifClose(g) && *xgWriterError());
    EXPECT(!exists(part) && exists(path));
    remove(other);
    remove(path);
    g = xgGifCreate(path, Width, Height);
    EXPECT(g && xgGifAdd(g, pixels, 10) && exists(part));
    xgGifCancel(g);
    EXPECT(!exists(path) && !exists(part));
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    char path[1024];
    int failed = 0;

    static uint32_t rgba[48][64];
    for (int y = 0; y < 48; y++) {
        for (int x = 0; x < 64; x++) {
            rgba[y][x] = x < 8 && y < 8 ? 0 : (uint32_t)(x * 4) | (uint32_t)(y * 5) << 8 | 0x80u << 16 | 0xFFu << 24;
        }
    }
    snprintf(path, sizeof(path), "%s/test.png", dir);
    if (!xgPngWrite(path, &rgba[0][0], 64, 48)) {
        fprintf(stderr, "png: %s\n", xgWriterError());
        failed++;
    }

    static int16_t pcm[44100 * 2];
    for (int i = 0; i < 44100; i++) {
        pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)(sin(i * 2 * M_PI * 440 / 44100) * 12000);
    }
    snprintf(path, sizeof(path), "%s/test.wav", dir);
    if (!xgWavWrite(path, pcm, 44100, 2, 44100)) {
        fprintf(stderr, "wav: %s\n", xgWriterError());
        failed++;
    }

    XgGltf* g = xgGltfCreate();
    size_t pngSize;
    uint8_t* png = xgPngEncode(&rgba[0][0], 64, 48, &pngSize);
    int textured = png != NULL ? xgGltfAddTexturedMaterial(g, "picture", png, pngSize, 0) : -1;
    int coloured = xgGltfAddColourMaterial(g, "colours");
    free(png);
    const float quad[] = {-1, -1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0};
    const float quadUv[] = {0, 1, 1, 1, 0, 0, 1, 0};
    const uint32_t quadIdx[] = {0, 1, 2, 1, 3, 2};
    const float tri[] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float triCol[] = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1};
    const uint32_t triIdx[] = {0, 1, 2};
    int m0 = xgGltfAddMesh(g, "quad", textured, quad, quadUv, NULL, 4, quadIdx, 6);
    int m1 = xgGltfAddMesh(g, "triangle", coloured, tri, NULL, triCol, 3, triIdx, 3);
    const float up[3] = {0, 1.5f, 0};
    int root = xgGltfAddNode(g, "root", -1, -1, NULL, NULL, NULL);
    int n0 = xgGltfAddNode(g, "quad", m0, root, NULL, NULL, NULL);
    int n1 = xgGltfAddNode(g, "triangle", m1, root, up, NULL, NULL);
    if (xgGltfAddNode(g, "a\"b\\c\x01", -1, root, NULL, NULL, NULL) < 0) {
        fprintf(stderr, "gltf: could not add the node with a name to escape\n");
        failed++;
    }
    const float delta0[9] = {0, 0, 0, 1, 0, 0, 0, 0, 0};
    const float delta1[9] = {0, 0, 0, 0, 0, 0, 0, 1, 0};
    const float initial[2] = {0.25f, 0.5f};
    if (xgGltfAddMorphTarget(g, m1, 0, delta0, 3) < 0 ||
        xgGltfAddMorphTarget(g, m1, 0, delta1, 3) < 0 ||
        !xgGltfSetMorphWeights(g, m1, initial, 2)) failed++;
    int a = xgGltfAddAnimation(g, "test");
    const float times[3] = {0, 1, 2};
    const float moves[9] = {0, 0, 0, 0, 1, 0, 0, 0, 0};
    const float turns[12] = {0, 0, 0, 1, 0, 0.7071068f, 0, 0.7071068f, 0, 1, 0, 0};
    const float sizes[9] = {1, 1, 1, 2, 2, 2, 1, 1, 1};
    const float weights[6] = {0, 0, 1, 0, 0, 1};
    if (m0 < 0 || m1 < 0 || n0 < 0 || n1 < 0 || a < 0 || xgGltfAddChannel(g, a, root, 't', times, moves, 3) < 0 ||
        xgGltfAddChannel(g, a, n0, 'r', times, turns, 3) < 0 || xgGltfAddChannel(g, a, n1, 's', times, sizes, 3) < 0 ||
        xgGltfAddWeightsChannel(g, a, n1, times, weights, 3, 2) < 0 ||
        xgGltfAddStepChannel(g, a, n0, 's', times, sizes, 3) < 0) {
        fprintf(stderr, "gltf: could not build the scene\n");
        failed++;
    }
    const float badTimes[3] = {0, 0, 2};
    const float badWeights[6] = {0, 0, NAN, 0, 0, 1};
    if (xgGltfAddMorphTarget(g, m1, 0, delta0, 2) >= 0 ||
        xgGltfSetMorphWeights(g, m1, initial, 1) ||
        xgGltfAddWeightsChannel(g, a, n0, times, weights, 3, 2) >= 0 ||
        xgGltfAddWeightsChannel(g, a, n1, badTimes, weights, 3, 2) >= 0 ||
        xgGltfAddWeightsChannel(g, a, n1, times, badWeights, 3, 2) >= 0) {
        fprintf(stderr, "gltf: invalid morph data accepted\n");
        failed++;
    }
    snprintf(path, sizeof(path), "%s/test.glb", dir);
    Glb glb = {0};
    if (!xgGltfWriteGlb(g, path)) {
        fprintf(stderr, "glb: %s\n", xgWriterError());
        failed++;
    } else {
        readGlb(&glb, path);
    }
    xgGltfDestroy(g);

    failed += check(1, u32At(&glb, 0) == 0x46546C67u && u32At(&glb, 4) == 2 && u32At(&glb, 8) == glb.size,
                    "the header's magic, version or file size is wrong");
    failed += check(2, u32At(&glb, 12) % 4 == 0 && u32At(&glb, 16) == 0x4E4F534Au,
                    "the JSON chunk's length or type is wrong");
    failed += check(3, glb.bin != NULL && glb.binSize % 4 == 0 && 28 + glb.jsonSize + glb.binSize == glb.size,
                    "the BIN chunk's place, length or type is wrong");
    char buffers[64];
    snprintf(buffers, sizeof(buffers), "\"buffers\":[{\"byteLength\":%zu}]", glb.binSize);
    failed += check(4, glb.bin != NULL && occurrences(&glb, buffers) == 1,
                    "the JSON's buffer is not one of the BIN chunk's length");
    failed += check(5, occurrences(&glb, "a\\\"b\\\\c\\u0001") == 1, "the escaped node name is not there once");
    failed += check(6, occurrences(&glb, "\"nodes\":[0]") == 1 && occurrences(&glb, "\"children\":[1,2,3]") == 1,
                    "the scene's root or its children are wrong");
    failed += check(7, occurrences(&glb, "\"STEP\"") == 2 && occurrences(&glb, "\"LINEAR\"") == 3,
                    "the channels are not 2 STEP and 3 LINEAR");
    failed += check(8, occurrences(&glb, "\"type\":\"SCALAR\",\"min\":[0],\"max\":[2]") == 5,
                    "the 5 channels' times do not all range from 0 to 2");
    failed += check(9, occurrences(&glb, "\"weights\":[0.25,0.5]") == 1, "the mesh's morph weights are wrong");
    failed += check(10, occurrences(&glb, "\"targets\":[{\"POSITION\":6},{\"POSITION\":7}]") == 1,
                    "the morph targets are wrong");
    /* One: the refused calls above left no channel behind. */
    failed += check(11, occurrences(&glb, "\"path\":\"weights\"") == 1, "there is not one weights channel");
    free(glb.data);

    /* The alignment in the BIN chunk: the bytes 1 to 5 stand in for a picture
     * (no real PNG), so 3 bytes of padding come before the positions. */
    snprintf(path, sizeof(path), "%s/test_align.glb", dir);
    const uint8_t picture[5] = {1, 2, 3, 4, 5};
    XgGltf* g2 = xgGltfCreate();
    int material = g2 != NULL ? xgGltfAddTexturedMaterial(g2, "5 bytes", picture, sizeof(picture), 0) : -1;
    int mesh = material >= 0 ? xgGltfAddMesh(g2, "triangle", material, tri, NULL, NULL, 3, triIdx, 3) : -1;
    Glb align = {0};
    if (mesh < 0) {
        fprintf(stderr, "gltf: could not build the second scene\n");
        failed++;
    } else if (!xgGltfWriteGlb(g2, path)) {
        fprintf(stderr, "glb: %s\n", xgWriterError());
        failed++;
    } else {
        readGlb(&align, path);
    }
    failed += check(12, occurrences(&align, "\"byteOffset\":8,\"byteLength\":36") == 1 &&
                            occurrences(&align, "\"byteOffset\":44,\"byteLength\":12") == 1,
                    "the positions' or the indices' buffer view is wrong");
    failed += check(13, align.binSize >= 8 + sizeof(tri) && align.bin[5] == 0 && align.bin[6] == 0 &&
                            align.bin[7] == 0 && memcmp(align.bin + 8, tri, sizeof(tri)) == 0,
                    "the padding or the positions in the BIN chunk are wrong");
    /* The same scene was just written to this path, so a 0 is the refusal. */
    failed += check(14, align.size > 0 && xgGltfAddMorphTarget(g2, mesh, 0, delta0, 3) >= 0 &&
                            !xgGltfWriteGlb(g2, path),
                    "a morph target without weights was not refused");
    free(align.data);
    xgGltfDestroy(g2);

#ifndef _WIN32
    testReplacement(dir, "png", writePng);
    testReplacement(dir, "wav", writeWav);
    testReplacement(dir, "glb", writeGlb);
#endif
    testGif(dir);
    failed += failures;
    printf("writertest: %s (%s), %d checks\n", failed ? "FAILED" : "written", dir, checks);
    return failed;
}
