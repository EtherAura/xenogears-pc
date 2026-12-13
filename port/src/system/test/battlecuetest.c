#include "battle/battle.h"
#include "main/sound.h"
#include "pc_arena.h"

void battleSoundEffect(u8 id);

static SeqFile soundEffectSeq = { .u14.m14_id = 0x1234 };
SeqFile* gBattleCurrentSoundEffectSeq = &soundEffectSeq;
u8 startCharacterJumpToEnemyVar0;

static int privateSelection;
static struct {
    int ordinaryCalls;
    int volumeCalls;
    s32 ordinaryId;
    s32 volumeId;
    u32 volume;
} dispatch;

int pcVersusPrivateSelection(void) {
    return privateSelection;
}

void pcPlaySoundEffectAtVolume(s32 id, u32 volume) {
    dispatch.volumeCalls++;
    dispatch.volumeId = id;
    dispatch.volume = volume;
}

void playSoundEffect(s32 id) {
    dispatch.ordinaryCalls++;
    dispatch.ordinaryId = id;
}

static int checks;
static unsigned int cue;
#define CHECK_CONTEXT fprintf(stderr, "cue 0x%02X, privacy %d, jump %d: ", \
                              cue, privateSelection, startCharacterJumpToEnemyVar0)
#include "test/check.h"

int main(void) {
    static const struct {
        u8 id;
        int privacy;
        int muted;
    } cases[] = {
        { 0x4C, 1, 1 },
        { 0x4D, 1, 1 },
        { 0x4E, 1, 1 },
        { 0x4F, 1, 1 },
        { 0x5A, 1, 1 },
        { 0x4B, 1, 0 },
        { 0x50, 1, 0 },
        { 0x59, 1, 0 },
        { 0x5B, 1, 0 },
        { 0x4C, 0, 0 },
        { 0x5A, 0, 0 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        cue = cases[i].id;
        privateSelection = cases[i].privacy;
        dispatch.ordinaryCalls = 0;
        dispatch.volumeCalls = 0;
        battleSoundEffect(cases[i].id);

        const s32 expectedId = 0x12340000 | cases[i].id;
        CHECK(dispatch.ordinaryCalls == 1 - cases[i].muted);
        CHECK(dispatch.volumeCalls == cases[i].muted);
        if (cases[i].muted) {
            CHECK(dispatch.volumeId == expectedId);
            CHECK(dispatch.volume == 0);
        } else {
            CHECK(dispatch.ordinaryId == expectedId);
        }
    }

    cue = 0x4F;
    privateSelection = 1;
    dispatch.ordinaryCalls = 0;
    dispatch.volumeCalls = 0;
    startCharacterJumpToEnemyVar0 = 0;
    battleSoundEffect2(0x4F);
    CHECK(dispatch.ordinaryCalls == 0);
    CHECK(dispatch.volumeCalls == 0);

    startCharacterJumpToEnemyVar0 = 1;
    battleSoundEffect2(0x4F);
    CHECK(dispatch.ordinaryCalls == 0);
    CHECK(dispatch.volumeCalls == 1);
    CHECK(dispatch.volumeId == 0x1234004F);
    CHECK(dispatch.volume == 0);

    printf("battle cue routing: %d checks passed\n", checks);
    return 0;
}
