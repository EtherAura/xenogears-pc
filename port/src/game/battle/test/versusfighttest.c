/* The battle's side of a match with its own formation. The table, party and
 * file system are stand-ins. Only the usual versus start should read a file.
 * At the end, read the result sent to the dialogue window above Rematch / Leave. */
#include <setjmp.h>
#include <string.h>

#include "test/check.h"
#include "../versus.c"
#include "../practice.c"

GameState gameState;
BattleBss_800CCCE8 battleEntities;
u8 battleConfigs[0x220];
u8 requestedBattleConfig;

static int checks, failures;
static const PcArenaFight* supplied;
static int parties, mirrors;

int pcVersusCheckpoint(void) { return 1; }
int pcVersusSession(void) { return PC_VERSUS_IN; }
int pcVersusTable(void) { return 12; }
int pcVersusConfig(void) { return 5; }
void pcVersusMirrorSetup(void) { mirrors++; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
int pcArenaRosterConfig(u8* config) { (void)config; return 0; }
int pcArenaRosterActive(void) { return 0; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterEnemyTeams(void) { return 0; }
int pcArenaRosterStartInGear(void) { return 0; }
int pcArenaRosterCallGear(void) { return 0; }
int pcArenaRosterExitGear(void) { return 0; }

int pcArenaMatchFight(PcArenaFight* out) {
    if (!supplied) return 0;
    *out = *supplied;
    return 1;
}

int pcArenaMatchGear(int actions) {
    return !supplied || ((actions & PC_GEAR_RIDE) && supplied->gears);
}

int pcVersusGears(void) { return pcArenaMatchGear(PC_GEAR_RIDE); }

int pcArenaApplyMatchParty(void) {
    parties++;
    gameState.m1D34_currentParty[0] = 2;
    gameState.m1D34_currentParty[1] = 4;
    gameState.m1D34_currentParty[2] = 0xFF;
    gameState.m26C_party[2].mA0_gearNum = 1;
    gameState.m26C_party[4].mA0_gearNum = 0xFF;
    memset(gameState.m22B1_isOnGear, 0, 3);
    return 1;
}

static u8 table[0x200], buffer[0x200];
static int fileCalls, directory, offset;

s32 getCurrentDirectory(s32* dir, s32* sub) {
    fileCalls++;
    *dir = directory;
    *sub = offset;
    return 0;
}

s32 setCurrentDirectory(s32 dir, s32 sub) {
    fileCalls++;
    directory = dir;
    offset = sub;
    return 0;
}

s32 getFileSizeAligned(s32 file) {
    fileCalls++;
    EXPECT(directory == 0x20 && offset == 3 && file == 19);
    return sizeof table;
}

void* allocateBattleHeap(s32 size, s32 flags) {
    fileCalls++;
    EXPECT(size == sizeof buffer && flags == 1);
    return buffer;
}

s32 readFile(s32 file, void* dest, s32 a2, s32 a3) {
    fileCalls++;
    EXPECT(directory == 0x20 && offset == 3 && file == 19);
    EXPECT(dest == buffer && a2 == 0 && a3 == 0x80);
    memcpy(dest, table, sizeof table);
    return 0;
}

s32 waitReadCompletion(s32 mode) {
    fileCalls++;
    EXPECT(mode == 0);
    return 0;
}

s32 freeHeap(void* ptr) {
    fileCalls++;
    EXPECT(ptr == buffer);
    return 0;
}

static void setup(const PcArenaFight* fight, int rides) {
    u8 expected[sizeof battleConfigs];
    int config = fight ? 0 : pcVersusConfig();
    supplied = fight;
    fileCalls = parties = mirrors = 0;
    directory = 9;
    offset = 2;
    requestedBattleConfig = 11;
    memset(battleConfigs, 0xAB, sizeof battleConfigs);
    memcpy(expected, battleConfigs, sizeof expected);
    if (fight) {
        memset(expected, 0, 0x200);
        memcpy(expected, fight->config, sizeof fight->config);
    } else {
        memcpy(expected, table, sizeof table);
    }
    expected[config * 0x20 + 1] &= ~0x10; /* the checked party replaces any forced one */
    pcVersusBattleSetup();
    EXPECT(requestedBattleConfig == config);
    EXPECT(memcmp(battleConfigs, expected, sizeof expected) == 0);
    EXPECT(fileCalls == (fight ? 0 : 8));
    EXPECT(directory == 9 && offset == 2);
    EXPECT(parties == 1 && mirrors == 1);
    EXPECT(gameState.m22B1_isOnGear[0] == rides);
    EXPECT(!gameState.m22B1_isOnGear[1] && !gameState.m22B1_isOnGear[2]);
    battleEntities.m0_entities[0].m0_base.mA0_gearNum = 1;
    battleEntities.m0_entities[0].mA4_gear.m60_hp = 100;
    EXPECT(partyCanCallGear(0) == (fight == NULL));
    EXPECT(pcVersusPartyExitEnabled() == (fight == NULL));
}

/* The window opens at once. Keep the words readable here (arenaprompttest
 * checks the font codes) and leave on the prompt's first frame. */
BattleBss_800C48E8 performAttackSub3_var0;
BattleBss_800CCB04 D_800CCB04;
sUnkMonsterStatus unknownMonsterStatus0[8];
static sBattleVar1 vars;
sBattleVar1* battleVar1 = &vars;
static jmp_buf left;
static int results, words;
static char displayed[LABEL];
#if VERSION_JP
#define SOLO_WIN "CLEAR"
#else
#define SOLO_WIN "You win"
#endif

int pcArenaMatchOn(void) { return 1; }
int pcArenaPractice(void) { return 0; }
int pcComSide(int side) { return supplied != NULL && side == 1; }
s32 isControllerConnected(s32 port) { (void)port; return 1; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
s32 battleRenderDebugAndMain(void) { return 0; }
void battleSoundEffect2(u8 id) { (void)id; }
void softReboot(void) {}
void pcArenaMatchRematch(void) {}
void pcArenaMatchLeave(void) { longjmp(left, 1); }
void pcArenaPromptBegin(int solo) { EXPECT(solo == (supplied != NULL)); }
int pcArenaPromptChars(void) { return PC_PROMPT_CHARS; }
int pcArenaPromptStep(int* sound) { *sound = PC_PROMPT_SOUND_NONE; return PC_PROMPT_LEAVE; }
int pcArenaPromptState(int* pick, int* ready, int* players) { (void)pick; (void)ready; (void)players; return 0; }
int pcArenaPromptLines(u8* out, int size) { if (size > 0) out[0] = 0; return 0; }

int pcArenaFightEnding(u8* out, int size, int result) {
    results++;
    EXPECT(result == 0x21 && size == LABEL && !words);
    return supplied ? snprintf((char*)out, size, SOLO_WIN) : 0;
}

int pcArenaPromptWord(u8* out, int size, const char* s) {
    words++;
    return snprintf((char*)out, size, "%s", s);
}

void allocateAndSetupBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h, u8 deferred, u8 render) {
    (void)x; (void)y; (void)w; (void)h; (void)deferred; (void)render;
    vars.mBF_isDialogWindowInitialized3[idx] = 1;
}
void setupWindowSize2(DialogWindow18* p, s16 x1, s16 y1, s16 x, s16 y, s16 width, s16 height) {
    (void)p; (void)x1; (void)y1; (void)x; (void)y; (void)width;
    EXPECT(height == (supplied ? 2 : 3));
}
void resetDialogWindow18(DialogWindow18* p) { (void)p; }
void dealocateDialogWindow18Memory(DialogWindow18* p) { (void)p; }
void clearBattleDialogWindow(u8 idx) { (void)idx; }
void setupMultiChoiceColor(DialogWindow18* p, u8 r, u8 g, u8 b) { (void)p; (void)r; (void)g; (void)b; }
void setSelectedLineForMultiChoice(DialogWindow18* p, u8 line) { (void)p; (void)line; }
void updateAndRenderTextForDialogWindow(DialogWindow18* p, void* ot, s32 buf) { (void)p; (void)ot; (void)buf; }
s32 addDialogWindowsToOTSub2(DialogWindow18* p, u8* line) {
    (void)p;
    snprintf(displayed, sizeof displayed, "%s", (const char*)line);
    return 0;
}

static void ending(const PcArenaFight* fight) {
    supplied = fight;
    results = words = 0;
    displayed[0] = 0;
    performAttackSub3_var0.m2_battleRunningVar1 = 0x21;
    if (setjmp(left) == 0) {
        pcVersusBattleOver();
        EXPECT(0); /* a match only leaves through the prompt */
    }
    EXPECT(results == 1 && words == (fight == NULL));
    EXPECT(strcmp(displayed, fight ? SOLO_WIN : pcVersusEnding(0x21).line) == 0);
    EXPECT(pcVersusLastResult() == 0x21);
    closeWindow();
}

int main(void) {
    PcArenaFight fight = {0};
    for (int i = 0; i < 0x200; i++) table[i] = (u8)(i * 7);
    table[5 * 0x20 + 1] = 0x10;
    for (int i = 0; i < 0x20; i++) fight.config[i] = (u8)(i + 1);
    setup(&fight, 0);
    fight.gears = 1;
    setup(&fight, 1);
    fight.config[1] |= 0x10;
    setup(&fight, 1);
    fight.config[1] |= 0x40;
    setup(&fight, 0);
    setup(NULL, 1);
    ending(&fight);
    ending(NULL);
    printf("versusfighttest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
