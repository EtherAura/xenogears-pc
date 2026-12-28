/* A made-up program, its memory and the public stream formats around it. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "system/ps1addr.h"
#include "system/ps1unpack.h"

static int checks;
#include "test/check.h"

enum { HEADER = 2048, PROGRAM = 4096, EXE = HEADER + PROGRAM, LOAD = 0x16000, LEAD = 319 };
enum Kind { GZIP, ZLIB, ZSTD, NO_SIZE };
static const char* const kinds[] = {"gzip", "zlib", "Zstandard", "Zstandard"};
static const char unknown[] = "This save state is packed in a way the port does not know.";
#ifdef VERSION_JP
static const char serial[] = "SLUS_006.64";
static const char otherRelease[] = "This is a US save state (SLUS_006.64).";
#else
static const char serial[] = "SLPS_011.60";
static const char otherRelease[] = "This is a Japanese save state (SLPS_011.60).";
#endif

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void append(Ps1StateBytes* file, const void* src, size_t n) {
    if (!n) return;
    uint8_t* p = realloc(file->data, file->size + n);
    if (!p) abort();
    file->data = p;
    if (src) memcpy(p + file->size, src, n);
    else memset(p + file->size, 0, n);
    file->size += n;
}

/* The short program fits in one stored or raw block, so a probe of the
 * packed bytes alone can be misleading. Optionally compress one zero. */
static Ps1StateBytes packBlocks(enum Kind kind, const uint8_t* data, size_t size, size_t prefix,
                                size_t compressedAt) {
    Ps1StateBytes file = {0};
    append(&file, NULL, prefix);
    const uint8_t gzip[] = {31, 139, 8, 0, 0, 0, 0, 0, 0, 255};
    const uint8_t zlib[] = {0x78, 1};
    uint8_t zstd[] = {0x28, 0xB5, 0x2F, 0xFD, 0, 0x38, 0, 0, 0};
    if (kind == GZIP) append(&file, gzip, sizeof gzip);
    else if (kind == ZLIB) append(&file, zlib, sizeof zlib);
    else if (kind == NO_SIZE) append(&file, zstd, 6);
    else {
        zstd[4] = 0xA0;
        put32(zstd + 5, (uint32_t)size);
        append(&file, zstd, sizeof zstd);
    }
    for (size_t i = 0; i < size;) {
        if (i == compressedAt) {
            if (data[i++] != 0) abort();
            if (kind == GZIP || kind == ZLIB) {
                /* Non-final fixed block, literal zero, end code (18 bits).
                 * The next stored block's three zero bits share the last byte. */
                const uint8_t fixed[] = {0x62, 0};
                append(&file, fixed, sizeof fixed);
            } else {
                /* A compressed block with one raw literal and no sequences. */
                const uint8_t compressed[] = {28, 0, 0, 8, 0, 0};
                append(&file, compressed, sizeof compressed);
            }
        }
        uint32_t n = size - i > 65535 ? 65535 : (uint32_t)(size - i);
        uint8_t header[5] = {i + n == size};
        if (kind == GZIP || kind == ZLIB) {
            put32(header + 1, n | (~n << 16));
            append(&file, header, 5);
        } else {
            put32(header, (n << 3) | header[0]);
            append(&file, header, 3);
        }
        append(&file, data + i, n);
        i += n;
    }
    if (kind == GZIP) {
        uint8_t trailer[8];
        put32(trailer, SDL_crc32(0, data, size));
        put32(trailer + 4, (uint32_t)size);
        append(&file, trailer, sizeof trailer);
    } else if (kind == ZLIB) {
        uint32_t a = 1, b = 0;
        for (size_t i = 0; i < size; i++) {
            a = (a + data[i]) % 65521;
            b = (b + a) % 65521;
        }
        uint8_t trailer[] = {b >> 8, b, a >> 8, a};
        append(&file, trailer, sizeof trailer);
    }
    return file;
}

static Ps1StateBytes pack(enum Kind kind, const uint8_t* data, size_t size, size_t prefix) {
    return packBlocks(kind, data, size, prefix, size);
}

static int found(const Ps1StateBytes* state, const uint8_t* exe, const char* kind, size_t offset,
                 unsigned streams, const char* inner) {
    Ps1StateFacts facts;
    const char* why = ps1StateInspect(state, exe, EXE, &facts);
    if (why) fprintf(stderr, "%s at %zu: %s\n", kind, offset, why);
    CHECK(!why);
    CHECK(facts.field == 317 && facts.memoryOffset == LEAD);
    CHECK(facts.packing[0].kind && !strcmp(facts.packing[0].kind, kind));
    CHECK(facts.packing[0].offset == offset && facts.packing[0].streams == streams);
    if (inner) {
        CHECK(facts.packing[1].kind && !strcmp(facts.packing[1].kind, inner));
        CHECK(facts.packing[1].offset == 200 && facts.packing[1].streams == 1);
    } else CHECK(!facts.packing[1].kind);
    return 0;
}

static int refused(const Ps1StateBytes* state, const uint8_t* exe, const char* want) {
    Ps1StateFacts facts;
    const char* why = ps1StateInspect(state, exe, EXE, &facts);
    if (!why || strcmp(why, want)) fprintf(stderr, "expected '%s', got '%s'\n", want, why ? why : "success");
    CHECK(why && !strcmp(why, want));
    return 0;
}

