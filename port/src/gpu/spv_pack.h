/*
 * The compiled shaders of a program that keeps them once and packed (spv_pack.c).
 */
#ifndef XG_SPV_PACK_H
#define XG_SPV_PACK_H

#include <stddef.h>
#include <stdint.h>

/* The words of all shaders, as tools/spv_pack.py packed them, into out, which takes exactly outWords. sums: their
 * check sums as the caller's code was built with. NULL when done; else what is wrong with the pack (English, for
 * the log), and out is not to be used. (Only in a program that packs them, and in this file's test.) */
const char* spvUnpack(const uint32_t* pack, size_t packWords, uint32_t* out, size_t outWords, const uint64_t sums[2]);

/* This program's shaders. shaderWordsStart (main.c) begins to unpack them on a thread, beside the window's and the
 * driver's start; shaderWordsReady (vk.c gvkInit) waits until they are there, before the first one is made
 * (shaderModule). Concurrent callers share the wait. shaderWordsShutdown joins an outstanding thread even
 * when the start ended before the GPU was ready. Plain shaders need none of this. */
enum { SHADER_WORDS_DAMAGED, SHADER_WORDS_READY, SHADER_WORDS_NO_MEMORY };
void shaderWordsStart(void);
int shaderWordsReady(void); /* SHADER_WORDS_* above */
void shaderWordsShutdown(void);

#endif
