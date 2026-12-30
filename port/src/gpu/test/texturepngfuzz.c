/*
 * texturepngfuzz: the texture pack's PNG loading (port/src/gpu/texture_pack.c; xg-jr5) under
 * AddressSanitizer and UndefinedBehaviorSanitizer, built by tools/test_texture_png_fuzz.py.
 * Community texture packs bring third-party PNGs to these functions:
 *
 *   texturePackReadPng  file size cap PNG_BYTES, IHDR side cap 2048, PNG_PIXELS, an integer
 *                       1..8 scale of the texture with its aspect; the stored-deflate fast path
 *                       (pngDecodeStored) and otherwise SDL_LoadPNG_IO, converted to RGBA32
 *   decodeImage         indexed 0: texturePackReadPng, alpha in three classes; indexed 1: the
 *                       stored greyscale index map (pngDecodeStoredGray, PNG_BYTES) and else
 *                       texturePackReadPng with r == g == b, alpha 255, index below the limit
 *   decodeBeetle        (decodeImage with BEETLE_KIND) BEETLE_PNG_BYTES, 8-bit only, a power
 *                       of two scale 1..16, SDL_LoadPNG_IO, halved to 8x, 4096 a side, 4M pixels
 *
 * texture_pack.c itself is compiled into this file (its static decodeImage and decodeBeetle are
 * the code under test, unchanged). The driver links with -Wl,--wrap for SDL_IOFromFile,
 * SDL_CloseIO, SDL_LoadPNG_IO, pngDecodeStored and pngDecodeStoredGray: each wrapper counts the
 * call and forwards to the real function, so every case can say which decoder the caller chose
 * and that every stream it opened was closed. Nothing of the caller is replaced.
 *
 *     texturepngfuzz SEED ITERATIONS DIR REPRO    directed cases, then the campaign
 *     texturepngfuzz replay FILE DIR W H          one file through the three entry points
 *     texturepngfuzz pack-ini DIR                 the packs' text readers in an empty DIR: pack.ini
 *                                                 (metadata), rooms.txt (roomsRead), animated.txt
 *                                                 (animatedRead, then animStillKey), poses/<key>.pose
 *                                                 (poseRead) and the sprite pack's pack.ini
 *                                                 (spriteMetadata): fixed cases, then the last four
 *                                                 over their fixtures mutated from a fixed seed
 *
 * Every PNG is made here (PNG specification, W3C third edition; zlib RFC 1950; deflate RFC 1951:
 * stored blocks and one fixed-Huffman block, the latter for files SDL must inflate). Inputs are
 * written to DIR (the driver's temporary directory). Exit 0 and "texturepngfuzz: PASS" when
 * everything held; when a sanitizer stops the run, the input being decoded is written to REPRO.
 */

#include "../texture_pack.c" /* first: it defines _GNU_SOURCE */

#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <sanitizer/common_interface_defs.h>

#if defined(__SANITIZE_ADDRESS__)
#define FUZZ_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define FUZZ_ASAN 1
#endif
#endif
#ifndef FUZZ_ASAN
#error "texturepngfuzz is built with -fsanitize=address,undefined (tools/test_texture_png_fuzz.py)"
#endif

#ifndef TEXTUREPNGFUZZ_CONTROL
#define TEXTUREPNGFUZZ_CONTROL 0 /* the driver's negative controls (1 to 7), never in the real run */
#endif

#if defined(VERSION_JP)
#define FUZZ_VERSION "JP"
#else
#define FUZZ_VERSION "US"
#endif

/* Renderer services the linked vram.c and texture_dump.c name (as texturepacktest.c stubs them):
 * no GPU and no VRAM traffic here; none is on the PNG path. */
#include "gpu/gpu_internal.h"
void gp0VramChanging(VRect r) { (void)r; }
void gvkUpload(VRect r, const uint16_t* src, int pitch) { (void)r, (void)src, (void)pitch; }
void gvkReadback(VRect r, uint16_t* dst, int pitch) { (void)r, (void)dst, (void)pitch; abort(); }
void gpuLog(const char* fmt, ...) { (void)fmt; }

static int failures;
static char label[160];
static unsigned long long directed, callsRead, callsImage, callsIndex, callsBeetle, decodedRead;

#define EXPECT(c)                                                                                  \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            failures++;                                                                            \
            fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, label, #c);               \
        }                                                                                          \
    } while (0)

static void die(const char* what) {
    fprintf(stderr, "texturepngfuzz: %s\n", what);
    exit(2);
}

/* ---- counting wrappers (-Wl,--wrap): each forwards to the real function --------------------- */

static unsigned long long nOpen, nClose, nStored, nStoredOk, nGray, nGrayOk, nSdl, nSdlOk;

SDL_IOStream* __real_SDL_IOFromFile(const char* file, const char* mode);
SDL_IOStream* __wrap_SDL_IOFromFile(const char* file, const char* mode);
SDL_IOStream* __wrap_SDL_IOFromFile(const char* file, const char* mode) {
    SDL_IOStream* io = __real_SDL_IOFromFile(file, mode);
    if (io != NULL) nOpen++;
    return io;
}
bool __real_SDL_CloseIO(SDL_IOStream* io);
bool __wrap_SDL_CloseIO(SDL_IOStream* io);
bool __wrap_SDL_CloseIO(SDL_IOStream* io) {
    if (io != NULL) nClose++;
    return __real_SDL_CloseIO(io);
}
SDL_Surface* __real_SDL_LoadPNG_IO(SDL_IOStream* src, bool closeio);
SDL_Surface* __wrap_SDL_LoadPNG_IO(SDL_IOStream* src, bool closeio);
SDL_Surface* __wrap_SDL_LoadPNG_IO(SDL_IOStream* src, bool closeio) {
    nSdl++;
    SDL_Surface* s = __real_SDL_LoadPNG_IO(src, closeio);
    if (s != NULL) nSdlOk++;
    return s;
}
uint8_t* __real_pngDecodeStored(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other);
uint8_t* __wrap_pngDecodeStored(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other);
uint8_t* __wrap_pngDecodeStored(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other) {
    nStored++;
    uint8_t* px = __real_pngDecodeStored(f, size, w, h, maxSide, maxPixels, other);
    if (px != NULL) nStoredOk++;
    return px;
}
uint8_t* __real_pngDecodeStoredGray(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other);
uint8_t* __wrap_pngDecodeStoredGray(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other);
uint8_t* __wrap_pngDecodeStoredGray(const uint8_t* f, size_t size, int* w, int* h, int maxSide, uint64_t maxPixels, int* other) {
    nGray++;
    uint8_t* px = __real_pngDecodeStoredGray(f, size, w, h, maxSide, maxPixels, other);
    if (px != NULL) nGrayOk++;
    return px;
}

typedef struct {
    unsigned long long open, close, stored, storedOk, gray, grayOk, sdl, sdlOk;
} Counts;

static Counts snap(void) {
    Counts c = {nOpen, nClose, nStored, nStoredOk, nGray, nGrayOk, nSdl, nSdlOk};
    return c;
}
static Counts since(Counts a) {
    Counts c = {nOpen - a.open, nClose - a.close, nStored - a.stored, nStoredOk - a.storedOk,
                nGray - a.gray, nGrayOk - a.grayOk, nSdl - a.sdl, nSdlOk - a.sdlOk};
    return c;
}

/* ---- the input being decoded, for a sanitizer's report -------------------------------------- */

static char filePath[1200];
static const uint8_t* curIn;
static size_t curN;
static const char* curFn;
static const char* reproPath;

static void onDeath(void) {
    if (curIn == NULL) {
        fprintf(stderr, "texturepngfuzz: stopped outside a decoder call, after [%s]\n", label);
        return;
    }
    fprintf(stderr, "texturepngfuzz: stopped in %s on [%s] (%zu bytes)\n", curFn ? curFn : "?", label, curN);
    if (reproPath != NULL && curN <= (1u << 20)) {
        FILE* f = fopen(reproPath, "wb");
        if (f != NULL) {
            fwrite(curIn, 1, curN, f);
            fclose(f);
            fprintf(stderr, "texturepngfuzz: reproducer written to %s\n", reproPath);
        }
    }
}

static void put(const uint8_t* f, size_t n) {
    FILE* o = fopen(filePath, "wb");
    if (o == NULL || (n && fwrite(f, 1, n, o) != n) || fclose(o) != 0) die("cannot write the case file");
    curIn = f;
    curN = n;
}

/* ---- PNG making -------------------------------------------------------------------------------- */

typedef struct {
    uint8_t* p;
    size_t n, cap;
} Buf;

static void bufRoom(Buf* b, size_t n) {
    if (b->n + n <= b->cap) return;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + n) cap *= 2;
    uint8_t* p = realloc(b->p, cap);
    if (p == NULL) die("out of memory");
    b->p = p;
    b->cap = cap;
}
static void bufPut(Buf* b, const void* d, size_t n) {
    bufRoom(b, n);
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void bufByte(Buf* b, uint8_t v) { bufPut(b, &v, 1); }
static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static void bufBe32(Buf* b, uint32_t v) {
    uint8_t q[4];
    put32(q, v);
    bufPut(b, q, 4);
}
static uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t crcTable[256];
static void crcInit(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crcTable[i] = c;
    }
}
static uint32_t crc(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crcTable[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* a chunk: its length, type and data appended by the caller, then chunkEnd */
static size_t chunkBegin(Buf* b, const char* type) {
    size_t at = b->n;
    bufBe32(b, 0);
    bufPut(b, type, 4);
    return at;
}
static void chunkEnd(Buf* b, size_t at) {
    put32(b->p + at, (uint32_t)(b->n - at - 8));
    bufBe32(b, crc(b->p + at + 4, b->n - at - 4));
}
/* the CRC of the chunk at `at` recomputed for its (possibly damaged) length, when it fits */
static void fixCrc(uint8_t* f, size_t n, size_t at) {
    uint32_t len = get32(f + at);
    if (at + 12 <= n && len <= n - at - 12) put32(f + at + 8 + len, crc(f + at + 4, (size_t)len + 4));
}
/* the offset of the nth chunk of `type` (its length field), or SIZE_MAX */
static size_t findChunk(const uint8_t* f, size_t n, const char* type, int nth) {
    size_t pos = 8;
    while (pos + 12 <= n) {
        uint32_t len = get32(f + pos);
        if (memcmp(f + pos + 4, type, 4) == 0 && nth-- == 0) return pos;
        if (len > n - pos - 12) break;
        pos += 12 + (size_t)len;
    }
    return SIZE_MAX;
}

typedef struct {
    int w, h, type, depth;
    int comp;      /* 0 stored blocks, 1 one fixed-Huffman block, 2 stored blocks for half then fixed */
    int filter;    /* every row's filter: 0 none, 1 sub, 2 up */
    int solid;     /* every pixel the same (big images compress to kilobytes) */
    int grey;      /* colour channels equal, alpha 255 (an index map in RGB or RGBA) */
    int mod;       /* samples below mod, 0 any */
    size_t block;  /* stored block bytes (0: 65535) */
    size_t split;  /* IDAT chunk bytes (0: one IDAT) */
    size_t pad;    /* data bytes of a private ancillary chunk before the IDATs (0: none) */
    size_t tail;   /* bytes after IEND */
    int pokeX, pokeY, pokeC, pokeV; /* one sample replaced (pokeV < 0: none) */
} Spec;

static Spec spec(int w, int h, int type, int comp) {
    Spec s;
    memset(&s, 0, sizeof(s));
    s.w = w;
    s.h = h;
    s.type = type;
    s.depth = 8;
    s.comp = comp;
    s.pokeV = -1;
    return s;
}
static int channels(int type) { return type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1; }

static int sample(const Spec* s, int x, int y, int c) {
    if (s->pokeV >= 0 && x == s->pokeX && y == s->pokeY && c == s->pokeC) return s->pokeV;
    if (s->grey && (s->type == 4 || s->type == 6) && c == channels(s->type) - 1) return 255;
    int cc = s->grey ? 0 : c;
    unsigned v = s->solid ? 0x5Au + 0x31u * (unsigned)cc : ((unsigned)(x * 7 + y * 13 + cc * 61) ^ (unsigned)(x * y));
    if (s->type == 3) v %= 16;
    if (s->mod) v %= (unsigned)s->mod;
    return (int)(v & 255);
}
static void palette(int i, uint8_t o[3]) {
    o[0] = (uint8_t)(i * 16);
    o[1] = (uint8_t)(255 - i * 9);
    o[2] = (uint8_t)(i * 5 + 3);
}
/* what a decoder must give for pixel (x, y), as RGBA */
static void oracle(const Spec* s, int x, int y, uint8_t o[4]) {
    o[3] = 255;
    switch (s->type) {
    case 0: o[0] = o[1] = o[2] = (uint8_t)sample(s, x, y, 0); break;
    case 2: for (int c = 0; c < 3; c++) o[c] = (uint8_t)sample(s, x, y, c); break;
    case 3: palette(sample(s, x, y, 0), o); break;
    case 4: o[0] = o[1] = o[2] = (uint8_t)sample(s, x, y, 0); o[3] = (uint8_t)sample(s, x, y, 1); break;
    default: for (int c = 0; c < 4; c++) o[c] = (uint8_t)sample(s, x, y, c); break;
    }
}

static uint8_t* scanlines(const Spec* s, size_t* len) {
    int ch = channels(s->type), bps = s->depth == 16 ? 2 : 1, bpp = ch * bps;
    size_t row = (size_t)s->w * bpp;
    uint8_t* raw = malloc((row + 1) * (size_t)s->h);
    uint8_t* cur = malloc(row);
    uint8_t* prev = calloc(row, 1);
    if (raw == NULL || cur == NULL || prev == NULL) die("out of memory");
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++)
            for (int c = 0; c < ch; c++) {
                int v = sample(s, x, y, c);
                uint8_t* p = cur + ((size_t)x * ch + c) * bps;
                p[0] = (uint8_t)v;
                if (bps == 2) p[1] = (uint8_t)(v ^ 0x55);
            }
        uint8_t* o = raw + (size_t)y * (row + 1);
        o[0] = (uint8_t)s->filter;
        for (size_t i = 0; i < row; i++) {
            int a = i >= (size_t)bpp ? cur[i - bpp] : 0, b = y ? prev[i] : 0;
            o[1 + i] = (uint8_t)(cur[i] - (s->filter == 1 ? a : s->filter == 2 ? b : 0));
        }
        memcpy(prev, cur, row);
    }
    free(cur);
    free(prev);
    *len = (row + 1) * (size_t)s->h;
    return raw;
}

