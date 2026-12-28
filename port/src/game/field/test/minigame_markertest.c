/* The local player's mark on a made-up field, through the real field tick
 * and the platform's store. No game, GTE or network is running. */
#include <stdio.h>
#include <string.h>

#include "../minigame_field.c"
#include "system/minigame.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

/* The field, the match and the game's functions. */
FieldBss_800AF880 fieldSceneState;
static sFieldEntity actors[14];
static sFieldScriptEntity entities[14];
s32 g_playerControlledActor = 5, g_totalActors = 14, fieldMapNumber;
s32 partyFieldActorIds[3] = {5, 8, 0xFF};
static int match, matchTerms, view;
static unsigned vblank = 100;

int pcMinigameMatch(int* terms) {
    if (terms != NULL) *terms = matchTerms;
    return match;
}
int netplayActive(void) { return 1; }
int settingsBool(const char* key, int def) { (void)key; return def; }
int pcVersusPerspective(void) { return view; }
unsigned int hwVSyncCount(void) { return vblank; }
int pcArenaMatchOn(void) { return 2; }
int pcArenaMatchSolo(void) { return 0; }
void pcArenaMatchLeave(void) {}
void pcArenaMatchRematch(void) {}
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void softReboot(void) {}

static GameState kernel;
GameState* pKernelGameState = &kernel;
DialogWindow gDialogWindows[4];
FieldScriptData* rawFieldScriptData;
sFieldScriptEntity* pCurrentFieldScriptActor;
s32 g_frameOddOrEven, currentFieldActorId, currentParty[3];
s16 fieldRandomBattleVar, fieldVars[0x400];
u8 g_menuDisabled[2], updateCharacterVar4;
u16 updateCharacterRotationOrder1[16], updateCharacterRotationOrder2[16];
u16 padButtonForScripts, padButtonForScriptsPad1, padButtonForDialogs, padButtonForDialogs2, g_padButtonForField;
void* partyCharacterBuffers[3];
u8* fieldActorSetupParams;

int pcComLevel(void) { return 0; }
int pcGameplayAutoRun(void) { return 0; }
s32 isControllerConnected(s32 port) { (void)port; return 1; }
s32 pcPadHeldRemappedPort(s32 port) { (void)port; return 0; }
s32 getVariable(s32 index) { return fieldVars[index >> 1]; }
void setVar(s32 index, s32 value) { fieldVars[index >> 1] = (s16)value; }
s32 isScriptAlreadyRunning(sFieldScriptEntity* e, s32 routine) { (void)e; (void)routine; return 0; }
u16 getScriptEntryPoint(s32 actor, s32 routine) { (void)actor; (void)routine; return 0; }
void setCurrentActor2DPosition(s32 x, s32 z) { (void)x; (void)z; }
s32 ratan2(s32 y, s32 x) { (void)y; (void)x; return 0; }
s32 length2d(s32 x, s32 y) { (void)x; (void)y; return 0; }
s32 findTriangleInWalkMesh(s32 x, s32 z, s32 mesh, SVECTOR* p, VECTOR* normal) {
    (void)x; (void)z; (void)mesh; (void)p; normal->vy = 0; return -1;
}
void spriteActorSetTimeScale(SpriteActorCore* actor, s32 scale) { (void)actor; (void)scale; }
void updateScriptActor3dRotation(s32 actor) { (void)actor; }
void resetFieldScriptEntityGraphicEntity(s32 actor, s32 slot, void* setup, s32 bank, s32 x, s32 a, s32 b) {
    (void)actor; (void)slot; (void)setup; (void)bank; (void)x; (void)a; (void)b;
}
void setupRGBFaderSlot0_fadeIn(s32 steps) { (void)steps; }
s32 findFreeDialogWindow(void) { return -1; }
s32 allocateDialogWindow(void) { return 0; }
s32 createDialogWindow(s16 x, s16 y, s32 dialog, s32 index, s32 w, s32 h, s32 fieldActor, s32 actor, s32 mode,
                       u32 flags, u32 flags2) {
    (void)x; (void)y; (void)dialog; (void)index; (void)w; (void)h; (void)fieldActor; (void)actor;
    (void)mode; (void)flags; (void)flags2; return 0;
}
void flagWindowOpenBF(s32 index) { (void)index; }
void pcFieldDialogWide(s32 index, s32 x, s32 want, s32 width) { (void)index; (void)x; (void)want; (void)width; }
s32 releaseDialogWindow(s16 index) { (void)index; return 0; }
void resetDialogWindow18(DialogWindow18* w) { (void)w; }
void addDialogWindowsToOTSub1(DialogWindow18* w) { (void)w; }
s32 addDialogWindowsToOTSub2(DialogWindow18* w, u8* line) { (void)w; (void)line; return 0; }
void updateAndRenderTextForDialogWindow(DialogWindow18* w, void* ot, s32 buf) { (void)w; (void)ot; (void)buf; }

