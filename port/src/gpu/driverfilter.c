/*
 * The Vulkan loader's driver filter for the device in use (driverfilter.h,
 * xg-auhu). Facts: VkDriverId's values (the Vulkan specification), the
 * manifest file names each driver installs, and the loader's filter variable
 * (Vulkan-Loader's documentation); the code is this file's own.
 */
#include "gpu/driverfilter.h"

#include <stddef.h>

/* VkDriverId, by value: the names are not all in every platform's headers. */
enum {
    DRIVER_AMD_PROPRIETARY = 1,
    DRIVER_AMD_OPEN_SOURCE = 2,
    DRIVER_MESA_RADV = 3,
    DRIVER_NVIDIA_PROPRIETARY = 4,
    DRIVER_INTEL_PROPRIETARY_WINDOWS = 5,
    DRIVER_INTEL_OPEN_SOURCE_MESA = 6,
    DRIVER_MESA_LLVMPIPE = 13,
    DRIVER_MESA_TURNIP = 18,
    DRIVER_MESA_V3DV = 19,
    DRIVER_MESA_PANVK = 20,
    DRIVER_MESA_VENUS = 22,
    DRIVER_MESA_DOZEN = 23,
    DRIVER_MESA_NVK = 24,
    DRIVER_IMAGINATION_OPEN_SOURCE_MESA = 25,
};

/* Substrings rather than whole names: the architecture and the folder differ
 * from system to system, and a glob that names the manifest's own stem
 * cannot match another driver's file by its folder. */
const char* driverFilterGlobs(uint32_t driverID) {
    switch (driverID) {
    case DRIVER_AMD_PROPRIETARY:
    case DRIVER_AMD_OPEN_SOURCE: return "*amd_icd*,*amd_pro_icd*,*amd-vulkan*,*amdvlk*";
    case DRIVER_MESA_RADV: return "*radeon_icd*";
    case DRIVER_NVIDIA_PROPRIETARY: return "*nvidia_icd*,*nv-vk*";
    case DRIVER_INTEL_PROPRIETARY_WINDOWS: return "*igvk*";
    case DRIVER_INTEL_OPEN_SOURCE_MESA: return "*intel_icd*,*intel_hasvk_icd*";
    case DRIVER_MESA_LLVMPIPE: return "*lvp_icd*";
    case DRIVER_MESA_TURNIP: return "*freedreno_icd*";
    case DRIVER_MESA_V3DV: return "*broadcom_icd*";
    case DRIVER_MESA_PANVK: return "*panfrost_icd*";
    case DRIVER_MESA_VENUS: return "*virtio_icd*";
    case DRIVER_MESA_DOZEN: return "*dzn_icd*";
    case DRIVER_MESA_NVK: return "*nouveau_icd*";
    case DRIVER_IMAGINATION_OPEN_SOURCE_MESA: return "*powervr_mesa_icd*";
    default: return NULL;
    }
}

int driverFilterDrops(const DriverFilterDevice* devices, int count, int chosen) {
    if (devices == NULL || chosen < 0 || chosen >= count || driverFilterGlobs(devices[chosen].driverID) == NULL) return 0;
    int drops = 0;
    for (int i = 0; i < count; i++) {
        /* (a device that does not say its driver is another's: it is not the chosen one's) */
        if (i != chosen && devices[i].gpu && devices[i].driverID != devices[chosen].driverID) drops++;
    }
    return drops;
}
