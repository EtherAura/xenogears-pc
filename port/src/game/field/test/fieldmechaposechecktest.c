#include "common.h"
#include "field_mecha/mecha.h"
#include "../../../test/check.h"
#include <stddef.h>
#include <string.h>

static int checks;

enum {
    POSE_START = offsetof(sMechaDataTable2_4_4, m18_data) / sizeof(s16),
    PREFIX_WORDS = 6,
    POSE_WORDS = 6,
};

int main(void) {
    union {
        sMechaDataTable2_4_4 header;
        s16 words[POSE_START + PREFIX_WORDS + POSE_WORDS];
    } keyframe = {0};
    const s16 pose[POSE_WORDS] = {10, -20, 30, 100, -200, 300};
    const s16 prefix[PREFIX_WORDS] = {901, 902, 903, 904, 905, 906};
    sMechaBone bones[2] = {
        { .mA_numBones = 2, .m54_rotationAngles = { .vx = 77 } },
        {0},
    };
    sMechaBone* child = &bones[1];
    sMechaInitVar2Sub lockedRotation = { .m3_tag = 0xFF };

    keyframe.header.m4_flags = 0;
    keyframe.header.m6_isStaticPose = 1;
    keyframe.header.mC_numRotations = 1;
    keyframe.header.mE_numTranslations = 1;
    memcpy(&keyframe.words[POSE_START], pose, sizeof(pose));

    CHECK(mechaSetPoseFromKeyframe(bones, keyframe.words) == 1);
    CHECK(bones[0].m54_rotationAngles.vx == 77);
    CHECK(child->m54_rotationAngles.vx == 10);
    CHECK(child->m54_rotationAngles.vy == -20);
    CHECK(child->m54_rotationAngles.vz == 30);
    CHECK(child->m5C_translation[0] == 100);
    CHECK(child->m5C_translation[1] == -200);
    CHECK(child->m5C_translation[2] == 300);
    CHECK(child->m4_needTranslationUpdate == 1);
    CHECK(child->m5_needRotationUpdate == 1);

    child->m4_needTranslationUpdate = 0;
    child->m5_needRotationUpdate = 0;
    CHECK(mechaSetPoseFromKeyframe(bones, keyframe.words) == 1);
    CHECK(child->m4_needTranslationUpdate == 0);
    CHECK(child->m5_needRotationUpdate == 0);

    *child = (sMechaBone){0};
    child->m70_animTracks[0] = &lockedRotation;
    CHECK(mechaSetPoseFromKeyframe(bones, keyframe.words) == 1);
    CHECK(bones[0].m54_rotationAngles.vx == 77);
    CHECK(child->m54_rotationAngles.vx == 0);
    CHECK(child->m54_rotationAngles.vy == 0);
    CHECK(child->m54_rotationAngles.vz == 0);
    CHECK(child->m5C_translation[0] == 100);
    CHECK(child->m5C_translation[1] == -200);
    CHECK(child->m5C_translation[2] == 300);
    CHECK(child->m4_needTranslationUpdate == 1);
    CHECK(child->m5_needRotationUpdate == 0);

    *child = (sMechaBone){0};
    keyframe.header.m6_isStaticPose = 0;
    memcpy(&keyframe.words[POSE_START], prefix, sizeof(prefix));
    memcpy(&keyframe.words[POSE_START + PREFIX_WORDS], pose, sizeof(pose));
    CHECK(mechaSetPoseFromKeyframe(bones, keyframe.words) == 1);
    CHECK(bones[0].m54_rotationAngles.vx == 77);
    CHECK(child->m54_rotationAngles.vx == 10);
    CHECK(child->m54_rotationAngles.vy == -20);
    CHECK(child->m54_rotationAngles.vz == 30);
    CHECK(child->m5C_translation[0] == 100);
    CHECK(child->m5C_translation[1] == -200);
    CHECK(child->m5C_translation[2] == 300);
    CHECK(child->m4_needTranslationUpdate == 1);
    CHECK(child->m5_needRotationUpdate == 1);

    printf("gameplay_fieldmechaposechecktest: static, repeated, locked and prefixed poses passed (%d checks)\n", checks);
    return 0;
}
