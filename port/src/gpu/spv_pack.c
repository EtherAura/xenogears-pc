/*
 * The compiled shaders of a program that keeps them once (port/CMakeLists.txt XG_SHARED_DATA: both engines of one
 * executable, all game libraries of an Android app) and packed (XG_PACK_SHADERS). It carries the pack, xgSpvPack
 * (port/src/shared/spv_shared.c), and unpacks it at its start into xgSpvWords, whose members the renderer's code
 * names as its shaders (tools/spv_header.py). tools/spv_pack.py packs them and says how the pack is laid out; the
 * numbers here are its numbers.
 */
#include "spv_pack.h"

#if defined(XG_PACK_SHADERS) || defined(XG_SPV_PACK_TEST)
#include <stdlib.h>

#include "../../third_party/libchdr/deps/lzma-26.02/include/LzmaDec.h"

enum {
    HEAD_WORDS = 12,    /* the pack's: magic, counts, check sums, sizes, LZMA's properties */
    SHAPE_WORDS = 128,  /* two bytes for each opcode below SHAPED */
    SHAPED = 256,
    ALL_IDS = 255,      /* a shape's ids: all the words left */
    MODULE_WORDS = 5,   /* a SPIR-V module's own header */
};

static const char noMemory[] = "no memory";

static void* take(ISzAllocPtr unused, size_t size) {
    (void)unused;
    return malloc(size);
}

static void give(ISzAllocPtr unused, void* memory) {
    (void)unused;
    free(memory);
}

/* One shader's ids, which the pack holds relative to the results before them, as they were. 0 when its
 * instructions do not fill it exactly. */
static int restore(uint32_t* word, uint32_t words, const uint8_t* shapes) {
    static const uint8_t plainShape[2] = {0, 0};
    uint32_t last = 0;
    if (words < MODULE_WORDS) return 0;
    for (uint32_t at = MODULE_WORDS; at < words;) {
        uint32_t size = word[at] >> 16, opcode = word[at] & 0xFFFF;
        if (size == 0 || size > words - at) return 0;
        const uint8_t* shape = opcode < SHAPED ? shapes + 2 * opcode : plainShape;
        uint32_t hasType = shape[0] & 1, hasResult = shape[0] >> 1 & 1, plain = shape[0] >> 2, ids = shape[1];
        uint32_t fixed = 1 + hasType + hasResult + plain;
        if (fixed > size) return 0;
        if (hasResult) {
            uint32_t* result = &word[at + 1 + hasType];
            last = *result += last + 1;
        }
        if (ids == ALL_IDS || ids > size - fixed) ids = size - fixed;
        for (uint32_t *id = &word[at + fixed], *end = id + ids; id < end; id++) {
            uint32_t w = *id;
            *id = w & 1 ? w >> 1 : last - (w >> 1 | (w & 0x80000000u));
        }
        at += size;
    }
    return 1;
}

const char* spvUnpack(const uint32_t* pack, size_t packWords, uint32_t* out, size_t outWords, const uint64_t sums[2]) {
    if (packWords < HEAD_WORDS + SHAPE_WORDS || pack[0] != 0x50534758u || pack[1] != 0x314B5056u) return "not a pack";
    uint32_t shaders = pack[2];
    if (pack[3] != outWords || (pack[4] | (uint64_t)pack[5] << 32) != sums[0] ||
        (pack[6] | (uint64_t)pack[7] << 32) != sums[1]) {
        return "another program's shaders";
    }
    size_t nameWords = pack[8] / 4u + (pack[8] % 4u != 0), dataWords = pack[9] / 4u + (pack[9] % 4u != 0);
    size_t left = packWords - HEAD_WORDS - SHAPE_WORDS;
    if (shaders > left || nameWords > left - shaders || dataWords > left - shaders - nameWords) return "cut short";
    const uint8_t* shapes = (const uint8_t*)(pack + HEAD_WORDS);
    const uint32_t* sizes = pack + HEAD_WORDS + SHAPE_WORDS;

    ISzAlloc memory = {take, give};
    SizeT made = (SizeT)outWords * 4, read = pack[9];
    ELzmaStatus status;
    SRes result = LzmaDecode((Byte*)out, &made, (const Byte*)(sizes + shaders + nameWords), &read,
                             (const Byte*)(pack + 10), LZMA_PROPS_SIZE, LZMA_FINISH_END, &status, &memory);
    if (result == SZ_ERROR_MEM) return noMemory;
    if (result != SZ_OK || made != (SizeT)outWords * 4) return "damaged";

    size_t at = 0;
    for (uint32_t i = 0; i < shaders; i++) {
        if (sizes[i] > outWords - at || !restore(out + at, sizes[i], shapes)) return "damaged";
        at += sizes[i];
    }
    uint64_t sum = 0, sumOfSums = 0;
    for (size_t i = 0; i < outWords; i++) {
        sum += out[i];
        sumOfSums += sum;
    }
    return at == outWords && sum == sums[0] && sumOfSums == sums[1] ? NULL : "damaged";
}
#endif

