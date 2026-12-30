/* A field's return from a battle (field/f_800A19B0.c saveFieldStateToSaveBlock, restoreFieldStateFromSaveBlock): who
 * gets back the sprite state from before it. Where somebody of the party has got into a Gear or out of one meanwhile,
 * on a field where that swaps their sprites, the party's stay as the field has set them up: the state before the
 * battle is another sprite's, and spriteActorRestoreState would wait for a step its animation may not have. The
 * original Japanese release lacks the rule; the PC's has it with the original-game bug fixes on, and gives the room's
 * size and pace back all the same. The switch counts as it is at the return: a battle may begin with the other. */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "field/field.h"
#include "main/debug_font.h"
#include "main/game_state.h"
#include "main/sprite.h"
#include "pc_gameplay.h"

static int checks, failures;
#include "test/check.h"

void saveFieldStateToSaveBlock(void);
void restoreFieldStateFromSaveBlock(void);

enum { ACTORS = 6, PARTY = 3, SAVED_BACKGROUND = 0x40, SAVED_EFFECTS = 0x300 };
enum { WALKS = 1, FORCED = 7, SIZE = 0x600, PACE = 0x1000 };
#ifdef VERSION_JP
enum { JAPANESE = 1 };
#else
enum { JAPANESE = 0 };
#endif

/* ---- the field's data the two functions reach ---- */

static GameState state;
GameState* pKernelGameState = &state;
s32 savedPartyIsOnGear[3];
s32 gearSwitchingEnabled, g_totalActors, fieldDebugDisable = 1;
u8 overlayStateSaveBlock[0x8000];
u8* fieldSaveBlockCursor;
u8 fieldSceneState[0x400];
static s32 walkMesh[0x100];
s32* walkMeshVar1 = walkMesh;
s16 fieldVars[0x400];
sFieldState D_800AFA54;

static int fixes; /* F1's "Original-game bug fixes" */
int pcGameplayOriginalBugFixes(void) { return fixes; }

void sprintf_screen(const char* fmt, ...) { (void)fmt; } /* (the size of the block, in a debug build of the game) */
s32 pcFieldSaveRangeSize(s32 range) { return range == FIELD_SAVE_BACKGROUND ? SAVED_BACKGROUND : SAVED_EFFECTS; }
u8* pcFieldSaveRange(u8* cursor, s32 range, s32 load) { (void)load; return cursor + pcFieldSaveRangeSize(range); }

/* Actors 0 to 2 are the party's; 3 to 5 are others, of whom 4's animation is a forced one and 5's sprite never gets its
 * state back. The extra blocks of two make the save block's entries differ in length. */
static SpriteActorCore sprites[ACTORS];
static SpriteObject drawn[ACTORS];
static sFieldEntity actors[ACTORS];
static sFieldScriptEntity scripts[ACTORS];
static s16 rotation[6];
static Vec2s16 zone[4];

/* ---- the sprites' states: the place in one is the number of the sprite it was taken from ---- */

static int restored[ACTORS];  /* the state each was given; -1: none */
static int animation[ACTORS]; /* and the animation in it */

void spriteActorSaveState(SpriteActorCore* sprite, SpriteActorState* to) {
    int n = (int)(sprite - sprites);
    memset(to, 0, sizeof(*to));
    to->m0_position.vx = n;
    to->m14_animationId = WALKS;
    for (int i = 0; i < 3; i++) to->m24_scale[i] = drawn[n].m6_scale[i];
    to->m2A_scale = sprite->m2C_scale;
    to->m2C_entityScale = sprite->m82_entityScale;
}
void spriteActorRestoreState(SpriteActorCore* sprite, SpriteActorState* from) {
    restored[sprite - sprites] = from->m0_position.vx;
    animation[sprite - sprites] = from->m14_animationId;
}

/* The room's own size and pace of each sprite, or what the field sets a new one up with. */
static void size(int room) {
    for (int i = 0; i < ACTORS; i++) {
        for (int j = 0; j < 3; j++) drawn[i].m6_scale[j] = (s16)(room ? SIZE + 16 * i + j : 0x1000);
        sprites[i].m2C_scale = (s16)(room ? SIZE + 16 * i + 3 : 0xC00);
        sprites[i].m82_entityScale = (s16)(room ? PACE + i : 0x2000);
    }
}

