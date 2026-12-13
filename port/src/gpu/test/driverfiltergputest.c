/*
 * Only the chosen device's driver stays loaded (gpu/vk.c driverNarrow,
 * gpu/driverfilter.c), on the devices this machine has.
 *
 * A start with XG_VK_ALL_DRIVERS=1 lists every device, as before. A plain
 * start then takes the same device, and where the list had a GPU of another
 * driver (driverFilterDrops) the instance in use no longer lists it; on a
 * machine with one GPU nothing changes. The loader's variable is not left
 * set; a filter that finds no such driver goes back to every driver with
 * the same device in use; and a start under the player's own loader variable
 * changes nothing.
 * On a loader with the driver filter (1.3.234 or later) a machine worth a
 * filter must get one: the driver names in driverfilter.c are then right
 * for it.
 *
 *   driverfiltergputest [scratch dir, not used]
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
#include "gpu/driverfilter.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

enum { MOST = 16 };
typedef struct {
    uint32_t count, chosen;
    DriverFilterDevice devices[MOST];
    char names[MOST][VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    char name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE]; /* the device in use */
} Listing;

/* The instance in use: its devices, and which of them is the one in use. */
static int listing(Listing* l) {
    memset(l, 0, sizeof *l);
    l->chosen = MOST;
    VkPhysicalDevice pds[MOST];
    /* As in createDevice, ask for the device count first. Some Android
     * loaders crashed when given the whole array for a single device. */
    CHECK(vkEnumeratePhysicalDevices(vk.instance, &l->count, NULL) == VK_SUCCESS);
    CHECK(l->count != 0);
    if (l->count > MOST) l->count = MOST;
    VkResult r = vkEnumeratePhysicalDevices(vk.instance, &l->count, pds);
    CHECK(r == VK_SUCCESS || r == VK_INCOMPLETE);
    for (uint32_t i = 0; i < l->count; i++) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pds[i], &props);
        l->devices[i].gpu = props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU;
        memcpy(l->names[i], props.deviceName, sizeof l->names[i]);
        if (props.apiVersion >= VK_API_VERSION_1_2) {
            VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
            vkGetPhysicalDeviceProperties2(pds[i], &p2);
            l->devices[i].driverID = (uint32_t)driver.driverID;
        }
        if (pds[i] == vk.physical) {
            l->chosen = i;
            memcpy(l->name, props.deviceName, sizeof l->name);
        }
    }
    CHECK(l->chosen < l->count);
    return 0;
}

static int start(Listing* l) {
    CHECK(gpuInit(NULL));
    gpuVBlank();
    CHECK(listing(l) == 0);
    return 0;
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_CLOCK", "step") == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    const char* theirs = SDL_getenv("VK_LOADER_DRIVERS_SELECT");
    if (theirs != NULL && theirs[0] != '\0') {
        printf("driverfiltergputest: VK_LOADER_DRIVERS_SELECT is set here: nothing to check\n");
        return 0;
    }

    /* Every driver, as before. */
    Listing all, kept, again;
    CHECK(testSetEnv("XG_VK_ALL_DRIVERS", "1") == 0);
    CHECK(start(&all) == 0);
    CHECK(gvkDriversDropped() == 0);
    uint32_t loader = VK_API_VERSION_1_0;
    vkEnumerateInstanceVersion(&loader);
    gpuShutdown();
    int worth = driverFilterDrops(all.devices, (int)all.count, (int)all.chosen);

    /* The chosen device's driver alone, where another GPU's would stay. */
    CHECK(testSetEnv("XG_VK_ALL_DRIVERS", "0") == 0);
    CHECK(start(&kept) == 0);
    int dropped = gvkDriversDropped();
    CHECK(strcmp(kept.name, all.name) == 0); /* the same device either way */
    CHECK(dropped == 0 || dropped == worth);
    if (loader >= VK_MAKE_API_VERSION(0, 1, 3, 234)) CHECK(dropped == worth); /* this loader has the filter */
    if (dropped > 0) {
        CHECK(kept.count + (uint32_t)dropped <= all.count);
        for (uint32_t i = 0; i < kept.count; i++) { /* no GPU of another driver is left */
            CHECK(!kept.devices[i].gpu || kept.devices[i].driverID == kept.devices[kept.chosen].driverID);
        }
    } else {
        CHECK(kept.count == all.count);
    }
    const char* left = SDL_getenv("VK_LOADER_DRIVERS_SELECT"); /* ours only while the instance was made */
    CHECK(left == NULL || left[0] == '\0');
    gpuShutdown();

    /* A filter that finds no such driver: back to every driver, the same device in use. */
    CHECK(testSetEnv("XG_TEST_VK_DRIVER_GLOBS", "*no-driver-by-this-name*") == 0);
    CHECK(start(&again) == 0);
    CHECK(gvkDriversDropped() == 0);
    CHECK(again.count == all.count && strcmp(again.name, all.name) == 0);
    left = SDL_getenv("VK_LOADER_DRIVERS_SELECT");
    CHECK(left == NULL || left[0] == '\0');
    gpuShutdown();
    CHECK(testSetEnv("XG_TEST_VK_DRIVER_GLOBS", "") == 0);

    /* The player's own loader variable (one that takes no driver away): nothing of ours. */
    CHECK(testSetEnv("VK_LOADER_DRIVERS_DISABLE", "no-driver-by-this-name*") == 0);
    CHECK(start(&again) == 0);
    CHECK(gvkDriversDropped() == 0);
    CHECK(again.count == all.count && strcmp(again.name, all.name) == 0);
    gpuShutdown();

    SDL_Quit();
    printf("driverfiltergputest: %d checks passed (%u device%s; %d other GPU%s left unloaded on %s)\n", checks, all.count,
           all.count == 1 ? "" : "s", dropped, dropped == 1 ? "" : "s", all.name);
    return 0;
}