static int formats(const Ps1StateBytes* plain, const uint8_t* exe) {
    CHECK(!found(plain, exe, "plain", 0, 0, NULL));
    /* A false signature in the header must not hide real plain memory. */
    const uint8_t stray[] = {0x28, 0xB5, 0x2F, 0xFD, 0x08};
    memcpy(plain->data, stray, sizeof stray);
    CHECK(!found(plain, exe, "plain", 0, 0, NULL));
    memset(plain->data, 0, sizeof stray);
    for (int kind = GZIP; kind <= NO_SIZE; kind++) {
        for (size_t prefix = 0; prefix <= 200; prefix += 200) {
            Ps1StateBytes file = pack(kind, plain->data, plain->size, prefix);
            const char* path = "ps1unpacktest.state";
            CHECK(!SDL_GetPathInfo(path, NULL));
            CHECK(SDL_SaveFile(path, file.data, file.size));
            Ps1StateBytes read;
            const char* why = ps1StateRead(path, &read);
            CHECK(SDL_RemovePath(path));
            CHECK(!why && read.size == file.size);
            CHECK(!found(&read, exe, kinds[kind], prefix, 1, NULL));
            free(read.data);

            file.size--;
            CHECK(!refused(&file, exe, ps1Cut));
            file.size++;
            if (kind == GZIP || kind == ZLIB) {
                file.data[file.size - (kind == GZIP ? 8 : 1)] ^= 1;
                CHECK(!refused(&file, exe, ps1Unreadable));
            }
            free(file.data);
        }
    }
    return 0;
}

/* LOAD is beyond the prefix. After checking the file header a successful
 * probe checks the rest of that prefix for displaced DEFLATE headers. */
static size_t ramPrefix(size_t offset) {
    return offset < 65536 ? 65536 - offset : 0;
}

static int verifyCost(const Ps1StateBytes* file, const uint8_t* exe, size_t expected,
                      const char* kind, size_t offset) {
    int failures = 0;
    size_t walked, headers, verified;
    Ps1StateFacts facts;
    const char* why = ps1StateSearchCounted(file, exe + HEADER, PROGRAM, LOAD, &facts, &walked, &headers, &verified);
    if (kind) expected += ramPrefix(offset);
    EXPECTF(verified == expected, "expected %zu verified bytes, got %zu", expected, verified);
    if (!kind) {
        EXPECT(walked < PS1_WALK_LIMIT && headers < PS1_HEADER_LIMIT);
        EXPECTF(why && !strcmp(why, unknown), "got %s", why ? why : "success");
    } else {
        EXPECTF(!why, "got %s", why);
        EXPECT(!why && facts.packing[0].kind && !strcmp(facts.packing[0].kind, kind));
        EXPECT(!why && facts.field == 317 && facts.memoryOffset == offset);
        EXPECT(verified < PS1_VERIFY_LIMIT);
    }
    return failures;
}

static int mixedBlocks(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    for (int kind = GZIP; kind <= ZSTD; kind++) {
        for (size_t at = 0; at <= 65535; at += 65535) {
            Ps1StateBytes file = packBlocks(kind, plain->data, plain->size, 37, at);
            EXPECTF(!found(&file, exe, kinds[kind], 37, 1, NULL), "%s compressed at %zu", kinds[kind], at);
            /* Stored block headers make the input larger than the output. */
            size_t cost = kind == ZSTD ? 0 : 4096 + file.size - 37 - (kind == GZIP ? 18 : 6);
            EXPECT(!verifyCost(&file, exe, cost, kinds[kind], LEAD));
            free(file.data);
        }
        /* The second piece starts beyond the prefix. Its program is
         * visible but the whole RAM image needs both pieces. */
        size_t split = 70000;
        Ps1StateBytes first = pack(kind, plain->data, split, 12);
        Ps1StateBytes second = packBlocks(kind, plain->data + split, plain->size - split, 64, 0);
        append(&first, second.data, second.size);
        free(second.data);
        EXPECTF(!found(&first, exe, kinds[kind], 12, 2, NULL), "%s mixed second piece", kinds[kind]);
        free(first.data);
    }
    return failures;
}

/* The same state just over the first bound, once with the input hitting
 * the bound first and once with the output hitting it first. */
static int verifyRetries(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    const size_t first = 4 * 1024 * 1024, size = first + 1;
    uint8_t* data = calloc(1, size);
    CHECK(data);
    memcpy(data, plain->data, plain->size);
    const size_t prefix = 512;
    Ps1StateBytes large = packBlocks(GZIP, data, size, prefix, 0);
    size_t body = large.size - prefix - 18;
    EXPECT(body > first);
    EXPECT(!verifyCost(&large, exe, 2 * 4096 + first + body, "gzip", LEAD));

    /* Replace the first 517 zeros with a fixed block containing one
     * literal and two copies of length 258 at distance one. The end code
     * shares the next byte with the non-final stored block header. */
    const uint8_t run[] = {0x62, 0x18, 0x05, 0xA3, 0};
    Ps1StateBytes small = pack(GZIP, data + 517, size - 517, prefix + sizeof run);
    memcpy(small.data + prefix, large.data + prefix, 10);
    memcpy(small.data + prefix + 10, run, sizeof run);
    memcpy(small.data + small.size - 8, large.data + large.size - 8, 8);
    EXPECT(small.size - prefix - 10 < first);
    /* The program moves back by 517 bytes, less the gzip header, fixed
     * block and two stored headers. RAM now appears to start before gzip. */
    size_t shift = 517 - (10 + sizeof run + 2 * 5) - LEAD;
    EXPECT(!verifyCost(&small, exe, shift + 1 + 2 * 4096 + first + size, "gzip", LEAD));
    EXPECT(!found(&small, exe, "gzip", prefix, 1, NULL));
    free(small.data);
    free(large.data);
    free(data);
    return failures;
}

/* Both the gzip extra field and the zlib header end at the same fixed
 * block. Non-final stored blocks then run right to the end of plain RAM. */
