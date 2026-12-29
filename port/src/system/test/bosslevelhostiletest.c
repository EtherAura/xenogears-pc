/* The bosses at the party's level (system/boss_level.c, included whole) from a hostile state
 * (system/test/statehostile.h): both parties' numbers, and what each enemy's have become. */
#include <limits.h>

#include "../boss_level.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* What a battle asks: the script's numbers, an enemy that comes in and one copied. */
static void exercise(void) {
    static const int values[] = {-5, 0, 1, 90, 255, 32767, INT_MAX};
    sBattleEntity e = {.m0_base = {.m4E_MaxHP = 900, .m58_attack = 60, .m59_defence = 40, .m5B_ether = 30,
                                   .m5C_etherDefence = 20, .m5E_hitPercentage = 90, .m5F_evadePercentage = 10},
                       .mA4_gear = {.m3C_engineOutput = 40, .m3F_attackMultiplier = 10, .m70_defence = 300}};
    EXPECT(match.count >= 0 && match.count <= XG_PARTY_MEMBERS);
    for (int slot = 2; slot <= 11; slot++) {
        for (size_t i = 0; i < sizeof values / sizeof *values; i++) {
            for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT; stat++) {
                for (int gear = 0; gear < 2; gear++) {
                    int value = pcBossLevelValue(slot, stat, gear, values[i]);
                    EXPECT(values[i] <= 0 ? value == values[i] : value > 0);
                }
            }
            for (int field = 0; field < 13; field++) { /* the bytes that a script sets */
                for (int read = 0; read < 2; read++) {
                    int value = values[i] & 0xFF;
                    if (pcBossLevelScript(slot, field, &value, read)) EXPECT(value >= 0 && value <= 255);
                }
            }
        }
    }
    e.m15A_flags = seed & 1 ? 0x80 : 0;
    pcBossLevelLoaded(&e, 4);
    pcBossLevelCopied(5, 4);
    EXPECT(pcBossLevelOn(5) == pcBossLevelOn(4));
}

int main(void) {
    PcBossMatch party = {.count = 3};
    sBattleEntity e = {.m0_base = {.m4E_MaxHP = 900, .m58_attack = 60, .m59_defence = 40, .m5E_hitPercentage = 90}};
    for (int k = 0; k < 3; k++) {
        party.then[k] = (PcBossFighter){.hp = 120, .plain = 30, .blow = 60, .chip = 36, .ether = 15, .guard = 12,
                                        .etherGuard = 10, .hit = 92, .evade = 6};
        party.now[k] = (PcBossFighter){.hp = 700, .plain = 160, .blow = 420, .chip = 48, .ether = 70, .guard = 90,
                                       .etherGuard = 60, .hit = 99, .evade = 12};
    }
    pcBossLevelSet(&party);
    pcBossLevelLoaded(&e, 3);
    EXPECT(stateSame(bossLevelStateIo));
    hostileTake(bossLevelStateIo);
    pcBossLevelSet(NULL);
    EXPECT(!pcBossLevelOn(3));
    EXPECT(hostileLoad(bossLevelStateIo, 0));
    EXPECT(pcBossLevelOn(3) && match.count == 3 && pcBossLevelValue(3, GAMEPLAY_ENEMY_HP, 0, 900) > 2000);
    for (int i = 1; i <= 3000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(bossLevelStateIo, seed));
        exercise();
    }
    /* A state from before this setting has nothing here: the bosses are as they are. */
    pcBossLevelSet(NULL);
    hostileTake(bossLevelStateIo);
    pcBossLevelSet(&party);
    pcBossLevelLoaded(&e, 3);
    EXPECT(hostileLoad(bossLevelStateIo, 0));
    EXPECT(!pcBossLevelOn(3) && pcBossLevelValue(3, GAMEPLAY_ENEMY_HP, 0, 900) == 900);

    printf("bosslevelhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
