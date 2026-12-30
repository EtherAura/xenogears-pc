/*
 * The compiled shaders, once for all the parts of an executable made of parts and for all the game libraries of an
 * Android app (port/CMakeLists.txt XG_SHARED_DATA). This file, linked once outside them, holds the shaders packed
 * (XG_PACK_SHADERS, tools/spv_pack.py) and the memory that the engine that runs unpacks them into
 * (port/src/gpu/spv_pack.c); or, in a program that does not pack them, the shaders as they are.
 */
#include "xg_spv_words.h"

#ifdef XG_PACK_SHADERS
const uint32_t xgSpvPack[] = {
#include "xg_spv_pack.inc"
};
const uint32_t xgSpvPackWords = sizeof xgSpvPack / sizeof xgSpvPack[0];
XgSpvWords xgSpvWords;
#else
const XgSpvWords xgSpvWords = {
#include "xg_spv_plain.inc"
};
#endif
