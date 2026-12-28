/* Which device takes render passes by default on Android (vk.c, the only
 * caller, asks on Android alone). It reads only what it is given, so its test
 * (test/dxtselecttest.c) runs it on made-up devices, on any host. */
#ifndef PORT_GPU_VK_DXT_H
#define PORT_GPU_VK_DXT_H

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

/* On the Android DXT-48-1536, dynamic rendering loses MSAA samples and large
 * passes can fail at command end. Use render passes with core barriers and
 * shaders. An explicit compatibility choice (including 0) or a requested
 * tile path keeps its usual meaning.
 * requested: envText("XG_VK_COMPAT"), NULL when unset or empty. */
static inline int dxtRenderPassDefault(const VkPhysicalDeviceProperties* p, int compat, int interlock,
                                       const char* requested, int tile, int nativeOnly) {
    unsigned minor = VK_API_VERSION_MINOR(p->apiVersion);
    return !compat && !interlock && !requested && !tile && !nativeOnly &&
           p->vendorID == 0x1010 && p->deviceID == 0x71061212 &&
           VK_API_VERSION_MAJOR(p->apiVersion) == 1 && (minor == 3 || minor == 4);
}

#endif
