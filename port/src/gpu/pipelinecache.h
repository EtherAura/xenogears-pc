/*
 * The Vulkan pipeline cache's file (xg-rsej): how the port keeps the bytes
 * vkGetPipelineCacheData gives it, for one device and driver, and how it
 * checks them before they may reach vkCreatePipelineCache. No Vulkan call
 * here: bytes in, bytes out.
 *
 * A file is a header of the port's own, then the driver's bytes untouched.
 * Every number is little-endian, at a fixed offset, whatever the host:
 *
 *    0  8  magic "XGVKPIPE"
 *    8  4  format version (PIPELINE_CACHE_FORMAT, 1)
 *   12  4  header size (PIPELINE_CACHE_HEADER_SIZE, 64): where the bytes start
 *   16  4  vendorID       (VkPhysicalDeviceProperties)
 *   20  4  deviceID       (VkPhysicalDeviceProperties)
 *   24  4  driverVersion  (VkPhysicalDeviceProperties; the driver's bytes do
 *                          not carry it, so the port keeps it here)
 *   28  4  the bytes' length
 *   32 16  pipelineCacheUUID (VkPhysicalDeviceProperties)
 *   48  4  the bytes' checksum (32-bit FNV-1a)
 *   52 12  zero
 *   64     the bytes, exactly that length, and nothing after them
 *
 * The bytes themselves must open with Vulkan's own header, version one
 * (VkPipelineCacheHeaderVersionOne: its length, VK_PIPELINE_CACHE_HEADER_VERSION_ONE,
 * vendorID, deviceID, pipelineCacheUUID; 32 bytes, least significant byte
 * first, by the Vulkan specification), naming the same device.
 *
 * Anything else (no file, another format, a short or long file, another
 * device or driver, damaged bytes) is a miss: the game starts with an empty
 * cache, never an error.
 */
#ifndef PORT_GPU_PIPELINECACHE_H
#define PORT_GPU_PIPELINECACHE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PIPELINE_CACHE_FORMAT 1
#define PIPELINE_CACHE_HEADER_SIZE 64
#define PIPELINE_CACHE_UUID_SIZE 16 /* VK_UUID_SIZE */

/* The device and driver a cache belongs to, from VkPhysicalDeviceProperties. */
typedef struct {
    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t driverVersion;
    uint8_t uuid[PIPELINE_CACHE_UUID_SIZE]; /* pipelineCacheUUID */
} PipelineCacheDevice;

/* What pipelineCacheRead found: OK, or why it is a miss. */
typedef enum {
    PIPELINE_CACHE_OK,
    PIPELINE_CACHE_EMPTY,     /* no bytes at all (no file) */
    PIPELINE_CACHE_UNKNOWN,   /* not this format, or another version of it */
    PIPELINE_CACHE_TRUNCATED, /* shorter than its header says */
    PIPELINE_CACHE_LENGTH,    /* a length that cannot be: header size, bytes too short, data after them */
    PIPELINE_CACHE_VENDOR,    /* another vendorID */
    PIPELINE_CACHE_DEVICE,    /* another deviceID */
    PIPELINE_CACHE_DRIVER,    /* another driverVersion */
    PIPELINE_CACHE_UUID,      /* another pipelineCacheUUID */
    PIPELINE_CACHE_CHECKSUM,  /* the bytes are not the ones written */
    PIPELINE_CACHE_PAYLOAD,   /* the bytes' own Vulkan header is not this device's */
} PipelineCacheResult;

/* The file's length for `payloadSize` bytes; 0 when it cannot be one. */
size_t pipelineCacheFileSize(size_t payloadSize);

/* Writes the file for `payload` (vkGetPipelineCacheData's bytes for `dev`)
 * into out[0..outSize). Returns its length, or 0 when the bytes are not a
 * cache of `dev` (pipelineCacheRead would refuse them) or out is too short. */
size_t pipelineCacheWrite(const PipelineCacheDevice* dev, const void* payload, size_t payloadSize, void* out,
                          size_t outSize);

/* 32-bit FNV-1a checksum over `data[0..size)`. */
uint32_t pipelineCacheChecksum(const void* data, size_t size);

/* Checks file[0..fileSize) for `dev`. On PIPELINE_CACHE_OK *payload points at
 * the bytes inside `file` and *payloadSize is their length; on a miss they are
 * NULL and 0. `file` may be NULL when fileSize is 0. */
PipelineCacheResult pipelineCacheRead(const PipelineCacheDevice* dev, const void* file, size_t fileSize,
                                      const void** payload, size_t* payloadSize);

/* As pipelineCacheRead, reusing a checksum already computed over the payload
 * (haveChecksum != 0) when the file's payload length matches `checkedLength`. */
PipelineCacheResult pipelineCacheReadChecked(const PipelineCacheDevice* dev, const void* file, size_t fileSize,
                                             int haveChecksum, size_t checkedLength, uint32_t preChecksum,
                                             const void** payload, size_t* payloadSize);

/* A result's name, for the log. */
const char* pipelineCacheResultName(PipelineCacheResult r);

#ifdef __cplusplus
}
#endif

#endif
