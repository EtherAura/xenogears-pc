/*
 * The Vulkan pipeline cache's file (xg-rsej): the format is pipelinecache.h's.
 * Facts from the Vulkan specification (VkPipelineCacheHeaderVersionOne); the
 * code is this file's own.
 */
#include "gpu/pipelinecache.h"

#include <string.h>

static const uint8_t kMagic[8] = {'X', 'G', 'V', 'K', 'P', 'I', 'P', 'E'};

/* VkPipelineCacheHeaderVersionOne: its length and VK_PIPELINE_CACHE_HEADER_VERSION_ONE. */
#define VK_HEADER_ONE_SIZE 32
#define VK_HEADER_VERSION_ONE 1

static uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* 32-bit FNV-1a (Fowler, Noll and Vo's published hash). */
static uint32_t checksum(const uint8_t* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

uint32_t pipelineCacheChecksum(const void* data, size_t size) {
    return checksum((const uint8_t*)data, size);
}
static int payloadIsDevice(const PipelineCacheDevice* dev, const uint8_t* p, size_t n) {
    if (n < VK_HEADER_ONE_SIZE) return 0;
    uint32_t headerSize = get32(p);
    return headerSize >= VK_HEADER_ONE_SIZE && headerSize <= n && get32(p + 4) == VK_HEADER_VERSION_ONE &&
           get32(p + 8) == dev->vendorID && get32(p + 12) == dev->deviceID &&
           memcmp(p + 16, dev->uuid, PIPELINE_CACHE_UUID_SIZE) == 0;
}

size_t pipelineCacheFileSize(size_t payloadSize) {
    if (payloadSize > 0xFFFFFFFFu || payloadSize > (size_t)-1 - PIPELINE_CACHE_HEADER_SIZE) return 0;
    return PIPELINE_CACHE_HEADER_SIZE + payloadSize;
}

size_t pipelineCacheWrite(const PipelineCacheDevice* dev, const void* payload, size_t payloadSize, void* out,
                          size_t outSize) {
    size_t total = pipelineCacheFileSize(payloadSize);
    if (!dev || !payload || !out || total == 0 || outSize < total) return 0;
    if (!payloadIsDevice(dev, (const uint8_t*)payload, payloadSize)) return 0;
    uint8_t* o = (uint8_t*)out;
    memset(o, 0, PIPELINE_CACHE_HEADER_SIZE);
    memcpy(o, kMagic, sizeof kMagic);
    put32(o + 8, PIPELINE_CACHE_FORMAT);
    put32(o + 12, PIPELINE_CACHE_HEADER_SIZE);
    put32(o + 16, dev->vendorID);
    put32(o + 20, dev->deviceID);
    put32(o + 24, dev->driverVersion);
    put32(o + 28, (uint32_t)payloadSize);
    memcpy(o + 32, dev->uuid, PIPELINE_CACHE_UUID_SIZE);
    put32(o + 48, checksum((const uint8_t*)payload, payloadSize));
    if (o + PIPELINE_CACHE_HEADER_SIZE != (const uint8_t*)payload) {
        memcpy(o + PIPELINE_CACHE_HEADER_SIZE, payload, payloadSize);
    }
    return total;
}

PipelineCacheResult pipelineCacheReadChecked(const PipelineCacheDevice* dev, const void* file, size_t fileSize,
                                             int haveChecksum, size_t checkedLength, uint32_t preChecksum,
                                             const void** payload, size_t* payloadSize) {
    if (payload) *payload = NULL;
    if (payloadSize) *payloadSize = 0;
    if (!file || fileSize == 0) return PIPELINE_CACHE_EMPTY;
    const uint8_t* f = (const uint8_t*)file;

    /* The magic as far as there is any, then the version, before any length is believed. */
    if (memcmp(f, kMagic, fileSize < sizeof kMagic ? fileSize : sizeof kMagic) != 0) return PIPELINE_CACHE_UNKNOWN;
    if (fileSize < 12) return PIPELINE_CACHE_TRUNCATED;
    if (get32(f + 8) != PIPELINE_CACHE_FORMAT) return PIPELINE_CACHE_UNKNOWN;
    if (fileSize < PIPELINE_CACHE_HEADER_SIZE) return PIPELINE_CACHE_TRUNCATED;
    if (get32(f + 12) != PIPELINE_CACHE_HEADER_SIZE) return PIPELINE_CACHE_LENGTH;
    for (int i = 52; i < PIPELINE_CACHE_HEADER_SIZE; i++) {
        if (f[i] != 0) return PIPELINE_CACHE_UNKNOWN;
    }

    /* The bytes' range: inside the file, exactly to its end. */
    uint32_t length = get32(f + 28);
    if (length < VK_HEADER_ONE_SIZE) return PIPELINE_CACHE_LENGTH;
    size_t room = fileSize - PIPELINE_CACHE_HEADER_SIZE;
    if (room < length) return PIPELINE_CACHE_TRUNCATED;
    if (room > length) return PIPELINE_CACHE_LENGTH;

    if (!dev) return PIPELINE_CACHE_VENDOR;
    if (get32(f + 16) != dev->vendorID) return PIPELINE_CACHE_VENDOR;
    if (get32(f + 20) != dev->deviceID) return PIPELINE_CACHE_DEVICE;
    if (get32(f + 24) != dev->driverVersion) return PIPELINE_CACHE_DRIVER;
    if (memcmp(f + 32, dev->uuid, PIPELINE_CACHE_UUID_SIZE) != 0) return PIPELINE_CACHE_UUID;

    const uint8_t* bytes = f + PIPELINE_CACHE_HEADER_SIZE;
    uint32_t sum = (haveChecksum && checkedLength == length) ? preChecksum : checksum(bytes, length);
    if (sum != get32(f + 48)) return PIPELINE_CACHE_CHECKSUM;
    if (!payloadIsDevice(dev, bytes, length)) return PIPELINE_CACHE_PAYLOAD;

    if (payload) *payload = bytes;
    if (payloadSize) *payloadSize = length;
    return PIPELINE_CACHE_OK;
}

PipelineCacheResult pipelineCacheRead(const PipelineCacheDevice* dev, const void* file, size_t fileSize,
                                      const void** payload, size_t* payloadSize) {
    return pipelineCacheReadChecked(dev, file, fileSize, 0, 0, 0, payload, payloadSize);
}

const char* pipelineCacheResultName(PipelineCacheResult r) {
    switch (r) {
    case PIPELINE_CACHE_OK: return "ok";
    case PIPELINE_CACHE_EMPTY: return "empty";
    case PIPELINE_CACHE_UNKNOWN: return "unknown format";
    case PIPELINE_CACHE_TRUNCATED: return "truncated";
    case PIPELINE_CACHE_LENGTH: return "invalid length";
    case PIPELINE_CACHE_VENDOR: return "another vendor";
    case PIPELINE_CACHE_DEVICE: return "another device";
    case PIPELINE_CACHE_DRIVER: return "another driver version";
    case PIPELINE_CACHE_UUID: return "another pipeline cache UUID";
    case PIPELINE_CACHE_CHECKSUM: return "damaged";
    case PIPELINE_CACHE_PAYLOAD: return "the driver's header is another device's";
    }
    return "?";
}
