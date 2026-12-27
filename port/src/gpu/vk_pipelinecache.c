/*
 * The pipelines' cache, kept on disk between runs (xg-rsej).
 *
 * Every pipeline (vk.c, vk_scene.c, shaderchain.c) is created through one
 * VkPipelineCache. What the driver put in it is written to a file once the
 * pipelines of a start (or of an option turned on during play) are made, and
 * given back to the driver at the next start, which then compiles nothing it
 * compiled before.
 *
 * Until now the port relied on the driver's own shader cache alone. That one
 * is the driver's to fill and to limit: with it full of an earlier driver
 * version's entries (1 GB, the driver's limit) an RTX 3070 Ti stored nothing
 * new, and every start compiled the scene's and the 4x Scene MSAA's pipelines
 * again. Other drivers keep none at all. Measured with the driver's cache
 * turned off, a start at 4x Scene MSAA with the scene effects on, to the
 * first vblanks: that card 10 to 14 s without this file and 0.8 s with it;
 * an Intel UHD 770 (Mesa) 37 s and 0.9 s. With the driver's cache working a
 * start takes the same either way. (What the file does not change: that
 * NVIDIA driver, without a cache of its own, still compiles in a thread of
 * its own during the first seconds of play.)
 *
 * The file: <save folder>/cache/vulkan-pipelines.bin (the saves backup leaves
 * the cache folder out). XG_VK_PIPELINE_CACHE=<file> names another;
 * XG_VK_PIPELINE_CACHE=none: no cache object and no file, the pipelines made
 * as before. A headless run (XG_HEADLESS, the tests' devices) keeps no file
 * unless one is named: thousands of test runs would each write theirs. The
 * start after one that died in the GPU's setup (vk_safestart.c) uses none and
 * removes the file: what the driver wrote before is not handed back to a
 * driver that may have died on it. Later safe starts make a new one, except
 * at the safest level.
 *
 * Its layout and its checks are pipelinecache.h's: a head with the device,
 * the driver's version and the data's checksum, then the driver's data as
 * vkGetPipelineCacheData gave it. A file is given to the driver only when
 * all of it checks: whole, unchanged, and written by this device with this
 * driver. A driver is free to refuse data it does not know (or to fail on
 * it: a cut-off or foreign file has crashed drivers), so nothing unchecked
 * reaches it; and when it refuses checked data all the same, the cache
 * starts empty.
 *
 * Threads: the specification has the cache's use in the creation calls
 * synchronised by the implementation, so the game thread and the threads that
 * compile pipelines (the scene's, the MSAA's) share it as it is. The file is
 * written by a thread of its own, started from the game thread's vblank
 * (pipelineCacheTick) once no pipeline has been made for PIPELINE_CACHE_SETTLE,
 * and at the end of the run if something is still unwritten. Reading the data
 * (vkGetPipelineCacheData) needs no synchronisation with the creation calls
 * either. The file is replaced whole (written beside it, then renamed).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vk_internal.h"
#include "pipelinecache.h"
#include "system/env.h"
#include "system/settings.h"
#include "system/cores.h"

#define PIPELINE_CACHE_SETTLE 3000000000ull /* ns without a new pipeline before the file is written */
#define PIPELINE_CACHE_MOST ((size_t)256 << 20) /* more than this is not kept (shader presets' passes are the largest) */
/* A file past this is not taken up again: the cache starts empty and the next writing replaces it. The driver
 * only ever adds to a cache, so the pipelines of every version of the game played would stay in the file. */
#define PIPELINE_CACHE_RENEW ((size_t)96 << 20)

static struct {
    VkPipelineCache cache;
    PipelineCacheDevice device;
    char path[1024];     /* "": no file */
    SDL_AtomicInt used;  /* creation calls that took the cache (pipelineCacheUse) */
    int seen;            /* `used` at the last vblank, and when it last changed */
    uint64_t seenAt;
    int written;         /* `used` when the file was last written (or its writing started) */
    size_t taken;        /* the data taken from the file at the start, bytes (0: none) */
    size_t fileSize;     /* the data the file holds, bytes */
    SDL_Thread* thread;  /* the writer, while it runs */
    SDL_AtomicInt running;
} pc;

/* Startup preload: read and checksum the cache file while Vulkan loads the
 * driver, creates the instance and opens the device. */
static struct {
    SDL_Thread* thread;
    char path[1024];
    void* file;
    size_t size;
    size_t checkedLength;
    uint32_t checksum;
    int haveChecksum;
} pcPreload;