static int shortStarts(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    Ps1StateBytes file = {0};
    append(&file, plain->data, plain->size);
    const uint8_t starts[] = {31, 139, 8, 4, 0, 0, 0, 0, 0, 255, 2, 0, 0x78, 1, 0x62, 0};
    memcpy(file.data, starts, sizeof starts);
    size_t last = 0;
    for (size_t at = sizeof starts; at + 5 <= file.size;) {
        uint32_t len = file.size - at - 5;
        if (len > 65535) len = 65535;
        last = at;
        file.data[at] = 0;
        put32(file.data + at + 1, len | (~len << 16));
        at += 5 + len;
    }
    EXPECT(!verifyCost(&file, exe, 2 * (4096 + 4 * 1024 * 1024), "plain", LEAD));
    /* A complete body with a missing or wrong trailer is still ambiguous. */
    file.data[last] = 1;
    EXPECT(!found(&file, exe, "plain", 0, 0, NULL));
    const uint8_t wrong[] = {255, 255, 255, 255, 0, 0, 0, 0};
    append(&file, wrong, sizeof wrong);
    EXPECT(!found(&file, exe, "plain", 0, 0, NULL));
    free(file.data);
    return failures;
}

static int chanceStarts(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    for (int packed = 0; packed <= 1; packed++) {
        /* Leave the last of the 64 stream tries for the real member. */
        size_t count = packed ? 63 : 1024;
        Ps1StateBytes file = {0};
        if (packed) file = packBlocks(GZIP, plain->data, plain->size, count * 16, 0);
        else {
            append(&file, NULL, count * 16);
            append(&file, plain->data, plain->size);
        }
        for (size_t i = 0; i < count; i++) {
            uint8_t* p = file.data + i * 16;
            const uint8_t gzip[] = {31, 139, 8};
            const uint8_t zlib[] = {0x78, 0x9C};
            if (i & 1) memcpy(p, gzip, sizeof gzip);
            else memcpy(p, zlib, sizeof zlib);
            /* Alternate invalid stored lengths with dynamic blocks
             * claiming too many literal codes in their first three bytes. */
            if (i & 2) p[(i & 1) ? 10 : 2] = 0xFD;
        }
        if (packed) EXPECT(!found(&file, exe, "gzip", count * 16, 1, NULL));
        else {
            /* A stored length inside RAM reaches the program by chance.
             * Its four trailer bytes cannot be an Adler-32. */
            size_t ram = count * 16 + LEAD;
            const uint8_t stored[] = {0x78, 1, 1, 255, 255, 0, 0};
            size_t at = ram + 45000;
            memcpy(file.data + at, stored, sizeof stored);
            memset(file.data + at + sizeof stored + 65535, 255, 4);
            size_t cost = count / 2 * (4096 + 3) + 4096 + 5 + 65535;
            EXPECT(!verifyCost(&file, exe, cost, "plain", ram));
        }
        free(file.data);
    }
    return failures;
}

/* Each extra field ends at the same DEFLATE body. The complete, unrelated
 * member ends before RAM. The packed search reads it just once. */
static int verifyLimit(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    const size_t prefix = 64 + 63 * 12;
    uint8_t* zeros = calloc(1, PS1_RAM_SIZE);
    CHECK(zeros);
    Ps1StateBytes file = packBlocks(GZIP, zeros, PS1_RAM_SIZE, prefix, 0);
    free(zeros);
    for (size_t at = 64; at < prefix; at += 12) {
        size_t skip = prefix + 10 - at - 12;
        const uint8_t header[] = {31, 139, 8, 4, 0, 0, 0, 0, 0, 255, skip, skip >> 8};
        memcpy(file.data + at, header, sizeof header);
    }
    append(&file, plain->data, plain->size);
    EXPECT(!verifyCost(&file, exe, PS1_VERIFY_LIMIT, NULL, 0));
    /* The same exhausted check must not hide the other release. */
    Ps1StateBytes other = pack(ZLIB, (const uint8_t*)serial, sizeof serial, 0);
    memcpy(file.data, other.data, other.size);
    free(other.data);
    EXPECT(!refused(&file, exe, otherRelease));
    free(file.data);
    return failures;
}

/* A state packed in pieces, each preceded by its size. */
static Ps1StateBytes pieces(const Ps1StateBytes* plain, enum Kind kind, unsigned count, size_t gap) {
    Ps1StateBytes file = {0};
    for (unsigned i = 0; i < count; i++) {
        size_t start = i * plain->size / count;
        size_t end = (i + 1) * plain->size / count;
        Ps1StateBytes piece = pack(kind, plain->data + start, end - start, gap);
        if (gap >= 4) put32(piece.data, (uint32_t)(piece.size - gap));
        append(&file, piece.data, piece.size);
        free(piece.data);
    }
    return file;
}

