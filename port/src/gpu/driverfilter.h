/*
 * The Vulkan loader's driver filter for the device in use (xg-auhu): which
 * drivers a run may leave unloaded, and how the loader is told. No Vulkan
 * call here.
 *
 * The loader loads every driver it finds for an instance, and the instance
 * keeps them all for its whole life, whichever device is then used. On a
 * machine with two GPUs a run on one keeps the other's driver open: a
 * laptop's discrete GPU kept awake while the game plays on the integrated
 * one, and on the development machine every test run on the Intel GPU held
 * the NVIDIA driver's descriptors too, until that driver refused new
 * devices (vkCreateDevice failed for whoever came next).
 *
 * The loader can be told to load only some drivers (Vulkan-Loader's
 * LoaderDriverInterface.md, "Driver Filtering", loaders built with the
 * 1.3.234 headers or later): VK_LOADER_DRIVERS_SELECT, a comma-separated
 * list of globs matched against each driver's manifest file name. Nothing
 * in the Vulkan API names a device's manifest, so the globs here come from
 * the device's VkDriverId and the names those drivers are installed under
 * (Mesa's <name>_icd.<arch>.json, NVIDIA's nvidia_icd.json and nv-vk64.json,
 * Intel's igvk64.json, AMD's amd*.json). A name that is not as expected only
 * means the filter finds no such device, and vk.c then goes back to every
 * driver: the filter is never trusted, only tried.
 */
#ifndef PORT_GPU_DRIVERFILTER_H
#define PORT_GPU_DRIVERFILTER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A device as the first instance listed it. */
typedef struct {
    uint32_t driverID; /* VkDriverId (VkPhysicalDeviceDriverProperties), 0 when the device does not say */
    int gpu;           /* a GPU of some kind; 0: a CPU's rasteriser (VK_PHYSICAL_DEVICE_TYPE_CPU) */
} DriverFilterDevice;

/* VK_LOADER_DRIVERS_SELECT's value for a VkDriverId's driver: the globs its
 * manifest's file name matches. NULL for a driver whose manifest names are
 * not known here. */
const char* driverFilterGlobs(uint32_t driverID);

/* How many GPUs of other drivers keeping only devices[chosen]'s driver leaves
 * out: what a filter is worth. 0 (no filter) when there is none, or when
 * the chosen device's driver is not known (driverFilterGlobs). A CPU's
 * rasteriser beside the GPU is not worth an instance made twice. */
int driverFilterDrops(const DriverFilterDevice* devices, int count, int chosen);

#ifdef __cplusplus
}
#endif

#endif
