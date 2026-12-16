#include "battle/battle.h"

void setBoneVisibility_battle(sLoadedMechas* mecha, sMechaBone* bone, s32 flags);
void detachMechaBoneSubtree_battle(sMechaInitVar2* pool, s32 index,
                                  sMechaBone* bones, sMechaBone* detached);
void reattachMechaBones_battle(sMechaBone* detached, sMechaBone* bones);

static int checks;
#include "test/check.h"

int main(void) {
    sMechaBone bones[4] = {
        {.m7_isEnabled = 1, .mA_numBones = 4},
        {.m0_parentBone = &bones[0], .m7_isEnabled = 1, .mA_numBones = 1},
        {.m0_parentBone = &bones[1], .m7_isEnabled = 1, .mA_numBones = 2},
        {.m0_parentBone = &bones[0], .m7_isEnabled = 1, .mA_numBones = 3},
    };
    sMechaBone detached[4] = {
        {.m7_isEnabled = 1, .mA_numBones = 4},
        {.m0_parentBone = &detached[0], .mA_numBones = 1},
        {.m0_parentBone = &detached[1], .mA_numBones = 2},
        {.m0_parentBone = &detached[0], .mA_numBones = 3},
    };
    sLoadedMechas mecha = {.m4_bones = bones};
    static const struct {
        s32 flags;
        u8 enabled[4];
    } visibility[] = {
        {0,    {1, 0, 1, 1}},
        {0x80, {1, 0, 0, 1}},
        {0x81, {1, 1, 1, 1}},
    };

    for (size_t step = 0; step < sizeof(visibility) / sizeof(visibility[0]); ++step) {
        setBoneVisibility_battle(&mecha, &bones[1], visibility[step].flags);
        for (size_t bone = 0; bone < 4; ++bone) {
            CHECK(bones[bone].m7_isEnabled == visibility[step].enabled[bone]);
        }
    }

    sMechaInitVar2Sub tracks[3] = {
        {.m0_inUse = 1}, {.m0_inUse = 1}, {.m0_inUse = 1},
    };
    sMechaInitVar2 pool = {.m0_tracks = tracks, .m4_firstFree = 3, .m6_count = 3};
    bones[1].m70_animTracks[1] = &tracks[1];
    bones[2].m70_animTracks[2] = &tracks[2];
    bones[3].m70_animTracks[0] = &tracks[0];

    detachMechaBoneSubtree_battle(&pool, 1, bones, detached);
    static const u8 sourceAfterDetach[4] = {1, 0, 0, 1};
    static const u8 detachedAfterDetach[4] = {1, 1, 1, 0};
    for (size_t bone = 0; bone < 4; ++bone) {
        CHECK(bones[bone].m7_isEnabled == sourceAfterDetach[bone]);
        CHECK(detached[bone].m7_isEnabled == detachedAfterDetach[bone]);
    }
    for (size_t slot = 0; slot < 3; ++slot) {
        CHECK(bones[1].m70_animTracks[slot] == NULL);
        CHECK(bones[2].m70_animTracks[slot] == NULL);
    }
    CHECK(tracks[0].m0_inUse == 1);
    CHECK(tracks[1].m0_inUse == 0);
    CHECK(tracks[2].m0_inUse == 0);
    CHECK(pool.m4_firstFree == 1);
    CHECK(bones[3].m70_animTracks[0] == &tracks[0]);

    reattachMechaBones_battle(detached, bones);
    static const u8 detachedAfterReattach[4] = {1, 0, 0, 0};
    for (size_t bone = 0; bone < 4; ++bone) {
        CHECK(detached[bone].m7_isEnabled == detachedAfterReattach[bone]);
        CHECK(bones[bone].m7_isEnabled == 1);
    }
    for (size_t slot = 0; slot < 3; ++slot) {
        CHECK(bones[1].m70_animTracks[slot] == NULL);
        CHECK(bones[2].m70_animTracks[slot] == NULL);
    }

    printf("battle mecha bones: %d checks passed\n", checks);
    return 0;
}
