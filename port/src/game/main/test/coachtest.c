/* Practice still needed, with synthetic requirements and no game state. */
#include <stdio.h>
#include <string.h>
#include "pc_coach.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static int counters(void) {
    static const u8 strings[7][5] = {
        { 0xFA }, { 0xFA, 0xFA }, { 0xFA, 0xFA, 0xFA }, { 0xFA, 0xFA, 0xFA, 0xFA },
        { 0xFB }, { 0xFA, 0xFB }, { 0xF9 }
    };
    u16 needs[7] = {0}, done[7] = {0}, left[7];
    for (int i = 0; i < 7; i++) {
        CHECK(!strcmp((const char*)pcCoachString(i), (const char*)strings[i]));
    }
    testSetEnv("XG_DEATHBLOW_LEARNING", "100");
    memset(left, 0xFF, sizeof(left));
    CHECK(pcCoachLeft(2, needs, done, 3, left) == 0);
    CHECK(!memcmp(left, done, sizeof(left)));
    needs[0] = 12;
    needs[5] = 8;
    needs[6] = 1;
    done[0] = 5;
    done[5] = 2;
    CHECK(pcCoachLeft(2, needs, done, 3, left) == 3);
    CHECK(!memcmp(left, (u16[]){3, 0, 0, 0, 0, 2, 1}, sizeof(left)));
    CHECK(pcCoachLeft(2, needs, done, 0, left) == -1);
    memcpy(done, needs, sizeof(done));
    CHECK(pcCoachLeft(2, needs, done, 3, left) == 0);
    done[0]++;
    CHECK(pcCoachLeft(2, needs, done, 3, left) == 0);
    CHECK(!memcmp(left, (u16[7]){0}, sizeof(left)));
    needs[4] = done[4] = 0xFFFF;
    CHECK(pcCoachLeft(2, needs, done, 3, left) == -1);
    needs[4] = 0;
    needs[1] = 900;
    testSetEnv("XG_DEATHBLOW_LEARNING", "1");
    CHECK(pcGameplayDeathblowUses(2, 1, 0, 1, 900) == 90000);
    CHECK(pcCoachLeft(2, needs, done, 1, left) == 1 && left[1] == 65535);
    testSetEnv("XG_DEATHBLOW_LEARNING", "0");
    CHECK(pcCoachLeft(2, needs, done, 3, left) == -1);
    return 0;
}

static int attacks(void) {
    static const char* rates[] = { "1", "33", "100", "250", "1000" };
    for (int r = 0; r < 5; r++) {
        for (int step = 1; step <= 9; step++) {
            for (int fraction = 0; fraction <= 1; fraction++) {
                /* Start with zero or 73 hundredths at this loadout and counter. */
                testSetEnv("XG_DEATHBLOW_LEARNING", "0");
                unsigned progress = pcGameplayDeathblowPractice(5, 3, 11, 1);
                if (fraction) {
                    testSetEnv("XG_DEATHBLOW_LEARNING", "73");
                    progress = pcGameplayDeathblowPractice(5, 3, progress, 1);
                }
                testSetEnv("XG_DEATHBLOW_LEARNING", rates[r]);
                int uses = pcGameplayDeathblowUses(5, 3, progress, step, 34);
                CHECK(uses == pcGameplayDeathblowUses(5, 3, progress, step, 34));
                int actual = 0;
                while (progress < 34 && actual < 2300) {
                    progress = pcGameplayDeathblowPractice(5, 3, progress, step);
                    actual++;
                }
                CHECK(progress >= 34 && actual == uses);
                CHECK(pcGameplayDeathblowUses(5, 3, progress, step, 34) == 0);
            }
        }
    }
    /* The 65000 gate is tested before, not after, the attack. */
    testSetEnv("XG_DEATHBLOW_LEARNING", "100");
    CHECK(pcGameplayDeathblowUses(1, 6, 64999, 3, 65002) == 1);
    CHECK(pcGameplayDeathblowUses(1, 6, 64999, 3, 65003) == -1);
    CHECK(pcGameplayDeathblowUses(1, 6, 65000, 3, 65001) == -1);
    CHECK(pcGameplayDeathblowUses(1, 6, 0, 0, 1) == -1);
    testSetEnv("XG_DEATHBLOW_LEARNING", "1000");
    CHECK(pcGameplayDeathblowUses(1, 6, 64999, 510, 65534) == 1);
    CHECK(pcGameplayDeathblowUses(1, 6, 64999, 510, 65536) == -1);
    testSetEnv("XG_DEATHBLOW_LEARNING", "33");
    CHECK(pcGameplayDeathblowUses(16, 0, 0, 1, 10) == -1);
    CHECK(pcGameplayDeathblowUses(0, 8, 0, 5, 10) == 10);
    testSetEnv("XG_DEATHBLOW_LEARNING", "0");
    CHECK(pcGameplayDeathblowUses(0, 0, 0, 1, 1) == -1);
    return 0;
}

int main(void) {
    testSetEnv("XG_DEATHBLOW_LEARNING", "100");
    CHECK(!pcGameplayDeathblowCoachSetting() && !pcGameplayDeathblowCoach());
    testSetEnv("XG_DEATHBLOW_HINTS", "1");
    CHECK(pcGameplayDeathblowCoachSetting() && pcGameplayDeathblowCoach());
    testSetEnv("XG_DEATHBLOW_LEARNING", "0");
    CHECK(pcGameplayDeathblowCoachSetting() && !pcGameplayDeathblowCoach());
    testSetEnv("XG_DEATHBLOW_LEARNING", "1");
    CHECK(pcGameplayDeathblowCoach());
    testSetEnv("XG_DEATHBLOW_HINTS", "0");
    CHECK(!pcGameplayDeathblowCoachSetting() && !pcGameplayDeathblowCoach());
    testSetEnv("XG_DEATHBLOW_HINTS", "2");
    CHECK(!pcGameplayDeathblowCoachSetting() && !pcGameplayDeathblowCoach());

    pcGameplaySetDeathblowCoach(2);
    CHECK(settingsInt("deathblow_hints", -1) == 1 && pcGameplayDeathblowCoach());
    pcGameplaySetDeathblowCoach(0);
    CHECK(settingsInt("deathblow_hints", -1) == 0 && !pcGameplayDeathblowCoach());

    if (counters() || attacks()) return 1;
    printf("coachtest: %d checks passed\n", checks);
    return 0;
}
