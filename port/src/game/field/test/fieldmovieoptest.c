#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "../../../test/check.h"

void OPX_67(void);

static sFieldScriptEntity actor;
static FieldScriptData scriptHeader;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
FieldScriptData* rawFieldScriptData = &scriptHeader;
u8* pCurrentFieldScriptFile;
s16 fieldVars[0x400];

MovieParams fieldMovieParams;
s32 fieldMovieFlags;
s32 onlyUpdateDirector;
s32 iRam800adb70;

static int checks;

static int testMovieOpcode(u8 rawMode, s16 expectedLoop, s32 expectedFlags) {
    enum { startPC = 4 };
    /* Each operand is little-endian with bit 15 set for immediate values. */
    u8 script[] = {
        [startPC] = 0x67,
        7, 0x80,
        12, 0x80,
        3, 0x80,
        27, 0x80,
        rawMode, 0x80,
        18, 0x80,
        34, 0x80,
        96, 0x80,
        64, 0x80,
    };

    pCurrentFieldScriptFile = script;
    actor.mCC_scriptPC = startPC;
    fieldMovieParams = (MovieParams){ .m16_is24Bit = 1, .m1A_loop = -1 };
    fieldMovieFlags = -1;
    onlyUpdateDirector = 0;
    iRam800adb70 = 0;

    OPX_67();

    CHECK(fieldMovieParams.m0_movieId == 7);
    CHECK(fieldMovieParams.mA_sectorOffset == 12);
    CHECK(fieldMovieParams.mC_startFrame == 3);
    CHECK(fieldMovieParams.mE_lastFrame == 27);
    CHECK(fieldMovieParams.m10_modeAndSize[0] == 14);
    CHECK(fieldMovieParams.m10_modeAndSize[1] == 96);
    CHECK(fieldMovieParams.m10_modeAndSize[2] == 64);
    CHECK(fieldMovieParams.m2_buffer0X == 18);
    CHECK(fieldMovieParams.m4_buffer0Y == 34);
    CHECK(fieldMovieParams.m6_buffer1X == 18);
    CHECK(fieldMovieParams.m8_buffer1Y == 34);
    CHECK(fieldMovieParams.m1A_loop == expectedLoop);
    CHECK(fieldMovieFlags == expectedFlags);
    CHECK(fieldMovieParams.m16_is24Bit == 0);
    CHECK(fieldMovieParams.m18_soundSequenceId == 0xFF);
    CHECK(onlyUpdateDirector == 2);
    CHECK(iRam800adb70 == 1);
    CHECK(actor.mCC_scriptPC == 23);
    return 0;
}

int main(void) {
    if (testMovieOpcode(0xFE, 1, 0x40)) {
        fprintf(stderr, "OPX_67 raw mode 0xFE failed\n");
        return 1;
    }
    if (testMovieOpcode(0x0E, 0, 0)) {
        fprintf(stderr, "OPX_67 raw mode 0x0E failed\n");
        return 1;
    }
    printf("gameplay_fieldmovieoptest: field movie opcode passed (%d checks)\n", checks);
    return 0;
}
