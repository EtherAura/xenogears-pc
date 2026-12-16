/* ps1time.c's model tables as gpuCycles and init use them (xg-ezb88): the GPU
 * costs are PT_KINDS long and each kind's count and pixels reach its own entry,
 * and init copies the per-mode costs whole. ps1time.c is included whole, with
 * stubs for the rest of the port: no device, disc or game data. */
#define _GNU_SOURCE 1
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static int checks;
#include "../ps1time.c"
#include "test/check.h"

/* What ps1time.c reads from the rest of the port, at rest. */
uint32_t hwGameSafePoints;
int ps1timeSitesOn;
uint32_t pcPrimLinkCount;
int pcPrimLinkOn;
uint32_t gteCommandCount[64];
int gteCountOn;
Ps1timeGpu ps1timeGpu;
int ps1timeGpuOn;
double hwNow(void) { return 0; }
void hwBusy(double seconds) { (void)seconds; }
double hwVBlankNow(void) { return 0; }
int hwInInterrupt(void) { return 0; }
int hwGameSpeed(void) { return 1; }
int slowdownLogVBlank(int64_t* vblank) { *vblank = 0; return 0; }
int slowdownMatched(void) { return 0; }
unsigned settingsRevision(void) { return 0; }
int settingsBool(const char* key, int def) { (void)key; return def; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
void settingsSetInt(const char* key, int value) { (void)key; (void)value; }
int settingsSave(void) { return 1; }
int speedupEnabled(void) { return 0; }
int netplayActive(void) { return 0; }
int engineThis(void) { return ENGINE_ORIGINAL; }

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

int main(void) {
    /* The tables the static asserts guard. */
    CHECK(COUNT_OF(ps1timeModelGpuCount) == PT_KINDS);
    CHECK(COUNT_OF(ps1timeModelGpuPixel) == PT_KINDS);
    CHECK(COUNT_OF(ps1timeModelMode) == COUNT_OF(modelMode));
    CHECK(COUNT_OF(modelMode) == 8); /* the & 7 masks of loadModel and charge */

    /* init copies ps1timeModelMode into modelMode whole, with no file or log named. */
    unsetenv("XG_PS1TIME_LOG");
    unsetenv("XG_PS1TIME_SITES");
    unsetenv("XG_PS1TIME_MODEL");
    unsetenv("XG_SLOWDOWN");
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        modelMode[i] = -1.0 - (double)i; /* no cost the model can have */
    }
    CHECK(!ready);
    init();
    CHECK(ready && logFile == NULL && sitesFile == NULL && !replaying && fileFn == NULL);
    CHECK(memcmp(modelMode, ps1timeModelMode, sizeof(modelMode)) == 0);
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        CHECK(modelMode[i] == ps1timeModelMode[i]);
    }

    /* Nothing queued: the per-job cost alone (it is 0 in the model as fitted). */
    Ps1timeGpu d;
    memset(&d, 0, sizeof(d));
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB);
    CHECK(gpuCycles(&d) == 0);

    /* Each kind alone reaches its own entries: one primitive, one pixel, then both
     * at powers of two (the products are exact, so the sum rounds once however the
     * compiler contracts it). */
    for (int k = 0; k < PT_KINDS; k++) {
        memset(&d, 0, sizeof(d));
        d.count[k] = 1;
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + ps1timeModelGpuCount[k]);
        memset(&d, 0, sizeof(d));
        d.pixels[k] = 1;
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + ps1timeModelGpuPixel[k]);
        memset(&d, 0, sizeof(d));
        double count = (double)(1 << (k % 4)), pixels = (double)(1 << (k + 4));
        d.count[k] = count;
        d.pixels[k] = pixels;
        double kind = count * ps1timeModelGpuCount[k] + pixels * ps1timeModelGpuPixel[k];
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + kind);
    }

    /* The semi-transparent and shaded textured pixels' own costs. */
    memset(&d, 0, sizeof(d));
    d.semiPixels = 64;
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + 64 * PS1TIME_MODEL_GPU_SEMI);
    memset(&d, 0, sizeof(d));
    d.shadedTexPixels = 128;
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + 128 * PS1TIME_MODEL_GPU_SHADED);

    /* Every kind at once: the tables' dot product, summed in kind order as gpuCycles does. */
    memset(&d, 0, sizeof(d));
    double expect = PS1TIME_MODEL_GPU_JOB;
    for (int k = 0; k < PT_KINDS; k++) {
        d.count[k] = (double)(k + 1);
        d.pixels[k] = (double)(1 << k);
        expect += d.count[k] * ps1timeModelGpuCount[k] + d.pixels[k] * ps1timeModelGpuPixel[k];
    }
    double got = gpuCycles(&d);
    double diff = got > expect ? got - expect : expect - got;
    CHECK(diff <= 1e-9 * (expect > 1 ? expect : 1)); /* products not exact here: one rounding's leeway */

    /* A full cost cache (xg-khlqg): a listed function still costs its own entry,
     * looked up by name uncached, not the "other" rate. Every slot holds a distinct
     * dummy pointer, and the name is a fresh copy, so it misses the cache. */
    CHECK(fileFn == NULL); /* the built-in table, not a model file */
    size_t listed = 0;
    while (listed < COUNT_OF(ps1timeModelFn) && ps1timeModelFn[listed].cycles == modelOther) {
        listed++;
    }
    CHECK(listed < COUNT_OF(ps1timeModelFn)); /* an entry the fallback can tell from modelOther */
    static char dummies[COST_SLOTS];
    char name[256];
    CHECK(strlen(ps1timeModelFn[listed].fn) < sizeof(name));
    snprintf(name, sizeof(name), "%s", ps1timeModelFn[listed].fn);
    CHECK(name != ps1timeModelFn[listed].fn);
    memset(costs, 0, sizeof(costs));
    for (int i = 0; i < COST_SLOTS; i++) {
        costs[i].fn = &dummies[i];
        costs[i].cycles = modelOther;
    }
    CHECK(fnCost(name) == ps1timeModelFn[listed].cycles);
    CHECK(fnCost(name) == ps1timeModelFn[listed].cycles); /* still so: nothing was cached over */
    for (int i = 0; i < COST_SLOTS; i++) {
        CHECK(costs[i].fn == &dummies[i]);
    }
    memset(costs, 0, sizeof(costs)); /* the cache empty again for any later case */
    printf("PS1 time model tables: %d checks passed\n", checks);
    return 0;
}
