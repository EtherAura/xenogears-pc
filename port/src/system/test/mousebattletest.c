/* A photo can move an actor or show another without moving the click targets. */
#include "battle/battle.h"
#include "gte_pc.h"
#include "pc_arena.h"
#include "pc_game.h"
#include "pc_host.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "system/mouse.h"
#include "system/photo.h"
#include "system/savestate.h"
#include <string.h>

static int checks, failures;
#include "test/check.h"

static sBattleVar1 var1 = {.mC6_isTargetSelectionCursorVisible = 1};
static sBattleVar2 var2 = {.m2DD_currentActiveBattleMenu = 5, .m2E8_currentTarget = 3};
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
BattleBss_800C3EB0 battleBssBlock;
u8 targetsPerPriority[12], abilitySelectedTarget;
u16 abilityTargetBitmask;

static int active, drawing;
int photoActive(void) { return active; }
int pcPhotoDrawing(void) { return drawing; }
int pcWideGetMode(void) { return PC_WIDE_BATTLE; }
int pcVersusChoosing(void) { return 0; }
int mouseTargetEnabled(void) { return 1; }
void mouseLog(const char* fmt, ...) {}
unsigned int hwVSyncCount(void) { return 1; }
u8 selectNewSlotByDirection(u8 slot, u8 direction) { return direction == 0 ? 4 : slot; }
u16 bitmaskCharacterCheck(u16 mask, u8 id) { return mask & (1u << id); }

static int confirmsTarget(int x) {
    MousePlan plan;
    return mouseBattlePoint(x, 100, &plan) == 1 && plan.count == 0 && plan.confirm &&
           plan.check == MOUSE_CHECK_TARGET && plan.checkArg == 3 && mouseBattleCheck(plan.checkArg);
}

int main(void) {
    /* Identity rotation, projection distance equal to depth. */
    GteState zero = {0};
    gteLoad(&zero);
    gteCtc2(0, 4096); gteCtc2(2, 4096); gteCtc2(4, 4096);
    gteCtc2(26, 256);
    SpriteActorCore first = {.m36_height = 40}, second = {.m36_height = 40};
    SVECTOR here = {64, 120, 256, 0}, moved = {160, 120, 256, 0}, other = {256, 120, 256, 0};
    battleBssBlock.m8C8C_spriteActorCores[3] = &first;
    battleBssBlock.m8C8C_spriteActorCores[4] = &second;
    memset(targetsPerPriority, 0xFF, sizeof(targetsPerPriority));
    targetsPerPriority[0] = 3;
    targetsPerPriority[1] = 4;

    MousePlan plan;
    pcMouseBattleSprite(&first, &here);
    EXPECT(confirmsTarget(here.vx));
    active = drawing = 1;
    pcMouseBattleSprite(&first, &moved);
    pcMouseBattleSprite(&second, &other);
    drawing = 0;
    EXPECT(confirmsTarget(here.vx));
    EXPECT(mouseBattlePoint(moved.vx, 100, &plan) == -1);
    EXPECT(mouseBattlePoint(other.vx, 100, &plan) == -1);
    mouseBattleStateLoaded();
    active = 0;
    EXPECT(confirmsTarget(here.vx));

    mouseBattleStateLoaded();
    EXPECT(mouseBattlePoint(here.vx, 100, &plan) == -1);
    pcMouseBattleSprite(&first, &here);
    pcMouseBattleSprite(&second, &other);
    EXPECT(confirmsTarget(here.vx));
    EXPECT(mouseBattlePoint(other.vx, 100, &plan) == 1 && plan.checkArg == 4);
    printf("Battle mouse: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
