/* Gameplay saved state (system/gameplay.c, included whole) from a hostile state (system/test/statehostile.h): every
 * saved value is either only compared/copied or checked before unsigned arithmetic, so nothing needs holding. */
#include <stdio.h>
#include <string.h>

#include "../gameplay.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static uint32_t vsync = 100;
uint32_t hwVSyncCount(void) { return vsync; }
const char* settingsGet(const char* key) {
    if (strcmp(key, "deathblow_learning") == 0) return "200";
    if (strcmp(key, "enemy_hp") == 0) return "150";
    if (strcmp(key, "text_speed") == 0) return "4";
    return NULL;
}
int settingsInt(const char* key, int def) {
    if (strcmp(key, "text_speed") == 0) return 4;
    if (strcmp(key, "text_auto_advance") == 0) return 2;
    return def;
}
int settingsBool(const char* key, int def) { (void)key; return def; }
const char* settingsOverride(const char* key) { (void)key; return NULL; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { return 1; }

static u8 game[64];

static void exercise(void) {
    static const int byteFields[] = {3, 4, 5, 6, 9, 10};
    static const int wordFields[] = {0, 1, 13, 14};
    static const int vals[] = {-5, 0, 1, 50, 32767};
    sBattleEntity entity;

    for (int slot = 3; slot < 11; slot += 3) {
        for (int f = 0; f < (int)(sizeof byteFields / sizeof byteFields[0]); f++) {
            for (int v = 0; v < (int)(sizeof vals / sizeof vals[0]); v++) {
                (void)pcGameplayEnemyScriptValue(slot, 0, byteFields[f], vals[v], 1);
                (void)pcGameplayEnemyScriptValue(slot, 0, byteFields[f], vals[v], 0);
            }
        }
        for (int f = 0; f < (int)(sizeof wordFields / sizeof wordFields[0]); f++) {
            (void)pcGameplayEnemyScriptValue(slot, 1, wordFields[f], 500, 1);
            (void)pcGameplayEnemyScriptValue(slot, 1, wordFields[f], 500, 0);
        }
        (void)pcGameplayEnemyScriptValue(slot, 2, 0, 1000, 1);
        (void)pcGameplayEnemyScriptValue(slot, 2, 1, 500, 1);
        (void)pcGameplayEnemyScriptValue(slot, 2, 1, 500, 0);
    }
    memset(&entity, 0, sizeof entity);
    entity.m0_base.m4E_MaxHP = entity.m0_base.m4C_HP = 100;
    pcGameplayEnemyLoaded(&entity, 3, 1, 0);
    pcGameplayEnemyCopied(4, 3);

    (void)pcGameplayBattleClass();
    pcGameplayBattleStart(3, 0);
    pcGameplayBattleStart(3, 1);
    (void)pcGameplayDeathblowPractice(0, 0, 100, 10);
    (void)pcGameplayDeathblowPractice(15, 7, 65530, 50);

    {
        static const unsigned char msg[] = {'A', 'B', 0};
        pcGameplayDialogueText(&game[8], msg, 0x80);
        (void)pcGameplayDialogueSteps(&game[8], 0);
        (void)pcGameplayDialogueSteps(&game[8], 1);
        (void)pcGameplayDialogueSteps(&game[16], 1);
    }
    (void)pcGameplayDialogueAuto(0, 1, vsync);
    (void)pcGameplayDialogueAuto(1, 1, vsync + 180);
    (void)pcGameplayDialogueAuto(0, 0, vsync + 200);
}

int main(void) {
    sBattleEntity entity;

    hostileMemory(game, sizeof game);
    hostilePointer("dialogueWindows", 0, sizeof dialogueWindows[0]);

    memset(&entity, 0, sizeof entity);
    entity.m0_base.m4E_MaxHP = entity.m0_base.m4C_HP = 200;
    pcGameplayEnemyLoaded(&entity, 3, 1, 0);
    pcGameplayRandomBattle(5);
    pcGameplayBattleRetryClass();
    (void)pcGameplayDeathblowPractice(1, 2, 10, 3);
    {
        static const unsigned char msg[] = {'H', 'i', 0};
        pcGameplayDialogueText(&game[0], msg, 0x80);
    }
    (void)pcGameplayDialogueAuto(0, 1, vsync);

    EXPECT(stateSame(gameplayStateIo) && pendingRandomConfig == 5 && retryKeepsClass == 1);
    hostileTake(gameplayStateIo);

    for (int i = 1; i <= 5000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(gameplayStateIo, seed));
        exercise();
    }

    printf("gameplayhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
