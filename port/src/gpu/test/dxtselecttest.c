/* Which device takes render passes by default on Android (gpu/vk_dxt.h, the
 * function vk.c asks), on made-up device properties: the PowerVR DXT-48-1536
 * on Vulkan 1.3 and 1.4 whatever the patch version; no other vendor, device or
 * version; and not that device either once any one explicit choice is made.
 * The switches' values go through env.h's readers, as vk.c's do. No device. */
#include <stdint.h>
#include <stdio.h>

#include "gpu/vk_dxt.h"
#include "system/env.h"
#include "test/check.h"

static int checks, failures;

#define POWERVR 0x1010u
#define DXT_48_1536 0x71061212u

static VkPhysicalDeviceProperties device(uint32_t vendor, uint32_t id, uint32_t api) {
    VkPhysicalDeviceProperties p = {0};
    p.vendorID = vendor;
    p.deviceID = id;
    p.apiVersion = api;
    return p;
}

/* The device with nothing chosen: no switch set, none of its ways forced, no interlock. */
static int byDefault(uint32_t vendor, uint32_t id, uint32_t api) {
    VkPhysicalDeviceProperties p = device(vendor, id, api);
    return dxtRenderPassDefault(&p, 0, 0, envTextOf(NULL), envFlagOf(NULL), envFlagOf(NULL));
}

static void versions(void) {
    static const uint32_t patches[] = {0, 1, 128, 274, 303, 4095};
    for (size_t i = 0; i < sizeof patches / sizeof patches[0]; i++) {
        uint32_t patch = patches[i];
        EXPECTF(byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 3, patch)), "1.3.%u", patch);
        EXPECTF(byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 4, patch)), "1.4.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 0, patch)), "1.0.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 1, patch)), "1.1.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 2, patch)), "1.2.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, 5, patch)), "1.5.%u", patch);
        /* The minor versions that match, under another major. */
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 0, 3, patch)), "0.3.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 2, 3, patch)), "2.3.%u", patch);
        EXPECTF(!byDefault(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 2, 4, patch)), "2.4.%u", patch);
    }
}

static void otherDevices(void) {
    static const struct {
        const char* what;
        uint32_t vendor, id;
    } others[] = {
        {"another PowerVR", POWERVR, 0x12345678},
        {"a PowerVR one above", POWERVR, DXT_48_1536 + 1},
        {"a PowerVR one below", POWERVR, DXT_48_1536 - 1},
        {"a PowerVR with the id's low half", POWERVR, 0x1212},
        {"a PowerVR with the id's high half", POWERVR, 0x71060000},
        {"a Mali", 0x13b5, 0x12345678},
        {"a desktop NVIDIA", 0x10de, 0x1234},
        {"a desktop AMD", 0x1002, 0x67df},
        {"a desktop Intel", 0x8086, 0x4680},
        /* The device's own number is only its vendor's. */
        {"a Mali with the DXT's id", 0x13b5, DXT_48_1536},
        {"an NVIDIA with the DXT's id", 0x10de, DXT_48_1536},
        {"no vendor with the DXT's id", 0, DXT_48_1536},
        {"nothing filled in", 0, 0},
    };
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
        EXPECTF(!byDefault(others[i].vendor, others[i].id, VK_API_VERSION_1_3), "%s, 1.3", others[i].what);
        EXPECTF(!byDefault(others[i].vendor, others[i].id, VK_MAKE_API_VERSION(0, 1, 4, 0)), "%s, 1.4", others[i].what);
    }
}

/* Each choice alone, on the device that matches otherwise. */
static void choices(void) {
    for (uint32_t minor = 3; minor <= 4; minor++) {
        VkPhysicalDeviceProperties p = device(POWERVR, DXT_48_1536, VK_MAKE_API_VERSION(0, 1, minor, 0));
        EXPECTF(dxtRenderPassDefault(&p, 0, 0, NULL, 0, 0), "1.%u, nothing chosen", minor);

        EXPECTF(!dxtRenderPassDefault(&p, 1, 0, NULL, 0, 0), "1.%u, compat forced", minor);
        EXPECTF(!dxtRenderPassDefault(&p, 0, 1, NULL, 0, 0), "1.%u, interlock", minor);
        EXPECTF(!dxtRenderPassDefault(&p, 0, 0, NULL, 1, 0), "1.%u, tile image", minor);
        EXPECTF(!dxtRenderPassDefault(&p, 0, 0, NULL, 0, 1), "1.%u, native tiles only", minor);

        /* XG_VK_COMPAT: any text is a choice, 0 (dynamic rendering) too; an empty one is as if unset. */
        static const char* const given[] = {"0", "1", "khr", "renderpass", "legacy", "off", " "};
        for (size_t i = 0; i < sizeof given / sizeof given[0]; i++)
            EXPECTF(!dxtRenderPassDefault(&p, 0, 0, envTextOf(given[i]), 0, 0), "1.%u, XG_VK_COMPAT=\"%s\"", minor,
                    given[i]);
        EXPECTF(dxtRenderPassDefault(&p, 0, 0, envTextOf(""), 0, 0), "1.%u, XG_VK_COMPAT empty", minor);

        /* The two tile switches are flags: set to 0 or empty, they ask for nothing. */
        EXPECTF(!dxtRenderPassDefault(&p, 0, 0, NULL, envFlagOf("1"), 0), "1.%u, XG_VK_TILE_IMAGE=1", minor);
        EXPECTF(!dxtRenderPassDefault(&p, 0, 0, NULL, 0, envFlagOf("1")), "1.%u, XG_VK_TILE_NATIVE_ONLY=1", minor);
        EXPECTF(dxtRenderPassDefault(&p, 0, 0, NULL, envFlagOf("0"), envFlagOf("0")), "1.%u, both tile flags 0", minor);
        EXPECTF(dxtRenderPassDefault(&p, 0, 0, NULL, envFlagOf(""), envFlagOf("")), "1.%u, both tile flags empty",
                minor);
    }
}

int main(void) {
    versions();
    otherDevices();
    choices();
    if (failures) {
        fprintf(stderr, "dxtselecttest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("dxtselecttest: %d checks passed\n", checks);
    return 0;
}
