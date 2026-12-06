/* The loader's driver filter (gpu/driverfilter.c): which machines are worth
 * one, and the globs' shape. No device needed. */
#include <stdio.h>
#include <string.h>

#include "gpu/driverfilter.h"

static int checks;
#include "test/check.h"

enum { AMD = 1, RADV = 3, NVIDIA = 4, INTEL_WINDOWS = 5, INTEL_MESA = 6, LLVMPIPE = 13, MOLTENVK = 14, NVK = 24 };

/* Every glob is a substring glob (the loader's "*string*"): whole in its
 * commas, no white space, no glob that would match every manifest. */
static int globsWellFormed(uint32_t id) {
    const char* g = driverFilterGlobs(id);
    if (g == NULL || g[0] == '\0') return 0;
    for (const char* p = g; *p != '\0';) {
        const char* end = strchr(p, ',');
        size_t n = end != NULL ? (size_t)(end - p) : strlen(p);
        if (n < 5 || p[0] != '*' || p[n - 1] != '*') return 0;
        for (size_t i = 1; i + 1 < n; i++) {
            if (p[i] == '*' || p[i] == ' ' || p[i] == '/' || p[i] == '\\') return 0;
        }
        p += n + (end != NULL);
        if (end != NULL && *p == '\0') return 0;
    }
    return 1;
}

int main(void) {
    for (uint32_t id = 0; id < 64; id++) {
        if (driverFilterGlobs(id) != NULL) CHECK(globsWellFormed(id));
    }
    static const uint32_t known[] = {AMD, 2, RADV, NVIDIA, INTEL_WINDOWS, INTEL_MESA, LLVMPIPE, 18, 19, 20, 22, 23, NVK, 25};
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) CHECK(driverFilterGlobs(known[i]) != NULL);
    CHECK(driverFilterGlobs(0) == NULL);
    CHECK(driverFilterGlobs(MOLTENVK) == NULL);
    /* The names this was written from. */
    CHECK(strstr(driverFilterGlobs(NVIDIA), "*nvidia_icd*") != NULL && strstr(driverFilterGlobs(NVIDIA), "*nv-vk*") != NULL);
    CHECK(strstr(driverFilterGlobs(INTEL_MESA), "*intel_icd*") != NULL);
    CHECK(strcmp(driverFilterGlobs(RADV), "*radeon_icd*") == 0);
    /* No driver's globs match another's manifest name. */
    CHECK(strstr(driverFilterGlobs(INTEL_MESA), "nvidia") == NULL && strstr(driverFilterGlobs(NVIDIA), "intel") == NULL);
    CHECK(strstr(driverFilterGlobs(AMD), "radeon") == NULL && strstr(driverFilterGlobs(RADV), "amd") == NULL);

    /* Two GPUs of two drivers: a run on either leaves the other out. */
    DriverFilterDevice laptop[] = {{NVIDIA, 1}, {INTEL_MESA, 1}};
    CHECK(driverFilterDrops(laptop, 2, 0) == 1);
    CHECK(driverFilterDrops(laptop, 2, 1) == 1);
    /* One GPU, and a CPU's rasteriser beside it: nothing worth an instance made twice. */
    DriverFilterDevice desktop[] = {{RADV, 1}, {LLVMPIPE, 0}};
    CHECK(driverFilterDrops(desktop, 2, 0) == 0);
    CHECK(driverFilterDrops(desktop, 2, 1) == 1); /* (on the rasteriser, the GPU's driver can go) */
    DriverFilterDevice alone[] = {{NVIDIA, 1}};
    CHECK(driverFilterDrops(alone, 1, 0) == 0);
    /* Two devices of one driver: both stay. */
    DriverFilterDevice pair[] = {{NVIDIA, 1}, {NVIDIA, 1}};
    CHECK(driverFilterDrops(pair, 2, 0) == 0);
    /* Three: only the others' count. */
    DriverFilterDevice three[] = {{NVIDIA, 1}, {INTEL_MESA, 1}, {RADV, 1}, {LLVMPIPE, 0}, {NVIDIA, 1}};
    CHECK(driverFilterDrops(three, 5, 0) == 2);
    /* A chosen device whose driver's manifests are not known: no filter. */
    DriverFilterDevice unknown[] = {{MOLTENVK, 1}, {NVIDIA, 1}};
    CHECK(driverFilterDrops(unknown, 2, 0) == 0);
    CHECK(driverFilterDrops(unknown, 2, 1) == 1);
    DriverFilterDevice silent[] = {{0, 1}, {INTEL_MESA, 1}}; /* (one that does not say its driver) */
    CHECK(driverFilterDrops(silent, 2, 0) == 0);
    CHECK(driverFilterDrops(silent, 2, 1) == 1);
    /* Out of range: none. */
    CHECK(driverFilterDrops(laptop, 2, -1) == 0 && driverFilterDrops(laptop, 2, 2) == 0 && driverFilterDrops(NULL, 0, 0) == 0);
    printf("driverfiltertest: %d checks passed\n", checks);
    return 0;
}