static void begin(int game, int field) {
    match = game;
    matchTerms = pcMinigameTerms(game, 0, 2);
    fieldMapNumber = field;
    over = 0;
    view = 1;
    fieldSceneState.m290_actorArray = actors;
    fieldSceneState.m178_sceneSCRZ = 225;
    fieldSceneState.m1E4_projectionMatrix = (MATRIX){{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, {0, 0, 0}};
    for (int i = 0; i < g_totalActors; i++) {
        actors[i].m4C_scriptEntity = &entities[i];
        entities[i].m18_boundingVolume[1] = 24;
        actors[i].mC_matrix.t[0] = 0;
        actors[i].mC_matrix.t[1] = 24;
        actors[i].mC_matrix.t[2] = 100;
    }
}

static int at(float x, float y) {
    float dx, dy;
    return minigameMarkGet(&dx, &dy) && dx == x && dy == y;
}

static int absent(void) {
    float x, y;
    return !minigameMarkGet(&x, &y);
}

/* Even with a good point left from the last frame, this frame has none. */
static void noPoint(void) {
    minigameMarkSet(160, 112, vblank);
    minigameMark();
    CHECK(absent());
}

static void players(void) {
    static const struct { int game, field, second; } games[] = {
        {MINIGAME_POP, 127, 8}, {MINIGAME_BALLOONS, 128, 8}, {MINIGAME_CARDS, 321, 13}, {MINIGAME_RPS, 7, 3},
    };
    for (unsigned i = 0; i < sizeof games / sizeof games[0]; i++) {
        begin(games[i].game, games[i].field);
        CHECK(minigameMarkActor(1) == 5);
        CHECK(minigameMarkActor(2) == games[i].second);
        CHECK(minigameMarkActor(0) == -1 && minigameMarkActor(3) == -1);
        matchTerms = pcMinigameTermsSeats(match, 0, MINIGAME_SEAT_COM, MINIGAME_SEAT_PLAYER);
        CHECK(minigameMarkActor(1) == -1 && minigameMarkActor(2) == games[i].second);
        noPoint();
        view = 2;
        matchTerms = pcMinigameTermsSeats(match, 0, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM);
        CHECK(minigameMarkActor(1) == 5 && minigameMarkActor(2) == -1);
        noPoint();
    }
    begin(MINIGAME_METRONOME, 237);
    CHECK(minigameMarkActor(1) == -1 && minigameMarkActor(2) == -1);
    noPoint();
    begin(MINIGAME_POP, 128); /* the wrong tent */
    CHECK(minigameMarkActor(1) == -1 && minigameMarkActor(2) == -1);
    noPoint();
    begin(MINIGAME_POP, 127);
    view = 0;
    noPoint();
    view = 1;
    actors[5].m58_flags = 0x20;
    CHECK(minigameMarkActor(1) == -1);
    noPoint();
    actors[5].m58_flags = 0;
    actors[5].m4C_scriptEntity = NULL;
    noPoint();
    fieldSceneState.m290_actorArray = NULL;
    noPoint();
    begin(MINIGAME_CARDS, 321);
    g_totalActors = 5;
    CHECK(minigameMarkActor(1) == -1 && minigameMarkActor(2) == -1);
    g_totalActors = 14;
}

static void projection(void) {
    FieldBss_800AF880 scene;
    sFieldEntity before[14];
    sFieldScriptEntity scripts[14];
    unsigned hash;

    begin(MINIGAME_POP, 127);
    minigameMark();
    CHECK(at(160, 112));
    actors[5].mC_matrix.t[2] = 0;
    noPoint();
    actors[5].mC_matrix.t[2] = -100;
    noPoint();

    view = 2;
    actors[8].mC_matrix.t[0] = -80;
    actors[8].mC_matrix.t[1] = 18;
    actors[8].mC_matrix.t[2] = 12;
    fieldSceneState.m1E4_projectionMatrix = (MATRIX){{{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}}, {5, -6, 20}};
    memcpy(&scene, &fieldSceneState, sizeof scene);
    memcpy(before, actors, sizeof actors);
    memcpy(scripts, entities, sizeof entities);
    hash = pcMinigameStateHash();
    minigameMark();
    /* Head (-80,-6,12) becomes (17,-12,100), at 225/100 pixels per unit. */
    CHECK(at(198.25f, 85));
    CHECK(memcmp(&scene, &fieldSceneState, sizeof scene) == 0);
    CHECK(memcmp(before, actors, sizeof actors) == 0);
    CHECK(memcmp(scripts, entities, sizeof entities) == 0);
    CHECK(hash == pcMinigameStateHash());
}

static void ticks(void) {
    begin(MINIGAME_POP, 127);
    minigameMarkClear();
    pcMinigameFieldTick();
    CHECK(over == 0 && at(160, 112));
    vblank += 2;
    actors[5].mC_matrix.t[0] = 20;
    pcMinigameFieldTick();
    CHECK(at(205, 112));
    CHECK(pcMinigameHoldsFieldChange()); /* the script leaves after the tick */
    CHECK(over == 1 && absent());
    pcMinigameFieldTick();
    CHECK(absent());

    begin(MINIGAME_RPS, 7);
    entities[3].m8C_scriptSlots[0].m4_x12_priority = 0xF;
    pcMinigameFieldTick(); /* the husband's talk begins */
    CHECK(over == 0 && at(160, 112));
    pcMinigameFieldTick(); /* the talk ended without a throw */
    CHECK(over == 1 && absent());
}

int main(void) {
    players();
    projection();
    ticks();
    if (failures) return 1;
    printf("minigame_markertest: ok\n");
    return 0;
}
