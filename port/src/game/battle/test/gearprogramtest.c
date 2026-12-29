/* An attack whose program the Gear's model lacks (gearprogram.c), run by the
 * game's own interpreter on a made-up model and a made-up disc: the cast comes
 * from the disc's file and the turn goes on, where the word behind the model's
 * table was run as a program. */
#include "battle/battle.h"
#include "field_mecha/mecha.h"

static int checks, failures;
#include "test/check.h"
#include <stdlib.h>
#include <string.h>

enum { OWN = 48, POSES = 17, BOSS = 3 };

/* What the attack's programs use of the battle. */
sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];
sBattleVisualEntity battleVisualEntities[11];
sBattleVar48 battleCurrentDamages[32];
sJumpAnimationControlStruct* jumpAnimationControlStruct;
sMechaInitVar2 battleMechaInitVar2;
struct sBattleMechaInitData* battleEnvMechaInitData;
s32 allocateJumpAnimationStructVar0;
u16 mechaAnimSelfIndex, mechaPlayAnimationVar0_battle;
s16 gearAbilityAnimationId;
u8 fxFragmentInitialized;

void mechaPlayAnimation_battle(u16 index, u16 targets, s32 id);
void processMechaAnimData_battle(sLoadedMechas* gear, sMechaInitVar2* tracks, s32 state, s32 steps, s32 more);
u32 updateMechAnimSub3_battle(sMechaInitVar2* tracks, sMechaBone* bones, s32 tag, s32 speed);

static int effect, effects, damage, steps, shared;
void requestFxFragmentSetup(s16 id) { effect = id; fxFragmentInitialized = 0; }
s32 mecha_battle_op3(void) { return effects; }
void createAllDamageDisplaysIfAnimating(void) { damage++; }
void queueMechaBattleAnimationStep(void) { steps++; }
u8 getBattleSlotLayout(u8 entity) { return shared; }
u8 getGearAnimStatusBits(u8 entity) { return 0; }
void stopCdRead(s32 wait) {}
s32 isCDBusy(void) { return 0; }
void resetMemoryAllocStats(s32 a, s32 b) {}

/* The interpreter's other operations need these; a call to one is a failure.
 * (By their names in the object file: the headers have their real types.) */
#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
#define SYMBOL(name) __asm__(TEXT(__USER_LABEL_PREFIX__) #name)
#define NEVER(name)                                                                                                    \
    void never_##name(void) SYMBOL(name);                                                                              \
    void never_##name(void) { fprintf(stderr, #name " called\n"); exit(1); }
#define BLANK(name) char blank_##name[64] SYMBOL(name) __attribute__((aligned(16)));
NEVER(DrawSync) NEVER(LoadImage) NEVER(MoveImage) NEVER(StoreImage) NEVER(allocateHeap) NEVER(createRotationMatrix)
NEVER(fadeSoundEffectVolume) NEVER(findSequenceInLoadedList) NEVER(freeHeap) NEVER(freeMechaCloth_battle)
NEVER(freeModelBlock) NEVER(getAngleSin) NEVER(getFileSizeAligned)
NEVER(initFieldEntitySub4Sub5Sub0) NEVER(loadSequence) NEVER(mecha_battle_op3_2) NEVER(modelsBattleRigCreated)
NEVER(pcBattleFreeMechaData2) NEVER(pcConvertMechaData2) NEVER(pcFreeMechaData2) NEVER(pcFreeModel)
NEVER(pcHeapRequestType) NEVER(pcVersusGearHome) NEVER(pcVersusGearPartSlot) NEVER(pwbDeusClear) NEVER(pwbDeusSkip)
NEVER(readFile) NEVER(setBattleCameraMode1IfAllowed) NEVER(setBattleCameraMode4IfAllowed)
NEVER(shrinkAllocation) NEVER(signalEffectMechaEvent) NEVER(unloadSequence) NEVER(uploadTextureToVram)
int pcPerfectWorks(int feature) { return 0; }
unsigned char pcScratchpad[4096] __attribute__((aligned(16)));
BattleBss_800CCCE8 battleEntities;
BLANK(allocateSavePointMeshDataSub0_var0) BLANK(battle800c3df8) BLANK(battle800d2fc0) BLANK(battleCameraAt)
BLANK(battleCameraEye) BLANK(battleCameraVar0) BLANK(battleMechaExtraAnimFiles) BLANK(battleTerrainSearchGeneration)
BLANK(battleTerrainTriangleCount) BLANK(battleTerrainTriangles) BLANK(battleTerrainVertices)
BLANK(createSavePointMeshData_mode6) BLANK(currentBattleLoaderTransitionEffect) BLANK(gBattleCurrentSoundEffectSeq)
BLANK(gCurrentBattleEventSeq) BLANK(mechaEventAnimSnapCamera) BLANK(mechaEventAnimWaitState)
BLANK(mechaEventAnimWaitTag) BLANK(mechaEventCameraDistance) BLANK(mechaEventCameraHeight)
BLANK(mechaEventCameraPitch) BLANK(mechaEventCameraYaw) BLANK(mechaEventTargetDistance)
BLANK(mechaEventTargetHeight) BLANK(mechaEventTargetYaw) BLANK(performAttackSub3_var0)
BLANK(spriteBytecode2ExtendedE0_Var0)
sMechaInitVar2Sub* mechaEventAnimTracks[9];

