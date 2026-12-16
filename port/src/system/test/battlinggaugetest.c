#include "battling/battling.h"

#include <stdlib.h>
#include <string.h>

s32 canBattlingGearAddGauge(BattlingGear* gear, s32 amount);
s32 addBattlingGearGauge(BattlingGear* gear, s32 amount, s32 mode);

s32 battlingGameMode;
static int sfxCalls;
static s32 sfxId;
static int checks;
static const char* caseName;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

s32 getBattlingSceneMode(void) {
    return 0;
}

void playBattlingSfx(s32 id) {
    ++sfxCalls;
    sfxId = id;
}

s32 pcPwArena(void) {
    return 0;
}

s32 pcPwArenaOverheatCost(s32 over) {
    fprintf(stderr, "%s: unexpected arena overheat cost for %d\n", caseName, over);
    exit(EXIT_FAILURE);
}

static void setup(const char* name) {
    caseName = name;
    battlingGameMode = 1;
    sfxCalls = 0;
    sfxId = 0;
}

int main(void) {
    static const struct {
        const char* name;
        s32 amount;
        s32 admitted;
    } admissionCases[] = {
        { "admit +10 at 1 HP", 10, 1 },
        { "reject +11 at 1 HP", 11, 0 },
    };
    static const struct {
        const char* name;
        s32 gameMode;
        s32 actionMode;
        s32 hp;
        s32 pending;
        s32 added;
        s32 gauge;
        s32 damage;
        s32 etherLoss;
        s32 boostLoss;
        int soundCalls;
        s32 soundId;
    } additions[] = {
        { "ether overheat",    1, 1, 2, 0, 1, 4096, 1, 1, 0, 0, 0 },
        { "boost overheat",    1, 2, 2, 0, 1, 4096, 1, 0, 1, 0, 0 },
        { "lethal overheat",   1, 1, 1, 7, 0, 4090, 0, 0, 0, 1, 0x2E },
        { "game mode 4",       4, 1, 1, 7, 1, 4090, 7, 0, 0, 0, 0 },
        { "game mode 6",       6, 1, 1, 7, 1, 4090, 7, 0, 0, 0, 0 },
    };

    for (size_t i = 0; i < sizeof(admissionCases) / sizeof(admissionCases[0]); ++i) {
        BattlingGear gear = { .mB4_hp = 1, .mB6_gauge = 4090 };
        unsigned char before[sizeof(gear)];

        setup(admissionCases[i].name);
        memcpy(before, &gear, sizeof(gear));
        CHECK(canBattlingGearAddGauge(&gear, admissionCases[i].amount) == admissionCases[i].admitted);
        CHECK(memcmp(before, &gear, sizeof(gear)) == 0);
        CHECK(sfxCalls == 0);
    }

    for (size_t i = 0; i < sizeof(additions) / sizeof(additions[0]); ++i) {
        BattlingGear gear = {
            .mB4_hp = additions[i].hp,
            .mB6_gauge = 4090,
            .mBA_damage = additions[i].pending,
        };

        setup(additions[i].name);
        battlingGameMode = additions[i].gameMode;
        CHECK(addBattlingGearGauge(&gear, 26, additions[i].actionMode) == additions[i].added);
        CHECK(gear.mB6_gauge == additions[i].gauge);
        CHECK(gear.mBA_damage == additions[i].damage);
        CHECK(gear.mB4_hp == additions[i].hp);
        CHECK(gear.m1654_etherHpLoss == additions[i].etherLoss);
        CHECK(gear.m1658_boostHpLoss == additions[i].boostLoss);
        CHECK(sfxCalls == additions[i].soundCalls);
        CHECK(sfxId == additions[i].soundId);
    }

    printf("Battling Gear gauge: %d checks passed\n", checks);
    return 0;
}