static int layouts(const Ps1StateBytes* plain, const uint8_t* exe) {
    Ps1StateBytes five = pieces(plain, ZLIB, 5, 4);
    CHECK(!found(&five, exe, "zlib", 4, 5, NULL));
    free(five.data);
    Ps1StateBytes many = pieces(plain, ZLIB, 64, 4);
    CHECK(!found(&many, exe, "zlib", 4, 64, NULL));
    free(many.data);
    Ps1StateBytes split = pieces(plain, NO_SIZE, 2, 64);
    CHECK(!found(&split, exe, "Zstandard", 64, 2, NULL));
    free(split.data);
    split = pieces(plain, ZLIB, 2, 65);
    CHECK(!refused(&split, exe, ps1Cut));
    free(split.data);
    Ps1StateBytes gzip = pieces(plain, GZIP, 2, 0);
    append(&gzip, "padding", 7);
    CHECK(!found(&gzip, exe, "gzip", 0, 2, NULL));
    CHECK(!ps1StateUnpack(&gzip));
    CHECK(gzip.size == plain->size && !memcmp(gzip.data, plain->data, plain->size));
    free(gzip.data);

    Ps1StateBytes inner = pack(ZLIB, plain->data, plain->size, 200);
    Ps1StateBytes outer = pack(GZIP, inner.data, inner.size, 16);
    CHECK(!found(&outer, exe, "gzip", 16, 1, "zlib"));
    Ps1StateBytes third = pack(ZSTD, outer.data, outer.size, 0);
    CHECK(!refused(&third, exe, unknown));
    free(third.data);
    free(outer.data);

    /* A false start, then an unrelated complete stream, then the state. */
    const uint8_t bad[] = {0x78, 1, 7};
    memcpy(inner.data, bad, sizeof bad);
    Ps1StateBytes small = pack(ZLIB, bad, sizeof bad, 0);
    memcpy(inner.data + 180, small.data, small.size);
    CHECK(!found(&inner, exe, "zlib", 200, 1, NULL));
    free(small.data);
    free(inner.data);

    /* Neither a bad FCHECK nor a stream requiring a dictionary is plain. */
    Ps1StateBytes invalid = pack(ZLIB, plain->data, plain->size, 4);
    invalid.data[5] = 0;
    CHECK(!refused(&invalid, exe, unknown));
    invalid.data[0] = 0x78;
    invalid.data[1] = 0x20;
    CHECK(!refused(&invalid, exe, unknown));
    free(invalid.data);
    return 0;
}

static int stoppedRuns(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    Ps1StateBytes empty = {calloc(1, plain->size), plain->size};
    CHECK(empty.data);
    const uint8_t large[] = {0x28, 0xB5, 0x2F, 0xFD, 0xA0, 1, 0, 0, 4}; /* 64 MB + 1 */
    Ps1StateBytes extra = pack(ZLIB, (const uint8_t*)"x", 1, 4);
    for (int game = 0; game <= 1; game++) {
        const Ps1StateBytes* bytes = game ? plain : &empty;
        Ps1StateBytes two = pieces(bytes, ZSTD, 2, 0);
        append(&two, NULL, 64);
        append(&two, large, sizeof large);
        if (game) EXPECT(!found(&two, exe, "Zstandard", 0, 2, NULL));
        else EXPECT(!refused(&two, exe, ps1TooLarge));

        /* Only inspection has a program to tell it the run was enough. */
        Ps1StateBytes original = two;
        EXPECT(ps1StateUnpack(&two) == ps1TooLarge);
        EXPECT(two.data == original.data && two.size == original.size);
        free(two.data);

        Ps1StateBytes many = pieces(bytes, ZLIB, 64, 4);
        append(&many, extra.data, extra.size);
        if (game) EXPECT(!found(&many, exe, "zlib", 4, 64, NULL));
        else EXPECT(!refused(&many, exe, unknown));
        free(many.data);
    }
    free(extra.data);
    free(empty.data);
    return failures;
}

static int gzipHeaders(const uint8_t* exe) {
    int failures = 0;
    uint8_t data[64] = {0};
    uint8_t* p = data + 12;
    Ps1StateBytes file = {data, sizeof data}, start = {p, sizeof data - 12};
    p[0] = 0x1F;
    p[1] = 0x8B;
    EXPECT(!refused(&file, exe, unknown)); /* invalid method */
    EXPECT(!refused(&start, exe, ps1Unreadable));
    Ps1StateBytes shortFile = {data, 15};
    EXPECT(!refused(&shortFile, exe, unknown));
    p[2] = 8;
    EXPECT(!refused(&shortFile, exe, ps1Cut));
    p[3] = 0x20; /* reserved flag */
    EXPECT(!refused(&file, exe, unknown));
    p[3] = 2; /* wrong header CRC */
    EXPECT(!refused(&file, exe, unknown));
    p[3] = 4;
    p[10] = 100; /* valid so far, but the extra field runs off the end */
    EXPECT(!refused(&file, exe, ps1Cut));

    Ps1StateBytes member = pack(GZIP, data, sizeof data, 200);
    memcpy(member.data + 12, p, 2); /* stray magic before the real member */
    member.size--;
    EXPECT(!refused(&member, exe, ps1Cut));
    member.size++;
    member.data[member.size - 8] ^= 1;
    EXPECT(!refused(&member, exe, ps1Unreadable));
    free(member.data);
    return failures;
}

/* NULL kind means the walk could not prove the apparent plain state safe. */
static int walkCost(const Ps1StateBytes* file, const uint8_t* exe, size_t expected, const char* kind, size_t offset) {
    int failures = 0;
    size_t walked, headers, verified;
    Ps1StateFacts facts;
    const char* why = ps1StateSearchCounted(file, exe + HEADER, PROGRAM, LOAD, &facts, &walked, &headers, &verified);
    EXPECTF(walked == expected, "expected %zu, walked %zu", expected, walked);
    EXPECT(verified == (kind ? ramPrefix(offset) : 0));
    if (!kind) EXPECTF(why && !strcmp(why, unknown), "got %s", why ? why : "success");
    else {
        EXPECT(!why && facts.packing[0].kind && !strcmp(facts.packing[0].kind, kind));
        EXPECT(!why && facts.field == 317 && facts.memoryOffset == offset);
    }
    return failures;
}

static int plainHeaders(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    for (int kind = GZIP; kind <= ZSTD; kind++) {
        /* The block extends into RAM, but ends well before the program. */
        Ps1StateBytes header = pack(kind, plain->data, LEAD, 11);
        memcpy(plain->data, header.data, LEAD);
        EXPECTF(!found(plain, exe, "plain", 0, 0, NULL), "%s header", kinds[kind]);
        /* One block, then every possible gap from zero through 64. */
        EXPECT(!walkCost(plain, exe, LEAD + 1 + 65, "plain", LEAD));
        memset(plain->data, 0, LEAD);
        free(header.data);
    }
    return failures;
}