static int SDLCALL preloadRun(void* unused) {
    (void)unused;
    size_t size = 0;
    void* file = SDL_LoadFile(pcPreload.path, &size);
    pcPreload.file = file;
    pcPreload.size = size;
    if (file != NULL && size > PIPELINE_CACHE_HEADER_SIZE) {
        size_t payloadSize = size - PIPELINE_CACHE_HEADER_SIZE;
        if (payloadSize <= PIPELINE_CACHE_RENEW) {
            pcPreload.checksum = pipelineCacheChecksum((const uint8_t*)file + PIPELINE_CACHE_HEADER_SIZE, payloadSize);
            pcPreload.checkedLength = payloadSize;
            pcPreload.haveChecksum = 1;
        }
    }
    return 0;
}

void pipelineCachePreloadCancel(void) {
    if (pcPreload.thread != NULL) {
        SDL_WaitThread(pcPreload.thread, NULL);
        pcPreload.thread = NULL;
    }
    if (pcPreload.file != NULL) {
        SDL_free(pcPreload.file);
        pcPreload.file = NULL;
    }
    memset(&pcPreload, 0, sizeof pcPreload);
}

void pipelineCachePreload(int headless) {
    pipelineCachePreloadCancel();
    const char* named = envText("XG_VK_PIPELINE_CACHE");
    if (named != NULL && envWord(named, "none")) return;
    pipelineCachePath(headless, pcPreload.path, sizeof pcPreload.path);
    if (pcPreload.path[0] == '\0') return;
    pcPreload.thread = hostThreadCreate(preloadRun, "pipeline preload", NULL);
    if (pcPreload.thread == NULL) pcPreload.path[0] = '\0';
}

void pipelineCachePath(int headless, char* out, size_t size) {
    out[0] = '\0';
    const char* named = envText("XG_VK_PIPELINE_CACHE");
    if (named != NULL) {
        if (!envWord(named, "none")) snprintf(out, size, "%s", named);
        return;
    }
    if (headless) return;
    static const char name[] = "/vulkan-pipelines.bin";
    char* pref = userFolder();
    if (pref == NULL) return;
    int n = snprintf(out, size, "%scache", pref);
    SDL_free(pref);
    if (n < 0 || (size_t)n + sizeof name > size || !SDL_CreateDirectory(out)) {
        out[0] = '\0';
        return;
    }
    memcpy(out + n, name, sizeof name);
}