/* deflate output, least significant bit first (RFC 1951 3.1.1) */
typedef struct {
    Buf* b;
    uint32_t acc;
    int bits;
} Bits;
static void putBits(Bits* w, uint32_t v, int n) {
    w->acc |= v << w->bits;
    w->bits += n;
    while (w->bits >= 8) {
        bufByte(w->b, (uint8_t)w->acc);
        w->acc >>= 8;
        w->bits -= 8;
    }
}
static void putCode(Bits* w, uint32_t code, int len) { /* Huffman codes go most significant bit first */
    uint32_t r = 0;
    for (int i = 0; i < len; i++) r = r << 1 | (code >> i & 1);
    putBits(w, r, len);
}
static void putSymbol(Bits* w, int v) { /* the fixed literal/length code, RFC 1951 3.2.6 */
    if (v < 144) putCode(w, 0x30u + v, 8);
    else if (v < 256) putCode(w, 0x190u + v - 144, 9);
    else if (v < 280) putCode(w, (uint32_t)(v - 256), 7);
    else putCode(w, 0xC0u + v - 280, 8);
}
static const uint16_t lengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};

/* one final fixed-Huffman block over raw[from..len): greedy matches at distances 1 to 4 */
static void fixedBlock(Buf* z, const uint8_t* raw, size_t from, size_t len) {
    Bits w = {z, 0, 0};
    putBits(&w, 1, 1); /* BFINAL */
    putBits(&w, 1, 2); /* BTYPE 01 */
    for (size_t i = from; i < len;) {
        size_t best = 0;
        int dist = 0;
        for (int d = 1; d <= 4 && (size_t)d <= i; d++) {
            size_t l = 0;
            while (l < 258 && i + l < len && raw[i + l] == raw[i + l - d]) l++;
            if (l > best) {
                best = l;
                dist = d;
            }
        }
        if (best >= 3) {
            int k = 28;
            while (lengthBase[k] > best) k--;
            putSymbol(&w, 257 + k);
            putBits(&w, (uint32_t)(best - lengthBase[k]), lengthExtra[k]);
            putCode(&w, (uint32_t)(dist - 1), 5);
            i += best;
        } else {
            putSymbol(&w, raw[i++]);
        }
    }
    putSymbol(&w, 256);
    if (w.bits) putBits(&w, 0, 8 - w.bits);
}

static void zlibStream(Buf* z, const Spec* s, const uint8_t* raw, size_t len) {
    bufByte(z, 0x78);
    bufByte(z, 0x01);
    size_t storedEnd = s->comp == 0 ? len : s->comp == 2 ? len / 2 : 0, block = s->block ? s->block : 65535;
    for (size_t at = 0; at < storedEnd;) {
        size_t k = storedEnd - at < block ? storedEnd - at : block;
        bufByte(z, s->comp == 0 && at + k == storedEnd);
        uint8_t le[4] = {(uint8_t)k, (uint8_t)(k >> 8), (uint8_t)~k, (uint8_t)(~k >> 8)};
        bufPut(z, le, 4);
        bufPut(z, raw + at, k);
        at += k;
    }
    if (s->comp) fixedBlock(z, raw, storedEnd, len);
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + raw[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    bufBe32(z, b << 16 | a);
}

static void build(Buf* f, const Spec* s) {
    memset(f, 0, sizeof(*f));
    bufPut(f, "\x89PNG\r\n\x1a\n", 8);
    size_t at = chunkBegin(f, "IHDR");
    bufBe32(f, (uint32_t)s->w);
    bufBe32(f, (uint32_t)s->h);
    uint8_t rest[5] = {(uint8_t)s->depth, (uint8_t)s->type, 0, 0, 0};
    bufPut(f, rest, 5);
    chunkEnd(f, at);
    if (s->type == 3) {
        at = chunkBegin(f, "PLTE");
        for (int i = 0; i < 16; i++) {
            uint8_t rgb[3];
            palette(i, rgb);
            bufPut(f, rgb, 3);
        }
        chunkEnd(f, at);
    }
    if (s->pad) {
        at = chunkBegin(f, "prVt");
        bufRoom(f, s->pad);
        for (size_t i = 0; i < s->pad; i++) f->p[f->n + i] = (uint8_t)(i * 31);
        f->n += s->pad;
        chunkEnd(f, at);
    }
    size_t len;
    uint8_t* raw = scanlines(s, &len);
    Buf z = {0};
    zlibStream(&z, s, raw, len);
    free(raw);
    size_t split = s->split ? s->split : z.n;
    for (size_t o = 0; o < z.n; o += split) {
        at = chunkBegin(f, "IDAT");
        bufPut(f, z.p + o, z.n - o < split ? z.n - o : split);
        chunkEnd(f, at);
    }
    free(z.p);
    chunkEnd(f, chunkBegin(f, "IEND"));
    bufRoom(f, s->tail);
    for (size_t i = 0; i < s->tail; i++) f->p[f->n + i] = (uint8_t)(i * 7 + 1);
    f->n += s->tail;
}
/* a file of exactly `size` bytes: the image, then bytes after IEND */
static void buildSized(Buf* f, Spec s, size_t size) {
    s.tail = 0;
    build(f, &s);
    if (f->n > size) die("buildSized: the image alone is bigger");
    s.tail = size - f->n;
    free(f->p);
    build(f, &s);
    if (f->n != size) die("buildSized: wrong size");
}

/* ---- the entry points under test ---------------------------------------------------------------- */

static void streamsClosed(const Counts* d) {
    /* SDL_LoadPNG_IO(io, true) closes its stream itself, success or not */
    EXPECT(d->open == d->close + d->sdl);
}
/* every chunk up to IEND declares no more bytes than the file has left (this harness's own walk): the
 * callers refuse any other file before SDL_LoadPNG_IO, which allocates a declared length up front */
static int declaredFits(const uint8_t* f, size_t n) {
    size_t pos = 8;
    while (pos < n && n - pos >= 8) {
        uint32_t len = get32(f + pos);
        if (len > 0x7FFFFFFFu || len > n - pos - 8) return 0;
        if (memcmp(f + pos + 4, "IEND", 4) == 0) return 1;
        pos += 12 + (size_t)len;
    }
    return 1;
}
static uint32_t ihdrW(const uint8_t* f, size_t n) { return n >= 24 ? get32(f + 16) : 0; }
static uint32_t ihdrH(const uint8_t* f, size_t n) { return n >= 24 ? get32(f + 20) : 0; }

typedef struct {
    SDL_Surface* s;
    int scale, found;
    Counts d;
} ReadRes;

/* texturePackReadPng on the file just written, and its contract whatever the input */
static ReadRes readPng(int w, int h) {
    ReadRes r;
    memset(&r, 0, sizeof(r));
    r.scale = -1;
    curFn = "texturePackReadPng";
    Counts a = snap();
    r.s = texturePackReadPng(filePath, w, h, &r.scale, &r.found);
    r.d = since(a);
    callsRead++;
    streamsClosed(&r.d);
    EXPECT(r.found == 1);
    if (r.d.sdl) EXPECT(declaredFits(curIn, curN));
    if (curN > PNG_BYTES) EXPECT(r.s == NULL && r.d.open == 0);
    if (curN < 33) EXPECT(r.s == NULL && r.d.stored == 0 && r.d.sdl == 0);
    if (r.d.stored == 0 && r.d.sdl == 0) EXPECT(r.s == NULL);
    if (r.s != NULL) {
        decodedRead++;
        uint32_t pw = ihdrW(curIn, curN), ph = ihdrH(curIn, curN);
        EXPECT(r.s->format == SDL_PIXELFORMAT_RGBA32);
        EXPECT((uint32_t)r.s->w == pw && (uint32_t)r.s->h == ph);
        EXPECT(pw >= 1 && ph >= 1 && pw <= 2048 && ph <= 2048 && (uint64_t)pw * ph <= PNG_PIXELS);
        EXPECT(r.scale >= 1 && r.scale <= 8 && r.s->w == w * r.scale && r.s->h == h * r.scale);
        EXPECT(r.d.storedOk == 1 || r.d.sdlOk == 1);
    }
    curFn = NULL;
    return r;
}
static void readDone(ReadRes* r) {
    SDL_DestroySurface(r->s);
    r->s = NULL;
}

typedef struct {
    int ok, found;
    Decoded dec;
    Counts d;
} DecRes;

/* decodeImage (indexed 0, 1 or BEETLE_KIND) on the file just written, and its contract */
static DecRes decodeFile(int w, int h, int indexed, int limit) {
    DecRes r;
    memset(&r, 0, sizeof(r));
    curFn = indexed == BEETLE_KIND ? "decodeImage/decodeBeetle" : "decodeImage";
    Counts a = snap();
    r.ok = decodeImage(filePath, w, h, indexed, limit, &r.dec, &r.found);
    r.d = since(a);
    if (indexed == BEETLE_KIND) callsBeetle++;
    else if (indexed) callsIndex++;
    else callsImage++;
    streamsClosed(&r.d);
    EXPECT(r.found == 1);
    if (r.d.sdl) EXPECT(declaredFits(curIn, curN));
    uint32_t pw = ihdrW(curIn, curN), ph = ihdrH(curIn, curN);
    if (!r.ok) EXPECT(r.dec.rgba == NULL && r.dec.indices == NULL);
    else if (indexed == BEETLE_KIND) {
        int s = r.dec.scale;
        EXPECT(r.dec.rgba != NULL && r.dec.indices == NULL);
        EXPECT(s == 1 || s == 2 || s == 4 || s == 8);
        EXPECT((uint64_t)w * s <= 4096 && (uint64_t)h * s <= 4096 && (uint64_t)w * h * s * s <= 4096u * 1024u);
        EXPECT(curN <= BEETLE_PNG_BYTES && r.d.sdlOk == 1 && r.d.stored == 0);
        EXPECT(pw % (uint32_t)w == 0 && ph == (uint32_t)h * (pw / (uint32_t)w) && pw / (uint32_t)w % (uint32_t)s == 0);
        if (r.dec.rgba != NULL)
            for (size_t i = 0; i < (size_t)w * h * s * s; i++) {
                uint8_t al = r.dec.rgba[i * 4 + 3];
                if (al != 0 && al != 128 && al != 255) {
                    EXPECT(!"a Beetle alpha outside 0, 128, 255");
                    break;
                }
            }
    } else {
        int s = r.dec.scale;
        EXPECT(s >= 1 && s <= 8 && pw == (uint32_t)(w * s) && ph == (uint32_t)(h * s));
        EXPECT(curN <= PNG_BYTES);
        size_t count = (size_t)w * h * s * s;
        if (indexed) {
            EXPECT(r.dec.indices != NULL && r.dec.rgba == NULL);
            EXPECT(r.d.grayOk == 1 || r.d.sdlOk == 1);
            if (r.dec.indices != NULL)
                for (size_t i = 0; i < count; i++)
                    if (r.dec.indices[i] >= limit) {
                        EXPECT(!"an index at or above the limit");
                        break;
                    }
        } else {
            EXPECT(r.dec.rgba != NULL && r.dec.indices == NULL);
            EXPECT(r.d.storedOk == 1 || r.d.sdlOk == 1);
            if (r.dec.rgba != NULL)
                for (size_t i = 0; i < count; i++) {
                    uint8_t al = r.dec.rgba[i * 4 + 3];
                    if (al != 0 && al != 128 && al != 255) {
                        EXPECT(!"an alpha outside 0, 128, 255");
                        break;
                    }
                }
        }
    }
    curFn = NULL;
    return r;
}
static void decDone(DecRes* r) {
    decodedFree(&r->dec); /* (a large picture's memory is not malloc's) */
    memset(&r->dec, 0, sizeof(r->dec));
}

static uint8_t alphaClass(uint8_t a) { return a < 64 ? 0 : a < 192 ? 128 : 255; }
static uint8_t beetleClass(uint8_t a) { return a == 0 ? 0 : a == 255 ? 255 : 128; }

static int surfaceIs(const SDL_Surface* sf, const Spec* s) {
    if (sf == NULL || sf->w != s->w || sf->h != s->h || sf->format != SDL_PIXELFORMAT_RGBA32) return 0;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            uint8_t o[4];
            oracle(s, x, y, o);
            if (memcmp((const uint8_t*)sf->pixels + (size_t)y * sf->pitch + (size_t)x * 4, o, 4) != 0) return 0;
        }
    return 1;
}
static int rgbaIs(const uint8_t* px, const Spec* s, int step, int ow, int oh, int beetle) {
    if (px == NULL) return 0;
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {
            uint8_t o[4];
            oracle(s, x * step, y * step, o);
            o[3] = beetle ? beetleClass(o[3]) : alphaClass(o[3]);
            if (memcmp(px + ((size_t)y * ow + x) * 4, o, 4) != 0) return 0;
        }
    return 1;
}
static int indicesAre(const uint8_t* px, const Spec* s) {
    if (px == NULL) return 0;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            uint8_t o[4];
            oracle(s, x, y, o);
            if (px[(size_t)y * s->w + x] != o[0]) return 0;
        }
    return 1;
}