/* The disc: file 147 of the enemy sets' directory. Its model's second word and
 * its program each lie across two sectors. */
enum { LBA = 900, MODEL = 2042, TABLE = 100, PROGRAM = 1940 }; /* in the file; from MODEL; from there */
static u8 file[3 * 2048];
static s32 fileSize, directory[2] = {0x28, 1}, unread, sectors;
s32 getCurrentDirectory(s32* a, s32* b) { *a = directory[0]; *b = directory[1]; return 0; }
s32 setCurrentDirectory(s32 a, s32 b) { directory[0] = a; directory[1] = b; return 0; }
static s32 ours(s32 index) { return directory[0] == 0xC && directory[1] == 1 && index == 147; }
s32 getFileStartSector(s32 index) { return ours(index) ? LBA : 0; }
s32 getFileSize(s32 index) { return ours(index) ? fileSize : 0; }
int cdReadRawSector(int lba, unsigned char out[2352]) {
    if (unread || lba < LBA || lba >= LBA + 3) return 0;
    memset(out, 0xEE, 2352);
    memcpy(out + 24, file + (lba - LBA) * 2048, 2048);
    sectors++;
    return 1;
}

static void word(u32 at, u32 value) {
    for (int i = 0; i < 4; i++) file[at + i] = (u8)(value >> i * 8);
}

/* A made-up cast: the effect asked for, pose 15 until it is there, 16 while
 * it runs, the turn over. */
static const u16 made[] = {0x73, 0x0F11, 0x100, 0x72, 0x13, 0x10, 0x500, 0x21, 0x2F, 0x61, 8, 0x32, 4, 0xFF14, 0x1FF, 2, 0};

static void burn(const u16* program, int words, int programs) {
    memset(file, 0, sizeof file);
    word(8, MODEL);
    word(MODEL + 4, TABLE);
    word(MODEL + TABLE, programs + 1);
    word(MODEL + TABLE + 8 + 4 * OWN, PROGRAM);
    for (int i = 0; i < words; i++) {
        file[MODEL + TABLE + PROGRAM + 2 * i] = (u8)program[i];
        file[MODEL + TABLE + PROGRAM + 2 * i + 1] = (u8)(program[i] >> 8);
    }
    fileSize = MODEL + TABLE + PROGRAM + 2 * words;
    unread = sectors = 0;
}

/* A model: its poses each turn the second bone to a place of their own, its
 * programs stand still, and the sound table's count comes right after them,
 * as in a converted file. */
