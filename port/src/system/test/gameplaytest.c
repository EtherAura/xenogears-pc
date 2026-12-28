/* Synthetic state calls the real encounter functions; no discs or saves. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "field/field.h"
#include "main/sound.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "test/env.h"
#ifndef _WIN32
#include "worldmap/worldmap.h"
#endif

GameState gameState;
FieldBss_800B2184 op9DVar1;
s32 playMusicAuthorized, fieldExecuteVar3, fieldChangePrevented;
s32 loadCompleted, fieldMusicLoadPending, mechaOverlayLoadingMode;
s32 bBattleSequenceInitialized, fieldDebugDisable;
s16 fieldRandomBattleVar;
u8 fieldTransitionCompleted, requestedBattleConfig, battleInitVar1;
u8 encounterProbabilityWeight[16];
s16 worldmapEncounterCountdowns[16];
s32 worldmapEncounterTimer, worldmapEncounterPeriod, worldmapEncounterTimerCount, worldmapEncounterTriggered;
s32 currentlyLoadedMusic = -1, playMusicSubVar0;
SoundInstance* pMusic;
static int draws, battles, battleWays, refills, checks;

int rand(void) { draws++; return 32767; }
/* The Enhanced engine's encounter code asks whether this is a 60 Hz field's frame between: never here. */
__attribute__((weak)) s32 pcFieldOffTick(void) { return 0; }
void loadGameModeOverlay(s32 mode) { if (mode == 2) battles++; }
/* Speedup transitions (fieldspeed.c): the field's roll marks the battle's way in. */
void pcTransitionBattle(int on) { if (on) battleWays++; }
void logFieldDebugEncounter(s32 encounter) { (void)encounter; }
#ifndef _WIN32
void __real_setInitialEncounterData(void);
void __wrap_setInitialEncounterData(void) {
    refills++;
    __real_setInitialEncounterData();
}

u16 worldmapEncounterScenarioThresholds[5];
sWorldmapEncounterTable* worldmapFile1Buffer_2C_data[16];
sWorldmapBattleSetup battleConfigs;
s16 worldmapEncounterZoneRemap[16];

s32 getWorldmapEncounterZone(VECTOR* pos) { (void)pos; return 0; }
s16 getWorldmapGroundType(VECTOR* pos) { (void)pos; return 0; }
s32 rollWorldmapRandomEncounter(VECTOR* pos, s32 scenario);
#endif
s32 checkForRandomEncounter(void);
void updateWorldmapEncounterTimers(void);
void initWorldmapEncounterTimers(void);

#include "test/check.h"

static void rate(int value) {
    char text[32];
    snprintf(text, sizeof(text), "%d", value);
    testSetEnv("XG_ENCOUNTER_RATE", text);
}

/* settings.c's room (xg-89ft.35): every key described keeps its comment and
 * every key set this run beats its XG_ override, past the 128 of each it once
 * held. More keys than the port describes: about 245 in all, 117 by the end
 * of a boot, the menu's as they are changed. */
#define CAPACITY_KEYS 400

static void capacityKey(char* key, size_t size, int i) {
    snprintf(key, size, "capacity_%03d", i);
}

/* CHECK returns 1 from these on a failure. */
static int capacityWrite(void) {
    char key[32], about[80];
    for (int i = 0; i < CAPACITY_KEYS; i++) {
        capacityKey(key, sizeof(key), i);
        snprintf(about, sizeof(about), "%s: the room check's key %d", key, i);
        settingsDescribe(key, about);
    }
    testSetEnv("XG_CAPACITY_399", "override");
    CHECK(settingsInt("capacity_399", -1) == -1 && settingsOverride("capacity_399") != NULL);
    for (int i = 0; i < CAPACITY_KEYS; i++) {
        capacityKey(key, sizeof(key), i);
        settingsSetInt(key, i);
    }
    CHECK(settingsInt("capacity_399", -1) == 399 && settingsOverride("capacity_399") == NULL);
    /* pins too (settingsPin) */
    for (int i = 0; i < CAPACITY_KEYS; i++) {
        snprintf(key, sizeof(key), "pinned_%03d", i);
        settingsPin(key, "1");
    }
    CHECK(settingsPinned("pinned_399") && settingsInt("pinned_399", 0) == 1);
    settingsUnpinAll();
    CHECK(!settingsPinned("pinned_399") && settingsGet("pinned_399") == NULL);
    return 0;
}