/* Every empty piece leads to the same long run of non-final empty blocks.
 * None covers the program in the full RAM image that follows. */
static int longBlocks(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    const uint8_t zlib[] = {0x78, 1, 1, 0, 0, 255, 255, 0, 0, 0, 1};
    const uint8_t zstd[] = {0x28, 0xB5, 0x2F, 0xFD, 0x20, 0, 1, 0, 0};
    for (int kind = ZLIB; kind <= ZSTD; kind++) {
        const uint8_t* piece = kind == ZLIB ? zlib : zstd;
        size_t size = kind == ZLIB ? sizeof zlib : sizeof zstd;
        size_t header = kind == ZLIB ? 2 : 6;
        size_t block = kind == ZLIB ? 5 : 3;
        Ps1StateBytes file = {0};
        append(&file, NULL, 1024 * size + header + 262144 * block);
        for (size_t i = 0; i < 1024; i++) memcpy(file.data + i * size, piece, size);
        memcpy(file.data + 1024 * size, piece, header);
        if (kind == ZLIB) {
            for (size_t i = 1024 * size + header; i < file.size; i += block)
                file.data[i + 3] = file.data[i + 4] = 255; /* complement of zero */
        }
        append(&file, plain->data, plain->size);
        EXPECTF(!walkCost(&file, exe, PS1_WALK_LIMIT, NULL, 0), "%s", kinds[kind]);
        /* A short piece can identify the release even after the walk stops. */
        Ps1StateBytes other = pack(kind, (const uint8_t*)serial, sizeof serial, 0);
        memcpy(file.data, other.data, other.size);
        free(other.data);
        EXPECT(!refused(&file, exe, otherRelease));
        free(file.data);
    }
    return failures;
}

/* All the names end at the same zero, megabytes past the last start. */
static int longNames(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    const size_t prefix = 5 * 512 * 1024;
    Ps1StateBytes file = {0};
    append(&file, NULL, prefix);
    memset(file.data, 255, prefix);
    const uint8_t name[] = {31, 139, 8, 8};
    for (size_t i = 0; i + 10 <= 65536; i += 10) memcpy(file.data + i, name, sizeof name);
    append(&file, plain->data, plain->size);
    EXPECT(!walkCost(&file, exe, PS1_WALK_LIMIT, NULL, 0));

    /* The first checksum fits, the second does not. Eleven positions,
     * two names (the second ten bytes shorter) and one header CRC. */
    file.data[3] |= 2;
    file.data[13] |= 2;
    size_t first = prefix - 10 + 1;
    EXPECT(!walkCost(&file, exe, 11 + first + (first - 10) + (first + 10), NULL, 0));
    free(file.data);
    return failures;
}

/* A real gzip comment can use the whole allowance. The decoder must still
 * get to the RAM at byte zero. With a shorter comment the prefix of the
 * decoded piece needs more steps than the file left it. */
static int sharedWalk(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    for (size_t lead = 0; lead <= LEAD; lead += LEAD) {
        size_t comment = PS1_WALK_LIMIT + 1 - lead / 2;
        Ps1StateBytes member = pack(GZIP, plain->data + LEAD - lead, PS1_RAM_SIZE + lead, 0);
        Ps1StateBytes file = {0};
        append(&file, member.data, 10);
        file.data[3] = 16;
        append(&file, NULL, comment);
        memset(file.data + 10, 'C', comment - 1);
        append(&file, member.data + 10, member.size - 10);
        free(member.data);
        if (lead) EXPECT(!walkCost(&file, exe, PS1_WALK_LIMIT, NULL, 0));
        else {
            EXPECT(!walkCost(&file, exe, PS1_WALK_LIMIT, "gzip", 0));
            file.size--; /* A damaged stream cannot settle the plain reading. */
            EXPECT(!walkCost(&file, exe, PS1_WALK_LIMIT, NULL, 0));
        }
        free(file.data);
    }
    return failures;
}

static void repeatFrame(Ps1StateBytes* file, uint8_t byte, size_t size) {
    uint8_t header[9] = {0x28, 0xB5, 0x2F, 0xFD, 0xA0};
    put32(header + 5, (uint32_t)size);
    append(file, header, sizeof header);
    while (size) {
        uint32_t len = size > 131072 ? 131072 : (uint32_t)size;
        uint8_t block[4];
        put32(block, (len << 3) | 2 | (len == size));
        block[3] = byte;
        append(file, block, sizeof block);
        size -= len;
    }
}

/* A failed search must report the limit even if an earlier piece looked
 * cut short. Passing facts asks for a successful search instead. */
static int headerCost(const Ps1StateBytes* file, const uint8_t* exe, size_t expected, Ps1StateFacts* facts) {
    int failures = 0;
    size_t walked, headers, verified;
    Ps1StateFacts result = {0};
    const char* why = ps1StateSearchCounted(file, exe + HEADER, PROGRAM, LOAD, &result, &walked, &headers, &verified);
    EXPECTF(headers == expected, "expected %zu header bytes, got %zu", expected, headers);
    EXPECT(verified == (facts ? ramPrefix(result.memoryOffset) : 0));
    if (facts) {
        EXPECTF(!why, "got %s", why);
        *facts = result;
    } else EXPECTF(why && !strcmp(why, unknown), "got %s", why ? why : "success");
    return failures;
}

/* The name and comment are scanned through both zeroes, then included
 * again in the CRC along with the fixed header, XLEN and extra field. */
enum { STRINGS = sizeof "slot.gz\0save", CRC_AT = 10 + 2 + 65535 + STRINGS, MEMBER_COST = STRINGS + CRC_AT };

