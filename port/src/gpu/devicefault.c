/*
 * The driver's report of a lost device as log lines (devicefault.h, xg-08inj).
 * The query follows the VK_EXT_device_fault specification: a call with no
 * VkDeviceFaultInfoEXT gives the counts, a second with arrays of those sizes
 * fills them.
 */
#include "devicefault.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef VK_EXT_device_fault

/* A description's length, never past its array (a driver may leave out the terminator). */
static int descriptionLength(const char* text) {
    int n = 0;
    while (n < VK_MAX_DESCRIPTION_SIZE && text[n] != '\0') n++;
    return n;
}

static const char* addressKind(VkDeviceFaultAddressTypeEXT type) {
    switch (type) {
    case VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT: return "none";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT: return "invalid read";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT: return "invalid write";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT: return "invalid execute";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT: return "instruction pointer (unknown)";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT: return "instruction pointer (invalid)";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT: return "instruction pointer (fault)";
    default: return "unknown kind";
    }
}

void deviceFaultLines(const VkDeviceFaultCountsEXT* counts, const VkDeviceFaultInfoEXT* info,
                      VkDeviceSize vendorBinarySize, DeviceFaultSay say, void* user) {
    char line[VK_MAX_DESCRIPTION_SIZE + 128];
    int n = descriptionLength(info->description);
    if (n > 0) snprintf(line, sizeof line, "vulkan: device fault: %.*s", n, info->description);
    else snprintf(line, sizeof line, "vulkan: device fault: (no description)");
    say(user, line);
    for (uint32_t i = 0; info->pAddressInfos != NULL && i < counts->addressInfoCount; i++) {
        const VkDeviceFaultAddressInfoEXT* a = &info->pAddressInfos[i];
        snprintf(line, sizeof line, "vulkan: device fault: address %u: %s at 0x%016llx (precision %llu)", i,
                 addressKind(a->addressType), (unsigned long long)a->reportedAddress,
                 (unsigned long long)a->addressPrecision);
        say(user, line);
    }
    for (uint32_t i = 0; info->pVendorInfos != NULL && i < counts->vendorInfoCount; i++) {
        const VkDeviceFaultVendorInfoEXT* v = &info->pVendorInfos[i];
        int len = descriptionLength(v->description);
        snprintf(line, sizeof line, "vulkan: device fault: vendor %u: %.*s (code 0x%llx, data 0x%llx)", i,
                 len > 0 ? len : (int)sizeof "(no description)" - 1, len > 0 ? v->description : "(no description)",
                 (unsigned long long)v->vendorFaultCode, (unsigned long long)v->vendorFaultData);
        say(user, line);
    }
    if (vendorBinarySize > 0) {
        snprintf(line, sizeof line, "vulkan: device fault: vendor binary of %llu bytes (not read)",
                 (unsigned long long)vendorBinarySize);
        say(user, line);
    }
}

void deviceFaultReport(VkDevice device, PFN_vkGetDeviceFaultInfoEXT get, DeviceFaultSay say, void* user) {
    if (get == NULL) return;
    char line[160];
    VkDeviceFaultCountsEXT counts = {.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    VkResult r = get(device, &counts, NULL);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
        snprintf(line, sizeof line, "vulkan: device fault: the driver's report could not be counted (VkResult %d)",
                 (int)r);
        say(user, line);
        return;
    }
    uint32_t addresses = counts.addressInfoCount, vendors = counts.vendorInfoCount;
    VkDeviceSize binary = counts.vendorBinarySize;
    VkDeviceFaultInfoEXT info = {.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    info.pAddressInfos = addresses ? calloc(addresses, sizeof *info.pAddressInfos) : NULL;
    info.pVendorInfos = vendors ? calloc(vendors, sizeof *info.pVendorInfos) : NULL;
    if ((addresses && info.pAddressInfos == NULL) || (vendors && info.pVendorInfos == NULL)) {
        snprintf(line, sizeof line, "vulkan: device fault: no memory for the driver's report (%u addresses, %u vendor entries)",
                 addresses, vendors);
        say(user, line);
    } else {
        counts.vendorBinarySize = 0; /* the binary is not asked for: only its size is written */
        info.pVendorBinaryData = NULL;
        r = get(device, &counts, &info);
        if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
            snprintf(line, sizeof line, "vulkan: device fault: the driver's report could not be read (VkResult %d)",
                     (int)r);
            say(user, line);
        } else {
            /* What it wrote, never past what was allocated. */
            if (counts.addressInfoCount > addresses) counts.addressInfoCount = addresses;
            if (counts.vendorInfoCount > vendors) counts.vendorInfoCount = vendors;
            deviceFaultLines(&counts, &info, binary, say, user);
        }
    }
    free(info.pAddressInfos);
    free(info.pVendorInfos);
}

#else
typedef int deviceFaultUnused; /* (headers without VK_EXT_device_fault: nothing here) */
#endif
