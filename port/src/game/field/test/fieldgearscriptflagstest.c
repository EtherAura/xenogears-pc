#include "common.h"
#include "field/field.h"
#include "main/game_state.h"
#include "../../../test/check.h"

void restoreOnGearScriptFlags(void);

static GameState fixtureGameState;
static sFieldScriptEntity onFoot = {.m0_fieldScriptFlags = 0xD01};
static sFieldScriptEntity sentinel = {.m0_fieldScriptFlags = 0xD81};
static sFieldScriptEntity mounted = {.m0_fieldScriptFlags = 0xD01};
static sFieldEntity actors[] = {
    {.m4C_scriptEntity = &onFoot},
    {.m4C_scriptEntity = &sentinel},
    {.m4C_scriptEntity = &mounted},
};

sFieldState D_800AFA54 = {.mBC_actorArray = actors};
s32 partyFieldActorIds[3] = {2, 0, 0xFF};
s32 gearSwitchingEnabled;
GameState* pKernelGameState = &fixtureGameState;

static int checks;
static int failures;

int main(void) {
    fixtureGameState.m22B1_isOnGear[0] = 1;
    fixtureGameState.m22B1_isOnGear[1] = 0;
    fixtureGameState.m22B1_isOnGear[2] = 1;

    gearSwitchingEnabled = 0;
    restoreOnGearScriptFlags();
    CHECK(mounted.m0_fieldScriptFlags == 0xD01);
    CHECK(onFoot.m0_fieldScriptFlags == 0xD01);
    CHECK(sentinel.m0_fieldScriptFlags == 0xD81);

    gearSwitchingEnabled = 1;
    restoreOnGearScriptFlags();
    CHECK(mounted.m0_fieldScriptFlags == 0xA01);
    CHECK(onFoot.m0_fieldScriptFlags == 0xD01);
    CHECK(sentinel.m0_fieldScriptFlags == 0xD81);

    if (failures != 0) {
        return 1;
    }

    printf("gameplay_fieldgearscriptflagstest: Gear script flags passed (%d checks)\n", checks);
    return 0;
}
