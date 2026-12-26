/* Field minigame statics (game/field/minigame_field.c): hostile saved window, metronome turn/next, card COM place,
 * fairSwapped, fairCom*, and cardsNear indices must stay within bounds. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../minigame_field.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

DialogWindow gDialogWindows[4];
s32 g_frameOddOrEven;
u16 padButtonForScriptsPad1, padButtonForScripts, padButtonForDialogs, padButtonForDialogs2, g_padButtonForField;
s32 g_playerControlledActor, g_totalActors, fieldMapNumber, currentFieldActorId;
u8 updateCharacterVar4;
u16 updateCharacterRotationOrder1[16], updateCharacterRotationOrder2[16];
s32 playerCanRun;
FieldBss_800AF880 fieldSceneState;
GameState* pKernelGameState;
u8 g_menuDisabled[2];
s16 fieldRandomBattleVar;
s16 fieldVars[0x400];
void* partyCharacterBuffers[3];
u8* fieldActorSetupParams;
s32 currentParty[3];
s32 partyFieldActorIds[3];
s32 startScriptsForCollisionsVar0;
sFieldScriptEntity* pCurrentFieldScriptActor;

static int fakeGame = MINIGAME_METRONOME;
static int fakeTerms = 0x10; /* two players */
static sFieldEntity actors[40];
static sFieldScriptEntity entities[40];

