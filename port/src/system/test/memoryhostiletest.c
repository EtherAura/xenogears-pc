/* The copy of a module (memory.c) after a hostile state (statehostile.h). The field keeps the gear shop's copy of
 * field_mecha by its address, in the game's memory: a state from elsewhere may have any place of the game's there,
 * and a converted state's raw savedModule bytes hold untranslated pointers and must never overwrite a module. */
#include "../memory.c"

#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int convertedLoad;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
#include "test/check.h"

int xgStateConverted(const XgState* s) {
    (void)s;
    return convertedLoad;
}

static char fieldData[16], mechaData[3000], mechaBss[5000], largeData[1000], largeBss[SAVED_MODULE_MAX];
PortModule portModules[] = {
    {"field", fieldData, fieldData + sizeof fieldData, NULL, NULL},
    {"field_mecha", mechaData, mechaData + sizeof mechaData, mechaBss, mechaBss + sizeof mechaBss},
    {"large", largeData, largeData + sizeof largeData, largeBss, largeBss + sizeof largeBss},
};
const int portModuleCount = 3;
void slowdownModeEntry(int mode) { (void)mode; }
static int spritePrecise;
void pcGameplaySetSpritePrecise(int on) { spritePrecise = on != 0; }

/* The game's own memory, less than a copy long. */
static uint8_t game[4096];

static int all(const char* p, size_t n, int v) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] != v) return 0;
    }
    return 1;
}

static void fill(int v) {
    memset(mechaData, v, sizeof mechaData);
    memset(mechaBss, v, sizeof mechaBss);
}

int main(void) {
    hostileMemory(game, sizeof game);
    portModulesInit();
    spritePrecise = 1;
    portResetGameMode(2);
    EXPECT(spritePrecise == 0);
    spritePrecise = 1;
    portResetGameMode(1);
    EXPECT(spritePrecise == 0);

    /* Same-build raw save and rewind inside the gear shop: bit-identical and restorable. */
    convertedLoad = 0;
    fill(1);
    void* kept = portSaveModule("field_mecha");
    EXPECT(kept == savedModule);
    EXPECT(stateSame(memoryStateIo));
    hostileTake(memoryStateIo);
    portResetModule("field_mecha");
    EXPECT(all(mechaData, sizeof mechaData, 0) && all(mechaBss, sizeof mechaBss, 0));
    memset(savedModule, 9, sizeof savedModule);
    EXPECT(hostileLoad(memoryStateIo, 0));
    portRestoreModule("field_mecha", kept);
    EXPECT(all(mechaData, sizeof mechaData, 1) && all(mechaBss, sizeof mechaBss, 1));

    /* A module larger than savedModule must never read past savedModule. */
    memset(largeData, 4, sizeof largeData);
    memset(largeBss, 4, sizeof largeBss);
    portRestoreModule("large", savedModule);
    EXPECT(all(largeData, sizeof largeData, 4) && all(largeBss, sizeof largeBss, 4));

    /* Converted / foreign loads: savedModule is cleared and never restored over field_mecha. */
    convertedLoad = 1;
    {
        unsigned char forged[sizeof savedModule];
        memset(forged, 0x41, sizeof forged);
        statePut("savedModule", 0, forged, NULL, sizeof forged);
        EXPECT(hostileLoad(memoryStateIo, 0));
        EXPECT(all((const char*)savedModule, sizeof savedModule, 0));
        fill(2);
        portRestoreModule("field_mecha", savedModule);
        EXPECT(all(mechaData, sizeof mechaData, 2) && all(mechaBss, sizeof mechaBss, 2));
    }

    for (int i = 1; i < 300; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(memoryStateIo, seed));
        EXPECT(all((const char*)savedModule, sizeof savedModule, 0));
        fill(2);
        void* copy = hostileBelow(4) ? (void*)(uintptr_t)hostileAddress() : savedModule;
        portRestoreModule("field_mecha", copy);
        EXPECT(all(mechaData, sizeof mechaData, 2) && all(mechaBss, sizeof mechaBss, 2));
        portResetGameMode((int)(int32_t)hostileNumber());
        EXPECT(!portSavedModuleOnHeap());
    }

    /* A fresh portSaveModule after a converted load works normally again. */
    fill(5);
    kept = portSaveModule("field_mecha");
    EXPECT(kept == savedModule);
    portResetModule("field_mecha");
    portRestoreModule("field_mecha", kept);
    EXPECT(all(mechaData, sizeof mechaData, 5) && all(mechaBss, sizeof mechaBss, 5));

    /* A module too large for the buffer: the host's copy, given back once. */
    memset(largeBss, 3, sizeof largeBss);
    kept = portSaveModule("large");
    EXPECT(kept != savedModule && portSavedModuleOnHeap());
    portResetModule("large");
    portRestoreModule("large", kept);
    EXPECT(all(largeBss, sizeof largeBss, 3) && !portSavedModuleOnHeap());

    printf("memoryhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
