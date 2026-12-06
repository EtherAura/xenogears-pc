/* The pipeline cache's file (pipelinecache.c, xg-rsej) on synthetic bytes, no
 * device: a cache written for a device reads back byte for byte; another
 * vendor, device, driver version or pipelineCacheUUID, each alone, is a miss;
 * so are no bytes, another format or version, every shorter file, lengths that
 * cannot be, damaged bytes and bytes whose own Vulkan header is another
 * device's. Nothing that is refused is handed back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/pipelinecache.h"

static int failures;
static int checks;

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            fprintf(stderr, "pipelinecachetest: line %d: ", __LINE__);                                                \
            fprintf(stderr, __VA_ARGS__);                                                                             \
            fprintf(stderr, "\n");                                                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

#define PAYLOAD_SIZE 300

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static PipelineCacheDevice device(void) {
    PipelineCacheDevice d;
    d.vendorID = 0x8086u;
    d.deviceID = 0x46A6u;
    d.driverVersion = 0x05C0A00Bu;
    for (int i = 0; i < PIPELINE_CACHE_UUID_SIZE; i++) d.uuid[i] = (uint8_t)(0xA0 + i * 7);
    return d;
}

/* Synthetic driver bytes: Vulkan's version-one header for `d`, then a pattern. */
static void makePayload(const PipelineCacheDevice* d, uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(i * 31 + 5);
    put32(p, 32);
    put32(p + 4, 1);
    put32(p + 8, d->vendorID);
    put32(p + 12, d->deviceID);
    memcpy(p + 16, d->uuid, PIPELINE_CACHE_UUID_SIZE);
}

/* Reads and checks that a miss hands nothing back. */
static PipelineCacheResult readAs(const PipelineCacheDevice* d, const void* file, size_t size) {
    const void* payload = (const void*)1;
    size_t payloadSize = 12345;
    PipelineCacheResult r = pipelineCacheRead(d, file, size, &payload, &payloadSize);
    if (r != PIPELINE_CACHE_OK) {
        CHECK(payload == NULL && payloadSize == 0, "a miss (%s) handed back bytes", pipelineCacheResultName(r));
    }
    return r;
}

#define EXPECT(d, file, size, want)                                                                                   \
    do {                                                                                                              \
        PipelineCacheResult got_ = readAs((d), (file), (size));                                                       \
        CHECK(got_ == (want), "expected %s, got %s", pipelineCacheResultName(want), pipelineCacheResultName(got_)); \
    } while (0)

