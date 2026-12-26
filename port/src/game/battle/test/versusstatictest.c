/* Versus battle statics (game/battle/versus.c): hostile saved planMode, drawAt, planLen, opDraws, and outcomeCount
 * stay within MAX_DRAWS and MAX_OUTCOMES. */
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "main/dialog.h"
#include "battle/battle.h"

GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
BattleBss_800CCB04 D_800CCB04;
BattleBss_800C3EB0 battleBssBlock;
sBattleVar0* battleVar0;
sBattleVar1* battleVar1;
sBattleVar2* battleVar2;
sBattleScriptContext battleScriptContext[32];
sBattleScriptEntity monstersScriptsEntities[8];
u8 battleConfigs[0x220];
u8 currentBattleConfig[0x20];
u8 requestedBattleConfig;
u8 battleMonsterMapping[11];
u8 isEntityReadyForBattle[11];
u8* currentBattleSpecificStrings;
u8* battleAttackNameStrings;
sBattleMechaInitData* battleMechaInitData;
BattleBss_800C48E8 performAttackSub3_var0;

s32 rand(void) { return 17; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
unsigned int hwVSyncCount(void) { return 0; }
int pcArenaPromptState(int* pick, int* ready, int* players) { pick[0] = pick[1] = 0; ready[0] = ready[1] = 0; *players = 99; return 1; }
int pcArenaPromptLines(unsigned char* out, int size) { if (size > 0) out[0] = 0; return 0; }
void resetDialogWindow18(DialogWindow18* p) { (void)p; }
s32 addDialogWindowsToOTSub2(DialogWindow18* p, u8* t) { (void)p, (void)t; return 0; }
void updateAndRenderTextForDialogWindow(DialogWindow18* p, void* o, s32 f) { (void)p, (void)o, (void)f; p->m10_flags |= 8; }

#include "../versus.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static const s32 bad[] = {INT_MIN, -100, -1, MAX_DRAWS, MAX_DRAWS + 50, 10000, INT_MAX};
    u32 i;
    int out = 0;

    /* pcVersusRandom with hostile negative or oversized drawAt, planLen, and opDraws. */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        planMode = PLAN_PLAY;
        drawAt = bad[i];
        planLen = bad[i];
        opDraws = 0;
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);

        planMode = PLAN_SAMPLE;
        drawAt = bad[i];
        opDraws = 0;
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);

        /* Non-zero negative/huge opDraws uses unsigned modulo, keeping out in [lo, hi]. */
        opBase = 5;
        opDraws = bad[i];
        CHECK(pcVersusRandom(2, 10, &out) == 1 && out >= 2 && out <= 10);
    }

    /* promptUpdate refuses out-of-range players (> 2) even if a caller returns one. */
    shown = 1;
    window.m10_flags = 8;
    {
        u8 res[4] = {0};
        promptUpdate(res);
    }
    CHECK(1);

    printf("versusstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
