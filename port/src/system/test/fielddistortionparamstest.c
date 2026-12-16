#ifdef PLATFORM_PC

#include "field/screen_effects.h"
#include "test/check.h"

void setScreenDistortionParams(s32 a, s32 b, s32 c, s32 d, s32 e, s32 f, s32 frames);

FieldScreenEffects fieldScreenEffects;

static int checks;
static int failures;

static void testSteps(s32 frames, s16 expectedDivider, const s32 expectedSteps[6]) {
    static const s32 current[] = { 2 << 16, 9 << 16, 0, 7 << 16, 1 << 16, 4 << 16 };

    fieldScreenEffects.m4_distortionParamDivider = -1;
    for (int i = 0; i < 6; i++) {
        fieldScreenEffects.m8_distortionParamDiff[i] = current[i];
        fieldScreenEffects.m20_distortionParam[i] = -1;
    }

    setScreenDistortionParams(8, 3, 3, 7, 10, 0, frames);

    EXPECTF(fieldScreenEffects.m4_distortionParamDivider == expectedDivider,
            "frames %d: divider %d, expected %d", frames,
            fieldScreenEffects.m4_distortionParamDivider, expectedDivider);
    for (int i = 0; i < 6; i++) {
        EXPECTF(fieldScreenEffects.m20_distortionParam[i] == expectedSteps[i],
                "frames %d param %d: step %d, expected %d", frames, i,
                fieldScreenEffects.m20_distortionParam[i], expectedSteps[i]);
        EXPECTF(fieldScreenEffects.m8_distortionParamDiff[i] == current[i],
                "frames %d param %d: current %d, expected %d", frames, i,
                fieldScreenEffects.m8_distortionParamDiff[i], current[i]);
    }
}

int main(void) {
    /* The last three-frame step truncates -262144 / 3 toward zero. */
    static const s32 threeFrameSteps[] = { 131072, -131072, 65536, 0, 196608, -87381 };
    static const s32 zeroFrameSteps[] = { 393216, -393216, 196608, 0, 589824, -262144 };

    testSteps(3, 3, threeFrameSteps);
    testSteps(0, 1, zeroFrameSteps);
    if (failures) {
        return 1;
    }
    printf("gameplay_fielddistortionparamstest: distortion parameter steps passed (%d checks)\n", checks);
    return 0;
}

#endif
