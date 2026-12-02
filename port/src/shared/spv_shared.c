/*
 * The compiled shaders, once for all the parts of an executable with both releases (port/CMakeLists.txt
 * XG_BOTH_RELEASES): each part's GPU code only declares them (XG_SHARED_DATA, tools/spv_header.py), and
 * this file, linked once outside the parts, defines them.
 */
#include <stdint.h>

#define XG_SPV_SHARED_DEFINITIONS
#include "xg_spv_all.h"