static int capacityRead(const char* path) {
    char key[32], line[200], want[200];
    CHECK(settingsInt("capacity_399", -1) == 399);
    /* the last key's comment just above it */
    capacityKey(key, sizeof(key), CAPACITY_KEYS - 1);
    snprintf(want, sizeof(want), "# %s: the room check's key %d\n", key, CAPACITY_KEYS - 1);
    FILE* f = fopen(path, "r");
    int comment = 0, found = 0;
    while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
        if (comment && strcmp(line, "capacity_399=399\n") == 0) found = 1;
        comment = strcmp(line, want) == 0;
    }
    if (f != NULL) fclose(f);
    CHECK(found);
    return 0;
}

static void field(void) {
    memset(&op9DVar1, 0, sizeof(op9DVar1));
    playMusicAuthorized = fieldExecuteVar3 = fieldChangePrevented = fieldTransitionCompleted = 1;
    fieldMusicLoadPending = fieldRandomBattleVar = loadCompleted = mechaOverlayLoadingMode = 0;
    bBattleSequenceInitialized = battles = battleWays = refills = draws = 0;
    fieldDebugDisable = 1;
    op9DVar1.m114_encounterTimer = 1000;
    op9DVar1.m110_encounterDataCountdown = 1000;
    op9DVar1.m118_encounterCount = 1;
    op9DVar1.m11C_encounterTriggerTimes[0] = 100;
    memset(encounterProbabilityWeight, 0, sizeof(encounterProbabilityWeight));
    encounterProbabilityWeight[0] = 255;
}

static void world(void) {
    worldmapEncounterTimer = 1000;
    worldmapEncounterPeriod = 384;
    worldmapEncounterTimerCount = 1;
    worldmapEncounterTriggered = 0;
    memset(worldmapEncounterCountdowns, 0, sizeof(worldmapEncounterCountdowns));
    worldmapEncounterCountdowns[0] = 100;
    draws = 0;
}

#ifndef _WIN32
/* Run with no pending random battle so the successful roll can be cleared. */
static int worldmapRollCases(void) {
    VECTOR pos = {0};
    sWorldmapEncounterTable table = {0};
    sWorldmapBattleSetup seededSetup;
    sWorldmapBattleSetup savedSetup = battleConfigs;
    sWorldmapEncounterTable* savedTable = worldmapFile1Buffer_2C_data[0];
    u16 savedThreshold = worldmapEncounterScenarioThresholds[1];
    u8 savedConfig = requestedBattleConfig;
    int savedDraws = draws;
    int savedClass = pcGameplayBattleClass();

    memset(&seededSetup, 0xA5, sizeof(seededSetup));
    memset(&table.m0_battleSetup, 0x5A, sizeof(table.m0_battleSetup));
    worldmapEncounterScenarioThresholds[1] = 1;
    worldmapFile1Buffer_2C_data[0] = &table;
    battleConfigs = seededSetup;
    requestedBattleConfig = 7;
    draws = 0;

    CHECK(rollWorldmapRandomEncounter(&pos, 0) == 0);
    CHECK(draws == 0);
    CHECK(memcmp(&battleConfigs, &seededSetup, sizeof(battleConfigs)) == 0);
    CHECK(requestedBattleConfig == 7);

    table.m200_weights[0][3] = 1;
    CHECK(rollWorldmapRandomEncounter(&pos, 0) == 1);
    CHECK(draws == 1);
    CHECK(memcmp(&battleConfigs, &table.m0_battleSetup, sizeof(battleConfigs)) == 0);
    CHECK(requestedBattleConfig == 3);

    /* The cutoff between two nonadjacent slots, with rand() fixed at 32767:
     * total 10 gives r = 32767 % 10 + 1 = 8, exactly slot 2's weight, so slot
     * 2 (a strict boundary or a modulo by total + 1 would pick slot 9). */
    memset(table.m200_weights[0], 0, sizeof(table.m200_weights[0]));
    table.m200_weights[0][2] = 8;
    table.m200_weights[0][9] = 2;
    battleConfigs = seededSetup;
    requestedBattleConfig = 7;
    draws = 0;
    CHECK(rollWorldmapRandomEncounter(&pos, 0) == 1);
    CHECK(draws == 1);
    CHECK(memcmp(&battleConfigs, &table.m0_battleSetup, sizeof(battleConfigs)) == 0);
    CHECK(requestedBattleConfig == 2);

    /* Total 11 gives r = 32767 % 11 + 1 = 10, one past slot 2's 9, so slot 9
     * across the zeros between them (a dropped + 1 would stay on slot 2). */
    memset(table.m200_weights[0], 0, sizeof(table.m200_weights[0]));
    table.m200_weights[0][2] = 9;
    table.m200_weights[0][9] = 2;
    battleConfigs = seededSetup;
    requestedBattleConfig = 7;
    draws = 0;
    CHECK(rollWorldmapRandomEncounter(&pos, 0) == 1);
    CHECK(draws == 1);
    CHECK(memcmp(&battleConfigs, &table.m0_battleSetup, sizeof(battleConfigs)) == 0);
    CHECK(requestedBattleConfig == 9);

    pcGameplaySetBattleClass(savedClass);
    draws = savedDraws;
    requestedBattleConfig = savedConfig;
    battleConfigs = savedSetup;
    worldmapFile1Buffer_2C_data[0] = savedTable;
    worldmapEncounterScenarioThresholds[1] = savedThreshold;
    return 0;
}

