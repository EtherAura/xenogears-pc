/* The unpacker's lifetime without a device. Include it here so we can count joins and refuse
 * its allocations and thread starts without affecting SDL's own. */
#include <SDL3/SDL.h>
#include <stdlib.h>
#include "system/cores.h"
#include "gpu/gpu_internal.h"
#include "test/check.h"

static int checks, noThread, noMemoryForDecoder;
static SDL_AtomicInt starts, joins, allocations;

static void* allocate(size_t size) {
    SDL_AddAtomicInt(&allocations, 1);
    return noMemoryForDecoder ? NULL : malloc(size);
}

static SDL_Thread* start(SDL_ThreadFunction fn, const char* name, void* data) {
    SDL_AddAtomicInt(&starts, 1);
    return noThread ? NULL : SDL_CreateThread(fn, name, data);
}

static void join(SDL_Thread* thread, int* status) {
    SDL_AddAtomicInt(&joins, 1);
    SDL_WaitThread(thread, status);
}

void gpuLog(const char* fmt, ...) { (void)fmt; }

#undef hostThreadCreate
#define hostThreadCreate start
#define SDL_WaitThread join
#define malloc allocate
#include "../spv_pack.c"
#undef malloc
#undef SDL_WaitThread

static int SDLCALL waitForWords(void* unused) {
    (void)unused;
    return shaderWordsReady();
}

int main(void) {
    shaderWordsShutdown();
    CHECK(SDL_GetAtomicInt(&starts) == 0);
    shaderWordsStart();
    shaderWordsStart();
    shaderWordsShutdown(); /* no driver or window */
    shaderWordsShutdown();
    CHECK(SDL_GetAtomicInt(&starts) == 1 && SDL_GetAtomicInt(&joins) == 1);

    noThread = 1;
    SDL_SetAtomicInt(&allocations, 0);
    shaderWordsStart();
    shaderWordsShutdown(); /* no worker and no use for the shaders */
    CHECK(SDL_GetAtomicInt(&allocations) == 0);
    noMemoryForDecoder = 1;
    CHECK(shaderWordsReady() == SHADER_WORDS_NO_MEMORY); /* synchronous fallback */
    CHECK(SDL_GetAtomicInt(&allocations) != 0);
    noThread = 0;
    shaderWordsStart();
    CHECK(shaderWordsReady() == SHADER_WORDS_NO_MEMORY);
    CHECK(SDL_GetAtomicInt(&joins) == 2);
    noMemoryForDecoder = 0;

    /* Retry, with two callers waiting on the same worker. */
    shaderWordsStart();
    SDL_Thread* other = SDL_CreateThread(waitForWords, "second caller", NULL);
    CHECK(other != NULL);
    CHECK(shaderWordsReady() == SHADER_WORDS_READY);
    int result;
    SDL_WaitThread(other, &result);
    CHECK(result == SHADER_WORDS_READY);
    shaderWordsShutdown();
    CHECK(SDL_GetAtomicInt(&starts) == 5 && SDL_GetAtomicInt(&joins) == 3);
    printf("spvthreadtest: %d checks passed\n", checks);
    return 0;
}