static void checkedMember(Ps1StateBytes* file, const uint8_t* data, size_t size, size_t longComment) {
    Ps1StateBytes member = pack(GZIP, data, size, 0);
    size_t start = file->size;
    member.data[3] = 2 | 16; /* header CRC and comment */
    if (!longComment) member.data[3] |= 4 | 8; /* extra and name */
    append(file, member.data, 10);
    if (longComment) {
        append(file, NULL, longComment);
        memset(file->data + start + 10, 'C', longComment - 1);
    } else {
        const uint8_t extra[] = {255, 255, 'A', 'A', 251, 255}; /* One 65531-byte subfield. */
        append(file, extra, sizeof extra);
        append(file, NULL, 65531);
        append(file, "slot.gz\0save", STRINGS);
    }
    uint32_t crc = SDL_crc32(0, file->data + start, file->size - start);
    const uint8_t check[] = {crc, crc >> 8};
    append(file, check, sizeof check);
    append(file, member.data + 10, member.size - 10);
    free(member.data);
}

static int checkedRuns(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    for (unsigned count = 1; count <= 64; count *= 64) {
        Ps1StateBytes file = {0};
        for (unsigned i = 0; i < count; i++) {
            size_t start = i * plain->size / count;
            size_t end = (i + 1) * plain->size / count;
            checkedMember(&file, plain->data + start, end - start, 0);
        }
        Ps1StateFacts facts;
        EXPECT(!headerCost(&file, exe, count * MEMBER_COST, &facts));
        EXPECT(facts.field == 317 && facts.memoryOffset == LEAD);
        EXPECT(facts.packing[0].kind && !strcmp(facts.packing[0].kind, "gzip"));
        EXPECT(facts.packing[0].streams == count);
        if (count == 1) {
            file.data[CRC_AT] ^= 1;
            EXPECT(ps1StateUnpack(&file) == ps1Unreadable);
        } else {
            EXPECT(!ps1StateUnpack(&file));
            EXPECT(file.size == plain->size && !memcmp(file.data, plain->data, plain->size));
        }
        free(file.data);
    }

    /* The second piece is beyond the prefix. Both comments fit but the
     * second CRC does not. Unpacking must not return just the first piece. */
    size_t comment = PS1_HEADER_LIMIT / 4;
    Ps1StateBytes file = {0};
    checkedMember(&file, plain->data, LEAD + LOAD + PROGRAM, comment);
    checkedMember(&file, plain->data, 1, comment);
    EXPECT(!headerCost(&file, exe, 3 * comment + 10, NULL));
    Ps1StateBytes original = file;
    const char* why = ps1StateUnpack(&file);
    EXPECT(why && !strcmp(why, unknown));
    EXPECT(file.data == original.data && file.size == original.size);
    free(file.data);
    return failures;
}

static int longSingleName(const uint8_t* exe) {
    int failures = 0;
    Ps1StateBytes member = pack(GZIP, (const uint8_t*)"x", 1, 0);
    Ps1StateBytes file = {0};
    append(&file, member.data, 10);
    file.data[3] = 8;
    append(&file, NULL, PS1_HEADER_LIMIT + 2);
    memset(file.data + 10, 'N', PS1_HEADER_LIMIT + 1);
    append(&file, member.data + 10, member.size - 10);
    free(member.data);

    Ps1StateBytes copy = {0};
    append(&copy, file.data, file.size);
    uint8_t* original = file.data;
    const char* why = ps1StateUnpack(&file);
    EXPECT(why && !strcmp(why, unknown));
    EXPECT(file.data == original && file.size == copy.size && !memcmp(file.data, copy.data, copy.size));
    free(copy.data);
    if (why) {
        EXPECT(!headerCost(&file, exe, PS1_HEADER_LIMIT, NULL));
        memcpy(file.data + 10, serial, sizeof serial - 1);
        EXPECT(!refused(&file, exe, otherRelease));
    }
    free(file.data);
    return failures;
}

static int overlappingHeaders(const uint8_t* exe) {
    int failures = 0;
    Ps1StateBytes file = {0};
    append(&file, NULL, 2 * 1024 * 1024);
    memset(file.data, 255, file.size);
    file.data[file.size - 11] = 0; /* One terminator, then room for CRC and trailer. */
    for (int crc = 0; crc <= 1; crc++) {
        const uint8_t name[] = {31, 139, 8, crc ? 10 : 8};
        for (unsigned i = 0; i < 32; i++) memcpy(file.data + i * 10, name, sizeof name);
        EXPECT(!headerCost(&file, exe, PS1_HEADER_LIMIT, NULL));

        /* With CRCs the outer member leaves room for three names but only
         * two checksums. Each name is ten bytes shorter than the last. */
        Ps1StateBytes outer = {0};
        checkedMember(&outer, file.data, file.size, 0);
        size_t first = file.size - 11 - 10 + 1;
        size_t names = first + (first - 10) + (first - 20);
        size_t checksums = (first + 10) + first;
        EXPECT(!headerCost(&outer, exe, crc ? MEMBER_COST + names + checksums : PS1_HEADER_LIMIT, NULL));
        free(outer.data);
    }
    free(file.data);
    return failures;
}

/* Keep a complete state in the prefix using repeated zeroes. The false
 * gzip headers use XLEN to skip over it, so all their names start in the
 * long nonzero tail. Finding the state needs no more header scans. */
