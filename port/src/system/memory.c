/*
 * Memory the game manages itself: the heap arena, and the overlay data that a
 * mode switch resets.
 *
 * The PS1 heap is the RAM between the end of main's BSS (where the game-mode
 * overlays load) and 0x801FC000, about 1.55 MB. Structs with pointers or
 * ordering-table tags are larger on the PC, so the PC arena is bigger.
 *
 * The PS1 reloads an overlay's image from disc and clears its BSS each time it
 * is loaded, so its initialised data starts from the same values every time.
 * On the PC every overlay is linked in once: each overlay's data and BSS sit in
 * their own sections (tools/pc_link.py, port/CMakeLists.txt), a copy of the
 * data is kept from startup, and portResetModule puts both back.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#include "savestate.h"
#include "system.h"
#include "pc_host.h"

#define PORT_HEAP_SIZE (8 * 1024 * 1024)

/* Page-aligned: BattleBlinkTask.m20_phase (src/battle/b_800B7C28.c,
 * updateCharacterBlinkColor) is never initialised by retail and holds a leftover
 * host heap pointer whose low bits become the blink phase; with the arena on a
 * page boundary heap pointers keep the same low 12 bits on every build (Linux,
 * Windows, any link layout), so that phase is the same on all of them. */
static _Alignas(4096) unsigned char heapArena[PORT_HEAP_SIZE];

unsigned char* portHeapStart(void) {
    return heapArena;
}

unsigned char* portHeapEnd(void) {
    return heapArena + PORT_HEAP_SIZE;
}

/* The PS1's 1 KB scratchpad. The game C reaches it through PSX_SCRATCH
 * (include/common.h: 0x1F800000 + offset on the PS1, this block + offset on
 * the PC), so it can sit anywhere: until 2026-11 it was mapped at the PS1
 * address itself, which an Android app's Java heap holds (xg-mrj.3.4). A
 * whole page, page-aligned: its addresses' low 12 bits are the PS1's. Saved
 * by savestate.c (part "scratchpad"). */
_Alignas(4096) unsigned char pcScratchpad[4096];

#include "portmodules.h" /* gen/modules.c: the module table */

static unsigned char** pristineData;
static uint8_t* moduleTouched;

void portModulesInit(void) {
    pristineData = calloc((size_t)portModuleCount, sizeof(*pristineData));
    moduleTouched = calloc((size_t)portModuleCount, sizeof(*moduleTouched));
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (moduleTouched != NULL && strcmp(m->name, "main") == 0) {
            moduleTouched[i] = 1;
        }
        if (m->dataStart != NULL && m->dataEnd > m->dataStart) {
            size_t size = (size_t)(m->dataEnd - m->dataStart);
            pristineData[i] = malloc(size);
            memcpy(pristineData[i], m->dataStart, size);
        }
    }
}

int portModuleTouched(int index) {
    if (moduleTouched == NULL || index < 0 || index >= portModuleCount) {
        return 1;
    }
    return moduleTouched[index] != 0;
}

void portModuleTouchAll(void) {
    if (moduleTouched != NULL) {
        memset(moduleTouched, 1, (size_t)portModuleCount);
    }
}

const unsigned char* portModulePristine(int index) {
    if (pristineData == NULL || index < 0 || index >= portModuleCount) {
        return NULL;
    }
    return pristineData[index];
}

/* Host memory for the 60 Hz Battling's sandbox copies (between.c; game-side
 * code has no libc). calloc keeps untouched pages on the OS zero page. */
void* portSandboxAlloc(size_t n) {
    return calloc(1, n ? n : 1);
}

/* The sandbox itself and whether it was set up (between.c: 0 not yet, 1
 * ready, -1 failed). Here, outside every state: between.c is linked into the
 * battling module, whose BSS a state holds, so a pointer kept there came back
 * from a state as the writing process's malloc address and the first frame
 * after a load in a fresh process wrote through it (xg-xf02). */
void* portBattlingSandbox;
int portBattlingSandboxState;

/* A module's data and BSS ranges (the 60 Hz Battling's memory sandbox,
 * port/src/game/battling/between.c). 0 when there is no such module. */
int portModuleRange(const char* name, void** dataStart, void** dataEnd, void** bssStart, void** bssEnd) {
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (strcmp(m->name, name) != 0) {
            continue;
        }
        *dataStart = m->dataStart;
        *dataEnd = m->dataEnd;
        *bssStart = m->bssStart;
        *bssEnd = m->bssEnd;
        return 1;
    }
    return 0;
}

