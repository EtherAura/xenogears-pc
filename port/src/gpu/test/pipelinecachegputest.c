/*
 * The pipelines' cache on a device (gpu/vk_pipelinecache.c; its file's layout
 * and checks have their own test on made-up bytes, pipelinecachetest.c).
 *
 * With the file in the scratch folder (XG_VK_PIPELINE_CACHE):
 *   - a start with no file writes one at its end, whole and this device's;
 *   - a start with that file takes all of its data;
 *   - a start whose pipelines have settled writes the file from its own
 *     thread during the run (pipelineCacheTick), not only at the end;
 *   - a changed byte, a cut-off file and another device's file are each
 *     refused, the device starts all the same and its end leaves a good
 *     file again;
 *   - XG_VK_PIPELINE_CACHE=none reads and writes none.
 *
 *   pipelinecachegputest <scratch dir>
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/vk_internal.h"
#include "gpu/pipelinecache.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static char path[1200];
static PipelineCacheDevice real;

/* The file as it is on disk: 1 whole and the device's, 0 not, -1 none. */
static int fileGood(size_t* dataSize) {
    size_t size = 0;
    void* file = SDL_LoadFile(path, &size);
    if (file == NULL) return -1;
    const void* data = NULL;
    size_t n = 0;
    int good = pipelineCacheRead(&real, file, size, &data, &n) == PIPELINE_CACHE_OK;
    if (dataSize != NULL) *dataSize = good ? n : 0;
    SDL_free(file);
    return good;
}

static int start(void) {
    CHECK(gpuInit(NULL));
    gpuVBlank();
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    real.vendorID = props.vendorID;
    real.deviceID = props.deviceID;
    real.driverVersion = props.driverVersion;
    memcpy(real.uuid, props.pipelineCacheUUID, sizeof real.uuid);
    return 0;
}

/* A start with `file` (size bytes) in place of the good one: refused, the
 * device there all the same, and a good file again after its end. */
static int refused(const void* file, size_t size) {
    CHECK(SDL_SaveFile(path, file, size));
    CHECK(fileGood(NULL) == 0);
    CHECK(start() == 0);
    CHECK(pipelineCacheTaken() == 0);
    gpuShutdown();
    CHECK(fileGood(NULL) == 1);
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: pipelinecachegputest <scratch dir>\n");
        return 2;
    }
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_CLOCK", "step") == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    snprintf(path, sizeof path, "%s/pipelines.bin", argv[1]);
    CHECK(SDL_CreateDirectory(argv[1]));
    SDL_RemovePath(path);
    CHECK(testSetEnv("XG_VK_PIPELINE_CACHE", path) == 0);

    /* No file: nothing taken, one written at the end. */
    CHECK(start() == 0);
    CHECK(pipelineCacheTaken() == 0);
    gpuShutdown();
    size_t first = 0;
    CHECK(fileGood(&first) == 1);
    CHECK(first > 0);

    /* That file: all of it taken, and still good after the run. */
    CHECK(start() == 0);
    CHECK(pipelineCacheTaken() == first);
    gpuShutdown();
    CHECK(fileGood(NULL) == 1);

    /* The writer, during a run: no file, and one is there before the end. */
    SDL_RemovePath(path);
    CHECK(start() == 0);
    CHECK(pipelineCacheTaken() == 0);
    pipelineCacheTick(); /* sees the start's pipelines */
    CHECK(fileGood(NULL) == -1);
    int there = -1;
    for (int i = 0; i < 400 && there != 1; i++) { /* the settle time, then the writer: 20 s at most */
        SDL_Delay(50);
        pipelineCacheTick();
        there = fileGood(NULL);
    }
    CHECK(there == 1);
    gpuShutdown();
    size_t whole = 0;
    CHECK(fileGood(&whole) == 1);

    /* Refused files. */
    size_t size = 0;
    uint8_t* good = SDL_LoadFile(path, &size);
    CHECK(good != NULL && size == pipelineCacheFileSize(whole));
    uint8_t* bad = malloc(size);
    CHECK(bad != NULL);
    memcpy(bad, good, size);
    bad[size - 1] ^= 0x01; /* a changed byte */
    CHECK(refused(bad, size) == 0);
    CHECK(refused(good, size - 1) == 0); /* cut off */
    CHECK(refused(good, PIPELINE_CACHE_HEADER_SIZE / 2) == 0);
    PipelineCacheDevice other = real; /* another device's, whole under its own head */
    other.deviceID ^= 0x5A5A;
    memcpy(bad, good + PIPELINE_CACHE_HEADER_SIZE, whole);
    bad[12] = (uint8_t)other.deviceID; /* the device in Vulkan's own header, least significant byte first */
    bad[13] = (uint8_t)(other.deviceID >> 8);
    bad[14] = (uint8_t)(other.deviceID >> 16);
    bad[15] = (uint8_t)(other.deviceID >> 24);
    uint8_t* foreign = malloc(size);
    CHECK(foreign != NULL);
    CHECK(pipelineCacheWrite(&other, bad, whole, foreign, size) == size);
    CHECK(refused(foreign, size) == 0);
    free(foreign);
    free(bad);
    SDL_free(good);

    /* none: no file read, none written. */
    SDL_RemovePath(path);
    CHECK(testSetEnv("XG_VK_PIPELINE_CACHE", "none") == 0);
    CHECK(start() == 0);
    CHECK(pipelineCacheTaken() == 0);
    gpuShutdown();
    CHECK(fileGood(NULL) == -1);

    SDL_Quit();
    printf("pipelinecachegputest: %d checks passed\n", checks);
    return 0;
}