void pipelineCacheOpen(int headless) {
    memset(&pc, 0, sizeof pc);
    const char* named = envText("XG_VK_PIPELINE_CACHE");
    if (named != NULL && envWord(named, "none")) {
        pipelineCachePreloadCancel();
        return;
    }
    if (vk.safeNoCache) {
        pipelineCachePreloadCancel();
        /* A safe start (vk_safestart.c): the driver is handed nothing it wrote before, and keeps nothing. */
        char path[sizeof pc.path];
        pipelineCachePath(headless, path, sizeof path);
        if (path[0] != '\0' && SDL_GetPathInfo(path, NULL)) {
            SDL_RemovePath(path);
            gpuLog("vulkan: pipeline cache: off for a safe start (%s removed)", path);
        } else {
            gpuLog("vulkan: pipeline cache: off for a safe start");
        }
        return;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    pc.device.vendorID = props.vendorID;
    pc.device.deviceID = props.deviceID;
    pc.device.driverVersion = props.driverVersion;
    memcpy(pc.device.uuid, props.pipelineCacheUUID, sizeof pc.device.uuid);
    pipelineCachePath(headless, pc.path, sizeof pc.path);
    size_t size = 0, dataSize = 0, checkedLength = 0;
    uint32_t preChecksum = 0;
    int haveChecksum = 0;
    void* file = NULL;
    if (pcPreload.thread != NULL) {
        SDL_WaitThread(pcPreload.thread, NULL);
        pcPreload.thread = NULL;
        if (pc.path[0] != '\0' && strcmp(pc.path, pcPreload.path) == 0) {
            file = pcPreload.file;
            size = pcPreload.size;
            haveChecksum = pcPreload.haveChecksum;
            checkedLength = pcPreload.checkedLength;
            preChecksum = pcPreload.checksum;
            pcPreload.file = NULL;
        }
        pipelineCachePreloadCancel();
    } else if (pc.path[0] != '\0') {
        file = SDL_LoadFile(pc.path, &size);
    }
    const void* data = NULL;
    if (file != NULL) {
        PipelineCacheResult found =
            pipelineCacheReadChecked(&pc.device, file, size, haveChecksum, checkedLength, preChecksum, &data, &dataSize);
        const char* why = pipelineCacheResultName(found);
        if (found == PIPELINE_CACHE_OK && dataSize > PIPELINE_CACHE_RENEW) {
            data = NULL;
            why = "grown large: started again";
        }
        if (data == NULL) gpuLog("vulkan: pipeline cache: %s not used (%s)", pc.path, why);
    }
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = data != NULL ? dataSize : 0;
    ci.pInitialData = data;
    VkResult r = vkCreatePipelineCache(vk.device, &ci, NULL, &pc.cache);
    if (r != VK_SUCCESS && data != NULL) {
        /* The driver refuses data that passed every check: empty then. */
        gpuLog("vulkan: pipeline cache: the driver took none of %s (%d)", pc.path, (int)r);
        data = NULL;
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        r = vkCreatePipelineCache(vk.device, &ci, NULL, &pc.cache);
    }
    if (r != VK_SUCCESS) {
        pc.cache = VK_NULL_HANDLE; /* the pipelines without one, as before */
        pc.path[0] = '\0';
    } else if (data != NULL) {
        pc.taken = pc.fileSize = dataSize;
        gpuLog("vulkan: pipeline cache: %zu KB from %s", dataSize / 1024, pc.path);
    }
    SDL_free(file);
}

size_t pipelineCacheTaken(void) {
    return pc.taken;
}

VkPipelineCache pipelineCacheUse(void) {
    if (pc.cache != VK_NULL_HANDLE) SDL_AddAtomicInt(&pc.used, 1);
    return pc.cache;
}

/* The cache's data to the file, when it has grown past what the file holds. A driver only adds to a cache, so
 * data of the file's size is the file's pipelines again; its bytes need not be (Mesa's differ from run to run,
 * and writing whenever they did rewrote 9 MB at the end of every run on an Intel GPU). */
static void fileWrite(void) {
    uint8_t* file = NULL;
    size_t size = 0, fileSize = 0;
    VkResult r = VK_INCOMPLETE;
    for (int tries = 0; tries < 4 && r == VK_INCOMPLETE; tries++) { /* (it may grow between the two calls) */
        if (vkGetPipelineCacheData(vk.device, pc.cache, &size, NULL) != VK_SUCCESS || size == 0 ||
            size == pc.fileSize || size > PIPELINE_CACHE_MOST) {
            free(file);
            return;
        }
        fileSize = pipelineCacheFileSize(size);
        if (fileSize == 0) {
            free(file);
            return;
        }
        uint8_t* room = realloc(file, fileSize);
        if (room == NULL) {
            free(file);
            return;
        }
        file = room;
        r = vkGetPipelineCacheData(vk.device, pc.cache, &size, file + PIPELINE_CACHE_HEADER_SIZE);
    }
    if (r != VK_SUCCESS || size == 0 || size == pc.fileSize) {
        free(file);
        return;
    }
    fileSize = pipelineCacheFileSize(size);
    /* (0: the driver's data does not open with Vulkan's header for this device: not kept) */
    if (fileSize == 0 ||
        pipelineCacheWrite(&pc.device, file + PIPELINE_CACHE_HEADER_SIZE, size, file, fileSize) != fileSize) {
        free(file);
        return;
    }
    char beside[sizeof pc.path + 8];
    snprintf(beside, sizeof beside, "%s.new", pc.path);
    if (SDL_SaveFile(beside, file, fileSize) && SDL_RenamePath(beside, pc.path)) {
        pc.fileSize = size;
        gpuLog("vulkan: pipeline cache: %zu KB kept in %s", size / 1024, pc.path);
    } else {
        gpuLog("vulkan: pipeline cache: %s not written (%s)", pc.path, SDL_GetError());
        SDL_RemovePath(beside);
    }
    free(file);
}

static int SDLCALL writerRun(void* unused) {
    (void)unused;
    fileWrite();
    SDL_SetAtomicInt(&pc.running, 0);
    return 0;
}

void pipelineCacheTick(void) {
    if (pc.cache == VK_NULL_HANDLE || pc.path[0] == '\0') return;
    if (pc.thread != NULL) {
        if (SDL_GetAtomicInt(&pc.running)) return;
        SDL_WaitThread(pc.thread, NULL);
        pc.thread = NULL;
    }
    int used = SDL_GetAtomicInt(&pc.used);
    if (used == pc.written) return;
    uint64_t now = SDL_GetTicksNS();
    if (used != pc.seen) {
        pc.seen = used;
        pc.seenAt = now;
        return;
    }
    if (now - pc.seenAt < PIPELINE_CACHE_SETTLE) return;
    pc.written = used;
    SDL_SetAtomicInt(&pc.running, 1);
    pc.thread = hostThreadCreate(writerRun, "pipeline cache", NULL);
    if (pc.thread == NULL) {
        SDL_SetAtomicInt(&pc.running, 0);
        pc.written = used - 1; /* at the next settle, or at the end */
    }
}

void pipelineCacheClose(int lost) {
    if (pc.thread != NULL) {
        SDL_WaitThread(pc.thread, NULL);
        pc.thread = NULL;
    }
    if (pc.cache != VK_NULL_HANDLE) {
        if (!lost && pc.path[0] != '\0' && SDL_GetAtomicInt(&pc.used) != pc.written) fileWrite();
        vkDestroyPipelineCache(vk.device, pc.cache, NULL);
    }
    memset(&pc, 0, sizeof pc);
}
