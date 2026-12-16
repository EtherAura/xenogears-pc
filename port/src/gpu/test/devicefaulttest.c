/* The driver's report of a lost device (devicefault.c, xg-08inj), on a faked
 * vkGetDeviceFaultInfoEXT: without the extension nothing is written (the
 * device-lost path as before); a filled report, whether the driver answers
 * VK_SUCCESS or VK_INCOMPLETE, gives its description, address and vendor
 * lines in two calls that never ask for the vendor binary; a refused call
 * gives one line; an empty description reads "(no description)"; one that
 * fills its array without a terminator is cut at VK_MAX_DESCRIPTION_SIZE. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/devicefault.h"

static int failures;
static int checks;

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            fprintf(stderr, "devicefaulttest: line %d: ", __LINE__);                                                  \
            fprintf(stderr, __VA_ARGS__);                                                                             \
            fprintf(stderr, "\n");                                                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

#ifdef VK_EXT_device_fault

/* The log: the lines written. */
#define MAX_LINES 16
static char lines[MAX_LINES][512];
static int lineCount;

static void say(void* user, const char* line) {
    (void)user;
    if (lineCount < MAX_LINES) snprintf(lines[lineCount], sizeof lines[0], "%s", line);
    lineCount++;
}

/* The faked driver. */
static struct {
    VkResult countResult, dataResult;
    int calls;
    int binaryAsked; /* the data call asked for the vendor binary */
    int emptyDescription, unterminated;
} fake;

#define FAKE_DEVICE ((VkDevice)(uintptr_t)0x5eed)

static VKAPI_ATTR VkResult VKAPI_CALL fakeGet(VkDevice device, VkDeviceFaultCountsEXT* counts,
                                               VkDeviceFaultInfoEXT* info) {
    fake.calls++;
    CHECK(device == FAKE_DEVICE, "the device handle is passed through");
    CHECK(counts != NULL && counts->sType == VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT, "counts' sType");
    if (info == NULL) {
        if (fake.countResult != VK_SUCCESS && fake.countResult != VK_INCOMPLETE) return fake.countResult;
        counts->addressInfoCount = 2;
        counts->vendorInfoCount = 1;
        counts->vendorBinarySize = 4096;
        return fake.countResult;
    }
    CHECK(info->sType == VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT, "info's sType");
    if (counts->vendorBinarySize != 0 || info->pVendorBinaryData != NULL) fake.binaryAsked = 1;
    if (fake.dataResult != VK_SUCCESS && fake.dataResult != VK_INCOMPLETE) return fake.dataResult;
    if (fake.unterminated) memset(info->description, 'x', VK_MAX_DESCRIPTION_SIZE);
    else if (!fake.emptyDescription) snprintf(info->description, VK_MAX_DESCRIPTION_SIZE, "page fault in shader");
    if (counts->addressInfoCount >= 2 && info->pAddressInfos != NULL) {
        info->pAddressInfos[0].addressType = VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT;
        info->pAddressInfos[0].reportedAddress = 0x12345000u;
        info->pAddressInfos[0].addressPrecision = 4096;
        info->pAddressInfos[1].addressType = VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT;
        info->pAddressInfos[1].reportedAddress = 0xabc0u;
        info->pAddressInfos[1].addressPrecision = 1;
    }
    if (counts->vendorInfoCount >= 1 && info->pVendorInfos != NULL) {
        snprintf(info->pVendorInfos[0].description, VK_MAX_DESCRIPTION_SIZE, "MMU fault");
        info->pVendorInfos[0].vendorFaultCode = 0x42;
        info->pVendorInfos[0].vendorFaultData = 0xdead;
    }
    /* A driver may say it wrote more than it was given room for: the report keeps to its arrays. */
    if (fake.dataResult == VK_INCOMPLETE) counts->addressInfoCount += 5;
    return fake.dataResult;
}

static void run(VkResult countResult, VkResult dataResult) {
    memset(&fake, 0, sizeof fake);
    memset(lines, 0, sizeof lines);
    lineCount = 0;
    fake.countResult = countResult;
    fake.dataResult = dataResult;
}