typedef struct {
    sLoadedMechas gear;
    sMechaBone bones[2];
    struct { sMechaDataTable2_4_4 head; s16 turn[3]; } pose[POSES];
    struct { s32 count; void* pose[POSES]; } poses;
    union { sMechaDataTable2_4 table; uptr word[2 + OWN + 3]; } anim;
    u16 still[OWN][2];
} MadeUp;

static void make(MadeUp* m, int entity, int x) {
    memset(m, 0, sizeof *m);
    m->bones[0].mA_numBones = 2;
    m->bones[1].mA_numBones = 1;
    m->bones[1].m0_parentBone = &m->bones[0];
    for (int b = 0; b < 2; b++) {
        for (int k = 0; k < 3; k++) {
            m->bones[b].mC_localMatrix.m[k][k] = m->bones[b].m2C_boneFinalMatrix.m[k][k] = m->bones[b].m4C_scale[k] = 4096;
        }
    }
    m->bones[0].m5C_translation[0] = x;
    m->bones[0].mC_localMatrix.t[0] = x;
    m->poses.count = POSES;
    for (int i = 0; i < POSES; i++) {
        m->pose[i].head.m6_isStaticPose = 1;
        m->pose[i].head.mC_numRotations = 1;
        ((s16*)m->pose[i].head.m18_data)[0] = i * 10; /* right behind the head's fields */
        m->poses.pose[i] = &m->pose[i];
    }
    m->anim.table.m0_count = OWN + 1;
    m->anim.table.m4_keyframes = (sMechaDataTable2_4_4_array*)&m->poses;
    for (int i = 0; i < OWN; i++) {
        m->anim.word[2 + i] = (uptr)m->still[i];
    }
    m->anim.word[2 + OWN] = 6;
    m->gear.m4_bones = m->bones;
    m->gear.m8_bytecodeTable = m->anim.table.m8_bytecode;
    m->gear.m14_keyframes = m->anim.table.m4_keyframes;
    m->gear.m1C_scale = 4096;
    m->gear.m3C_trackTag = -1;
    m->gear.m20_mechaEntryId = entity;
    battleMechas[entity] = &m->gear;
}

static MadeUp boss, hero;
static sMechaInitVar2Sub tracks[8];
static sJumpAnimationControlStruct turn;

/* The last of the boss's steps starts (again). */
static void restart(void) {
    effect = effects = damage = steps = 0;
    fxFragmentInitialized = 1; /* an earlier turn's */
    hero.gear.m10_bytecode0 = NULL;
    mechaPlayAnimation_battle(BOSS, 1, battleCurrentDamages[allocateJumpAnimationStructVar0 - 1].m47_battleAnimationToPlay);
}

/* The boss's turn: its steps' programs, the last one just started. */
static void start(const u8* step, int count) {
    memset(tracks, 0, sizeof tracks);
    battleMechaInitVar2 = (sMechaInitVar2){.m0_tracks = tracks, .m6_count = 8};
    make(&boss, BOSS, 0);
    make(&hero, 0, 1000);
    memset(battleCurrentDamages, 0xFF, sizeof battleCurrentDamages);
    for (int i = 0; i < count; i++) {
        battleCurrentDamages[i].m47_battleAnimationToPlay = step[i];
    }
    turn = (sJumpAnimationControlStruct){.m24_entity = BOSS, .m4A = 1};
    jumpAnimationControlStruct = &turn;
    allocateJumpAnimationStructVar0 = count;
    gearAbilityAnimationId = 245;
    restart();
}

static void frame(void) {
    u32 state = updateMechAnimSub3_battle(&battleMechaInitVar2, boss.bones, boss.gear.m3C_trackTag, 4096);
    processMechaAnimData_battle(&boss.gear, &battleMechaInitVar2, state, 1, 0);
}

static int pose(void) { return boss.bones[1].m54_rotationAngles.vx; }

static const u8 ether[] = {0xF4, 0xFA, OWN}, plain[] = {0xFA, OWN}, own[] = {0xF4, OWN - 1};