/* the stored fast path takes 8-bit RGB and RGBA stored blocks, not interlaced; all else goes to SDL */
static int storedPath(const Spec* s) { return s->comp == 0 && s->depth == 8 && (s->type == 2 || s->type == 6); }

/* ---- directed cases ------------------------------------------------------------------------------ */

static unsigned long long viaStored, viaGray, viaSdl;

/* a valid image through the three entry points at texture size w x h: pixels, scale and path */
static void validCase(const Spec* s, int w, int h) {
    Buf f;
    build(&f, s);
    put(f.p, f.n);
    directed++;
    int scale = s->w / w;
    ReadRes r = readPng(w, h);
    EXPECT(surfaceIs(r.s, s));
    EXPECT(r.scale == scale);
    if (storedPath(s)) {
        EXPECT(r.d.storedOk == 1 && r.d.sdl == 0);
        viaStored += r.d.storedOk == 1;
    } else {
        EXPECT(r.d.stored == 1 && r.d.storedOk == 0 && r.d.sdl == 1 && r.d.sdlOk == 1);
        viaSdl += r.d.sdlOk == 1;
    }
    readDone(&r);
    DecRes d = decodeFile(w, h, 0, 0);
    EXPECT(d.ok && d.dec.scale == scale && rgbaIs(d.dec.rgba, s, 1, s->w, s->h, 0));
    decDone(&d);
    if (scale == 1 || scale == 2 || scale == 4 || scale == 8) {
        d = decodeFile(w, h, BEETLE_KIND, 0);
        EXPECT(d.ok && d.dec.scale == scale && rgbaIs(d.dec.rgba, s, 1, s->w, s->h, 1));
        EXPECT(d.d.sdl == 1 && d.d.stored == 0);
        decDone(&d);
    }
    free(f.p);
}

static void validImages(void) {
    static const int types[5] = {0, 2, 3, 4, 6};
    int k = 0;
    for (int comp = 0; comp < 3; comp++)
        for (int t = 0; t < 5; t++)
            for (int scale = 1; scale <= 8; scale *= 2) {
                Spec s = spec(3 * scale, 2 * scale, types[t], comp);
                s.filter = k % 3;
                s.block = (size_t)(k % 4 == 1 ? 7 : k % 4 == 2 ? 1 : 0);
                s.split = (size_t)(k % 3 == 1 ? 5 : k % 3 == 2 ? 1 : 0);
                k++;
                snprintf(label, sizeof(label), "valid type %d comp %d scale %d filter %d", s.type, comp, scale, s.filter);
                validCase(&s, 3, 2);
            }
    /* odd scales: texturePackReadPng and decodeImage take 1..8, a Beetle pack only powers of two */
    for (int scale = 3; scale <= 7; scale += 2) {
        Spec s = spec(4 * scale, 4 * scale, 6, scale & 2 ? 1 : 0);
        snprintf(label, sizeof(label), "valid RGBA scale %d", scale);
        validCase(&s, 4, 4);
    }
    /* an unknown ancillary chunk and bytes after IEND, both decoders */
    for (int comp = 0; comp < 2; comp++) {
        Spec s = spec(8, 8, 6, comp);
        s.pad = 100000;
        s.tail = 3000;
        snprintf(label, sizeof(label), "valid with a 100000-byte private chunk, comp %d", comp);
        validCase(&s, 4, 4);
    }
    /* 16-bit samples: not the stored path; whatever SDL makes of them keeps the contract, and a Beetle pack refuses them before SDL */
    for (int t = 0; t < 5; t++) {
        if (types[t] == 3) continue;
        Spec s = spec(8, 8, types[t], 1);
        s.depth = 16;
        Buf f;
        build(&f, &s);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "16-bit type %d", s.type);
        ReadRes r = readPng(4, 4);
        EXPECT(r.d.stored == 1 && r.d.storedOk == 0 && r.d.sdl == 1);
        readDone(&r);
        DecRes d = decodeFile(4, 4, 0, 0);
        decDone(&d);
        d = decodeFile(4, 4, BEETLE_KIND, 0);
        EXPECT(!d.ok && d.d.sdl == 0 && d.d.open == 1);
        decDone(&d);
        free(f.p);
    }
}

/* one index-map case: decodeImage indexed 1 with `limit`; want 1 accepted */
static void indexCase(const char* what, const Spec* s, int w, int h, int limit, int want) {
    Buf f;
    build(&f, s);
    put(f.p, f.n);
    directed++;
    snprintf(label, sizeof(label), "index map: %s", what);
    DecRes d = decodeFile(w, h, 1, limit);
    EXPECT(d.ok == want);
    EXPECT(d.d.gray == 1);
    int grayPath = s->comp == 0 && s->type == 0 && s->depth == 8 && s->w <= 2048 && s->h <= 2048;
    if (grayPath) {
        /* the stored greyscale reader decoded it: accepted or refused there, never retried by SDL */
        EXPECT(d.d.grayOk == 1 && d.d.stored == 0 && d.d.sdl == 0);
        viaGray += d.d.grayOk == 1 && want; /* refused by the caller after decoding: not a checked image */
    } else if (want) {
        EXPECT(d.d.grayOk == 0 && d.d.sdlOk == 1);
        viaSdl += d.d.sdlOk == 1;
    }
    if (want) EXPECT(d.dec.scale == s->w / w && indicesAre(d.dec.indices, s));
    decDone(&d);
    free(f.p);
}

static void indexMaps(void) {
    for (int comp = 0; comp < 3; comp++) {
        Spec s = spec(8, 8, 0, comp);
        s.mod = 16;
        indexCase(comp ? "compressed grey, below the limit" : "stored grey, below the limit", &s, 4, 4, 16, 1);
        s.pokeX = 3, s.pokeY = 5, s.pokeC = 0, s.pokeV = 15;
        indexCase("one index at limit - 1", &s, 4, 4, 16, 1);
        s.pokeV = 16;
        indexCase("one index at the limit", &s, 4, 4, 16, 0);
        s.pokeV = 255;
        indexCase("one index 255", &s, 4, 4, 16, 0);
    }
    Spec z = spec(4, 4, 0, 0);
    z.mod = 1;
    indexCase("all zero, limit 1", &z, 4, 4, 1, 1);
    for (int type = 2; type <= 6; type += 4) {
        Spec s = spec(8, 8, type, 1);
        s.grey = 1;
        s.mod = 64;
        indexCase("RGB(A) with equal channels", &s, 4, 4, 64, 1);
        s.pokeX = 1, s.pokeY = 2, s.pokeC = 1, s.pokeV = 63;
        indexCase("RGB(A) with one unequal green", &s, 2, 2, 64, 0);
        if (type == 6) {
            s.pokeC = 3, s.pokeV = 254;
            indexCase("RGBA with one alpha 254", &s, 4, 4, 64, 0);
        }
    }
    Spec p = spec(8, 8, 3, 1);
    indexCase("palette image (not grey)", &p, 4, 4, 256, 0);
    Spec bad = spec(36, 36, 0, 0);
    indexCase("stored grey at scale 9", &bad, 4, 4, 256, 0);
    bad = spec(8, 12, 0, 0);
    indexCase("stored grey of another aspect", &bad, 4, 4, 256, 0);
    bad = spec(10, 10, 0, 0);
    indexCase("stored grey not a multiple", &bad, 4, 4, 256, 0);
}

/* a file rejected by the caller's own checks: no decoder ever sees it */
static void expectCapReject(const char* what, const uint8_t* f, size_t n, int w, int h) {
    put(f, n);
    directed++;
    snprintf(label, sizeof(label), "cap: %s", what);
    ReadRes r = readPng(w, h);
    EXPECT(r.s == NULL && r.d.stored == 0 && r.d.sdl == 0);
    readDone(&r);
}
static void expectAccept(const char* what, const Spec* s, const uint8_t* f, size_t n, int w, int h) {
    put(f, n);
    directed++;
    snprintf(label, sizeof(label), "cap: %s", what);
    ReadRes r = readPng(w, h);
    EXPECT(surfaceIs(r.s, s) && r.scale == s->w / w);
    EXPECT(storedPath(s) ? r.d.storedOk == 1 && r.d.sdl == 0 : r.d.sdlOk == 1);
    readDone(&r);
}

