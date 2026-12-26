/* Record battle effects at the mixer, without a controller. */
#include "battle/battle.h"
#include "field/field.h"
#include "pc_pad.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "system/photo.h"
#include "system/rumble.h"
#include "system/savestate.h"
#include <string.h>

static int checks, failures;
#include "test/check.h"

static sBattleVar2 var2;
sBattleVar2* battleVar2 = &var2;
BattleBss_800C3EB0 battleBssBlock;
BattleBss_800CCCE8 battleEntities;
BattleShake* battleCameraShakeTask;
FieldBss_800AF880 fieldSceneState;

static int active, drawing;
static int hits, knockouts, deathblows, stops;
int photoActive(void) { return active; }
int pcPhotoDrawing(void) { return drawing; }
int pcWideGetMode(void) { return PC_WIDE_BATTLE; }
int rumbleMode(void) { return RUMBLE_ENHANCED; }
int rumbleOffered(int port) { return 0; }
void rumbleLog(const char* fmt, ...) {}
void rumbleStopAll(void) { stops++; }

void rumbleAdd(float large, float small, int attack, int hold, int decay, const char* what) {
    if (!strcmp(what, "hit taken")) hits++;
    else if (!strcmp(what, "knocked out")) knockouts++;
    else if (!strcmp(what, "deathblow")) deathblows++;
    else EXPECTF(0, "unexpected effect %s", what);
}

int main(void) {
    float large, small;
    sBattleEntity* member = &battleEntities.m0_entities[0];
    member->m0_base.m4E_MaxHP = 100;
    member->m0_base.m4C_HP = 20;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 1 && knockouts == 0);

    /* Only the game's own hit at zero HP may claim the knockout. */
    member->m0_base.m4C_HP = 0;
    active = drawing = 1;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 1 && knockouts == 0 && deathblows == 0);
    drawing = active = 0;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 2 && knockouts == 1);
    var2.m2E4_deathblowCompleted = 1;
    rumbleGamePoll(&large, &small);
    EXPECT(deathblows == 1);

    active = 1;
    for (int i = 0; i < 10; i++) rumbleGameStateLoaded();
    active = 0;
    EXPECT(stops == 0);
    pcRumbleBattleDamage(0, 0, 20);
    rumbleGamePoll(&large, &small);
    EXPECT(hits == 3 && knockouts == 1);
    EXPECT(deathblows == 1);

    rumbleGameStateLoaded(); /* a player's load */
    EXPECT(stops == 1);
    pcRumbleBattleDamage(0, 0, 20);
    rumbleGamePoll(&large, &small);
    EXPECT(hits == 4 && knockouts == 2);
    EXPECT(deathblows == 2);
    printf("Battle rumble: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