static int afterHeaders(const uint8_t* exe) {
    int failures = 0;
    Ps1StateBytes compact = {0};
    repeatFrame(&compact, 0, LOAD);
    Ps1StateBytes program = pack(ZSTD, exe + HEADER, PROGRAM, 0);
    append(&compact, program.data, program.size);
    free(program.data);
    repeatFrame(&compact, 0, PS1_RAM_SIZE - LOAD - PROGRAM);
    for (int kind = GZIP; kind <= ZSTD; kind++) {
        Ps1StateBytes file = pack(kind, compact.data, compact.size, 1024);
        size_t tail = file.size;
        EXPECT(tail < 65536);
        if (tail >= 65536) {
            free(file.data);
            break;
        }
        append(&file, NULL, 2 * 1024 * 1024 - tail);
        memset(file.data + tail, 255, file.size - tail);
        file.data[file.size - 11] = 0;
        for (size_t at = 0; at < 32 * 12; at += 12) {
            size_t skip = tail - at - 12;
            const uint8_t name[] = {31, 139, 8, 14, 0, 0, 0, 0, 0, 255, skip, skip >> 8};
            memcpy(file.data + at, name, sizeof name);
        }
        Ps1StateFacts facts;
        EXPECT(!headerCost(&file, exe, PS1_HEADER_LIMIT, &facts));
        EXPECT(facts.packing[0].kind && !strcmp(facts.packing[0].kind, kinds[kind]));
        EXPECT(facts.packing[0].offset == 1024 && facts.packing[0].streams == 1);
        EXPECT(facts.packing[1].kind && !strcmp(facts.packing[1].kind, "Zstandard"));
        EXPECT(facts.packing[1].streams == 3 && facts.memoryOffset == 0);
        free(file.data);
    }
    free(compact.data);
    return failures;
}

/* All six frames start in the first 64 KB, so the last is already
 * decoded when the join has either no room or one byte left. */
static int fullRuns(const Ps1StateBytes* plain, const uint8_t* exe) {
    int failures = 0;
    size_t field = LEAD + (PS1_fieldMapNumber & (PS1_RAM_SIZE - 1));
    Ps1StateBytes program = pack(ZSTD, plain->data + LEAD + LOAD, PROGRAM, 0);
    Ps1StateBytes number = pack(ZSTD, plain->data + field, 4, 0);
    /* Seeing the program in the join without a full RAM image must
     * leave the original refusal alone. */
    Ps1StateBytes partial = {0};
    repeatFrame(&partial, 0, LEAD + LOAD);
    append(&partial, program.data, program.size);
    repeatFrame(&partial, 0, PS1_STATE_LIMIT + 1);
    EXPECT(!refused(&partial, exe, ps1TooLarge));
    free(partial.data);
    for (size_t room = 0; room <= 1; room++) {
        Ps1StateBytes file = {0};
        repeatFrame(&file, 0, LEAD + LOAD);
        append(&file, program.data, program.size);
        repeatFrame(&file, 0, field - (LEAD + LOAD + PROGRAM));
        append(&file, number.data, number.size);
        repeatFrame(&file, 0, PS1_STATE_LIMIT - field - 4 - room);
        repeatFrame(&file, 0, 2);
        EXPECT(file.size < 65536);
        EXPECTF(!found(&file, exe, "Zstandard", 0, 5, NULL), "%zu bytes left", room);
        free(file.data);
    }
    free(number.data);
    free(program.data);
    return failures;
}

/* One 64 MB frame of repeated bytes. The deliberately wrong checksum
 * fails only after the decoder has written all the output. */
static Ps1StateBytes badFrame(void) {
    Ps1StateBytes file = {0};
    repeatFrame(&file, 'x', PS1_STATE_LIMIT);
    file.data[4] |= 4;
    append(&file, NULL, 4);
    return file;
}

static int limits(const Ps1StateBytes* plain, const uint8_t* exe) {
    uint8_t large[] = {0x28, 0xB5, 0x2F, 0xFD, 0xE0, 0, 0, 0, 0, 1, 0, 0, 0};
    Ps1StateBytes claim = {large, sizeof large};
    CHECK(!refused(&claim, exe, ps1TooLarge)); /* 4 GB content */
    large[4] = 0;
    large[5] = 0x88; /* 128 MB window, unknown content size */
    CHECK(!refused(&claim, exe, ps1TooLarge));
    Ps1StateBytes edge = {0};
    append(&edge, NULL, 65536);
    append(&edge, large, sizeof large);
    CHECK(!refused(&edge, exe, unknown));
    Ps1StateBytes earlier = {edge.data + 1, edge.size - 1};
    CHECK(!refused(&earlier, exe, ps1TooLarge));
    free(edge.data);

    Ps1StateBytes one = pack(ZLIB, (const uint8_t*)"x", 1, 0);
    Ps1StateBytes bad = badFrame();
    for (int failure = 0; failure <= 1; failure++) {
        Ps1StateBytes piece = failure ? bad : one;
        unsigned limit = failure ? 4 : 64;
        Ps1StateBytes file = pack(ZLIB, plain->data, plain->size, limit * piece.size);
        for (unsigned i = 0; i < limit; i++) memcpy(file.data + i * piece.size, piece.data, piece.size);
        CHECK(!refused(&file, exe, unknown));
        Ps1StateBytes less = {file.data + piece.size, file.size - piece.size};
        CHECK(!found(&less, exe, "zlib", (limit - 1) * piece.size, 1, NULL));
        free(file.data);
    }
    /* Remove the checksum to make an exact 64 MB first piece. */
    bad.data[4] &= ~4u;
    bad.size -= 4;
    Ps1StateBytes extra = pack(ZSTD, (const uint8_t*)"x", 1, 0);
    append(&bad, extra.data, extra.size);
    CHECK(ps1StateUnpack(&bad) == ps1TooLarge);
    free(extra.data);
    free(bad.data);
    free(one.data);
    return 0;
}