/* The overlays loaded since the mode started, the latest first, each once, the mode's own the oldest: the PS1's
 * memory holds the last one read to an address (retailmem.c). By a hash of the name, 0 for none: a state is
 * read by builds whose module tables have another order. */
#define LOADED_MODULES 16
static uint32_t loadedModules[LOADED_MODULES];
static uint32_t moduleChanges; /* loads and mode starts so far */

static uint32_t moduleHash(const char* name) {
    uint32_t h = 2166136261u;
    for (; *name != '\0'; name++) {
        h = (h ^ (uint8_t)*name) * 16777619u;
    }
    return h;
}

static void moduleLoaded(const char* name) {
    uint32_t hash = moduleHash(name);
    int at = 0;
    while (at < LOADED_MODULES - 1 && loadedModules[at] != 0 && loadedModules[at] != hash) {
        at++;
    }
    memmove(&loadedModules[1], &loadedModules[0], (size_t)at * sizeof loadedModules[0]);
    loadedModules[0] = hash;
    moduleChanges++;
}

/* Where the PS1 loads an overlay: its data and BSS as a fresh load leaves them. */
void portResetModule(const char* name) {
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (strcmp(m->name, name) != 0) {
            continue;
        }
        if (pristineData[i] != NULL) {
            memcpy(m->dataStart, pristineData[i], (size_t)(m->dataEnd - m->dataStart));
        }
        if (m->bssStart != NULL && m->bssEnd > m->bssStart) {
            memset(m->bssStart, 0, (size_t)(m->bssEnd - m->bssStart));
        }
        if (moduleTouched != NULL) {
            moduleTouched[i] = 1;
        }
        moduleLoaded(name);
        return;
    }
    fprintf(stderr, "portResetModule: no module %s\n", name);
}

/* A module's BSS cleared, its data kept (main's at the soft reset). */
void portClearModuleBss(const char* name) {
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (strcmp(m->name, name) == 0) {
            if (m->bssStart != NULL && m->bssEnd > m->bssStart) {
                memset(m->bssStart, 0, (size_t)(m->bssEnd - m->bssStart));
            }
            if (moduleTouched != NULL) {
                moduleTouched[i] = 1;
            }
            return;
        }
    }
    fprintf(stderr, "portClearModuleBss: no module %s\n", name);
}

/* The overlay each game mode loads (kernel.c's gameModes; modes 0 and 5 are in main). */
static const char* const gameModeOverlays[7] = {
    NULL, "field", "battle", "worldmap", "battling", NULL, "movie",
};

/* bootGame calls this for every mode right before the mode's entry point (the
 * PS1's `jalr` there is where Beetle and Redux logs mark a mode start). */
static int gameModeNow = -1; /* the mode bootGame started last (a save state's label) */
void portDebugMenuOnMode(int prevMode, int mode) __attribute__((weak)); /* system/options.c */
void pcGameplaySetSpritePrecise(int on) __attribute__((weak)); /* gameplay.c: cleared at every mode start (xg-wj8l) */

void portResetGameMode(int mode) {
    int prev = gameModeNow;
    gameModeNow = mode;
    if (pcGameplaySetSpritePrecise != NULL) {
        pcGameplaySetSpritePrecise(0);
    }
    memset(loadedModules, 0, sizeof loadedModules);
    moduleChanges++;
    slowdownModeEntry(mode);
    if (portDebugMenuOnMode != NULL) {
        portDebugMenuOnMode(prev, mode);
    }
    if (mode >= 0 && mode < 7 && gameModeOverlays[mode] != NULL) {
        portResetModule(gameModeOverlays[mode]);
    }
}

void memorySoftReset(void) {
    gameModeNow = -1;
    memset(loadedModules, 0, sizeof loadedModules);
    moduleChanges++;
}

/* A copy of a module's data and BSS, and putting it back: the PS1 copies an
 * overlay's whole image aside and back, as the field does with field_mecha
 * around the gear shop, which loads its own fresh copy. One copy at a time,
 * in a static buffer: the game keeps the pointer in a local across the
 * whole shop, so a save state taken there holds it (savestate.h). A module
 * too large for it gets a host copy, and save states wait until it is back. */
#define SAVED_MODULE_MAX (64 * 1024)
#define SAVED_MODULE_HEAP 1
#define SAVED_MODULE_FOREIGN 2
static _Alignas(16) unsigned char savedModule[SAVED_MODULE_MAX];
static int savedModuleOnHeap;