int pcMinigameMatch(int* terms) { if (terms) *terms = fakeTerms; return fakeGame; }
int pcMinigameEndAsked(void) { return 0; }
int pcVersusPerspective(void) { return 0; }
void minigameMarkSet(float x, float y, unsigned int vblank) { (void)x, (void)y, (void)vblank; }
void minigameMarkClear(void) {}
int pcArenaMatchOn(void) { return 1; }
int pcArenaPromptState(int* pick, int* ready, int* players) { pick[0] = pick[1] = 0; ready[0] = ready[1] = 0; *players = 1; return 0; }
int pcArenaPromptStep(int* sound) { *sound = 0; return PC_PROMPT_WAIT; }
int pcArenaPromptWord(unsigned char* out, int size, const char* s) { (void)s; if (size > 0) out[0] = 0; return 0; }
int pcArenaPromptLines(unsigned char* out, int size) { if (size > 0) out[0] = 0; return 0; }
int pcArenaPromptChars(void) { return 20; }
void pcArenaPromptBegin(int solo) { (void)solo; }
void pcArenaMatchRematch(void) {}
void pcArenaMatchLeave(void) {}
s32 isControllerConnected(s32 port) { (void)port; return 1; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
unsigned int hwVSyncCount(void) { return 0; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void pcBacklogIgnore(const void* w) { (void)w; }
int pcComLevel(void) { return 1; }
int pcGameplayAutoRun(void) { return 0; }
s32 getVariable(s32 index) { return (index >= 0 && (index >> 1) < 0x400) ? fieldVars[index >> 1] : 0; }
void setVar(s32 index, s32 value) { if (index >= 0 && (index >> 1) < 0x400) fieldVars[index >> 1] = (s16)value; }
s32 isScriptAlreadyRunning(sFieldScriptEntity* e, s32 r) { (void)e, (void)r; return -1; }
void setCurrentActor2DPosition(s32 x, s32 z) { (void)x, (void)z; }
void spriteActorSetTimeScale(SpriteActorCore* a, s32 t) { (void)a, (void)t; }
s32 findFreeDialogWindow(void) { return 0; }
s32 allocateDialogWindow(void) { return 0; }
s32 createDialogWindow(s16 x, s16 y, s32 d, s32 idx, s32 w, s32 h, s32 fa, s32 a, s32 m, u32 f1, u32 f2) {
    (void)x, (void)y, (void)d, (void)idx, (void)w, (void)h, (void)fa, (void)a, (void)m, (void)f1, (void)f2;
    return 0;
}
void flagWindowOpenBF(s32 b) { (void)b; }
void pcFieldDialogWide(s32 idx, s32 px, s32 wx, s32 w) { (void)idx, (void)px, (void)wx, (void)w; }
s32 releaseDialogWindow(s16 idx) { CHECK(idx >= 0 && idx < 4); return 0; }
void setupRGBFaderSlot0_fadeIn(s32 s) { (void)s; }
void softReboot(void) {}
void startScriptsForCollisions(s32 i, sFieldEntity* e, sFieldScriptEntity* s) { (void)i, (void)e, (void)s; }
s32 CheckCollisionWithMesh(s32 a, ModelBlock* m, s32 sx, s32 sz, s32* oy, VECTOR* on) { (void)a, (void)m, (void)sx, (void)sz, (void)oy, (void)on; return 0; }
void resetFieldScriptEntityGraphicEntity(s32 a, s32 v, void* s, s32 cb, s32 cx, s32 m1, s32 m2) { (void)a, (void)v, (void)s, (void)cb, (void)cx, (void)m1, (void)m2; }
void updateScriptActor3dRotation(s32 a) { (void)a; }
u16 getScriptEntryPoint(s32 e, s32 s) { (void)e, (void)s; return 0; }
void resetDialogWindow18(DialogWindow18* p) { (void)p; }
void addDialogWindowsToOTSub1(DialogWindow18* p) { (void)p; }
s32 addDialogWindowsToOTSub2(DialogWindow18* p, u8* t) { (void)p, (void)t; return 0; }
void updateAndRenderTextForDialogWindow(DialogWindow18* p, void* o, s32 f) { (void)p, (void)o, (void)f; p->m10_flags |= 8; }
s32 length2d(s32 x, s32 y) { (void)x, (void)y; return 0; }
s32 ratan2(s32 y, s32 x) { (void)y, (void)x; return 0; }
FieldScriptData* rawFieldScriptData;
s32 findTriangleInWalkMesh(s32 x, s32 z, s32 layer, SVECTOR* pos, VECTOR* norm) { (void)x, (void)z, (void)layer, (void)pos, (void)norm; return -1; }

int main(void) {
    static const s32 bad[] = {INT_MIN, -100, -1, 4, 40, 10000, INT_MAX};
    u32 i;
    s32 confirm[2] = {PAD_CONFIRM, PAD_CONFIRM};

    memset(actors, 0, sizeof actors);
    memset(entities, 0, sizeof entities);
    for (i = 0; i < 40; i++) {
        actors[i].m4C_scriptEntity = &entities[i];
    }
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = 40;
    partyFieldActorIds[0] = 1;
    partyFieldActorIds[1] = 2;

    /* Out-of-range window indices must not read/write outside gDialogWindows[4]. */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        window = bad[i];
        notice = 1;
        CHECK(printed() == 0);
        printAgain();
        closeNotice();
        CHECK(notice == 0);

        over = 2;
        window = bad[i];
        pcMinigameFieldTick();
        over = 0;
    }

    /* Out-of-range metroTurn and metroNext in metroTurns and metronomeTick. */
    fakeGame = MINIGAME_METRONOME;
    fakeTerms = 0x10;
    fieldMapNumber = METRO_FIELD;
    gDialogWindows[0].m410_priority = 0;
    gDialogWindows[0].m40E_state = 0;
    gDialogWindows[0].m416_fieldActorId = METRO_BANK;
    gDialogWindows[0].m37C_cursor.m0_state = 0;
    gDialogWindows[0].m37C_cursor.m2_startOfMultiChoice = METRO_ASKS;
    gDialogWindows[0].m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    metro = 1;
    metroStops = 1;
    metroCounted = 1;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        metroTurn = bad[i];
        metroNext = bad[i];
        metroAsks = METRO_ASK_FRAMES + 1;
        gDialogWindows[0].m37C_cursor.m0_state = 0;
        metroTurns(&entities[METRO_BANK], confirm);
        CHECK(metroTurn == 0 || metroTurn == 1);
    }

    /* Out-of-range cardsComPlace in cardsCom. */
    fakeGame = MINIGAME_CARDS;
    fieldMapNumber = CARDS_FIELD;
    setVar(CARDS_PHASE, 3);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cardsComDoes = 1;
        cardsComPlace = bad[i];
        (void)cardsCom();
        CHECK(cardsComDoes == 0);
    }

    /* Out-of-range fairSwapped in pcMinigameScriptRun. */
    fakeGame = MINIGAME_BALLOONS;
    fakeTerms = 0x10;
    fieldMapNumber = BALLOONS_FIELD;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        fairSwapped = bad[i];
        pcMinigameScriptRun(BALLOONS_CHILDREN, 0);
        CHECK(fairSwapped == 0);
    }

    /* Out-of-range fairComLeft, fairComFor, fairComChild, and cardsNear actor indices. */
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        fairComLeft[0] = bad[i];
        fairComFor[0] = bad[i];
        (void)fairComChooses(0, 0, 1);
        CHECK(fairComLeft[0] >= 0 && fairComLeft[0] < g_totalActors);

        cardsNear = bad[i];
        cardsNearLogged = 0;
        cardsNearStep();
        pcMinigameScriptRun(1, 1);
    }

    printf("minigamestatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
