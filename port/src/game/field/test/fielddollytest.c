/* xg-7zuu6: an instant change of heading can leave the previous angle in
 * the dolly accumulator. Check all eight native steps of the next turn. */
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "test/check.h"

void OPX_6E(void);
void updateCameraDolly(void);

FieldBss_800AF880 fieldSceneState;
s32 fieldDebugDisable = 1;
u16 padButtonForScripts;
u8 cameraDirectionToDollyBitmask[8] = { 8, 4, 2, 1, 128, 64, 32, 16 };
static sFieldScriptEntity actor;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
static u8 script[4];
u8* pCurrentFieldScriptFile = script;
static int heading, checks;

void updateFieldDebugMouseCamera(void) {}

s32 getVar80(s32 offset, s32 flags) {
    (void)offset;
    (void)flags;
    return heading;
}

int main(void) {
    for (int direction = -1; direction <= 1; direction += 2) {
        padButtonForScripts = direction < 0 ? 4 : 8;
        for (int stale = -1; stale <= 1; stale++) {
            heading = direction < 0 ? 0 : 0xe00;
            fieldSceneState.m170_opA0_var1 = ((heading + stale * 0x200) & 0xfff) << 16;
            actor.mCC_scriptPC = 0;
            OPX_6E();
            /* Cross zero, then keep holding through another turn. */
            for (int step = 1; step <= 16; step++) {
                updateCameraDolly();
                CHECK((fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xfff) ==
                      ((heading + step * direction * 0x40) & 0xfff));
                CHECK(fieldSceneState.m176_cameraDollyVar0 == (16 - step) % 8);
            }
        }
    }

    /* An equivalent angle one revolution ahead is already in sync. */
    fieldSceneState.m170_opA0_var1 = 0x22000000;
    updateCameraDolly();
    CHECK(fieldSceneState.m170_opA0_var1 == 0x22400000);
    for (int step = 1; step < 8; step++) updateCameraDolly();

    /* A blocked press cannot disturb the angle or an ongoing script. */
    fieldSceneState.m158_op99Var7 = 0x8000;
    fieldSceneState.m170_opA0_var1 = 0x1230000;
    updateCameraDolly();
    CHECK(fieldSceneState.m170_opA0_var1 == 0x1230000);
    fieldSceneState.m158_op99Var7 = 0;
    fieldSceneState.m175_dollyStop = cameraDirectionToDollyBitmask[3];
    updateCameraDolly();
    CHECK(fieldSceneState.m170_opA0_var1 == 0x1230000);
    CHECK(fieldSceneState.m176_cameraDollyVar0 == 0);
    fieldSceneState.m175_dollyStop = 0;
    fieldSceneState.m176_cameraDollyVar0 = 3;
    fieldSceneState.m16C_cameraDollyVar1 = 0x100000;
    updateCameraDolly();
    CHECK(fieldSceneState.m170_opA0_var1 == 0x1330000);
    CHECK(fieldSceneState.m176_cameraDollyVar0 == 2);
    printf("Field camera turns: %d checks\n", checks);
    return 0;
}
