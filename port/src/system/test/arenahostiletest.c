/* Battle arena and versus request state (system/arena.c, included whole) from a hostile state
 * (system/test/statehostile.h): the requested battle table and config indices. GC drops the rest of arena.c whose
 * callees are missing. */
#include <stdio.h>
#include <string.h>

#include "../arena.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static const char* caseName = "fuzz";
#define CHECK_CONTEXT fprintf(stderr, "%s seed %llu, %s changed: ", caseName, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

GameState gameState;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;

int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcVersusTable(void) { return 0; }
int pcVersusConfig(void) { return 0; }
int netplayActive(void) { return 0; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table, (void)config; return 0; }
int settingsBool(const char* key, int def) { (void)key; return def; }
int settingsInt(const char* key, int def) { (void)key; return def; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
int settingsSave(void) { return 1; }
void padSetKeyboardPort(int port) { (void)port; }
int pcMinigameSeat(int game, int terms, int side) { (void)game, (void)terms, (void)side; return 0; }

static void exercise(void) {
    int table = -1, config = -1;
    u8 battleConfigs[0x220];
    u8 dirFiles[260];

    memset(battleConfigs, 0, sizeof battleConfigs);
    memset(dirFiles, 0, sizeof dirFiles);
    EXPECT(versusTable >= 0 && versusTable <= 252);
    EXPECT(versusConfig >= 0 && versusConfig <= 15);
    (void)pcArenaPending();
    if (pcVersusPending(&table, &config)) {
        EXPECT(table >= 0 && table <= 252);
        EXPECT(config >= 0 && config <= 15);
        battleConfigs[config * 0x20 + 1] &= ~0x10;
        (void)dirFiles[table + 7];
    }
    (void)pcVersusPhase(&table, &config);
    EXPECT(table >= 0 && table <= 252);
    EXPECT(config >= 0 && config <= 15);
    (void)pcVersusMirrorAsked();
}

static void loadForged(const char* name, int table, int config) {
    int savedTable, savedConfig;
    caseName = name;
    seed = 0;
    memcpy(&savedTable, hostileSaved[2].data, sizeof savedTable);
    memcpy(&savedConfig, hostileSaved[3].data, sizeof savedConfig);
    memcpy(hostileSaved[2].data, &table, sizeof table);
    memcpy(hostileSaved[3].data, &config, sizeof config);
    EXPECT(hostileLoad(arenaStateIo, 0));
    memcpy(hostileSaved[2].data, &savedTable, sizeof savedTable);
    memcpy(hostileSaved[3].data, &savedConfig, sizeof savedConfig);
    exercise();
}

int main(void) {
    versusEnvRead = 1;
    EXPECT(pcVersusRequest(14, 3) == 1);
    EXPECT(stateSame(arenaStateIo) && versusPending == 1 && versusTable == 14 && versusConfig == 3);
    hostileTake(arenaStateIo);

    loadForged("table-neg", -1, 3);
    loadForged("table-high", 300, 3);
    loadForged("config-neg", 14, -1);
    loadForged("config-high", 14, 40);

    caseName = "fuzz";
    for (int i = 1; i <= 20000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(arenaStateIo, seed));
        exercise();
    }

    /* A fresh versus request works cleanly afterwards. */
    caseName = "recovery";
    seed = 0;
    pcArenaCancel();
    pcVersusTaken();
    EXPECT(pcVersusRequest(14, 3) == 1);
    {
        int t = -1, c = -1;
        EXPECT(pcVersusPending(&t, &c) == 1 && t == 14 && c == 3);
    }

    printf("arenahostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