static int sized(int i, int room) {
    for (int j = 0; j < 3; j++) {
        if (drawn[i].m6_scale[j] != (room ? SIZE + 16 * i + j : 0x1000)) return 0;
    }
    return sprites[i].m2C_scale == (room ? SIZE + 16 * i + 3 : 0xC00) &&
           sprites[i].m82_entityScale == (room ? PACE + i : 0x2000);
}

static int atTheStart, atTheReturn; /* the switch as the battle begins, and as the field comes back */

static void battle(int switching, const int* before, const int* after) {
    for (int i = 0; i < 3; i++) state.m22B1_isOnGear[i] = (u8)before[i];
    gearSwitchingEnabled = switching;
    size(1);
    fixes = atTheStart;
    saveFieldStateToSaveBlock();
    fixes = atTheReturn;
    for (int i = 0; i < 3; i++) state.m22B1_isOnGear[i] = (u8)after[i];
    memset(restored, -1, sizeof(restored));
    size(0); /* (the field sets every sprite up anew) */
    restoreFieldStateFromSaveBlock();
}

/* The party's sprites were given their states back, or not: then the Japanese release's have the room's size and pace,
 * the US release's what they were set up with. The others' always are, each its own, but for 5's. The Japanese release
 * without the fixes gives everybody everything back, as the original does; the switch changes nothing in the US one. */
static void returned(int line, int party) {
    if (JAPANESE && !atTheReturn) party = 1;
    for (int i = 0; i < PARTY; i++) {
        EXPECTF(restored[i] == (party ? i : -1), "line %d: actor %d got %d", line, i, restored[i]);
        EXPECTF(sized(i, !party && JAPANESE), "line %d: actor %d's size and pace", line, i);
    }
    for (int i = PARTY; i < ACTORS; i++) {
        EXPECTF(restored[i] == (i == 5 ? -1 : i), "line %d: actor %d got %d", line, i, restored[i]);
        EXPECTF(sized(i, 0), "line %d: actor %d was touched", line, i);
    }
    EXPECTF(animation[3] == WALKS && animation[4] == FORCED, "line %d: %d %d", line, animation[3], animation[4]);
}
#define RETURNED(party) returned(__LINE__, party)

int main(void) {
    static const int foot[3] = {0, 0, 0}, gears[3] = {1, 1, 1}, first[3] = {1, 0, 0}, second[3] = {0, 1, 0},
                     third[3] = {0, 0, 1};

    g_totalActors = ACTORS;
    D_800AFA54.mBC_actorArray = actors;
    D_800AFA54.mB8_numObjects = ACTORS;
    for (int i = 0; i < ACTORS; i++) {
        sprites[i].m20_object = &drawn[i];
        actors[i].m4_pVramSpriteSheet = &sprites[i];
        actors[i].m4C_scriptEntity = &scripts[i];
        scripts[i].m124_special2dAnimationId = -1;
        scripts[i].mEA_forcedAnimation = 0xFF;
    }
    scripts[0].m0_fieldScriptFlags = 0x200;
    scripts[1].m0_fieldScriptFlags = 0x400;
    scripts[2].m0_fieldScriptFlags = 0x600;
    scripts[1].m134_x7 = 1;
    scripts[1].m110_modelRotation2 = rotation;
    scripts[3].m12C_xC = 1;
    scripts[3].m114_movementBoundingZone = zone;
    scripts[4].m124_special2dAnimationId = 0;
    scripts[4].mEA_forcedAnimation = FORCED;
    scripts[5].m4_flags = 0x1000000;

    for (int turn = 0; turn < 4; turn++) {
        atTheStart = turn & 1;
        atTheReturn = turn >> 1;
        battle(1, foot, foot);
        RETURNED(1);
        battle(1, gears, gears);
        RETURNED(1);
        battle(1, foot, gears); /* Call Gear, in a battle begun on foot */
        RETURNED(0);
        battle(1, foot, first);
        RETURNED(0);
        battle(1, foot, second);
        RETURNED(0);
        battle(1, foot, third);
        RETURNED(0);
        battle(1, gears, foot);
        RETURNED(0);
        battle(0, foot, gears); /* a field where nobody's sprite changes */
        RETURNED(1);
        battle(1, foot, foot); /* the next battle starts from who rides then */
        RETURNED(1);
    }

    if (failures) return 1;
    printf("fieldgearreturntest: who gets the sprite state back after a battle (%d checks)\n", checks);
    return 0;
}