int main(void) {
    PipelineCacheDevice dev = device();
    uint8_t payload[PAYLOAD_SIZE];
    makePayload(&dev, payload, sizeof payload);

    size_t total = pipelineCacheFileSize(sizeof payload);
    CHECK(total == PIPELINE_CACHE_HEADER_SIZE + sizeof payload, "file size %zu", total);
    uint8_t* file = malloc(total + 8);
    uint8_t* work = malloc(total + 8);
    if (!file || !work) return 2;

    /* Written: the header's fields where the format puts them, the bytes untouched after it. */
    CHECK(pipelineCacheWrite(&dev, payload, sizeof payload, file, total - 1) == 0, "wrote into too short a buffer");
    size_t n = pipelineCacheWrite(&dev, payload, sizeof payload, file, total + 8);
    CHECK(n == total, "wrote %zu, not %zu", n, total);
    CHECK(memcmp(file, "XGVKPIPE", 8) == 0, "magic");
    CHECK(file[8] == 1 && file[9] == 0 && file[10] == 0 && file[11] == 0, "format version");
    CHECK(file[12] == 64 && file[13] == 0, "header size");
    CHECK(file[16] == 0x86 && file[17] == 0x80 && file[18] == 0 && file[19] == 0, "vendorID little-endian");
    CHECK(file[24] == 0x0B && file[25] == 0xA0 && file[26] == 0xC0 && file[27] == 0x05, "driverVersion little-endian");
    CHECK(file[28] == (uint8_t)PAYLOAD_SIZE && file[29] == (uint8_t)(PAYLOAD_SIZE >> 8), "length");
    CHECK(memcmp(file + 32, dev.uuid, PIPELINE_CACHE_UUID_SIZE) == 0, "uuid");
    for (int i = 52; i < 64; i++) CHECK(file[i] == 0, "reserved byte %d", i);
    CHECK(memcmp(file + 64, payload, sizeof payload) == 0, "bytes changed when written");

    /* Read back: the same bytes, inside the file. */
    const void* got = NULL;
    size_t gotSize = 0;
    PipelineCacheResult r = pipelineCacheRead(&dev, file, total, &got, &gotSize);
    CHECK(r == PIPELINE_CACHE_OK, "round trip: %s", pipelineCacheResultName(r));
    CHECK(got == file + 64 && gotSize == sizeof payload, "round trip range");
    CHECK(got && memcmp(got, payload, sizeof payload) == 0, "round trip bytes");

    /* Another device or driver, one field at a time. */
    PipelineCacheDevice other = dev;
    other.vendorID ^= 1;
    EXPECT(&other, file, total, PIPELINE_CACHE_VENDOR);
    other = dev;
    other.deviceID ^= 1;
    EXPECT(&other, file, total, PIPELINE_CACHE_DEVICE);
    other = dev;
    other.driverVersion += 1;
    EXPECT(&other, file, total, PIPELINE_CACHE_DRIVER);
    for (int i = 0; i < PIPELINE_CACHE_UUID_SIZE; i++) {
        other = dev;
        other.uuid[i] ^= 0x40;
        EXPECT(&other, file, total, PIPELINE_CACHE_UUID);
    }

    /* No bytes. */
    EXPECT(&dev, NULL, 0, PIPELINE_CACHE_EMPTY);
    EXPECT(&dev, file, 0, PIPELINE_CACHE_EMPTY);

    /* Another format: the magic, the version (two, and zero). */
    for (int i = 0; i < 8; i++) {
        memcpy(work, file, total);
        work[i] ^= 0x20;
        EXPECT(&dev, work, total, PIPELINE_CACHE_UNKNOWN);
    }
    EXPECT(&dev, "XGVKPIPx", 3, PIPELINE_CACHE_TRUNCATED);
    EXPECT(&dev, "ABC", 3, PIPELINE_CACHE_UNKNOWN);
    memcpy(work, file, total);
    put32(work + 8, 2);
    EXPECT(&dev, work, total, PIPELINE_CACHE_UNKNOWN);
    put32(work + 8, 0);
    EXPECT(&dev, work, total, PIPELINE_CACHE_UNKNOWN);
    memcpy(work, file, total);
    work[60] = 1;
    EXPECT(&dev, work, total, PIPELINE_CACHE_UNKNOWN);

    /* Every shorter file (a copy of just that much, so nothing past it is in reach). */
    for (size_t len = 1; len < total; len++) {
        uint8_t* cut = malloc(len);
        if (!cut) return 2;
        memcpy(cut, file, len);
        EXPECT(&dev, cut, len, PIPELINE_CACHE_TRUNCATED);
        free(cut);
    }

    /* Lengths that cannot be. */
    memcpy(work, file, total);
    work[total] = 0;
    EXPECT(&dev, work, total + 1, PIPELINE_CACHE_LENGTH); /* data after the bytes */
    memcpy(work, file, total);
    put32(work + 12, 32);
    EXPECT(&dev, work, total, PIPELINE_CACHE_LENGTH); /* header size */
    put32(work + 12, 0xFFFFFFFFu);
    EXPECT(&dev, work, total, PIPELINE_CACHE_LENGTH);
    memcpy(work, file, total);
    put32(work + 28, PAYLOAD_SIZE + 1);
    EXPECT(&dev, work, total, PIPELINE_CACHE_TRUNCATED); /* longer than the file */
    put32(work + 28, 0xFFFFFFFFu);
    EXPECT(&dev, work, total, PIPELINE_CACHE_TRUNCATED);
    put32(work + 28, PAYLOAD_SIZE - 1);
    EXPECT(&dev, work, total, PIPELINE_CACHE_LENGTH); /* shorter than the file */
    put32(work + 28, 31);
    EXPECT(&dev, work, PIPELINE_CACHE_HEADER_SIZE + 31, PIPELINE_CACHE_LENGTH); /* no room for Vulkan's header */
    put32(work + 28, 0);
    EXPECT(&dev, work, PIPELINE_CACHE_HEADER_SIZE, PIPELINE_CACHE_LENGTH);

    /* Damaged bytes: any byte of them changed. */
    for (size_t i = 0; i < sizeof payload; i += 13) {
        memcpy(work, file, total);
        work[64 + i] ^= 0x01;
        EXPECT(&dev, work, total, PIPELINE_CACHE_CHECKSUM);
    }

    /* Bytes whose own Vulkan header is not this device's (written as if they were). */
    struct {
        size_t at;
        uint32_t value;
    } bad[] = {{0, 31}, {0, PAYLOAD_SIZE + 1}, {4, 2}, {8, 0x10DE}, {12, 0x1234}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        uint8_t p[PAYLOAD_SIZE];
        memcpy(p, payload, sizeof p);
        put32(p + bad[i].at, bad[i].value);
        CHECK(pipelineCacheWrite(&dev, p, sizeof p, work, total) == 0, "wrote bytes with a bad header (%zu)", i);
        /* the same file, made by hand */
        memcpy(work, file, total);
        memcpy(work + 64, p, sizeof p);
        uint32_t h = 2166136261u;
        for (size_t k = 0; k < sizeof p; k++) h = (h ^ p[k]) * 16777619u;
        put32(work + 48, h);
        EXPECT(&dev, work, total, PIPELINE_CACHE_PAYLOAD);
    }
    {
        uint8_t p[PAYLOAD_SIZE];
        memcpy(p, payload, sizeof p);
        p[20] ^= 0x10; /* the UUID inside */
        CHECK(pipelineCacheWrite(&dev, p, sizeof p, work, total) == 0, "wrote bytes of another UUID");
    }

    /* Writing refuses bytes too short for Vulkan's header, and another device's. */
    CHECK(pipelineCacheWrite(&dev, payload, 31, work, total) == 0, "wrote 31 bytes");
    other = dev;
    other.deviceID ^= 1;
    CHECK(pipelineCacheWrite(&other, payload, sizeof payload, work, total) == 0, "wrote another device's bytes");
    CHECK(pipelineCacheFileSize((size_t)-1) == 0, "a file of SIZE_MAX bytes");
    if (sizeof(size_t) > 4) {
        unsigned long long over = 0x100000000ull; /* more than the length field holds */
        CHECK(pipelineCacheFileSize((size_t)over) == 0, "a file over 4 GiB of bytes");
    }

    /* The smallest cache: Vulkan's header alone. */
    uint8_t small[32];
    makePayload(&dev, small, sizeof small);
    n = pipelineCacheWrite(&dev, small, sizeof small, work, total);
    CHECK(n == 96, "smallest file %zu", n);
    r = pipelineCacheRead(&dev, work, n, &got, &gotSize);
    CHECK(r == PIPELINE_CACHE_OK && gotSize == 32 && memcmp(got, small, 32) == 0, "smallest: %s",
          pipelineCacheResultName(r));

    free(file);
    free(work);
    if (failures) {
        fprintf(stderr, "pipelinecachetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("pipelinecachetest: %d checks passed\n", checks);
    return 0;
}