/* The roll's music in a room where every encounter asks for 0x1D and song 5 plays (XG_BATTLE_MUSIC), with the
 * second resident sample bank loaded or not. */
static int fieldRollMusicCases(void) {
    static union {
        SeqFile file;
        char bytes[0x40];
    } score;
    static SoundInstance playing;
    const struct {
        const char* mode;
        int bankUnloaded;
        int music;
    } cases[] = {{"0", 0, 0x1D}, {"1", 0, 5}, {"1", 1, 0x1D}, {"0", 1, 0x1D}, {"0", 0, 0x1D}};

    memcpy(score.bytes, "smds", 4);
    score.file.m8_size = sizeof(score);
    score.file.u1C.s.m1E = 0x30;
    memcpy(score.bytes + 0x30, "town", 5);
    playing.m8_seq = &score.file;
    playing.m10_flags = 0x8000;
    playing.m70_volume.mA_target = 0x7F00;
    pMusic = &playing;
    currentlyLoadedMusic = 5;
    rate(100);
    for (unsigned c = 0; c < sizeof(cases)/sizeof(*cases); c++) {
        testSetEnv("XG_BATTLE_MUSIC", cases[c].mode);
        playMusicSubVar0 = cases[c].bankUnloaded;
        field();
        op9DVar1.m11C_encounterTriggerTimes[0] = 1;
        for (int i = 0; i < 16; i++) op9DVar1.mEC_encounterMusicIds[i] = 0x1D;
        requestedBattleConfig = 7;
        checkForRandomEncounter();
        CHECK(op9DVar1.m10C_battleMusicId == cases[c].music);
        /* The same battle, to its one random number. */
        CHECK(draws == 1 && refills == 0 && battles == 1 && battleWays == 1);
        CHECK(requestedBattleConfig == 0 && bBattleSequenceInitialized == 1);
        CHECK(currentlyLoadedMusic == 5 && op9DVar1.mEC_encounterMusicIds[0] == 0x1D);
    }
    pMusic = NULL;
    currentlyLoadedMusic = -1;
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/settings.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        FILE* f = fopen(path, "w");
        CHECK(f != NULL);
        int seeded = fputs("duplicate_fixture=first\nduplicate_fixture=last\n", f);
        CHECK(fclose(f) == 0);
        CHECK(seeded != EOF);
        const char* value = settingsGet("duplicate_fixture");
        CHECK(value != NULL && strcmp(value, "last") == 0);
        settingsUnset("duplicate_fixture");
        CHECK(settingsGet("duplicate_fixture") == NULL);
        rate(400);
        pcGameplaySetEncounterRate(75);
        CHECK(pcGameplayEncounterRate() == 75);
        CHECK(settingsOverride("encounter_rate") == NULL);
        CHECK(capacityWrite() == 0);
        CHECK(settingsSave());
    } else if (!strcmp(argv[2], "read")) {
        CHECK(settingsGet("duplicate_fixture") == NULL);
        CHECK(pcGameplayEncounterRate() == 75);
        rate(200);
        CHECK(pcGameplayEncounterRate() == 200);
        CHECK(capacityRead(path) == 0);
    } else {
        CHECK(pcGameplayEncounterRate() == 100);
        const int rates[] = {0, 1, 25, 33, 50, 75, 99, 100, 125, 150, 200, 399, 400};
        for (unsigned r = 0; r < sizeof(rates)/sizeof(*rates); r++) {
            rate(rates[r]);
            int fraction = 0, sum = 0;
            for (int i = 0; i < 10000; i++) {
                int ticks = pcGameplayEncounterTicks(&fraction);
                CHECK(ticks >= 0 && ticks <= 4 && fraction >= 0 && fraction < 100);
                sum += ticks;
            }
            CHECK(sum == rates[r] * 100 && fraction == 0);
        }
        rate(-5); CHECK(pcGameplayEncounterRate() == 0);
        rate(900); CHECK(pcGameplayEncounterRate() == 400);
        testSetEnv("XG_ENCOUNTER_RATE", "1junk"); CHECK(pcGameplayEncounterRate() == 100);
        testSetEnv("XG_ENCOUNTER_RATE", "999999999999999999999999"); CHECK(pcGameplayEncounterRate() == 100);
        CHECK(draws == 0);

#ifndef _WIN32
        /* PE keeps unrelated callback tables from these complete game TUs;
         * Linux tests the native functions, Windows tests settings/math. */
        const struct {
            int timer, dataCountdown, triggerTime;
        } fieldTimerCases[] = {
            {1000, 999, 99},
            {0, 1000, 100},
        };

        /* Exercise the encounter tick that OP_UPDATE_CHARACTER calls for admitted input. */
        rate(100);
        for (unsigned c = 0; c < sizeof(fieldTimerCases)/sizeof(*fieldTimerCases); c++) {
            field();
            op9DVar1.m114_encounterTimer = fieldTimerCases[c].timer;
            requestedBattleConfig = 7;
            checkForRandomEncounter();
            CHECK(op9DVar1.m110_encounterDataCountdown == fieldTimerCases[c].dataCountdown);
            CHECK(op9DVar1.m11C_encounterTriggerTimes[0] == fieldTimerCases[c].triggerTime);
            CHECK(bBattleSequenceInitialized == 0 && requestedBattleConfig == 7);
            CHECK(draws == 0 && refills == 0 && battles == 0);
        }

        /* Refill replaces the due trigger before it can request a battle. */
        field();
        op9DVar1.m114_encounterTimer = 8;
        op9DVar1.m110_encounterDataCountdown = 1;
        op9DVar1.m11C_encounterTriggerTimes[0] = 1;
        requestedBattleConfig = 7;
        checkForRandomEncounter();
        CHECK(op9DVar1.m110_encounterDataCountdown == 8);
        CHECK(op9DVar1.m11C_encounterTriggerTimes[0] == 8);
        CHECK(refills == 1 && draws == 1 && battles == 0);
        CHECK(bBattleSequenceInitialized == 0 && requestedBattleConfig == 7);

        checkForRandomEncounter();
        CHECK(op9DVar1.m110_encounterDataCountdown == 7);
        CHECK(op9DVar1.m11C_encounterTriggerTimes[0] == 7);
        CHECK(refills == 1 && draws == 1 && battles == 0);
        CHECK(bBattleSequenceInitialized == 0 && requestedBattleConfig == 7);

        for (int r = 0; r <= 400; r += 50) {
            /* Neutral clears fractional clock state between test fixtures. */
            rate(100); field(); checkForRandomEncounter();
            world(); updateWorldmapEncounterTimers();
            field(); world(); rate(r);
            if (r == 0) {
                for (int i = 0; i < 500; i++) {
                    checkForRandomEncounter(); updateWorldmapEncounterTimers();
                }
                CHECK(op9DVar1.m110_encounterDataCountdown == 1000);
                CHECK(op9DVar1.m11C_encounterTriggerTimes[0] == 100);
                CHECK(worldmapEncounterTimer == 1000 && worldmapEncounterCountdowns[0] == 100 && worldmapEncounterTriggered == 0);
                CHECK(draws == 0 && battles == 0 && refills == 0);
                pcGameplayBattleStart(0, 0); /* no roll: a scripted battle for rewards */
                CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
                continue;
            }
            int calls = (10000 + r - 1) / r;
            for (int i = 1; i <= calls; i++) {
                checkForRandomEncounter(); updateWorldmapEncounterTimers();
                CHECK((battles != 0) == (i == calls));
                CHECK((worldmapEncounterTriggered != 0) == (i == calls));
            }
            CHECK(battles == 1 && draws == 1 && bBattleSequenceInitialized == 1);
            CHECK(battleWays == 1); /* the field's roll marked the way in (the world map's caller marks its own) */
            CHECK(op9DVar1.m110_encounterDataCountdown == 900 && worldmapEncounterTimer == 900);
            CHECK(requestedBattleConfig == 0 && playMusicAuthorized == 0);
            /* The field's roll makes the battle loading its config random. */
            pcGameplayBattleStart(requestedBattleConfig, 0);
            CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
        }

        /* Existing disabled areas and startup/load guards still prevent fights. */
        rate(400); field(); fieldRandomBattleVar = -1;
        for (int i = 0; i < 100; i++) checkForRandomEncounter();
        CHECK(battles == 0 && op9DVar1.m110_encounterDataCountdown == 1000);
        field(); playMusicAuthorized = 0; checkForRandomEncounter();
        CHECK(draws == 0 && battles == 0 && battleWays == 0);
        rate(100); world(); worldmapEncounterTimer = 1;
        updateWorldmapEncounterTimers();
        CHECK(draws == 1 && worldmapEncounterTimer == 384 && worldmapEncounterCountdowns[0] == 32767 % 384);
        /* 400%: four ticks in one call. The period expiring on tick 2 re-rolls
         * the countdown to 32767 % 384 + 1 = 128 and ticks 2-4 still run it to
         * 125 (and the timer from 384 to 382); expiring on tick 4 leaves 127. */
        rate(100); world(); updateWorldmapEncounterTimers(); /* neutral: clear the fraction */
        rate(400); world(); worldmapEncounterTimer = 2;
        updateWorldmapEncounterTimers();
        CHECK(draws == 1 && worldmapEncounterTimer == 382 && worldmapEncounterCountdowns[0] == 125);
        CHECK(worldmapEncounterTriggered == 0);
        rate(100); world(); updateWorldmapEncounterTimers(); /* neutral: clear the fraction */
        rate(400); world(); worldmapEncounterTimer = 4;
        updateWorldmapEncounterTimers();
        CHECK(draws == 1 && worldmapEncounterTimer == 384 && worldmapEncounterCountdowns[0] == 127);
        CHECK(worldmapEncounterTriggered == 0);
        gameState.m1834_vehicleMode = 0; initWorldmapEncounterTimers(); CHECK(worldmapEncounterPeriod == 384);
        gameState.m1834_vehicleMode = 0x4000; initWorldmapEncounterTimers(); CHECK(worldmapEncounterPeriod == 768);

        CHECK(worldmapRollCases() == 0);

        /* Both timers reach zero, but only the first due trigger is consumed. */
        rate(100);
        field();
        op9DVar1.m118_encounterCount = 2;
        op9DVar1.m11C_encounterTriggerTimes[0] = 1;
        op9DVar1.m11C_encounterTriggerTimes[1] = 1;
        memset(encounterProbabilityWeight, 0, sizeof(encounterProbabilityWeight));
        encounterProbabilityWeight[3] = 10;
        encounterProbabilityWeight[9] = 20;
        op9DVar1.mEC_encounterMusicIds[3] = 31;
        op9DVar1.mEC_encounterMusicIds[9] = 91;
        requestedBattleConfig = 7;

        /* The rand stub gives roll 30, selecting config 9. */
        checkForRandomEncounter();
        CHECK(op9DVar1.m11C_encounterTriggerTimes[0] == 0xFFFF);
        CHECK(op9DVar1.m11C_encounterTriggerTimes[1] == 0);
        CHECK(draws == 1 && refills == 0 && battles == 1 && battleWays == 1);
        CHECK(requestedBattleConfig == 9 && op9DVar1.m10C_battleMusicId == 91);
        CHECK(playMusicAuthorized == 0 && bBattleSequenceInitialized == 1);

        CHECK(fieldRollMusicCases() == 0);
#endif
    }
    printf("gameplay %s: %d checks passed\n", argv[2], checks);
    return 0;
}
