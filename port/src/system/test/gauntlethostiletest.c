/* Boss gauntlet state (system/gauntlet.c, included whole) from a hostile state (system/test/statehostile.h): the
 * run's state, fight count, index, retries, recovery, names, keys, battle configs and levels. GC drops the launch and
 * scan code whose callees are missing. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gauntlet.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static const char* caseName = "fuzz";
#define CHECK_CONTEXT fprintf(stderr, "%s seed %llu, %s changed: ", caseName, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static uint32_t vsync = 100;
int pcPhotoDrawing(void) { return 0; }
uint32_t hwVSyncCount(void) { return vsync; }
const char* settingsPath(void) { return "settings.ini"; }
const char* settingsGet(const char* key) { (void)key; return NULL; }
int settingsBool(const char* key, int def) { (void)key; return def; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { return 1; }
int pcGameplayHardMode(void) { return 0; }
int pcGameplayEnemyMultiplier(int stat) { (void)stat; return 100; }
int pcGameplayCheatSetting(int cheat) { (void)cheat; return 0; }
void stateRequestReturn(void) {}
int xgHeroStoryLevel(int progress) { return progress + 1; }

static int jsonSafe(const char* text, size_t size) {
    if (memchr(text, '\0', size) == NULL) return 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 0x20 || c >= 0x7F || c == '"' || c == '\\') return 0;
    }
    return 1;
}

static void exercise(int doRecord) {
    unsigned char table[PC_GAUNTLET_TABLE];
    unsigned char party[3];
    unsigned char configs[0x220];
    int gear = 0;

    EXPECT(R.state >= PC_GAUNTLET_IDLE && R.state <= PC_GAUNTLET_RUNNING);
    EXPECT(R.count >= 0 && R.count <= PC_GAUNTLET_MAX);
    EXPECT(R.count > 0 || R.state == PC_GAUNTLET_IDLE);
    EXPECT(R.current >= 0 && R.current <= R.count);
    EXPECT(R.retries >= 0 && R.retries <= 0x3FFFFFFF);
    EXPECT(R.recovery >= 0 && R.recovery < PC_GAUNTLET_RECOVERIES);
    EXPECT(jsonSafe(R.name, sizeof R.name));
    for (int i = 0; i < R.count; i++) {
        EXPECT(R.fights[i].config >= 0 && R.fights[i].config < PC_GAUNTLET_TABLE / 0x20);
        for (int k = 0; k < 3; k++) {
            EXPECT(R.fights[i].party[k] < CARD_SAVE_MEMBERS || R.fights[i].party[k] == 0xFF);
        }
        EXPECT(R.fights[i].storyLevel <= 99);
        EXPECT(jsonSafe(R.fights[i].key, sizeof R.fights[i].key));
        EXPECT(memchr(R.fights[i].name, '\0', sizeof R.fights[i].name) != NULL);
    }

    memset(configs, 0, sizeof configs);
    (void)strlen(pcGauntletName());
    pcGauntletTakeStart();
    for (int i = 0; i < R.count && i < 8; i++) {
        int cfg = pcGauntletFight(i, table, party, &gear);
        if (cfg >= 0) {
            configs[cfg * 0x20 + 1] |= 0x08;
        }
        (void)strlen(pcGauntletFightName(i));
        (void)pcGauntletFightMusic(i);
    }
    const XgHeroLoadout* heroes;
    EXPECT(pcGauntletBossLevel(party, &gear, &heroes) == (R.current < R.count && R.state == PC_GAUNTLET_RUNNING ?
                                                          R.fights[R.current].storyLevel : 0));
    pcGauntletNext();
    pcGauntletRetried();
    if (doRecord && R.state != PC_GAUNTLET_IDLE) {
        R.state = PC_GAUNTLET_RUNNING;
        pcGauntletFinish(1);
        remove("gauntlets.json");
    }
}

static void loadForged(const char* name, const GauntletRun* forged, int doRecord) {
    GauntletRun saved;
    caseName = name;
    seed = 0;
    memcpy(&saved, hostileSaved[0].data, sizeof saved);
    memcpy(hostileSaved[0].data, forged, sizeof *forged);
    EXPECT(hostileLoad(gauntletStateIo, 0));
    memcpy(hostileSaved[0].data, &saved, sizeof saved);
    exercise(doRecord);
}

static void setupRun(void) {
    static PcGauntletBoss bosses[2];
    static const int picks[2] = {0, 1};
    PcGauntletRoster roster;

    memset(&R, 0, sizeof R);
    R.lastResult = -1;
    memset(bosses, 0, sizeof bosses);
    bosses[0].disc = 1;
    bosses[0].field = 15;
    bosses[0].config = 3;
    snprintf(bosses[0].name, sizeof bosses[0].name, "Boss A");
    bosses[1].disc = 2;
    bosses[1].field = 100;
    bosses[1].config = 7;
    bosses[1].gear = 1;
    snprintf(bosses[1].name, sizeof bosses[1].name, "Boss B");

    memset(&roster, 0, sizeof roster);
    roster.count = 2;
    roster.ids[0] = 0;
    roster.ids[1] = 1;
    roster.hasGear[0] = 1;
    roster.hasGear[1] = 1;
    roster.party[0] = 0;
    roster.party[1] = 1;
    roster.party[2] = 0xFF;

    EXPECT(pcGauntletBegin("story", bosses, picks, 2, &roster) == 2);
}

int main(void) {
    GauntletRun base, forged;

    setupRun();
    EXPECT(stateSame(gauntletStateIo) && R.count == 2 && R.fights[1].config == 7);
    hostileTake(gauntletStateIo);
    memcpy(&base, hostileSaved[0].data, sizeof base);

    forged = base;
    forged.state = 99;
    loadForged("state-high", &forged, 0);

    forged = base;
    forged.count = 0;
    forged.state = PC_GAUNTLET_WAITING;
    loadForged("zero-waiting", &forged, 0);

    forged = base;
    forged.count = -3;
    loadForged("count-neg", &forged, 1);

    forged = base;
    forged.count = PC_GAUNTLET_MAX + 50;
    loadForged("count-high", &forged, 1);

    forged = base;
    forged.current = -5;
    loadForged("current-neg", &forged, 0);

    forged = base;
    forged.current = INT_MAX;
    loadForged("current-max", &forged, 0);

    forged = base;
    forged.retries = INT_MAX;
    loadForged("retries-max", &forged, 0);

    forged = base;
    forged.recovery = 99;
    loadForged("recovery-high", &forged, 1);

    forged = base;
    memset(forged.name, 'A', sizeof forged.name);
    loadForged("name-unterm", &forged, 1);

    forged = base;
    forged.fights[0].config = 40;
    loadForged("config-high", &forged, 0);

    forged = base;
    memset(forged.fights[0].key, 'K', sizeof forged.fights[0].key);
    loadForged("key-unterm", &forged, 1);

    forged = base;
    memset(forged.fights[0].name, 'N', sizeof forged.fights[0].name);
    loadForged("fight-name-unterm", &forged, 0);

    forged = base;
    forged.fights[0].party[0] = 42;
    forged.fights[0].party[1] = 200;
    forged.fights[0].party[2] = 11;
    loadForged("party-oob", &forged, 0);
    EXPECT(R.fights[0].party[0] == 0 && R.fights[0].party[1] == 0xFF && R.fights[0].party[2] == 0xFF);

    forged = base;
    forged.fights[0].storyLevel = 99;
    forged.fights[1].storyLevel = 100;
    loadForged("level-high", &forged, 0);
    EXPECT(R.fights[0].storyLevel == 99 && R.fights[1].storyLevel == 0);

    forged = base;
    snprintf(forged.name, sizeof forged.name, "bad\",\"fights\":999,\"x\":\"\n");
    snprintf(forged.fights[0].key, sizeof forged.fights[0].key, "1\"\\\r\n2");
    loadForged("json-inject", &forged, 0);
    remove("gauntlets.json");
    R.state = PC_GAUNTLET_RUNNING;
    pcGauntletFinish(1);
    {
        PcGauntletRecord recs[4];
        int n = pcGauntletRecords(recs, 4);
        EXPECT(n == 1 && recs[0].fights == 2 && strchr(recs[0].gauntlet, '"') == NULL);
        remove("gauntlets.json");
    }

    caseName = "fuzz";
    for (int i = 1; i <= 5000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(gauntletStateIo, seed));
        exercise((i & 127) == 0);
    }

    /* A fresh gauntlet starts cleanly after hostile states. */
    caseName = "recovery";
    seed = 0;
    setupRun();
    EXPECT(pcGauntletTakeStart() == 1);
    EXPECT(pcGauntletFight(0, NULL, NULL, NULL) == 3);
    EXPECT(pcGauntletFight(1, NULL, NULL, NULL) == 7);
    remove("gauntlets.json");

    printf("gauntlethostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