/* No cast to be had: the damage once, no effect, and the turn goes on. */
static void damageAlone(void) {
    EXPECT(effect == 0);
    for (int i = 0; i < 10; i++) frame();
    EXPECT(effect == 0 && damage == 1 && steps == 1 && pose() == 0);
    EXPECT(hero.gear.m10_bytecode0 == hero.still[1]);
}

/* The cast's turn with the disc as it is now. */
static void noCast(void) {
    start(ether, 3);
    damageAlone();
}

int main(void) {
    /* The Ether: asked for once, the boss holding its charge while it loads
     * and letting go while it runs; then its turn is over, once. The disc is
     * read at the start alone, whatever the game was reading. */
    burn(made, 17, OWN + 1);
    for (shared = 0; shared < 2; shared++) {
        unread = 0;
        start(ether, 3);
        EXPECT(sectors > 0 && directory[0] == 0x28 && directory[1] == 1);
        unread = 1;
        EXPECT(effect == 245 && fxFragmentInitialized == 0);
        for (int i = 0; i < 40; i++) frame();
        EXPECT(pose() == 150 && steps == 0);
        fxFragmentInitialized = effects = 1;
        for (int i = 0; i < 60; i++) frame();
        EXPECT(pose() == 160 && steps == 0);
        EXPECT(hero.gear.m10_bytecode0 == NULL);
        effects = 0;
        for (int i = 0; i < 10; i++) frame();
        EXPECT(steps == 1 && damage == 0);
        EXPECT(hero.gear.m10_bytecode0 == hero.still[1]);
    }
    unread = 0;

    /* A turn without an Ether, and a model without the second pose. */
    start(plain, 2);
    damageAlone();
    for (int gone = 0; gone < 2; gone++) {
        start(ether, 3);
        boss.poses.count = POSES - !gone;
        boss.poses.pose[POSES - 1] = gone ? NULL : &boss.pose[POSES - 1];
        restart();
        damageAlone();
    }

    /* A disc that cannot be read, or holds something else there. */
    unread = 1;
    noCast();
    burn(made, 17, OWN); /* no such program */
    noCast();
    burn(made, 17, OWN + 1);
    fileSize -= 6; /* the file ends before the turn is over */
    noCast();
    word(8, 0xFFFFFFFC); /* a model beyond the file */
    noCast();
    fileSize = 0;
    noCast();
    burn(made + 1, 16, OWN + 1); /* it loads no effect */
    noCast();
    {
        u16 other[80];
        for (int i = 0; i < 80; i++) other[i] = made[0];
        burn(other, 80, OWN + 1); /* no end */
        noCast();
        memcpy(other, made, sizeof made);
        other[3] = 0x3F; /* an operation no cast has */
        burn(other, 17, OWN + 1);
        noCast();
        other[3] = 0x72;
        other[12] = 0x200; /* it goes on behind its words */
        burn(other, 17, OWN + 1);
        noCast();
        other[12] = 4;
        burn(other, 17, OWN + 1);
        start(ether, 3);
        EXPECT(effect == 245);
    }

    /* The model's own programs, and a missing one nobody's turn waits for. */
    start(own, 2);
    EXPECT(boss.gear.m10_bytecode0 == boss.still[OWN - 1]);
    turn.m4A = 0;
    for (int id = 0; id < 0x50; id++) {
        mechaPlayAnimation_battle(BOSS, 1, id);
        EXPECT(boss.gear.m10_bytecode0 == (id < OWN ? boss.still[id] : NULL));
        frame();
    }
    turn.m4A = 1;
    mechaPlayAnimation_battle(0, 1, OWN); /* another Gear than the turn's */
    EXPECT(hero.gear.m10_bytecode0 == NULL);
    jumpAnimationControlStruct = NULL;
    mechaPlayAnimation_battle(BOSS, 1, OWN);
    EXPECT(boss.gear.m10_bytecode0 == NULL);
    EXPECT(effect == 0 && steps == 0 && damage == 0);

    printf("gear program: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