static void filled(VkResult result) {
    run(result, result);
    deviceFaultReport(FAKE_DEVICE, fakeGet, say, NULL);
    CHECK(fake.calls == 2, "two calls (counts, then data): %d", fake.calls);
    CHECK(!fake.binaryAsked, "the vendor binary is never asked for");
    CHECK(lineCount == 5, "five lines (description, two addresses, a vendor entry, the binary's size): %d", lineCount);
    CHECK(strcmp(lines[0], "vulkan: device fault: page fault in shader") == 0, "description: %s", lines[0]);
    CHECK(strcmp(lines[1], "vulkan: device fault: address 0: invalid read at 0x0000000012345000 (precision 4096)") == 0,
          "address 0: %s", lines[1]);
    CHECK(strcmp(lines[2], "vulkan: device fault: address 1: instruction pointer (fault) at 0x000000000000abc0 "
                           "(precision 1)") == 0,
          "address 1: %s", lines[2]);
    CHECK(strcmp(lines[3], "vulkan: device fault: vendor 0: MMU fault (code 0x42, data 0xdead)") == 0, "vendor: %s",
          lines[3]);
    CHECK(strcmp(lines[4], "vulkan: device fault: vendor binary of 4096 bytes (not read)") == 0, "binary: %s",
          lines[4]);
}

static void tests(void) {
    /* The extension absent: no query function, nothing written. */
    run(VK_SUCCESS, VK_SUCCESS);
    deviceFaultReport(FAKE_DEVICE, NULL, say, NULL);
    CHECK(lineCount == 0 && fake.calls == 0, "absent: nothing written (%d lines, %d calls)", lineCount, fake.calls);

    filled(VK_SUCCESS);
    filled(VK_INCOMPLETE);

    /* The counts refused: one line, no second call. */
    run(VK_ERROR_DEVICE_LOST, VK_SUCCESS);
    deviceFaultReport(FAKE_DEVICE, fakeGet, say, NULL);
    CHECK(fake.calls == 1 && lineCount == 1, "counts refused: one call, one line (%d, %d)", fake.calls, lineCount);
    CHECK(strcmp(lines[0], "vulkan: device fault: the driver's report could not be counted (VkResult -4)") == 0,
          "counts refused: %s", lines[0]);

    /* The data refused: one line. */
    run(VK_SUCCESS, VK_ERROR_OUT_OF_HOST_MEMORY);
    deviceFaultReport(FAKE_DEVICE, fakeGet, say, NULL);
    CHECK(fake.calls == 2 && lineCount == 1, "data refused: two calls, one line (%d, %d)", fake.calls, lineCount);
    CHECK(strcmp(lines[0], "vulkan: device fault: the driver's report could not be read (VkResult -1)") == 0,
          "data refused: %s", lines[0]);

    /* An empty description. */
    run(VK_SUCCESS, VK_SUCCESS);
    fake.emptyDescription = 1;
    deviceFaultReport(FAKE_DEVICE, fakeGet, say, NULL);
    CHECK(lineCount == 5 && strcmp(lines[0], "vulkan: device fault: (no description)") == 0, "empty: %s", lines[0]);

    /* A description with no terminator: cut at its array's end. */
    run(VK_SUCCESS, VK_SUCCESS);
    fake.unterminated = 1;
    deviceFaultReport(FAKE_DEVICE, fakeGet, say, NULL);
    char want[64 + VK_MAX_DESCRIPTION_SIZE];
    int at = snprintf(want, sizeof want, "vulkan: device fault: ");
    memset(want + at, 'x', VK_MAX_DESCRIPTION_SIZE);
    want[at + VK_MAX_DESCRIPTION_SIZE] = '\0';
    CHECK(lineCount == 5 && strcmp(lines[0], want) == 0, "unterminated: %zu characters", strlen(lines[0]));
}

#endif

int main(void) {
#ifdef VK_EXT_device_fault
    tests();
#else
    printf("devicefaulttest: these Vulkan headers have no VK_EXT_device_fault; nothing to test\n");
#endif
    if (failures) {
        fprintf(stderr, "devicefaulttest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("devicefaulttest: ok, %d checks passed\n", checks);
    return 0;
}