static void limits(void) {
    Buf f;
    /* PNG_BYTES: a file of exactly the cap decodes on both paths, one byte more is refused before it is opened */
    for (int comp = 0; comp < 2; comp++) {
        Spec s = spec(4, 4, 6, comp);
        buildSized(&f, s, PNG_BYTES);
        expectAccept(comp ? "PNG_BYTES exactly, compressed (SDL)" : "PNG_BYTES exactly, stored", &s, f.p, f.n, 4, 4);
        free(f.p);
        buildSized(&f, s, PNG_BYTES + 1);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "cap: PNG_BYTES + 1, comp %d", comp);
        ReadRes r = readPng(4, 4);
        EXPECT(r.s == NULL && r.found == 1 && r.d.open == 0);
        readDone(&r);
        free(f.p);
    }
    {
        Spec s = spec(4, 4, 0, 0);
        buildSized(&f, s, PNG_BYTES);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "cap: index map PNG_BYTES exactly");
        DecRes d = decodeFile(4, 4, 1, 256);
        EXPECT(d.ok && d.d.grayOk == 1 && indicesAre(d.dec.indices, &s));
        decDone(&d);
        free(f.p);
        buildSized(&f, s, PNG_BYTES + 1);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "cap: index map PNG_BYTES + 1");
        d = decodeFile(4, 4, 1, 256);
        EXPECT(!d.ok && d.found == 1 && d.d.gray == 0 && d.d.open == 0);
        decDone(&d);
        free(f.p);
    }
    /* the 2048 side cap, each axis, stored and compressed */
    for (int comp = 0; comp < 2; comp++)
        for (int axis = 0; axis < 2; axis++) {
            Spec s = spec(axis ? 1 : 2048, axis ? 2048 : 1, 2, comp);
            build(&f, &s);
            expectAccept(axis ? "height 2048 (side cap exactly)" : "width 2048 (side cap exactly)", &s, f.p, f.n, s.w, s.h);
            free(f.p);
            s = spec(axis ? 1 : 2049, axis ? 2049 : 1, 2, comp);
            build(&f, &s);
            expectCapReject(axis ? "height 2049" : "width 2049", f.p, f.n, s.w, s.h);
            free(f.p);
        }
    /* 2048 x 2048 (PNG_PIXELS exactly, scale 8 of a 256 x 256 page): stored RGB and compressed RGBA */
    for (int comp = 0; comp < 2; comp++) {
        Spec s = spec(2048, 2048, comp ? 6 : 2, comp);
        s.solid = 1;
        build(&f, &s);
        expectAccept(comp ? "2048x2048 compressed RGBA (SDL)" : "2048x2048 stored RGB", &s, f.p, f.n, 256, 256);
        free(f.p);
    }
    {
        Spec s = spec(2056, 2048, 2, 1);
        s.solid = 1;
        build(&f, &s);
        expectCapReject("2056x2048 at scale 8 of 257x256", f.p, f.n, 257, 256);
        free(f.p);
        s = spec(2048, 2056, 2, 1);
        s.solid = 1;
        build(&f, &s);
        expectCapReject("2048x2056 at scale 8 of 256x257", f.p, f.n, 256, 257);
        free(f.p);
    }
    /* the index map reader's own 2048 side: 2049 wide is refused there, then by texturePackReadPng's cap */
    {
        Spec s = spec(2048, 1, 0, 0);
        build(&f, &s);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "cap: index map 2048 wide");
        DecRes d = decodeFile(2048, 1, 1, 256);
        EXPECT(d.ok && d.d.grayOk == 1);
        decDone(&d);
        free(f.p);
        s = spec(2049, 1, 0, 0);
        build(&f, &s);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "cap: index map 2049 wide");
        d = decodeFile(2049, 1, 1, 256);
        EXPECT(!d.ok && d.d.gray == 1 && d.d.grayOk == 0 && d.d.stored == 0 && d.d.sdl == 0);
        decDone(&d);
        free(f.p);
    }
    /* scale 1..8, the texture's aspect, a whole multiple */
    {
        Spec s = spec(32, 32, 6, 1);
        build(&f, &s);
        expectAccept("scale 8", &s, f.p, f.n, 4, 4);
        free(f.p);
        static const int bad[4][2] = {{36, 36}, {8, 12}, {10, 10}, {2, 2}};
        for (int i = 0; i < 4; i++) {
            s = spec(bad[i][0], bad[i][1], 6, 1);
            build(&f, &s);
            char what[64];
            snprintf(what, sizeof(what), "%dx%d for a 4x4 texture", bad[i][0], bad[i][1]);
            expectCapReject(what, f.p, f.n, 4, 4);
            free(f.p);
        }
        s = spec(4, 4, 6, 1);
        build(&f, &s);
        for (int field = 0; field < 2; field++) {
            uint8_t save[4];
            memcpy(save, f.p + 16 + field * 4, 4);
            put32(f.p + 16 + field * 4, 0);
            fixCrc(f.p, f.n, 8);
            expectCapReject(field ? "height 0" : "width 0", f.p, f.n, 4, 4);
            memcpy(f.p + 16 + field * 4, save, 4);
            fixCrc(f.p, f.n, 8);
        }
        free(f.p);
    }
    /* decodeBeetle: BEETLE_PNG_BYTES exactly and + 1 */
    {
        Spec s = spec(4, 4, 6, 1);
        buildSized(&f, s, BEETLE_PNG_BYTES);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "beetle cap: BEETLE_PNG_BYTES exactly");
        DecRes d = decodeFile(4, 4, BEETLE_KIND, 0);
        EXPECT(d.ok && d.dec.scale == 1 && d.d.sdlOk == 1 && rgbaIs(d.dec.rgba, &s, 1, 4, 4, 1));
        decDone(&d);
        free(f.p);
        buildSized(&f, s, BEETLE_PNG_BYTES + 1);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "beetle cap: BEETLE_PNG_BYTES + 1");
        d = decodeFile(4, 4, BEETLE_KIND, 0);
        EXPECT(!d.ok && d.found == 1 && d.d.open == 0);
        decDone(&d);
        free(f.p);
    }
    /* decodeBeetle's scales and halving: (texture w, h, image w, h, accepted, scale kept, decoded by SDL) */
    static const struct {
        int w, h, pw, ph, ok, scale, sdl;
        const char* what;
    } beetle[] = {
        {4, 4, 64, 64, 1, 8, 1, "scale 16 halved to 8"},
        {4, 4, 32, 32, 1, 8, 1, "scale 8"},
        {4, 4, 128, 128, 0, 0, 0, "scale 32"},
        {4, 4, 12, 12, 0, 0, 0, "scale 3"},
        {4, 4, 8, 12, 0, 0, 0, "another aspect"},
        {4, 4, 10, 10, 0, 0, 0, "not a multiple"},
        {4096, 1, 4096, 1, 1, 1, 1, "4096 wide (side cap exactly)"},
        {4097, 1, 4097, 1, 0, 0, 1, "4097 wide (one past the side cap)"},
        {2048, 1, 8192, 4, 1, 2, 1, "8192 wide at scale 4 halved to 2"},
        {2048, 2048, 2048, 2048, 1, 1, 1, "4M pixels (pixel cap exactly)"},
        {2048, 2049, 2048, 2049, 0, 0, 1, "4M + 2048 pixels at scale 1"},
        {1024, 1025, 2048, 2050, 1, 1, 1, "4M + 4096 pixels at scale 2 halved to 1"},
    };
    for (size_t i = 0; i < sizeof(beetle) / sizeof(beetle[0]); i++) {
        Spec s = spec(beetle[i].pw, beetle[i].ph, 6, 1);
        s.solid = beetle[i].pw * beetle[i].ph > 65536;
        build(&f, &s);
        put(f.p, f.n);
        directed++;
        snprintf(label, sizeof(label), "beetle: %s", beetle[i].what);
        DecRes d = decodeFile(beetle[i].w, beetle[i].h, BEETLE_KIND, 0);
        EXPECT(d.ok == beetle[i].ok);
        EXPECT(beetle[i].sdl ? d.d.sdlOk == 1 : d.d.sdl == 0);
        if (beetle[i].ok) {
            int step = beetle[i].pw / beetle[i].w / beetle[i].scale;
            EXPECT(d.dec.scale == beetle[i].scale);
            EXPECT(rgbaIs(d.dec.rgba, &s, step, beetle[i].w * beetle[i].scale, beetle[i].h * beetle[i].scale, 1));
        }
        decDone(&d);
        free(f.p);
    }
}

/* a chunk declaring more bytes than the file has: refused before SDL_LoadPNG_IO by every caller */
static void probe(const uint8_t* f, size_t n, int w, int h);
static void oversized(void) {
    /* the campaign's find (seed 0x6a7235, iteration 2914): the 8x8 RGBA stored base, its first IDAT's length 0x2000001D */
    {
        Spec s = spec(8, 8, 6, 0);
        Buf p;
        build(&p, &s);
        size_t idat = findChunk(p.p, p.n, "IDAT", 0);
        if (idat == SIZE_MAX) die("no IDAT");
        p.p[idat] = 0x20;
        snprintf(label, sizeof(label), "oversized: the %zu-byte campaign reproducer", p.n);
        put(p.p, p.n);
        directed++;
        ReadRes r = readPng(4, 4);
        EXPECT(r.s == NULL && r.d.sdl == 0);
        readDone(&r);
        DecRes d = decodeFile(4, 4, BEETLE_KIND, 0);
        EXPECT(!d.ok && d.d.sdl == 0);
        decDone(&d);
        probe(p.p, p.n, 4, 4);
        free(p.p);
    }
    static const uint32_t lens[] = {0x2000001Du, 0x3FFFFFFFu, 0x40000000u};
    static const char* const types[] = {"IDAT", "PLTE", "prVt"};
    for (int t = 0; t < 3; t++)
        for (int comp = 0; comp < 2; comp++) {
            Spec s = spec(8, 8, t == 1 ? 3 : 6, comp);
            if (t == 2) s.pad = 40;
            Buf p;
            build(&p, &s);
            size_t at = findChunk(p.p, p.n, types[t], 0);
            if (at == SIZE_MAX) die("oversized: no such chunk");
            for (size_t v = 0; v < 3; v++)
                for (int fix = 0; fix < 2; fix++) {
                    uint8_t* f = malloc(p.n);
                    memcpy(f, p.p, p.n);
                    put32(f + at, lens[v]);
                    if (fix) fixCrc(f, p.n, at);
                    snprintf(label, sizeof(label), "oversized: %s length 0x%X, comp %d%s", types[t], lens[v], comp, fix ? "" : " (bad CRC)");
                    put(f, p.n);
                    directed++;
                    ReadRes r = readPng(4, 4);
                    EXPECT(r.s == NULL && r.d.sdl == 0);
                    readDone(&r);
                    for (int kind = 0; kind < 3; kind++) {
                        DecRes d = decodeFile(4, 4, kind == 2 ? BEETLE_KIND : kind, 256);
                        EXPECT(!d.ok && d.d.sdl == 0);
                        decDone(&d);
                    }
                    curIn = NULL;
                    free(f);
                }
            free(p.p);
        }
}

/* every entry point on a (possibly damaged) file: only the contracts */
static void probe(const uint8_t* f, size_t n, int w, int h) {
    put(f, n);
    ReadRes r = readPng(w, h);
    readDone(&r);
    DecRes d = decodeFile(w, h, 0, 0);
    decDone(&d);
    d = decodeFile(w, h, 1, 256);
    decDone(&d);
    d = decodeFile(w, h, BEETLE_KIND, 0);
    decDone(&d);
    curIn = NULL;
}

static unsigned long long crcAcceptedSdl, crcRefusedSdl;

