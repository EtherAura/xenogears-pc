/* Battle speed and field/transition speedup state (system/battlespeed.c and system/fieldspeed.c, included whole)
 * from a hostile state (system/test/statehostile.h): sinceShown must not overflow on increment or withhold frames
 * indefinitely. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../battlespeed.c"
#include "../fieldspeed.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static const char* caseName = "fuzz";
#define CHECK_CONTEXT fprintf(stderr, "%s seed %llu, %s changed: ", caseName, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static uint32_t vsync = 100;
static int gameSpeed = 1;
static int wideMode = PC_WIDE_BATTLE;
static int battleClass = GAMEPLAY_BATTLE_RANDOM;
static int online;

uint32_t hwVSyncCount(void) { return vsync; }
int pcPhotoDrawing(void) { return 0; }
int photoActive(void) { return 0; }
int hwInWorld(void) { return 0; }
double hwNow(void) { return (double)vsync / 60.0; }
double hwAudioTime(double now) { return now; }
void hwSetGameSpeed(int factor) { gameSpeed = factor < 1 ? 1 : factor > HW_GAME_SPEED_MAX ? HW_GAME_SPEED_MAX : factor; }
int hwGameSpeed(void) { return gameSpeed; }
uint32_t spuCdQueued(void) { return 0; }
int slowdownLogVBlank(int64_t* replay) { (void)replay; return 0; }
int netplayActive(void) { return online; }
int pcWideGetMode(void) { return wideMode; }
int pcGameplayBattleClass(void) { return battleClass; }
int pcGameplayBattleIsRandom(void) { return battleClass == GAMEPLAY_BATTLE_RANDOM; }
const char* settingsGet(const char* key) {
    if (strcmp(key, "battle_speed") == 0) return "4";
    if (strcmp(key, "field_speed") == 0) return "2";
    return NULL;
}
int settingsInt(const char* key, int def) {
    if (strcmp(key, "battle_speed") == 0) return 4;
    if (strcmp(key, "field_speed") == 0) return 2;
    return def;
}
int settingsBool(const char* key, int def) {
    if (strcmp(key, "speedup_transitions") == 0) return 1;
    return def;
}
int settingsPinned(const char* key) { (void)key; return 0; }
const char* settingsOverride(const char* key) { (void)key; return NULL; }
unsigned settingsRevision(void) { return 1; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { return 1; }

static void exercise(void) {
    int shown = 0;

    EXPECT(sinceShown >= 0 && sinceShown < HW_GAME_SPEED_MAX);
    for (int step = 0; step < HW_GAME_SPEED_MAX; step++) {
        battleSpeedVBlank();
        if (!battleSpeedHidden()) {
            shown++;
        }
    }
    EXPECT(shown > 0);
    EXPECT(sinceShown >= 0 && sinceShown < HW_GAME_SPEED_MAX);

    wideMode = PC_WIDE_FIELD;
    (void)fieldSpeedWanted();
    (void)transitionSpeedWanted();
    fieldSpeedMovie(0);
    pcTransitionMenu(0);
    pcTransitionMenuIdle(0);
    pcTransitionRoom(0);
    pcTransitionBattle(0);
    wideMode = PC_WIDE_BATTLE;
    battleSpeedBattleFrame(0, 0);
}

static void loadSinceShown(const char* name, int bad) {
    int saved;
    caseName = name;
    seed = 0;
    /* Chunk 7 is sinceShown in battleSpeedStateIo. */
    memcpy(&saved, hostileSaved[7].data, sizeof saved);
    memcpy(hostileSaved[7].data, &bad, sizeof bad);
    EXPECT(hostileLoad(battleSpeedStateIo, 0));
    memcpy(hostileSaved[7].data, &saved, sizeof saved);
    exercise();
}

static void storyResets(void) {
    caseName = "story";
    battleClass = GAMEPLAY_BATTLE_SCRIPTED;
    battleSpeedReset();
    battleSpeedBattleFrame(0, 0);
    EXPECT(battleSpeedStep());
    battleSpeedVBlank();
    EXPECT(gameSpeed == 2 && story.noted);

    /* An ordinary load resets the choice without changing any saved bytes. */
    EXPECT(stateSame(battleSpeedStateIo));
    battleSpeedVBlank();
    EXPECT(gameSpeed == 1 && !story.noted);

    EXPECT(battleSpeedStep());
    online = 1;
    battleSpeedVBlank();
    EXPECT(gameSpeed == 1 && battleSpeedStep());
    online = 0;
    battleSpeedVBlank();
    EXPECT(gameSpeed == 2);

    battleSpeedBattleStart(); /* a new fight or retry */
    battleSpeedVBlank();
    EXPECT(gameSpeed == 1 && !story.noted);
    EXPECT(battleSpeedStep());
    battleSpeedReset();
    battleSpeedBattleFrame(0, 0);
    battleSpeedVBlank();
    EXPECT(gameSpeed == 1 && story.noted);
}

int main(void) {
    battleSpeedBattleFrame(0, 0);
    battleSpeedVBlank();
    fieldSpeedMovie(1);
    pcTransitionRoom(1);
    EXPECT(stateSame(battleSpeedStateIo) && seenBattle == 1 && sinceShown == 1 && fieldMovie == 1 && transitionRoom == 1);
    hostileTake(battleSpeedStateIo);

    loadSinceShown("int-max", INT_MAX);
    loadSinceShown("int-min", INT_MIN);
    loadSinceShown("negative", -500);
    loadSinceShown("above-max", HW_GAME_SPEED_MAX);

    caseName = "fuzz";
    for (int i = 1; i <= 20000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(battleSpeedStateIo, seed));
        exercise();
    }

    /* Fresh battle speed cadence works cleanly afterwards. */
    caseName = "recovery";
    seed = 0;
    sinceShown = 0;
    hidden = 0;
    textHold = 0;
    battleWait = 0;
    seenCdAudio = 0;
    battleSpeedBattleFrame(0, 0);
    {
        int shown = 0;
        for (int i = 0; i < 4; i++) {
            battleSpeedVBlank();
            shown += !battleSpeedHidden();
        }
        EXPECT(shown == 1 && gameSpeed == 4);
    }

    storyResets();
    printf("battlespeedhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
