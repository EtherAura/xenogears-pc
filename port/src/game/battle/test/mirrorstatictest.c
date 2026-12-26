/* Mirror match and party-vs-party statics (game/battle/mirror.c): hostile saved mirrorChar, p2Count, p2Layout,
 * p2Hud1.m97_apMarkCount, Billy equipment indices, and viewSwapped/hudSaved0 stay within bounds. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"

GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
sBattleItemList battleEffectBF;
BattleBss_800CCB04 D_800CCB04;
BattleBss_800C3EB0 battleBssBlock;
static sBattleVar0 var0;
static sBattleVar1 var1;
static sBattleVar2 var2;
sBattleVar0* battleVar0 = &var0;
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
u8 battleCharacters[4];
u8 battlePartyMemberCount;
u8 battlePartyLayoutType;
u8 battleMonsterMapping[11];
u8* currentBattleSpecificStrings;
u8 battleConfigs[0x220];
u8 requestedBattleConfig;
u8 battleAmmoItemIds[0x30];
u8 battleAmmoItemCounts[0x30];
u16 partyMemberSpritesOffset[9];
sBattleConfig currentBattleConfig;
u8* battleCommandsSetups[19];
u16 party1C_InitialValues[16];
u16 partySavedCommandEnabledBF[16];
sBattleScriptEntity monstersScriptsEntities[8];
sUnkMonsterStatus unknownMonsterStatus0[8];
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
s32 battlePartyFileMapping[14][2];
u8 battleSpriteWidthPerCharacter[12];
u8 currentBattleLoaderTransitionEffect;
s16 currentEntityMaxHpCopy, currentEntityMaxHpForDisplay, currentEntityHpCopy, currentEntityHpForDisplay;
s32 currentEntityGearHpCopy, currentEntityGearMaxHpForDisplay, currentEntityGearHpForDisplay;
u8 currentEntityHpForDisplayBuffer[3], currentEntityMaxHpForDisplayBuffer[3];
u8 currentEntityGearMaxHpForDisplayBuffer[5], printIntegerToStringBattleBuffer[9];
u8 battleInputButton;
u8 previousNewBattleInputButton[2];
u8 startCharacterJumpToEnemyVar0;
sMonsterTurnDisplay previousEntityTurn;

static int primAdds;
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
unsigned int hwVSyncCount(void) { return 0; }
int pcVersusMirror(void) { return 1; }
int pcVersusPartyMatch(void) { return 0; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterCallGear(void) { return 0; }
int pcArenaRosterStartInGear(void) { return 0; }
int pcVersusCallGearSetting(void) { return 0; }
int pcVersusGears(void) { return 0; }
const u8* pcVersusPartyRecord(int side) { (void)side; return NULL; }
int pcVersusStage(u8 party[3], u8 places[3]) { (void)party, (void)places; return -1; }
int pcVersusPrivateSelection(void) { return 0; }
int pcVersusPerspective(void) { return 0; }
void pcVersusWord(u8* out, const char* s) { (void)s; out[0] = 0; }
void pcVersusGameText(u8* out, const u8* s, s32 max) { (void)s, (void)max; out[0] = 0; }
void battleRenderPolyArray(POLY_FT4* p, s32 n, s32 odd) { (void)p, (void)n, (void)odd; }
void AddPrim(void* ot, void* p) { (void)ot, (void)p; primAdds++; }
u16 bitmaskCharacterCheck(u16 m, u8 i) { return (u16)(m & (1u << (i & 15))); }
void initPartyBattleStats(void) {}

#include "../mirror.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static OTag ot[8];

    D_800CCB04.m0_pCurrentBattleOT = ot;
    D_800CCB04.m30_battleOddOrEven = 0;

    /* Out-of-range mirrorChar (>= 11) must be skipped by slot check, swapRows, buildNames, and saved portrait. */
    mirrorOn = 1;
    partyOn = 1;
    mirrorChar[0] = 200;
    mirrorChar[1] = 11;
    mirrorChar[2] = 0xFF;
    CHECK(pcVersusMirrorSlot(3) == 0 && pcVersusMirrorSlot(4) == 0 && pcVersusMirrorSlot(5) == 0);
    {
        const u16* pal = NULL;
        CHECK(pcVersusSavedPortrait(-1, &pal) == NULL);
        CHECK(pcVersusSavedPortrait(6, &pal) == NULL);
        CHECK(pcVersusSavedPortrait(3, &pal) == NULL);
    }
    swapRows();
    buildNames();

    /* Out-of-range p2Count (> 3) must not write past p2Party[3] in partyRecordRows. */
    p2Count = 200;
    partyRecordRows();
    CHECK(1);

    /* Out-of-range Billy weapon equipment indices must not read outside p2Ammo[]. */
    mirrorChar[0] = 4;
    p2Party[0].m6F_equipment[0] = 0x00; /* < 0x32 */
    p2Party[0].m6F_equipment[3] = 0xFF; /* past sizeof(p2Ammo) */
    partyLogBilly();
    CHECK(1);

    /* Out-of-range p2Layout (> 2) must clamp to 0 in hudIn, and NULL hudSaved0 must not clobber battleVar0 in hudOut. */
    p2Layout = 200;
    battleVar0 = &var0;
    battleVar1 = &var1;
    hudIn();
    CHECK(battlePartyLayoutType == 0);
    hudSaved0 = NULL;
    hudSaved1 = NULL;
    viewSwapped = 1;
    pcVersusViewSwap(0);
    CHECK(battleVar0 != NULL && battleVar1 != NULL);

    /* Out-of-range m97_apMarkCount (> 6) and m98_apMarksOddOrEven (> 1) must not read past m908_apMarks[12]. */
    battleVar0 = &p2Hud0;
    battleVar1 = &p2Hud1;
    p2Hud1.m97_apMarkCount = 250;
    p2Hud1.m98_apMarksOddOrEven = 250;
    primAdds = 0;
    drawRosterTurnGauge();
    CHECK(primAdds == 6);

    /* Out-of-range slot in pcVersusMirrorGearHud must not write outside m835C_apFuelLabels[3]. */
    p2HudReady = 1;
    pcVersusMirrorGearHud(-1, 1);
    pcVersusMirrorGearHud(2, 1);
    pcVersusMirrorGearHud(6, 1);
    pcVersusMirrorGearHud(100, 1);
    CHECK(1);

    printf("mirrorstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