static void headers(void) {
    for (int b = 0; b < 3; b++) {
        Spec s = spec(8, 8, b == 2 ? 0 : 6, b ? 1 : 0);
        Buf p;
        build(&p, &s);
        uint8_t* f = malloc(p.n);
        size_t n = p.n;
#define RESET() memcpy(f, p.p, n)
        /* the signature and IHDR's length and type: refused by the caller before any decoder */
        for (int i = 0; i < 16; i++) {
            RESET();
            f[i] ^= 0x20;
            snprintf(label, sizeof(label), "base %d: signature/IHDR byte %d", b, i);
            put(f, n);
            directed++;
            ReadRes r = readPng(4, 4);
            EXPECT(r.s == NULL && r.d.stored == 0 && r.d.sdl == 0);
            readDone(&r);
            probe(f, n, 4, 4);
        }
        /* each IHDR field, with its CRC fixed and not */
        static const uint32_t sizes[] = {0, 1, 4, 7, 9, 16, 2048, 2049, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
        for (int field = 0; field < 2; field++)
            for (size_t v = 0; v < sizeof(sizes) / sizeof(sizes[0]); v++)
                for (int fix = 0; fix < 2; fix++) {
                    RESET();
                    put32(f + 16 + field * 4, sizes[v]);
                    if (fix) fixCrc(f, n, 8);
                    snprintf(label, sizeof(label), "base %d: IHDR %s %u%s", b, field ? "height" : "width", sizes[v], fix ? "" : " (bad CRC)");
                    probe(f, n, 4, 4);
                    directed++;
                }
        static const uint8_t bytes[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 16, 255};
        for (int at = 24; at <= 28; at++)
            for (size_t v = 0; v < sizeof(bytes); v++)
                for (int fix = 0; fix < 2; fix++) {
                    RESET();
                    f[at] = bytes[v];
                    if (fix) fixCrc(f, n, 8);
                    snprintf(label, sizeof(label), "base %d: IHDR byte %d = %d%s", b, at, bytes[v], fix ? "" : " (bad CRC)");
                    probe(f, n, 4, 4);
                    directed++;
                }
        /* checksums: the stored path does not check them (pngfast.c); what SDL accepts must still be the image */
        size_t at[4] = {8, findChunk(f, n, "IDAT", 0), findChunk(f, n, "IEND", 0), SIZE_MAX};
        for (int c = 0; c < 4; c++) {
            RESET();
            if (c < 3) {
                if (at[c] == SIZE_MAX) die("no chunk");
                f[at[c] + 8 + get32(f + at[c])] ^= 0x01;
            } else {
                size_t idat = at[1];
                f[idat + 8 + get32(f + idat) - 1] ^= 0x01; /* the Adler-32's last byte */
                fixCrc(f, n, idat);
            }
            snprintf(label, sizeof(label), "base %d: %s", b, c == 0 ? "IHDR CRC" : c == 1 ? "IDAT CRC" : c == 2 ? "IEND CRC" : "Adler-32");
            put(f, n);
            directed++;
            ReadRes r = readPng(4, 4);
            if (b == 0) EXPECT(surfaceIs(r.s, &s) && r.d.storedOk == 1);
            else {
                EXPECT(r.d.sdl == 1);
                if (r.s != NULL) EXPECT(surfaceIs(r.s, &s));
                if (r.s != NULL) crcAcceptedSdl++;
                else crcRefusedSdl++;
            }
            readDone(&r);
            probe(f, n, 4, 4);
        }
#undef RESET
        free(f);
        free(p.p);
    }
}

static void chunks(void) {
    for (int b = 0; b < 4; b++) {
        Spec s = spec(8, 8, b == 3 ? 0 : 6, b);
        if (b == 3) s.comp = 0;
        s.split = 40;
        s.block = 50;
        Buf p;
        build(&p, &s);
        size_t n = p.n;
        uint8_t* f = malloc(n + 64);
        /* every length field of every chunk, CRC fixed or not */
        static const uint32_t lens[] = {0, 1, 12, 13, 14, 39, 41, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
        for (size_t pos = 8; pos + 12 <= n; pos += 12 + get32(p.p + pos))
            for (size_t v = 0; v < sizeof(lens) / sizeof(lens[0]); v++)
                for (int fix = 0; fix < 2; fix++) {
                    memcpy(f, p.p, n);
                    put32(f + pos, lens[v]);
                    if (fix) fixCrc(f, n, pos);
                    snprintf(label, sizeof(label), "base %d: chunk at %zu length %u%s", b, pos, lens[v], fix ? "" : " (bad CRC)");
                    probe(f, n, 4, 4);
                    directed++;
                }
        /* every byte boundary: a prefix of every length */
        for (size_t k = 0; k < n; k++) {
            snprintf(label, sizeof(label), "base %d: truncated to %zu of %zu", b, k, n);
            uint8_t* t = malloc(k ? k : 1);
            memcpy(t, p.p, k);
            probe(t, k, 4, 4);
            free(t);
            directed++;
        }
        /* a chunk dropped: each chunk in turn */
        for (size_t pos = 8; pos + 12 <= n; pos += 12 + get32(p.p + pos)) {
            size_t len = 12 + get32(p.p + pos);
            memcpy(f, p.p, pos);
            memcpy(f + pos, p.p + pos + len, n - pos - len);
            snprintf(label, sizeof(label), "base %d: chunk at %zu dropped", b, pos);
            probe(f, n - len, 4, 4);
            directed++;
        }
        free(f);
        free(p.p);
    }
    /* compressed-data boundaries: damaged stored blocks still reach SDL (texturePackReadPng tries it whatever
     * pngDecodeStored said); a stored block of the wrong LEN, NLEN, BTYPE 3 */
    Spec s = spec(8, 8, 6, 0);
    s.block = 100;
    Buf p;
    build(&p, &s);
    size_t idat = findChunk(p.p, p.n, "IDAT", 0);
    if (idat == SIZE_MAX) die("no IDAT");
    static const struct {
        size_t off;
        uint8_t x;
        const char* what;
    } hits[] = {{2, 0x06, "BTYPE 3"}, {3, 0x01, "LEN"}, {5, 0x01, "NLEN"}, {2, 0x01, "BFINAL cleared"},
                {0, 0x01, "zlib CMF"}, {1, 0x20, "zlib FDICT"}, {107, 0x06, "second block BTYPE 3"}};
    for (size_t i = 0; i < sizeof(hits) / sizeof(hits[0]); i++)
        for (int fix = 0; fix < 2; fix++) {
            uint8_t* f = malloc(p.n);
            memcpy(f, p.p, p.n);
            f[idat + 8 + hits[i].off] ^= hits[i].x;
            if (fix) fixCrc(f, p.n, idat);
            snprintf(label, sizeof(label), "stored blocks: %s%s", hits[i].what, fix ? "" : " (bad CRC)");
            put(f, p.n);
            directed++;
            ReadRes r = readPng(4, 4);
            EXPECT(r.d.stored == 1 && r.d.storedOk == 0 && r.d.sdl == 1);
            readDone(&r);
            probe(f, p.n, 4, 4);
            free(f);
        }
    free(p.p);
}

/* ---- the mutation campaign ------------------------------------------------------------------------ */

static uint64_t rngState;
static uint64_t rnd(void) { /* splitmix64 */
    uint64_t z = (rngState += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static size_t below(size_t n) { return n ? (size_t)(rnd() % n) : 0; }

#define MAX_MUTANT 65536

static void campaign(uint64_t seed, unsigned long iterations, unsigned long long* tried) {
    rngState = seed;
    enum { NB = 9 };
    static const int base[NB][4] = {/* w, h, type, comp */
                                    {8, 8, 6, 0}, {8, 8, 2, 0}, {8, 8, 6, 1}, {8, 8, 0, 1}, {8, 8, 3, 1},
                                    {8, 8, 6, 2}, {8, 8, 0, 0}, {8, 8, 4, 1}, {16, 16, 2, 1}};
    Buf png[NB];
    for (int i = 0; i < NB; i++) {
        Spec s = spec(base[i][0], base[i][1], base[i][2], base[i][3]);
        s.filter = i % 3;
        s.block = i & 1 ? 33 : 0;
        s.split = i % 3 == 2 ? 29 : 0;
        build(&png[i], &s);
    }
    uint8_t* m = malloc(MAX_MUTANT);
    if (m == NULL) die("out of memory");
    static const uint32_t magic[] = {0, 1, 2, 3, 4, 8, 13, 255, 256, 2047, 2048, 2049, 4096, 65535, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
    for (unsigned long it = 0; it < iterations; it++) {
        int b = (int)below(NB);
        size_t n = png[b].n;
        memcpy(m, png[b].p, n);
        int ops = 1 + (int)below(4), fixAll = (int)below(3) == 0;
        for (int o = 0; o < ops && n > 0; o++) {
            switch (below(10)) {
            case 0: m[below(n)] ^= (uint8_t)(1u << below(8)); break;
            case 1: m[below(n)] = (uint8_t)rnd(); break;
            case 2: m[below(n)] = (uint8_t)magic[below(8)]; break;
            case 3:
                if (n >= 4) put32(m + below(n - 3), magic[below(sizeof(magic) / sizeof(magic[0]))]);
                break;
            case 4: n = below(n + 1); break;
            case 5: { /* a range deleted */
                size_t at = below(n), k = 1 + below(n - at < 64 ? n - at : 64);
                memmove(m + at, m + at + k, n - at - k);
                n -= k;
                break;
            }
            case 6: { /* random bytes inserted */
                size_t at = below(n + 1), k = 1 + below(64);
                if (n + k > MAX_MUTANT) break;
                memmove(m + at + k, m + at, n - at);
                for (size_t i = 0; i < k; i++) m[at + i] = (uint8_t)rnd();
                n += k;
                break;
            }
            case 7: { /* a range repeated */
                size_t at = below(n), k = 1 + below(n - at < 256 ? n - at : 256);
                if (n + k > MAX_MUTANT) break;
                memmove(m + at + k, m + at, n - at);
                n += k;
                break;
            }
            case 8: /* IHDR's size */
                if (n >= 33) {
                    put32(m + 16 + 4 * below(2), (uint32_t)(below(3) ? 1 + below(40) : magic[below(sizeof(magic) / sizeof(magic[0]))]));
                    fixCrc(m, n, 8);
                }
                break;
            default: { /* a chunk's length */
                int nth = (int)below(4);
                size_t at = findChunk(m, n, nth == 0 ? "IHDR" : nth == 1 ? "IDAT" : nth == 2 ? "IEND" : "PLTE", 0);
                if (at != SIZE_MAX) put32(m + at, get32(m + at) + (uint32_t)below(5) - 2);
                break;
            }
            }
        }
        if (fixAll)
            for (size_t pos = 8; pos + 12 <= n && get32(m + pos) <= n - pos - 12; pos += 12 + get32(m + pos)) fixCrc(m, n, pos);
        int w = 4, h = 4;
        switch (below(4)) {
        case 0: w = 1 + (int)below(16), h = 1 + (int)below(16); break;
        case 1: w = h = 8; break;
        default: break;
        }
        snprintf(label, sizeof(label), "campaign seed 0x%llx iteration %lu (base %d, %zu bytes, texture %dx%d)",
                 (unsigned long long)seed, it, b, n, w, h);
        uint8_t* exact = malloc(n ? n : 1);
        memcpy(exact, m, n);
        probe(exact, n, w, h);
        free(exact);
        (*tried)++;
    }
    free(m);
    for (int i = 0; i < NB; i++) free(png[i].p);
}

/* ---- the driver's negative controls (built only with TEXTUREPNGFUZZ_CONTROL) ---------------------- */

static void control(void) {
#if TEXTUREPNGFUZZ_CONTROL
    Spec s = spec(8, 8, 6, 1);
    Buf f;
    build(&f, &s);
    put(f.p, f.n);
    snprintf(label, sizeof(label), "negative control %d", TEXTUREPNGFUZZ_CONTROL);
    DecRes d = decodeFile(4, 4, 0, 0);
    ReadRes r = readPng(4, 4);
    volatile int big = INT_MAX;
    switch (TEXTUREPNGFUZZ_CONTROL) {
    case 1: /* a read past decodeImage's RGBA */
        fprintf(stderr, "control: %d\n", d.dec.rgba[(size_t)8 * 8 * 4]);
        break;
    case 2: /* signed overflow */
        big = big + (int)f.n;
        break;
    case 3: /* a crash */
        abort();
    case 4: /* an expectation that fails */
        EXPECT(r.s == NULL);
        break;
    case 5: /* decodeImage's RGBA never freed */
        d.dec.rgba = NULL;
        break;
    case 6: /* never ends */
        fputs("texturepngfuzz: hang control entered\n", stderr);
        fflush(stderr);
        for (;;) big ^= 1;
    case 7: /* the SDL surface texturePackReadPng returned never destroyed (SDL's allocation, seen by LeakSanitizer) */
        r.s = NULL;
        break;
    }
    (void)big;
    readDone(&r);
    decDone(&d);
    free(f.p);
    curIn = NULL;
#endif
}

/* ---- pack.ini (xg-pj28): the texture pack's metadata reader, directed ----------------------------- */

/* metadata() as texturePackReload calls it: stats cleared and the options at their defaults first */
static Counts packIniRead(const char* scratch) {
    memset(&stats, 0, sizeof(stats));
    rectKeys = 1;
    packBytes = PACK_BYTES;
    cropLimit = CROP_BYTES;
    if (snprintf(dir, sizeof(dir), "%s", scratch) >= (int)sizeof(dir)) die("pack.ini directory path too long");
    Counts a = snap();
    metadata();
    return since(a);
}

/* ---- the other text readers (xg-pj28): rooms.txt, animated.txt, .pose, the sprite pack's pack.ini -- */

#define READER_SEED 0x706A3238u /* "pj28" */
#define READER_ROUNDS 1200      /* mutated inputs for each of the four readers */

static char readerDir[1024];
static unsigned long long readerCases;

/* a reader's file in the scratch directory; its text is what a sanitizer's report names (onDeath) */
static void textPath(char* out, size_t size, const char* name) {
    if (snprintf(out, size, "%s/%s", readerDir, name) >= (int)size) die("reader file path too long");
}
static void textPut(const char* name, const void* text, size_t n) {
    char path[sizeof(readerDir) + 64];
    textPath(path, sizeof(path), name);
    FILE* f = fopen(path, "wb");
    if (f == NULL || (n && fwrite(text, 1, n, f) != n) || fclose(f) != 0) die("cannot write a reader's file");
    curIn = text;
    curN = n;
}
static void textRemove(const char* name) {
    char path[sizeof(readerDir) + 64];
    textPath(path, sizeof(path), name);
    (void)remove(path);
    FILE* f = fopen(path, "rb");
    EXPECT(f == NULL);
    if (f != NULL) fclose(f);
}
static void bufText(Buf* b, const char* s) { bufPut(b, s, strlen(s)); }
static void bufFill(Buf* b, char c, size_t n) {
    bufRoom(b, n);
    memset(b->p + b->n, c, n);
    b->n += n;
}
static void bufDone(Buf* b) {
    curIn = NULL;
    free(b->p);
    memset(b, 0, sizeof(*b));
}
/* a fixture's four shapes on disk: LF or CRLF line ends (how & 1), the last line ended or not (how & 2) */
#define ENDINGS 4
static Buf textEnding(const char* text, int how) {
    Buf b = {0};
    size_t n = strlen(text);
    if ((how & 2) && n && text[n - 1] == '\n') n--;
    for (size_t i = 0; i < n; i++) {
        if ((how & 1) && text[i] == '\n') bufByte(&b, '\r');
        bufByte(&b, (uint8_t)text[i]);
    }
    return b;
}
static int lowestFd(void) { /* the same before and after the readers when each closed its file */
    int fd = open("/dev/null", O_RDONLY);
    if (fd < 0) die("cannot open /dev/null");
    close(fd);
    return fd;
}

/* rooms.txt: roomsRead over the file as it is, over stale state; whatever the input, only pages in limits */
typedef struct {
    int field, w, h, limit;
    uint64_t texel;
} RoomWant;
static void roomsRun(void) {
    memset(roomPages, 0x5A, sizeof(roomPages));
    roomCount = 3;
    roomField = 9;
    curFn = "roomsRead";
    roomsRead();
    curFn = NULL;
    readerCases++;
    EXPECT(roomField == -2 && roomCount >= 0 && roomCount <= ROOM_PAGES);
    for (int i = 0; i < roomCount; i++)
        EXPECT(roomPages[i].w >= 1 && roomPages[i].w <= 256 && roomPages[i].h >= 1 && roomPages[i].h <= 256 &&
               roomPages[i].limit >= 1 && roomPages[i].limit <= 256);
    if (roomCount < ROOM_PAGES) EXPECT(roomPages[roomCount].w == 0x5A5A5A5A); /* nothing written past the count */
}
static void roomsWant(const void* text, size_t n, const RoomWant* want, int count) {
    textPut("rooms.txt", text, n);
    roomsRun();
    EXPECT(roomCount == count);
    for (int i = 0; i < count && i < roomCount; i++)
        EXPECT(roomPages[i].field == want[i].field && roomPages[i].texel == want[i].texel && roomPages[i].w == want[i].w &&
               roomPages[i].h == want[i].h && roomPages[i].limit == want[i].limit);
}

static const char roomsFixture[] = "# field, texel key, width, height, colours\n"
                                   "\n"
                                   "5 0123456789abcdef 64 128 16\n"
                                   "5 FEDCBA9876543210 256 256 256\n"
                                   "   \t \n"
                                   "\t1024  2  16 8 256\n"
                                   "-1 3 1 1 1\n";
static const RoomWant roomsFixtureWant[] = {{5, 64, 128, 16, UINT64_C(0x0123456789ABCDEF)},
                                            {5, 256, 256, 256, UINT64_C(0xFEDCBA9876543210)},
                                            {1024, 16, 8, 256, 2},
                                            {-1, 1, 1, 1, 3}};

static void roomsDirected(void) {
    snprintf(label, sizeof(label), "rooms.txt absent");
    textRemove("rooms.txt");
    roomsRun();
    EXPECT(roomCount == 0);
    snprintf(label, sizeof(label), "rooms.txt empty");
    roomsWant("", 0, NULL, 0);
    for (int how = 0; how < ENDINGS; how++) {
        snprintf(label, sizeof(label), "rooms.txt fixture, line ends %d", how);
        Buf b = textEnding(roomsFixture, how);
        roomsWant(b.p, b.n, roomsFixtureWant, 4);
        bufDone(&b);
    }
    /* each line is skipped, and the good one after it is read */
    static const char* const bad[] = {
        "5 ab 0 64 16", "5 ab 64 0 16", "5 ab 64 64 0", "5 ab -64 64 16", "5 ab 64 -1 16", "5 ab 64 64 -16",
        "5 ab 257 64 16", "5 ab 64 257 16", "5 ab 64 64 257", "5 ab 2147483647 64 16", "5 ab 64 -2147483648 16",
        "5 ab 64 64 2147483647", "5 ab 64 64", "5 ab 64", "5 ab", "5", "x ab 64 64 16", "5 zz 64 64 16", "5 ab 64 64 x",
        "5,ab,64,64,16", "# 5 ab 64 64 16"};
    static const RoomWant good[] = {{6, 32, 16, 256, 0xCD}, {7, 1, 256, 1, 0xEF}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        snprintf(label, sizeof(label), "rooms.txt line '%s'", bad[i]);
        Buf b = {0};
        bufText(&b, bad[i]);
        bufText(&b, "\n6 cd 32 16 256\n");
        roomsWant(b.p, b.n, good, 1);
        bufDone(&b);
    }
    /* too large for int or for 64 bits: what the C library makes of them is its own, the limits hold (roomsRun) */
    static const char huge[] = "99999999999999999999 1 1 1 1\n5 fffffffffffffffffffff 64 64 16\n5 ab 4294967360 64 16\n"
                               "5 ab 64 99999999999999999999 16\n5 ab 64 64 -99999999999999999999\n6 cd 32 16 256\n";
    snprintf(label, sizeof(label), "rooms.txt numbers too large");
    textPut("rooms.txt", huge, sizeof(huge) - 1);
    roomsRun();
    EXPECT(roomCount >= 1 && roomPages[roomCount - 1].field == 6 && roomPages[roomCount - 1].texel == 0xCD);
    /* longer than the 160-byte line buffer, and to a byte around it: blanks after a page, junk before one */
    for (size_t len = 150; len <= 330; len += len < 170 ? 1 : 32) {
        snprintf(label, sizeof(label), "rooms.txt line of %zu bytes", len);
        Buf b = {0};
        bufText(&b, "6 cd 32 16 256");
        bufFill(&b, ' ', len - b.n);
        bufText(&b, "\n7 ef 1 256 1");
        roomsWant(b.p, b.n, good, 2);
        bufDone(&b);
        bufFill(&b, 'x', len);
        bufText(&b, "\n6 cd 32 16 256\n");
        roomsWant(b.p, b.n, good, 1);
        bufDone(&b);
    }
    /* the table's size exactly, and ten lines more */
    for (int lines = ROOM_PAGES; lines <= ROOM_PAGES + 10; lines += 10) {
        snprintf(label, sizeof(label), "rooms.txt of %d pages", lines);
        Buf b = {0};
        for (int i = 0; i < lines; i++) {
            char line[64];
            snprintf(line, sizeof(line), "%d %x %d 2 3\n", i, i + 1, i % 256 + 1);
            bufText(&b, line);
        }
        textPut("rooms.txt", b.p, b.n);
        roomsRun();
        EXPECT(roomCount == ROOM_PAGES);
        for (int i = 0; i < roomCount; i++)
            EXPECT(roomPages[i].field == i && roomPages[i].texel == (uint64_t)i + 1 && roomPages[i].w == i % 256 + 1 &&
                   roomPages[i].h == 2 && roomPages[i].limit == 3);
        bufDone(&b);
    }
}

/* animated.txt: animatedRead over the file as it is, then animStillKey on every shape it accepted, over
 * texels of exactly the shape's size: the key of the same texels with the region cleared and no region */
typedef struct {
    uint64_t key;
    int w, h, depth, n, r[3][4], rooms;
} AnimWant;
static unsigned long long animShapes;
static void animKey(const AnimShape* s) {
    size_t bpp = s->depth == 15 ? 2 : 1, row = (size_t)s->w * bpp, n = row * (size_t)s->h;
    uint8_t* t = malloc(n);
    uint8_t* cleared = malloc(n);
    if (t == NULL || cleared == NULL) die("out of memory");
    for (size_t i = 0; i < n; i++) t[i] = (uint8_t)((i * 37 + (i >> 8)) | 1);
    memcpy(cleared, t, n);
    DecodedTexture d;
    memset(&d, 0, sizeof(d));
    d.texels = t;
    curFn = "animStillKey";
    uint64_t key = animStillKey(&d, s);
    curFn = NULL;
    animShapes++;
    EXPECT(s->w >= 1 && s->w <= 256 && s->h >= 1 && s->h <= 256 && s->n >= 1 && s->n <= ANIM_RECTS);
    EXPECT(s->depth == 4 || s->depth == 8 || s->depth == 15);
    int inside = 1;
    for (int i = 0; i < s->n; i++)
        inside &= s->r[i][2] >= 1 && s->r[i][3] >= 1 && s->r[i][0] + s->r[i][2] <= s->w && s->r[i][1] + s->r[i][3] <= s->h;
    EXPECT(inside);
    if (inside) {
        for (int i = 0; i < s->n; i++)
            for (int y = 0; y < s->r[i][3]; y++)
                memset(cleared + (size_t)(s->r[i][1] + y) * row + s->r[i][0] * bpp, 0, s->r[i][2] * bpp);
        AnimShape whole = *s;
        whole.n = 0;
        EXPECT(animStillKey(&d, &whole) != key);
        d.texels = cleared;
        EXPECT(animStillKey(&d, &whole) == key);
    }
    free(t);
    free(cleared);
}
static void animRun(void) {
    curFn = "animatedRead";
    animatedRead();
    curFn = NULL;
    readerCases++;
    EXPECT(animPageCount >= 0 && (animPages != NULL) == (animPageCount > 0));
    for (int i = 0; i < animPageCount; i++) {
        EXPECT(animPages[i].rooms >= 0 && animPages[i].rooms <= roomCount);
        animKey(&animPages[i].shape);
    }
}
static void animWant(const void* text, size_t n, const AnimWant* want, int count) {
    textPut("animated.txt", text, n);
    animRun();
    EXPECT(animPageCount == count);
    for (int i = 0; i < count && i < animPageCount; i++) {
        const AnimShape* s = &animPages[i].shape;
        EXPECT(animPages[i].key == want[i].key && animPages[i].rooms == want[i].rooms);
        EXPECT(s->w == want[i].w && s->h == want[i].h && s->depth == want[i].depth && s->n == want[i].n);
        for (int k = 0; k < want[i].n && k < s->n; k++)
            for (int c = 0; c < 4; c++) EXPECT(s->r[k][c] == want[i].r[k][c]);
    }
}
/* one line's shape accepted (n rectangles) or refused, the good line after it read either way */
static void animLine(const char* line, int n) {
    snprintf(label, sizeof(label), "animated.txt line '%.100s'", line);
    Buf b = {0};
    bufText(&b, line);
    bufText(&b, "\nab 4 3 4 1,1,2,1\n");
    textPut("animated.txt", b.p, b.n);
    animRun();
    EXPECT(animPageCount == (n ? 2 : 1));
    if (n && animPageCount == 2) EXPECT(animPages[0].shape.n == n);
    if (animPageCount) EXPECT(animPages[animPageCount - 1].key == 0xAB && animPages[animPageCount - 1].shape.w == 4);
    bufDone(&b);
}

static const char animFixture[] = "# key, width, height, depth, rectangles\n"
                                  "\n"
                                  "0123456789abcdef 64 32 4 0,0,64,1 8,8,4,4\n"
                                  "   # an indented comment\n"
                                  "\tfedcba9876543210 256 16 8   0,0,256,16  \n"
                                  "2 16 8 15 15,7,1,1 0,0,1,8 3,2,5,4\n";
static const AnimWant animFixtureWant[] = {
    {UINT64_C(0x0123456789ABCDEF), 64, 32, 4, 2, {{0, 0, 64, 1}, {8, 8, 4, 4}}, 1},
    {UINT64_C(0xFEDCBA9876543210), 256, 16, 8, 1, {{0, 0, 256, 16}}, 1},
    {2, 16, 8, 15, 3, {{15, 7, 1, 1}, {0, 0, 1, 8}, {3, 2, 5, 4}}, 1}};

static void animDirected(void) {
    /* the rooms fixture names each of the three pages once */
    snprintf(label, sizeof(label), "animated.txt's rooms");
    roomsWant(roomsFixture, sizeof(roomsFixture) - 1, roomsFixtureWant, 4);
    snprintf(label, sizeof(label), "animated.txt absent");
    textRemove("animated.txt");
    animRun();
    EXPECT(animPageCount == 0);
    snprintf(label, sizeof(label), "animated.txt empty");
    animWant("", 0, NULL, 0);
    for (int how = 0; how < ENDINGS; how++) {
        snprintf(label, sizeof(label), "animated.txt fixture, line ends %d", how);
        Buf b = textEnding(animFixture, how);
        animWant(b.p, b.n, animFixtureWant, 3);
        bufDone(&b);
    }
    /* rectangles at the edge and one past it */
    static const char* const edge[] = {"0,0,64,32", "63,31,1,1", "63,0,1,32", "0,31,64,1", "0,0,1,1"};
    static const char* const past[] = {"64,0,1,1", "63,0,2,1", "0,0,65,1", "0,32,1,1", "0,31,1,2", "0,0,1,33",
                                       "-1,0,1,1", "0,-1,1,1", "0,0,0,1", "0,0,1,0", "0,0,-1,1", "0,0,1,-1",
                                       /* sums past INT_MAX, which wrap below the size */
                                       "2147483647,0,1,1", "1,0,2147483647,1", "0,2147483647,1,1", "0,1,1,2147483647",
                                       "2147483647,2147483647,2147483647,2147483647", "2147418113,0,65535,1",
                                       "-2147483648,0,1,1", "65536,0,1,1", "0,65536,1,1", "0,0,65537,1", "0,0,1,65537",
                                       /* not four numbers */
                                       "1,2,3", "1 2 3 4", "x", "0,0,1,1 x", "0,0,1,1 64,0,1,1", "0,0,1,1,0,0,1,1", ""};
    char line[1200];
    for (int depth = 4; depth <= 15; depth += depth == 4 ? 4 : 7) {
        for (size_t i = 0; i < sizeof(edge) / sizeof(edge[0]); i++) {
            snprintf(line, sizeof(line), "1 64 32 %d %s", depth, edge[i]);
            animLine(line, 1);
        }
        for (size_t i = 0; i < sizeof(past) / sizeof(past[0]); i++) {
            snprintf(line, sizeof(line), "1 64 32 %d %s", depth, past[i]);
            animLine(line, 0);
        }
    }
    /* the page's own size and depth */
    animLine("1 256 256 15 255,255,1,1 0,0,256,1", 2);
    animLine("1 1 1 4 0,0,1,1", 1);
    static const char* const bad[] = {"1 0 32 4 0,0,1,1", "1 64 0 4 0,0,1,1", "1 257 32 4 0,0,1,1", "1 64 257 4 0,0,1,1",
                                      "1 -64 32 4 0,0,1,1", "1 64 -32 4 0,0,1,1", "1 64 32 0 0,0,1,1", "1 64 32 1 0,0,1,1",
                                      "1 64 32 16 0,0,1,1", "1 64 32 -4 0,0,1,1", "1 64 32 24 0,0,1,1", "1 64 32", "1 64", "1",
                                      "zz 64 32 4 0,0,1,1", "1 2147483647 2147483647 4 0,0,1,1"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) animLine(bad[i], 0);
    /* ANIM_RECTS rectangles, and one more */
    for (int rects = ANIM_RECTS; rects <= ANIM_RECTS + 1; rects++) {
        size_t n = (size_t)snprintf(line, sizeof(line), "1 256 256 8");
        for (int i = 0; i < rects; i++) n += (size_t)snprintf(line + n, sizeof(line) - n, " %d,%d,2,3", i * 3, i * 2);
        animLine(line, rects == ANIM_RECTS ? ANIM_RECTS : 0);
    }
    /* longer than the 4096-byte line buffer, and to a byte around it */
    static const AnimWant good[] = {{0xAB, 4, 3, 4, 1, {{1, 1, 2, 1}}, 0}, {0xCD, 2, 2, 15, 1, {{0, 1, 1, 1}}, 0}};
    for (size_t len = 4090; len <= 12300; len += len < 4100 ? 1 : 2050) {
        snprintf(label, sizeof(label), "animated.txt line of %zu bytes", len);
        Buf b = {0};
        bufText(&b, "ab 4 3 4 1,1,2,1");
        bufFill(&b, ' ', len - b.n);
        bufText(&b, "\ncd 2 2 15 0,1,1,1");
        animWant(b.p, b.n, good, 2);
        bufDone(&b);
        bufFill(&b, 'x', len);
        bufText(&b, "\nab 4 3 4 1,1,2,1\n");
        animWant(b.p, b.n, good, 1);
        bufDone(&b);
    }
    /* more pages than the table's first size */
    snprintf(label, sizeof(label), "animated.txt of 200 pages");
    Buf b = {0};
    for (int i = 0; i < 200; i++) {
        snprintf(line, sizeof(line), "%x 8 8 4 %d,%d,1,1\n", i + 100, i % 8, i / 8 % 8);
        bufText(&b, line);
    }
    textPut("animated.txt", b.p, b.n);
    animRun();
    EXPECT(animPageCount == 200);
    for (int i = 0; i < animPageCount; i++)
        EXPECT(animPages[i].key == (uint64_t)i + 100 && animPages[i].shape.r[0][0] == i % 8 && animPages[i].shape.r[0][1] == i / 8 % 8);
    bufDone(&b);
}

/* poses/<key>.pose and its <key>.indices.png: poseRead over the files as they are */
#define POSE_TEST_KEY "0123456789abcdef"
#define POSE_TEXT "poses/" POSE_TEST_KEY ".pose"
#define POSE_IMAGE "poses/" POSE_TEST_KEY ".indices.png"
static unsigned long long posesLoaded, posesRefused;
static PoseRead poseRun(void) {
    PoseRead r;
    memset(&r, 0xA5, sizeof(r));
    Counts a = snap();
    curFn = "poseRead";
    poseRead(UINT64_C(0x0123456789ABCDEF), &r);
    curFn = NULL;
    Counts d = since(a);
    readerCases++;
    streamsClosed(&d);
    if (r.status == 1) {
        posesLoaded++;
        EXPECT(r.pose.w >= 1 && r.pose.w <= 256 && r.pose.h >= 1 && r.pose.h <= 256 && r.pose.scale >= 1 && r.pose.scale <= 8);
        EXPECT(r.indices != NULL && r.pose.indices == r.indices);
        for (size_t i = 0; r.indices != NULL && i < (size_t)r.pose.w * r.pose.h * r.pose.scale * r.pose.scale; i++)
            if (r.indices[i] >= 16) {
                EXPECT(!"a pose index at or above 16");
                break;
            }
        for (int i = 0; i < 3; i++) /* false for a NaN too */
            EXPECT(r.pose.a[i] >= -65536 && r.pose.a[i] <= 65536 && r.pose.b[i] >= -65536 && r.pose.b[i] <= 65536);
    } else {
        posesRefused += r.status == -1;
        EXPECT((r.status == 0 || r.status == -1) && r.indices == NULL && r.pose.indices == NULL);
    }
    return r;
}
static void poseImage(const Spec* s) {
    Buf f;
    build(&f, s);
    textPut(POSE_IMAGE, f.p, f.n);
    bufDone(&f);
}
static int poseStatus(const char* text) {
    textPut(POSE_TEXT, text, strlen(text));
    PoseRead r = poseRun();
    free(r.indices);
    curIn = NULL;
    return r.status;
}
/* a 4x3 pose's 2x index map: grey RGBA (kind 6), or compressed greyscale (kind 0) */
static Spec poseSpec(int w, int h, int type) {
    Spec s = spec(w, h, type, type == 0);
    s.grey = 1;
    s.mod = 16;
    return s;
}

static const char poseFixture[] = "# a comment\n"
                                  "\n"
                                  "size 4 3\n"
                                  "scale 2\n"
                                  "quad -1.5000 -2.2500 2.5000 -2.2500 -1.5000 0.7500\n";
#define POSE_QUAD "quad -1 -2 3 -2 -1 1\n"

static void poseDirected(void) {
    static const float a[3] = {-1.5f, 2.5f, -1.5f}, b[3] = {-2.25f, -2.25f, 0.75f};
    Spec s = poseSpec(8, 6, 6);
    snprintf(label, sizeof(label), ".pose absent");
    textRemove(POSE_TEXT);
    poseImage(&s);
    EXPECT(poseRun().status == 0);
    for (int type = 6; type >= 0; type -= 6)
        for (int how = 0; how < ENDINGS; how++) {
            snprintf(label, sizeof(label), ".pose fixture, line ends %d, image type %d", how, type);
            s = poseSpec(8, 6, type);
            poseImage(&s);
            Buf t = textEnding(poseFixture, how);
            textPut(POSE_TEXT, t.p, t.n);
            PoseRead r = poseRun();
            EXPECT(r.status == 1 && r.pose.w == 4 && r.pose.h == 3 && r.pose.scale == 2);
            EXPECT(memcmp(r.pose.a, a, sizeof(a)) == 0 && memcmp(r.pose.b, b, sizeof(b)) == 0);
            EXPECT(r.status == 1 && indicesAre(r.indices, &s));
            free(r.indices);
            bufDone(&t);
        }
    /* with the good image there, the text alone decides */
    static const char* const bad[] = {
        "", "size 4 3\n", POSE_QUAD, "size 0 3\n" POSE_QUAD, "size 4 0\n" POSE_QUAD, "size 257 3\n" POSE_QUAD,
        "size 4 257\n" POSE_QUAD, "size -4 3\n" POSE_QUAD, "size 4 -3\n" POSE_QUAD, "size 2147483647 3\n" POSE_QUAD,
        "size 4 -2147483648\n" POSE_QUAD, "size 4\n" POSE_QUAD, "size\n" POSE_QUAD, "size a b\n" POSE_QUAD,
        "size 5 3\n" POSE_QUAD, "size 4 3\nquad -1 -2 3 -2 -1\n", "size 4 3\nquad\n", "size 4 3\nquad a b c d e f\n",
        /* a later line that is cut short still replaces what it holds */
        "size 4 3\n" POSE_QUAD "size 300\n", "size 4 3\n" POSE_QUAD "quad nan\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        snprintf(label, sizeof(label), ".pose refused, text %zu", i);
        EXPECT(poseStatus(bad[i]) == -1);
    }
    /* each corner number: refused when not finite or past 65536 texels, taken up to there */
    static const struct {
        const char* number;
        int status;
    } corner[] = {{"nan", -1}, {"-nan", -1}, {"inf", -1}, {"-inf", -1}, {"infinity", -1}, {"1e39", -1}, {"-1e39", -1},
                  {"3e38", -1}, {"-3e38", -1}, {"1e30", -1}, {"2147483648", -1}, {"65537", -1}, {"-65537", -1},
                  {"65536", 1}, {"-65536", 1}, {"256.5", 1}, {"0", 1}, {"-0", 1}, {"1e-50", 1}, {"1e2", 1}};
    for (size_t i = 0; i < sizeof(corner) / sizeof(corner[0]); i++)
        for (int at = 0; at < 6; at++) {
            char text[160];
            size_t n = (size_t)snprintf(text, sizeof(text), "size 4 3\nquad");
            for (int k = 0; k < 6; k++) n += (size_t)snprintf(text + n, sizeof(text) - n, " %s", k == at ? corner[i].number : "1");
            snprintf(label, sizeof(label), ".pose corner number %d %s", at, corner[i].number);
            EXPECT(poseStatus(text) == corner[i].status);
        }
    /* longer than the 160-byte line buffer, and to a byte around it */
    for (size_t len = 156; len <= 420; len += len < 164 ? 1 : 64) {
        snprintf(label, sizeof(label), ".pose line of %zu bytes", len);
        Buf t = {0};
        bufFill(&t, 'x', len);
        size_t from = t.n + 1;
        bufText(&t, "\nsize 4 3");
        bufFill(&t, ' ', from + len - t.n);
        bufText(&t, "\n" POSE_QUAD);
        bufByte(&t, 0);
        EXPECT(poseStatus((const char*)t.p) == 1);
        bufDone(&t);
    }
    /* the image: missing, of another size, an index past 15, not grey, 256 texels a side */
    snprintf(label, sizeof(label), ".pose without its image");
    textRemove(POSE_IMAGE);
    EXPECT(poseStatus(poseFixture) == -1);
    static const struct {
        int w, h, type, pokeC, pokeV, status;
        const char *text, *what;
    } image[] = {{8, 7, 6, 0, -1, -1, poseFixture, "another size"},
                 {36, 27, 6, 0, -1, -1, poseFixture, "scale 9"},
                 {32, 24, 6, 0, -1, 1, poseFixture, "scale 8"},
                 {8, 6, 0, 0, 16, -1, poseFixture, "an index 16"},
                 {8, 6, 0, 0, 15, 1, poseFixture, "an index 15"},
                 {8, 6, 6, 1, 1, -1, poseFixture, "one unequal green"},
                 {8, 6, 6, 3, 254, -1, poseFixture, "one alpha 254"},
                 {256, 1, 6, 0, -1, 1, "size 256 1\n" POSE_QUAD, "256 wide"},
                 {1, 256, 6, 0, -1, 1, "size 1 256\n" POSE_QUAD, "256 high"}};
    for (size_t i = 0; i < sizeof(image) / sizeof(image[0]); i++) {
        snprintf(label, sizeof(label), ".pose image: %s", image[i].what);
        s = poseSpec(image[i].w, image[i].h, image[i].type);
        s.pokeX = 0, s.pokeY = 1, s.pokeC = image[i].pokeC, s.pokeV = image[i].pokeV;
        poseImage(&s);
        EXPECT(poseStatus(image[i].text) == image[i].status);
    }
    snprintf(label, sizeof(label), ".pose image: not a PNG");
    textPut(POSE_IMAGE, poseFixture, sizeof(poseFixture) - 1);
    EXPECT(poseStatus(poseFixture) == -1);
}

/* the sprite pack's pack.ini: spriteMetadata as texturePackReload calls it, the default budget first; the MB */
static size_t spriteRun(const void* text, size_t n) {
    textPut("pack.ini", text, n);
    poseLimit = POSE_BYTES;
    curFn = "spriteMetadata";
    spriteMetadata();
    curFn = NULL;
    readerCases++;
    EXPECT(poseLimit >= (size_t)64 << 20 && poseLimit <= (size_t)4096 << 20 && poseLimit % (1u << 20) == 0);
    return poseLimit >> 20;
}

static const char spriteFixture[] = "# cache_mb = 100\n"
                                    "; cache_mb = 101\n"
                                    "\n"
                                    "name = Directed sprites\n"
                                    "a line without an equals sign\n"
                                    "\tcache_mb \t=  768 \t\n";

static void spriteDirected(void) {
    snprintf(label, sizeof(label), "sprite pack.ini absent");
    textRemove("pack.ini");
    poseLimit = POSE_BYTES;
    spriteMetadata();
    readerCases++;
    EXPECT(poseLimit == POSE_BYTES);
    static const struct {
        const char* text;
        size_t mb;
    } ini[] = {{"", 512}, {spriteFixture, 768}, {"cache_mb=63\n", 64}, {"cache_mb=64\n", 64}, {"cache_mb=65\n", 65},
               {"cache_mb=1000\n", 1000}, {"cache_mb=4095\n", 4095}, {"cache_mb=4096\n", 4096}, {"cache_mb=4097\n", 4096},
               {"cache_mb=0\n", 64}, {"cache_mb=-5\n", 64}, {"cache_mb=many\n", 64}, {"cache_mb=\n", 64},
               {"cache_mb=128 MB\n", 128}, {"cache_mb=2147483648\n", 4096}, {"cache_mb=99999999999999999999\n", 4096},
               {"cache_mb=-99999999999999999999\n", 64}, {"cache_mb=100\ncache_mb=200\n", 200}, {"cache_mb\n", 512},
               {"=100\n", 512}, {"cache_mbs=100\n", 512}, {"Cache_MB=100\n", 512}, {"cache_mb=100=200\n", 100}};
    for (size_t i = 0; i < sizeof(ini) / sizeof(ini[0]); i++)
        for (int how = 0; how < ENDINGS; how++) {
            snprintf(label, sizeof(label), "sprite pack.ini text %zu, line ends %d", i, how);
            Buf b = textEnding(ini[i].text, how);
            EXPECT(spriteRun(b.p, b.n) == ini[i].mb);
            bufDone(&b);
        }
    /* longer than the 256-byte line buffer, and to a byte around it */
    for (size_t len = 250; len <= 800; len += len < 260 ? 1 : 128) {
        snprintf(label, sizeof(label), "sprite pack.ini line of %zu bytes", len);
        Buf b = {0};
        bufText(&b, "cache_mb=100");
        bufFill(&b, ' ', len - b.n);
        bufText(&b, "\nname=x\n");
        EXPECT(spriteRun(b.p, b.n) == 100);
        bufDone(&b);
        bufFill(&b, 'x', len);
        bufText(&b, "=1\ncache_mb=100\n");
        EXPECT(spriteRun(b.p, b.n) == 100);
        bufDone(&b);
    }
}

/* the four fixtures damaged, from a fixed seed: only the limits each reader promises */
static void bufSplice(Buf* b, size_t at, size_t drop, const char* in, size_t n) {
    bufRoom(b, n);
    memmove(b->p + at + n, b->p + at + drop, b->n - at - drop);
    if (n) memcpy(b->p + at, in, n);
    b->n = b->n - drop + n;
}
static void textMutate(Buf* b, const char* base) {
    static const char* const tokens[] = {"0", "-1", "1", "2", "4", "8", "15", "16", "64", "255", "256", "257", "4096", "65535",
                                         "65536", "2147483647", "-2147483648", "4294967296", "99999999999999999999",
                                         "-99999999999999999999", "nan", "inf", "-inf", "1e39", "0x10", "#", ";", "=", ",",
                                         "\r", "\n", " ", "\t"};
    static char run[5000];
    b->n = 0;
    bufText(b, base);
    for (int ops = 1 + (int)below(4); ops > 0 && b->n > 0; ops--) {
        size_t at = below(b->n);
        const char* token = tokens[below(sizeof(tokens) / sizeof(tokens[0]))];
        switch (below(8)) {
        case 0: b->p[at] ^= (uint8_t)(1u << below(8)); break;
        case 1: b->p[at] = (uint8_t)rnd(); break;
        case 2: b->n = at; break;
        case 3: { /* a range deleted */
            size_t left = b->n - at;
            bufSplice(b, at, 1 + below(left < 40 ? left : 40), NULL, 0);
            break;
        }
        case 4: { /* a number replaced */
            while (at < b->n && !isxdigit(b->p[at])) at++;
            size_t end = at;
            while (end < b->n && (isxdigit(b->p[end]) || b->p[end] == '.')) end++;
            bufSplice(b, at, end - at, token, strlen(token));
            break;
        }
        case 5: bufSplice(b, at, 0, token, strlen(token)); break;
        case 6: { /* a run past the line buffers */
            size_t n = 1 + below(below(2) ? sizeof(run) : 300);
            memset(run, " 0x9"[below(4)], n);
            bufSplice(b, at, 0, run, n);
            break;
        }
        default: { /* a range repeated */
            size_t n = 1 + below(b->n - at < 200 ? b->n - at : 200);
            memcpy(run, b->p + at, n);
            bufSplice(b, at, 0, run, n);
            break;
        }
        }
    }
}
static void readersMutated(void) {
    static const char* const names[4] = {"rooms.txt", "animated.txt", POSE_TEXT, "pack.ini"};
    static const char* const bases[4] = {roomsFixture, animFixture, poseFixture, spriteFixture};
    unsigned long long pages = 0, shapes = animShapes, loadedPoses = posesLoaded, refusedPoses = posesRefused;
    Spec s = poseSpec(8, 6, 6);
    poseImage(&s);
    rngState = READER_SEED;
    Buf m = {0};
    for (int round = 0; round < READER_ROUNDS; round++)
        for (int k = 0; k < 4; k++) {
            textMutate(&m, bases[k]);
            snprintf(label, sizeof(label), "%s mutated, seed 0x%x round %d (%zu bytes)", names[k], READER_SEED, round, m.n);
            if (k == 3) {
                spriteRun(m.p, m.n);
                continue;
            }
            textPut(names[k], m.p, m.n);
            if (k == 0) {
                roomsRun();
                pages += (unsigned long long)roomCount;
            } else if (k == 1) {
                animRun();
            } else {
                PoseRead r = poseRun();
                EXPECT(r.status != 0);
                free(r.indices);
            }
        }
    bufDone(&m);
    shapes = animShapes - shapes;
    loadedPoses = posesLoaded - loadedPoses;
    refusedPoses = posesRefused - refusedPoses;
    snprintf(label, sizeof(label), "mutated readers' totals");
    EXPECT(pages > 0 && shapes > 0 && loadedPoses > 0 && refusedPoses > 0); /* both answers were reached */
    printf("texturepngfuzz: text readers mutated: seed 0x%x, %d inputs; rooms.txt pages %llu, animated.txt shapes %llu, "
           "poses %llu loaded and %llu refused\n",
           READER_SEED, READER_ROUNDS * 4, pages, shapes, loadedPoses, refusedPoses);
}

/* every reader of the texture and sprite packs' text files but metadata(), in the same scratch directory */
static void textReadersDirected(const char* scratch) {
    if (snprintf(readerDir, sizeof(readerDir), "%s", scratch) >= (int)sizeof(readerDir)) die("reader directory path too long");
    snprintf(dir, sizeof(dir), "%s", readerDir);
    snprintf(spriteRoot, sizeof(spriteRoot), "%s", readerDir);
    snprintf(spriteDir, sizeof(spriteDir), "%s", readerDir);
    char path[sizeof(readerDir) + 64];
    textPath(path, sizeof(path), "poses");
    if (!SDL_CreateDirectory(path)) die("cannot make the poses directory");
    int fd = lowestFd();
    roomsDirected();
    animDirected();
    poseDirected();
    spriteDirected();
    unsigned long long fixed = readerCases;
    readersMutated();
    snprintf(label, sizeof(label), "text readers' files closed");
    EXPECT(lowestFd() == fd);
    animatedFree();
    roomCount = 0;
    roomField = -2;
    poseLimit = POSE_BYTES;
    dir[0] = spriteRoot[0] = spriteDir[0] = 0;
    printf("texturepngfuzz: text readers directed: rooms.txt, animated.txt, .pose, sprite pack.ini: %llu cases, "
           "%llu animated shapes keyed, %d failure(s)\n",
           fixed, animShapes, failures);
}

/* SCRATCH is a fresh empty directory: first no pack.ini, then one fixed fixture, then the other text readers */
static int packIniDirected(const char* scratch) {
    char path[sizeof(dir) + 32];
    if (snprintf(path, sizeof(path), "%s/pack.ini", scratch) >= (int)sizeof(path)) die("pack.ini path too long");

    snprintf(label, sizeof(label), "pack.ini absent");
    FILE* probeFile = fopen(path, "rb");
    EXPECT(probeFile == NULL);
    if (probeFile != NULL) fclose(probeFile);
    Counts d = packIniRead(scratch);
    EXPECT(d.open == 0 && d.close == 0);
    EXPECT(stats.name[0] == 0 && stats.author[0] == 0 && stats.message[0] == 0);
    EXPECT(rectKeys == 1 && packBytes == PACK_BYTES && cropLimit == CROP_BYTES);

    /* spaces and tabs around keys and values, a blank line, both comment styles (one holding an '='),
     * an unknown key, a line with no '=', and a last line with no newline */
    static const char fixture[] = "\n"
                                  "  # name = commented out\n"
                                  "; author = commented out\n"
                                  "name =  Directed Test Pack \t\n"
                                  "unknown_key = 7\n"
                                  "a line without an equals sign\n"
                                  "   \t \n"
                                  "\tauthor\t=\tA. Tester  ";
    FILE* f = fopen(path, "wb");
    if (f == NULL || fwrite(fixture, 1, sizeof(fixture) - 1, f) != sizeof(fixture) - 1 || fclose(f) != 0)
        die("cannot write pack.ini");
    snprintf(label, sizeof(label), "pack.ini fixture");
    d = packIniRead(scratch);
    EXPECT(d.open == 1 && d.close == 1);
    EXPECT(strcmp(stats.name, "Directed Test Pack") == 0);
    EXPECT(strcmp(stats.author, "A. Tester") == 0);
    EXPECT(stats.message[0] == 0);
    EXPECT(rectKeys == 1 && packBytes == PACK_BYTES && cropLimit == CROP_BYTES);
    if (remove(path) != 0) die("cannot remove pack.ini");

    printf("texturepngfuzz: pack.ini directed: absent file and fixture checked, %d failure(s)\n", failures);
    textReadersDirected(scratch);
    if (failures) {
        printf("texturepngfuzz: FAIL, %d expectation(s)\n", failures);
        return 1;
    }
    printf("texturepngfuzz: pack.ini directed PASS (%s)\n", FUZZ_VERSION);
    printf("texturepngfuzz: PASS\n");
    return 0;
}

/* ---- main ---------------------------------------------------------------------------------------- */

static void setDir(const char* dir) {
    if (snprintf(filePath, sizeof(filePath), "%s/case.png", dir) >= (int)sizeof(filePath)) die("directory path too long");
}

static int replay(const char* path, int w, int h) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) die("cannot open the replay file");
    Buf b = {0};
    uint8_t chunk[4096];
    size_t k;
    while ((k = fread(chunk, 1, sizeof(chunk), f)) > 0 && b.n <= BEETLE_PNG_BYTES) bufPut(&b, chunk, k);
    fclose(f);
    snprintf(label, sizeof(label), "replay %s at %dx%d", path, w, h);
    put(b.p, b.n);
    ReadRes r = readPng(w, h);
    printf("texturePackReadPng: %s (scale %d; pngDecodeStored %llu, SDL_LoadPNG_IO %llu)\n", r.s ? "decoded" : "NULL",
           r.s ? r.scale : 0, r.d.stored, r.d.sdl);
    readDone(&r);
    for (int kind = 0; kind < 3; kind++) {
        DecRes d = decodeFile(w, h, kind == 2 ? BEETLE_KIND : kind, 256);
        printf("decodeImage %s: %s (scale %d)\n", kind == 0 ? "RGBA" : kind == 1 ? "index map" : "Beetle", d.ok ? "decoded" : "0",
               d.ok ? d.dec.scale : 0);
        decDone(&d);
    }
    curIn = NULL;
    free(b.p);
    printf("texturepngfuzz: replay %s, %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    __sanitizer_set_death_callback(onDeath);
    setvbuf(stdout, NULL, _IOLBF, 0); /* what ran is still printed when a sanitizer stops the run */
    crcInit();
    if (argc == 3 && strcmp(argv[1], "pack-ini") == 0) return packIniDirected(argv[2]); /* before any PNG setup */
    if (argc == 6 && strcmp(argv[1], "replay") == 0) {
        setDir(argv[3]);
        int w = atoi(argv[4]), h = atoi(argv[5]);
        if (w < 1 || h < 1 || w > 4096 || h > 4096) die("replay texture size 1..4096");
        return replay(argv[2], w, h);
    }
    if (argc != 5) {
        fprintf(stderr, "usage: texturepngfuzz SEED ITERATIONS DIR REPRO | texturepngfuzz replay FILE DIR W H\n");
        return 2;
    }
    uint64_t seed = strtoull(argv[1], NULL, 0);
    unsigned long iterations = strtoul(argv[2], NULL, 0);
    setDir(argv[3]);
    reproPath = argv[4];
    if (iterations > 200000ul) die("at most 200000 iterations");
    int v = SDL_GetVersion();
    printf("texturepngfuzz: SDL headers %d.%d.%d, library %d.%d.%d (%s)\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
           SDL_MICRO_VERSION, SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v), SDL_GetRevision());
    Dl_info lib;
    if (dladdr((void*)SDL_GetVersion, &lib) && lib.dli_fname != NULL) printf("texturepngfuzz: SDL library file %s\n", lib.dli_fname);
#if !SDL_VERSION_ATLEAST(3, 4, 0)
    die("SDL older than 3.4: texture_pack.c has no SDL_LoadPNG_IO fallback to test");
#endif
    control();
#if TEXTUREPNGFUZZ_CONTROL
    printf("texturepngfuzz: %s\n", failures ? "FAIL" : "PASS"); /* a control's defect must be caught by now or at exit */
    return failures ? 1 : 0;
#endif
    validImages();
    indexMaps();
    unsigned long long validDirected = directed;
    limits();
    headers();
    chunks();
    oversized();
    unsigned long long directedCalls = callsRead + callsImage + callsIndex + callsBeetle, tried = 0;
    campaign(seed, iterations, &tried);
    printf("texturepngfuzz: version %s (shared PC code; no game engine runs)\n", FUZZ_VERSION);
    printf("texturepngfuzz: directed %llu cases (%llu valid-image cases), %llu calls; campaign seed 0x%llx, %lu iterations, %llu inputs\n",
           directed, validDirected, directedCalls, (unsigned long long)seed, iterations, tried);
    printf("texturepngfuzz: calls texturePackReadPng %llu (%llu decoded), decodeImage RGBA %llu, index map %llu, Beetle %llu\n",
           callsRead, decodedRead, callsImage, callsIndex, callsBeetle);
    printf("texturepngfuzz: decoders pngDecodeStored %llu (%llu decoded), pngDecodeStoredGray %llu (%llu decoded), "
           "SDL_LoadPNG_IO %llu (%llu decoded); streams opened %llu, closed by the caller %llu, by SDL_LoadPNG_IO %llu\n",
           nStored, nStoredOk, nGray, nGrayOk, nSdl, nSdlOk, nOpen, nClose, nSdl);
    printf("texturepngfuzz: valid images checked pixel for pixel via the stored path %llu, the grey index path %llu, "
           "SDL %llu; SDL on damaged checksums: %llu accepted (as the image), %llu refused\n",
           viaStored, viaGray, viaSdl, crcAcceptedSdl, crcRefusedSdl);
    printf("texturepngfuzz: caps (each exact limit decoded, one past refused): texturePackReadPng PNG_BYTES %u bytes "
           "(+1 never opened), side 2048 each axis stored and SDL (2049 and 2056 never decoded), PNG_PIXELS %u at "
           "2048x2048 stored and SDL (one past it is past the side cap too), scale 1..8 (9, another aspect, not a "
           "multiple, zero size never decoded); decodeImage index map PNG_BYTES (+1 never read), "
           "pngDecodeStoredGray side 2048, index limit - 1 kept and limit refused; decodeBeetle BEETLE_PNG_BYTES %u "
           "(+1 never opened), scales 3 and 32 refused before SDL, 16 halved to 8, side 4096 (4097 refused), "
           "4M pixels (4M + 2048 refused at 1x, halved from 2x)\n",
           PNG_BYTES, PNG_PIXELS, BEETLE_PNG_BYTES);
    EXPECT(viaStored > 0 && viaGray > 0 && viaSdl > 0 && nSdlOk > 0);
    if (failures) {
        printf("texturepngfuzz: FAIL, %d expectation(s)\n", failures);
        return 1;
    }
    printf("texturepngfuzz: PASS\n");
    return 0;
}