static int fixtures(void) {
    /* Fixed Huffman blocks in both wrappers, then a compressed Zstandard block. */
    static const uint8_t gzip[] = {
        0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x0B, 0xCE, 0xCC, 0x29, 0x4B, 0x2D,
        0x52, 0x28, 0x4A, 0xCC, 0xCC, 0x53, 0xC8, 0xCF, 0x53, 0x48, 0x2F, 0x4A, 0x4D, 0xCD, 0x53, 0x28,
        0xCA, 0xCF, 0x4F, 0x2B, 0xD6, 0x53, 0x08, 0x1E, 0x06, 0x72, 0x00, 0xDB, 0x7F, 0xA4, 0xBF, 0xE0,
        0x00, 0x00, 0x00,
    };
    static const uint8_t zlib[] = {
        0x78, 0xDA, 0x0B, 0xCE, 0xCC, 0x29, 0x4B, 0x2D, 0x52, 0x28, 0x4A, 0xCC, 0xCC, 0x53, 0xC8, 0xCF,
        0x53, 0x48, 0x2F, 0x4A, 0x4D, 0xCD, 0x53, 0x28, 0xCA, 0xCF, 0x4F, 0x2B, 0xD6, 0x53, 0x08, 0x1E,
        0x06, 0x72, 0x00, 0x5E, 0x0D, 0x50, 0x21,
    };
    static const uint8_t zstd[] = {
        0x28, 0xB5, 0x2F, 0xFD, 0x20, 0xE0, 0x1D, 0x01, 0x00, 0xE0, 0x53, 0x69, 0x6C, 0x76, 0x65, 0x72,
        0x20, 0x72, 0x61, 0x69, 0x6E, 0x20, 0x6F, 0x6E, 0x20, 0x67, 0x72, 0x65, 0x65, 0x6E, 0x20, 0x72,
        0x6F, 0x6F, 0x66, 0x73, 0x2E, 0x20, 0x01, 0x00, 0x04, 0x9F, 0x9A, 0x4E,
    };
    const char text[] = "Silver rain on green roofs. ";
    const struct { const uint8_t* data; size_t size; } samples[] = {
        {gzip, sizeof gzip}, {zlib, sizeof zlib}, {zstd, sizeof zstd},
    };
    CHECK((gzip[10] & 6) == 2 && (zlib[2] & 6) == 2 && (zstd[6] & 6) == 4);
    for (size_t i = 0; i < SDL_arraysize(samples); i++) {
        Ps1StateBytes file = {0};
        append(&file, samples[i].data, samples[i].size);
        CHECK(!ps1StateUnpack(&file));
        CHECK(file.size == 8 * (sizeof text - 1));
        for (size_t j = 0; j < file.size; j += sizeof text - 1)
            CHECK(!memcmp(file.data + j, text, sizeof text - 1));
        free(file.data);
    }
    return 0;
}

static int hostile(const uint8_t* exe) {
    uint8_t small[128] = {0};
    Ps1StateBytes opaque = {small, sizeof small};
    CHECK(!refused(&opaque, exe, unknown));
    for (int kind = GZIP; kind <= NO_SIZE; kind++) {
        Ps1StateBytes file = pack(kind, small, sizeof small, 0);
        Ps1StateFacts facts;
        for (int i = 0; i < 100; i++) {
            file.data[i] ^= 0xFF;
            CHECK(ps1StateInspect(&file, exe, EXE, &facts) != NULL);
            file.data[i] ^= 0xFF;
        }
        free(file.data);
    }
    Ps1StateBytes other = {calloc(1, PS1_RAM_SIZE), PS1_RAM_SIZE};
    CHECK(other.data);
    CHECK(!refused(&other, exe, ps1NoGame));
    memcpy(other.data, serial, sizeof serial);
    Ps1StateBytes packed = pack(ZSTD, other.data, other.size, 0);
    Ps1StateFacts facts;
    const char* why = ps1StateInspect(&packed, exe, EXE, &facts);
    CHECK(why && strstr(why, serial));
    free(packed.data);
    free(other.data);
    return 0;
}

int main(void) {
    uint8_t exe[EXE] = "PS-X EXE";
    put32(exe + 0x18, LOAD);
    put32(exe + 0x1C, PROGRAM);
    uint32_t x = 7123;
    for (size_t i = HEADER; i < EXE; i++) {
        x = x * 1664525u + 1013904223u;
        exe[i] = (uint8_t)(x >> 24);
    }
    Ps1StateBytes plain = {calloc(1, LEAD + PS1_RAM_SIZE), LEAD + PS1_RAM_SIZE};
    CHECK(plain.data);
    memcpy(plain.data + LEAD + LOAD, exe + HEADER, PROGRAM);
    put32(plain.data + LEAD + (PS1_fieldMapNumber & (PS1_RAM_SIZE - 1)), 317);
    int failed = formats(&plain, exe) || layouts(&plain, exe) || limits(&plain, exe) || fixtures() || hostile(exe);
    failed |= mixedBlocks(&plain, exe);
    failed |= verifyRetries(&plain, exe);
    failed |= shortStarts(&plain, exe);
    failed |= chanceStarts(&plain, exe);
    failed |= verifyLimit(&plain, exe);
    failed |= stoppedRuns(&plain, exe);
    failed |= fullRuns(&plain, exe);
    failed |= gzipHeaders(exe);
    failed |= plainHeaders(&plain, exe);
    failed |= longBlocks(&plain, exe);
    failed |= longNames(&plain, exe);
    failed |= sharedWalk(&plain, exe);
    failed |= checkedRuns(&plain, exe);
    failed |= longSingleName(exe);
    failed |= overlappingHeaders(exe);
    failed |= afterHeaders(exe);
    free(plain.data);
    if (failed) return 1;
    printf("ps1unpacktest: %d checks passed\n", checks);
    return 0;
}