void* portSaveModule(const char* name) {
    for (int i = 0; i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (strcmp(m->name, name) != 0) {
            continue;
        }
        size_t data = m->dataEnd > m->dataStart ? (size_t)(m->dataEnd - m->dataStart) : 0;
        size_t bss = m->bssEnd > m->bssStart ? (size_t)(m->bssEnd - m->bssStart) : 0;
        unsigned char* copy = savedModule;
        if (data + bss > sizeof(savedModule)) {
            copy = malloc(data + bss + 1);
            if (copy == NULL) {
                return NULL;
            }
            savedModuleOnHeap |= SAVED_MODULE_HEAP;
        } else {
            savedModuleOnHeap &= ~SAVED_MODULE_FOREIGN;
        }
        if (data > 0) {
            memcpy(copy, m->dataStart, data);
        }
        if (bss > 0) {
            memcpy(copy + data, m->bssStart, bss);
        }
        return copy;
    }
    fprintf(stderr, "portSaveModule: no module %s\n", name);
    return NULL;
}

void portRestoreModule(const char* name, void* copy) {
    if (copy == savedModule && (savedModuleOnHeap & SAVED_MODULE_FOREIGN)) {
        /* A converted state's raw module bytes hold native pointers that were not translated or checked. */
        fprintf(stderr, "portRestoreModule: %s: copy came from a converted state: it stays as it is\n", name);
        return;
    }
    if (copy != savedModule && !(savedModuleOnHeap & SAVED_MODULE_HEAP)) {
        /* None that portSaveModule made: the game keeps the pointer, so a state from elsewhere may say anything. */
        if (copy != NULL) fprintf(stderr, "portRestoreModule: %s: no copy of it there: it stays as it is\n", name);
        return;
    }
    for (int i = 0; copy != NULL && i < portModuleCount; i++) {
        PortModule* m = &portModules[i];
        if (strcmp(m->name, name) != 0) {
            continue;
        }
        size_t data = m->dataEnd > m->dataStart ? (size_t)(m->dataEnd - m->dataStart) : 0;
        size_t bss = m->bssEnd > m->bssStart ? (size_t)(m->bssEnd - m->bssStart) : 0;
        if (copy == savedModule && data + bss > sizeof(savedModule)) {
            fprintf(stderr, "portRestoreModule: %s: module larger than the saved buffer: it stays as it is\n", name);
            return;
        }
        if (data > 0) {
            memcpy(m->dataStart, copy, data);
        }
        if (bss > 0) {
            memcpy(m->bssStart, (unsigned char*)copy + data, bss);
        }
        if (moduleTouched != NULL) {
            moduleTouched[i] = 1;
        }
        moduleLoaded(name);
        break;
    }
    if (copy != savedModule) {
        free(copy);
        savedModuleOnHeap &= ~SAVED_MODULE_HEAP;
    }
}

int portModuleLoaded(int i) {
    for (int k = 0; i < LOADED_MODULES && loadedModules[i] != 0 && k < portModuleCount; k++) {
        if (moduleHash(portModules[k].name) == loadedModules[i]) {
            return k;
        }
    }
    return -1;
}

uint32_t portModuleChanges(void) {
    return moduleChanges;
}

/* ---- save states (savestate.h) ---- */

int portSavedModuleOnHeap(void) {
    return (savedModuleOnHeap & SAVED_MODULE_HEAP) != 0;
}

int portGameMode(void) {
    return gameModeNow;
}

/* The module copy the field may be holding (the heap arena and the modules'
 * sections are savestate.c's regions). */
void memoryStateIo(XgState* s) {
    XG_STATE_VAR(s, savedModule);
    XG_STATE_VAR(s, gameModeNow);
    XG_STATE_VAR(s, loadedModules);
    if (XG_STATE_HAVE(xgStateLoading) && xgStateLoading(s)) {
        moduleChanges++;
        if (loadedModules[0] == 0 && gameModeNow >= 0 && gameModeNow < 7 &&
            gameModeOverlays[gameModeNow] != NULL) {
            moduleLoaded(gameModeOverlays[gameModeNow]); /* a state from before the list names the mode only */
        }
    }
    if (!XG_STATE_LEFT(s)) {
        if (!XG_STATE_HAVE(xgStateConverted) || xgStateConverted(s)) {
            memset(savedModule, 0, sizeof(savedModule));
            savedModuleOnHeap |= SAVED_MODULE_FOREIGN;
        } else {
            savedModuleOnHeap &= ~SAVED_MODULE_FOREIGN;
        }
    }
}
