/*
 * Save states: the headless harness (savestate.h "Harness"; tools/statecheck.py, tools/statecanon.py
 * flows): saves and loads asked by the environment at given vblanks, served as the keys' are.
 */

#include "savestate.h"
#include "savestate_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    int parsed;
    struct {
        uint32_t vblank;
        char path[1100];
        int done;
        int safe; /* XG_STATE_SAVE_SAFE: at the first safe point from that vblank */
    } saves[16];
    int saveCount;
    char load[1100];
    int loadDone;
    uint32_t every;
    char everyPath[1100];
    struct {
        uint32_t vblank;
        int slot;
        int done;
    } slotSaves[16]; /* XG_STATE_SLOT_SAVE: as F7 does */
    int slotSaveCount;
    uint32_t slotLoadAt; /* XG_STATE_SLOT_LOAD: as F8 does */
    int slotLoad;        /* 0: none */
    int slotLoadDone;
} harness;

static void harnessParseSaves(const char* e, int safe) {
    while (e != NULL && *e != '\0' && harness.saveCount < 16) {
        unsigned long v;
        int n = 0;
        if (sscanf(e, "%lu:%n", &v, &n) < 1 || n == 0) {
            break;
        }
        const char* path = e + n;
        const char* end = strchr(path, ',');
        size_t len = end != NULL ? (size_t)(end - path) : strlen(path);
        harness.saves[harness.saveCount].vblank = (uint32_t)v;
        harness.saves[harness.saveCount].safe = safe;
        snprintf(harness.saves[harness.saveCount].path, sizeof harness.saves[0].path, "%.*s", (int)len, path);
        harness.saveCount++;
        e = end != NULL ? end + 1 : NULL;
    }
}

static void harnessParse(void) {
    harness.parsed = 1;
    harnessParseSaves(getenv("XG_STATE_SAVE"), 0);
    harnessParseSaves(getenv("XG_STATE_SAVE_SAFE"), 1);
    const char* e = getenv("XG_STATE_LOAD");
    if (e != NULL && e[0] != '\0') {
        snprintf(harness.load, sizeof harness.load, "%s", e);
    }
    for (e = getenv("XG_STATE_SLOT_SAVE"); e != NULL && *e != '\0' && harness.slotSaveCount < 16;) {
        unsigned long v, slot;
        int n = 0;
        if (sscanf(e, "%lu:%lu%n", &v, &slot, &n) < 2 || n == 0) {
            break;
        }
        harness.slotSaves[harness.slotSaveCount].vblank = (uint32_t)v;
        harness.slotSaves[harness.slotSaveCount].slot = (int)slot;
        harness.slotSaveCount++;
        e = e[n] == ',' ? e + n + 1 : NULL;
    }
    e = getenv("XG_STATE_SLOT_LOAD");
    if (e != NULL && e[0] != '\0') {
        unsigned long v, slot;
        if (sscanf(e, "%lu:%lu", &v, &slot) == 2) {
            harness.slotLoadAt = (uint32_t)v;
            harness.slotLoad = (int)slot;
        } else if (sscanf(e, "%lu", &slot) == 1) {
            harness.slotLoad = (int)slot;
        }
    }
    e = getenv("XG_STATE_EVERY");
    if (e != NULL && e[0] != '\0') {
        unsigned long v;
        int n = 0;
        if (sscanf(e, "%lu:%n", &v, &n) >= 1 && n > 0 && v > 0) {
            harness.every = (uint32_t)v;
            snprintf(harness.everyPath, sizeof harness.everyPath, "%s", e + n);
        }
    }
}

void stateHarnessCheck(uint32_t vblank) {
    if (!harness.parsed) {
        harnessParse();
    }
    if (netplayActive != NULL && netplayActive()) {
        return; /* an online session: no state taken or loaded (stateAvailable) */
    }
    if (stateBusy()) {
        return;
    }
    if (harness.load[0] != '\0' && !harness.loadDone) {
        harness.loadDone = 1;
        stateRequestFile(1, harness.load, 0);
        return;
    }
    if (harness.slotLoad > 0 && !harness.slotLoadDone && vblank >= harness.slotLoadAt) {
        harness.slotLoadDone = 1;
        stateRequestLoad(harness.slotLoad);
        return;
    }
    for (int i = 0; i < harness.slotSaveCount; i++) {
        if (!harness.slotSaves[i].done && vblank >= harness.slotSaves[i].vblank) {
            harness.slotSaves[i].done = 1;
            stateRequestSave(harness.slotSaves[i].slot);
            return;
        }
    }
    for (int i = 0; i < harness.saveCount; i++) {
        if (!harness.saves[i].done && vblank >= harness.saves[i].vblank) {
            harness.saves[i].done = 1;
            stateRequestFile(0, harness.saves[i].path, harness.saves[i].safe);
            return;
        }
    }
    if (harness.every != 0 && vblank % harness.every == 0) {
        stateRequestFile(0, harness.everyPath, 0);
    }
}

int stateHarnessReload(void) {
    const char* again = getenv("XG_STATE_RELOAD");
    return again != NULL && atoi(again) != 0;
}