#ifdef XG_PACK_SHADERS
#include <SDL3/SDL.h>

#include "../system/cores.h"
#include "gpu_internal.h"
#include "xg_spv_words.h"

static struct {
    SDL_Thread* thread;
    SDL_InitState started, ready;
    const char* wrong;
    uint64_t from, took; /* ns */
} words;

static int SDLCALL unpackRun(void* unused) {
    (void)unused;
    static const uint64_t sums[2] = XG_SPV_SUMS;
    words.wrong = spvUnpack(xgSpvPack, xgSpvPackWords, (uint32_t*)&xgSpvWords, sizeof xgSpvWords / sizeof(uint32_t), sums);
    words.took = SDL_GetTicksNS() - words.from;
    return 0;
}

void shaderWordsStart(void) {
    if (!SDL_ShouldInit(&words.started)) return;
    words.from = SDL_GetTicksNS(); /* (not on the thread: SDL_Init, beside it, must not start SDL's clock at the same time) */
    words.thread = hostThreadCreate(unpackRun, "xg-shaders", NULL);
    SDL_SetInitialized(&words.started, true);
}

/* The caller owns ready. Only one caller can join the thread or unpack in its place. */
static void joinWorker(void) {
    if (words.thread != NULL) SDL_WaitThread(words.thread, NULL);
    words.thread = NULL;
}

void shaderWordsShutdown(void) {
    if (!SDL_ShouldInit(&words.ready)) return; /* already joined */
    if (SDL_ShouldQuit(&words.started)) {
        joinWorker(); /* no thread: no reason to unpack on the way out */
        SDL_SetInitialized(&words.started, false);
    }
    SDL_SetInitialized(&words.ready, false);
}

int shaderWordsReady(void) {
    if (!SDL_ShouldInit(&words.ready)) return SHADER_WORDS_READY;
    uint64_t from = SDL_GetTicksNS();
    shaderWordsStart();
    if (words.thread != NULL) joinWorker();
    else unpackRun(NULL);
    if (words.wrong != NULL) {
        int result = words.wrong == noMemory ? SHADER_WORDS_NO_MEMORY : SHADER_WORDS_DAMAGED;
        gpuLog("vulkan: the program's shaders cannot be unpacked: %s", words.wrong);
        if (SDL_ShouldQuit(&words.started)) SDL_SetInitialized(&words.started, false);
        SDL_SetInitialized(&words.ready, false); /* allow another try */
        return result;
    }
    gpuLog("vulkan: the shaders unpacked in %.0f ms beside the start (waited %.0f ms)", (double)words.took / 1e6,
           (double)(SDL_GetTicksNS() - from) / 1e6);
    SDL_SetInitialized(&words.ready, true);
    return SHADER_WORDS_READY;
}
#else
void shaderWordsStart(void) {
}

void shaderWordsShutdown(void) {
}

int shaderWordsReady(void) {
    return SHADER_WORDS_READY;
}
#endif
