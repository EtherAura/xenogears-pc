#ifdef PLATFORM_PC

#include <string.h>

#include "field/screen_effects.h"
#include "test/check.h"

void setupRGBFaderSlot0_fadeToWhite(s32 steps);
void setupRGBFaderSlot0_fadeFromWhite(s32 steps);

FieldScreenEffects fieldScreenEffects;

static int checks;
static int failures;

static void checkValue(const char* direction, s32 steps, const char* field,
                       s32 actual, s32 expected) {
    EXPECTF(actual == expected, "%s with %d steps: %s was %d, expected %d",
            direction, steps, field, actual, expected);
}

static void testFade(void (*setup)(s32), const char* direction, s32 steps,
                     s32 current, s32 step, s16 duration) {
    ScreenEffectSlot* slots = fieldScreenEffects.m4C_screenEffects;
    const ScreenEffectSlot* slot = &slots[0];
    unsigned char* bytes = (unsigned char*)&fieldScreenEffects.m4C_screenEffects;
    unsigned char slot1Before[sizeof(slots[1])];

    /* Seed both whole slots, including the draw primitives and spare field. */
    for (size_t i = 0; i < sizeof(fieldScreenEffects.m4C_screenEffects); i++) {
        bytes[i] = (unsigned char)(i + 2);
    }
    memcpy(slot1Before, &slots[1], sizeof(slot1Before));

    setup(steps);

    checkValue(direction, steps, "current R", slot->m38_current.m0_R, current);
    checkValue(direction, steps, "current G", slot->m38_current.m4_G, current);
    checkValue(direction, steps, "current B", slot->m38_current.m8_B, current);
    checkValue(direction, steps, "step R", slot->m44_step.m0_R, step);
    checkValue(direction, steps, "step G", slot->m44_step.m4_G, step);
    checkValue(direction, steps, "step B", slot->m44_step.m8_B, step);
    checkValue(direction, steps, "duration", slot->m54_duration, duration);
    checkValue(direction, steps, "mode", slot->m50_mode, 1);
    checkValue(direction, steps, "active", slot->m52_isActive, 1);
    EXPECTF(memcmp(&slots[1], slot1Before, sizeof(slot1Before)) == 0,
            "%s with %d steps changed slot 1", direction, steps);
}

int main(void) {
    testFade(setupRGBFaderSlot0_fadeToWhite, "fade to white", 3, 0, 21845, 4);
    testFade(setupRGBFaderSlot0_fadeFromWhite, "fade from white", 3, 0xFF00, -21845, 4);
    /* Signed R3000 division by zero returns -1 or +1 based on the dividend. */
    testFade(setupRGBFaderSlot0_fadeToWhite, "fade to white", 0, 0, -1, 1);
    testFade(setupRGBFaderSlot0_fadeFromWhite, "fade from white", 0, 0xFF00, 1, 1);
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldwhitefadetest: white fader slot initialization passed (%d checks)\n", checks);
    return 0;
}

#endif
