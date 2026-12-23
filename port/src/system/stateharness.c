/*
 * Save states: the headless harness (savestate.h "Harness"; tools/statecheck.py, tools/statecanon.py
 * flows): saves and loads asked by the environment at given vblanks, served as the keys' are.
 */

#include "savestate.h"
#include "savestate_internal.h"
#include "env.h"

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
        char* vblankEnd;
        long long v = strtoll(e, &vblankEnd, 10);
        if (vblankEnd == e || *vblankEnd != ':' || v < 0 || v > UINT32_MAX) {
            break;
        }
        const char* path = vblankEnd + 1;
        const char* end = strchr(path, ',');
        size_t len = end != NULL ? (size_t)(end - path) : strlen(path);
        if (len == 0) {
            break;
        }
        harness.saves[harness.saveCount].vblank = (uint32_t)v;
        harness.saves[harness.saveCount].safe = safe;
        snprintf(harness.saves[harness.saveCount].path, sizeof harness.saves[0].path, "%.*s", (int)len, path);
        harness.saveCount++;
        e = end != NULL ? end + 1 : NULL;
    }
}

static void harnessParse(void) {
    harness.parsed = 1;
    harnessParseSaves(envText("XG_STATE_SAVE"), 0);
    harnessParseSaves(envText("XG_STATE_SAVE_SAFE"), 1);
    const char* e = envText("XG_STATE_LOAD");
    if (e != NULL) {
        size_t len = strlen(e);
        if (len >= sizeof harness.load) {
            fprintf(stderr, "XG_STATE_LOAD path is too long. No startup file will be loaded.\n");
        } else {
            memcpy(harness.load, e, len + 1);
        }
    }
    for (e = envText("XG_STATE_SLOT_SAVE"); e != NULL && *e != '\0' && harness.slotSaveCount < 16;) {
        char* end;
        long long v = strtoll(e, &end, 10);
        if (end == e || *end != ':' || v < 0 || v > UINT32_MAX) {
            break;
        }
        e = end + 1;
        long long slot = strtoll(e, &end, 10);
        if (end == e || (*end != ',' && *end != '\0') || slot < 1 || slot > STATE_SLOTS) {
            break;
        }
        harness.slotSaves[harness.slotSaveCount].vblank = (uint32_t)v;
        harness.slotSaves[harness.slotSaveCount].slot = (int)slot;
        harness.slotSaveCount++;
        e = *end == ',' ? end + 1 : NULL;
    }
    e = envText("XG_STATE_SLOT_LOAD");
    if (e != NULL) {
        char* end;
        long long v = 0;
        long long slot = strtoll(e, &end, 10);
        if (end != e && *end == ':') {
            v = slot;
            e = end + 1;
            slot = strtoll(e, &end, 10);
        }
        if (end != e && *end == '\0' && v >= 0 && v <= UINT32_MAX &&
            slot >= 1 && slot <= STATE_SLOTS) {
            harness.slotLoadAt = (uint32_t)v;
            harness.slotLoad = (int)slot;
        }
    }
    e = envText("XG_STATE_EVERY");
    if (e != NULL && *e >= '0' && *e <= '9') {
        char* end;
        long long v = strtoll(e, &end, 10);
        if (*end == ':' && end[1] != '\0' && v > 0 && v <= UINT32_MAX) {
            harness.every = (uint32_t)v;
            snprintf(harness.everyPath, sizeof harness.everyPath, "%s", end + 1);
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
    return envFlag("XG_STATE_RELOAD");
}

