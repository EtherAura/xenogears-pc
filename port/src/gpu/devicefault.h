/*
 * The driver's own report of a lost device (VK_EXT_device_fault, xg-08inj):
 * what it says went wrong, the faulting addresses and its vendor entries, as
 * lines for the log. createDevice (vk.c) enables the extension only where the
 * device offers it; deviceLost asks for the report once, before the game ends.
 *
 * Pure: no device of its own, the query function and the log line are given,
 * so the test (test/devicefaulttest.c) runs it on a faked driver.
 */
#ifndef XG_GPU_DEVICEFAULT_H
#define XG_GPU_DEVICEFAULT_H

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

/* One line of the report (no newline), and the caller's pointer. */
typedef void (*DeviceFaultSay)(void* user, const char* line);

#ifdef VK_EXT_device_fault
/* The lines for a filled report: "vulkan: device fault: <description>", then
 * one per address entry and one per vendor entry (of counts' numbers, which
 * are what info's arrays hold), then the vendor binary's size if it has one
 * (the binary itself is never written). Descriptions are read only up to
 * VK_MAX_DESCRIPTION_SIZE, so a driver's unterminated one is safe. */
void deviceFaultLines(const VkDeviceFaultCountsEXT* counts, const VkDeviceFaultInfoEXT* info,
                      VkDeviceSize vendorBinarySize, DeviceFaultSay say, void* user);

/* Asks the driver for its report and writes it: once for the counts, once for
 * the data (the vendor binary not asked for, only its size written). VK_SUCCESS
 * and VK_INCOMPLETE are taken; the counts are kept to what was allocated. With
 * get NULL (the extension off) nothing is written; a refused call or a failed
 * allocation writes one line. */
void deviceFaultReport(VkDevice device, PFN_vkGetDeviceFaultInfoEXT get, DeviceFaultSay say, void* user);
#endif

#endif
