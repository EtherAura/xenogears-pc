/* Battling's fire fade speeds up the picture for every song, and the music only for Battling's own theme.
 * Run the music hook and battlingMainTask in thread.c's order, up to the start of the round. Then step the
 * real fade through its last frame. All the files, the display and the sound driver are stand-ins. */
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/dialog.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "main/model.h"
#include "main/sound.h"
#include "battling/battling.h"
#include "pc_arena.h"
#include "pc_convert.h"
#include "pc_geometry.h"
#include "game/asmlabel.h"

void battlingMainTask(void);
void fadeOutBattlingFire(void);

enum { THEME = 0x0B, OTHER = 0x21 };
enum Load { FIELD, START, START_FAILED, REFUSED };

typedef struct {
    const char* name;
    int match, session, song;
    enum Load load;
    int bank, flags;
    int chosen, fast, normal; /* expected choice and number of tempo calls at load and at fade end */
} SongCase;

static const SongCase* current;
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", current->name)
#include "test/check.h"

/* ---- the music ---- */

SoundInstance* pMusic;
void* battlingMusic;
s32 battlingPlaysOwnMusic, battlingSpeedScale, battlingFireAnimating;
s16 battlingFireFade;
static SoundInstance music;
static int choices, selections, starts;
static int tempoCount;
static struct {
    void* instance;
    s32 tempo;
} calls[2];

int pcArenaMatchOn(void) { return current->match; }
int pcArenaSession(void) { return current->session; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }

int pcArenaMusic(int def) {
    choices++;
    EXPECT(def == THEME);
    return current->song;
}

int pcArenaMusicSelector(int id, int* wave, int* flags) {
    selections++;
    EXPECT(id == current->song);
    *wave = current->bank;
    *flags = current->flags;
    return current->load != REFUSED;
}

int pcStartIsolatedMusic(int id, int wave, int flags) {
    starts++;
    EXPECT(id == current->song && wave == current->bank && flags == current->flags);
    if (current->load == START_FAILED) return 0;
    pMusic = &music;
    return 1;
}

void setMusicInstanceTempo(void* instance, s32 tempo, s32 duration) {
    EXPECT(duration == 0);
    if (tempoCount == 2) {
        EXPECTF(0, "extra tempo call %#x", tempo);
        return;
    }
    calls[tempoCount].instance = instance;
    calls[tempoCount].tempo = tempo;
    tempoCount++;
}

/* ---- the task's entry and two Gears ---- */

static jmp_buf roundStart;
enum { ROUND_STARTED = 1, BAD_LOAD };

s32 startBattlingRound(void) {
    longjmp(roundStart, ROUND_STARTED);
}

u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel, battlingRubberBandMode, battlingBonusGearUnlocked;
s32 battlingGameMode, battlingSceneMode, battlingNextSceneMode, battlingStartRequested;
s32 battlingSelectedGear1, battlingSelectedGear2, battlingPrevSelectedGear1, battlingPrevSelectedGear2;
s32 battlingGearListCount, battlingStoryGear1, battlingStoryGear2, battlingRoundWinner;
BattlingGear battlingGear1, battlingGear2;
BattlingSettings battlingSettings;
BattlingMenu battlingMenus[8];
BattlingGearEntry battlingGearEntries[49];
BattlingGearEntry** battlingGearList;
BattlingGearDef* battlingGearDefs;
void* battlingGearFiles[2];
LoadingBatchCommand battlingStartupLoads[6];
BattlingMapCell* battlingHeightMap;
u8 battlingGearExtraModel[0x5F4];
u8* battlingDialogTexts;
void* battlingSfxSequence;
DialogWindow18 battlingMessageWindow;

/* The startup table's second offset gives setupBattlingGear its definitions. Each Gear file needs just
 * parameters (including the offset at +0x30) and room for the mirrored portrait. */
typedef struct {
    u32 offsets[3];
    BattlingGearDef defs[2];
} GearTable;

typedef struct {
    BattlingDataFile file;
    u32 params[16];
    u8 images[0x500];
} GearFile;

static GearFile gears[2];
static int heapUsed;

void* allocateHeap(s32 size, s32 flags) {
    static u32 heap[0x11000 / 4]; /* height map, five startup buffers and one portrait */
    if (size < 0 || size > (s32)sizeof heap - heapUsed * 4) {
        EXPECTF(0, "unexpected heap request for %d bytes", size);
        longjmp(roundStart, BAD_LOAD);
    }
    u32* p = heap + heapUsed;
    heapUsed += (size + 3) / 4;
    return p;
}

s32 freeHeap(void* p) { return 0; }
void freeHeapDelayed(void* p, s32 delay) {}
void flushDelayedFrees(void) {}
s32 getFileSizeAligned(s32 id) { return 4; }
s32 batchStartLoadingFiles(LoadingBatchCommand* files, s32 a, s32 b) { return 0; }
s32 setCurrentDirectory(s32 dir, s32 offset) { return 0; }
s32 waitReadCompletion(s32 mode) { return 0; }
void decompress(void* src, void* dst) {}
u32 doPointerRelocation(u32* data) { return 0; }

u8* mallocAndDecompress(void* src, s32 flags) {
    static GearTable table = {.offsets = {2, 0, offsetof(GearTable, defs)}};
    if (src == battlingStartupLoads[2].m4_loadPtr) return (u8*)&table;
    return src;
}

void** pcRelocTable(u32* data) {
    static void* files[37]; /* loadBattlingTextures reads through slot 36 */
    return files;
}

void* loadBattlingFile(s32 id) {
    if (id < 2 || id > 3) {
        EXPECTF(0, "unexpected Gear file %d", id);
        longjmp(roundStart, BAD_LOAD);
    }
    GearFile* gear = &gears[id - 2]; /* file number is the Gear number plus two */
    gear->file.m10_params = offsetof(GearFile, params);
    gear->file.m20_images = offsetof(GearFile, images);
    return gear;
}

void buildBattlingGearList(s32 all) {
    static BattlingGearEntry* list[2];
    battlingGearList = list;
    battlingGearListCount = 0; /* pcArenaBattlingRematchGears adds both */
    battlingGearEntries[1].m0_id = 1;
}

void setBattlingSceneMode(s32 mode) { battlingNextSceneMode = mode; }
int pcArenaBattlingModeAsked(int* level) { return 0; }
void startBattlingGearSelect(s32 mode) {}
void loadBattlingPortraitPair(s32 a, s32 b) {}
void freeBattlingPortraitFile(void) {}
void loadBattlingGearColorClut(CVECTOR* a, CVECTOR* b) {}
BattlingDataFile* relocateBattlingDataFile(BattlingDataFile* file) { return file; }
BattlingNode* loadBattlingSkeleton(BattlingDataFile* file) { return NULL; }
BattlingNode* createBattlingNode(void) { return NULL; }
void freeBattlingNodeTree(BattlingNode* node) {}
void addBattlingNodeChild(BattlingNode* parent, BattlingNode* child) {}
void setBattlingGearHitSounds(BattlingGear* gear) {}
void setBattlingTextureClutPos(s16 x, s16 y, s16 clutX, s16 clutY) {}
void relocateModelBlock(ModelBlock* block) {}

/* ---- startup, the fire and the screen ---- */

u16 newPadButtonForScripts, newPadButtonForScripts2, newPadButtonForDialogs, newPadButtonForField;
volatile s32 g_playTimeInVsync;
s16 battlingVsyncInterval;
s32 D_8009289C, battlingFrameCounter;
u8 battlingScreenClearFlag, battlingStageColorIndex, battlingEventFight, battlingBufferIndex;
u16 battlingDebugDisplayFlags;
OTag* battlingCurrentOt;
BattlingEffectLine battlingTimedLines[100];
BattlingHudPrims battlingHudPrims[2];
BattlingPrim28 battlingHudSprites[8][2];
DR_TPAGE battlingHudTPages[2][2];
u16 battlingHudSpriteClut[16], battlingShadowClut, battlingShadowTPage;
u8 battlingGauge1V, battlingGauge2V, battlingShadowU, battlingShadowV;

/* loadBattlingTextures names the first CLUT. Its texture page is the halfword just before it. */
u16 texturePairs[4][2] = {0};
__asm__(".globl " XG_ASM_LABEL(D_80091956) "\n.set " XG_ASM_LABEL(D_80091956) ", " XG_ASM_LABEL(texturePairs) " + 2");

TIM_IMAGE* ReadTIM(TIM_IMAGE* tim) {
    static RECT rect;
    static u32 clut[8];
    tim->crect = tim->prect = &rect;
    tim->caddr = tim->paddr = clut;
    return tim;
}

BattlingLayer* createBattlingLayer(u16 size) {
    static OTag ot[3]; /* renderBattlingFireScene uses entries 1 and 2 */
    static BattlingLayer layer = {.m4_ot = {ot, ot}};
    return &layer;
}

BattlingScene* createBattlingScene(BattlingLayer* layer) {
    static BattlingScene scene;
    scene.m284_layer = layer;
    return &scene;
}

s32 pcBattlingResume(BattlingScene** scene, s32* timer, s32* state, s32* hold) { return 0; }
void pcBattlingKeep(s32 site, BattlingScene* scene, s32 timer, s32 state, s32 hold) {}
void yieldBattlingThread(void) {}
void setVsyncUserCallback(void (*fn)(void)) {}
void initBattlingDisplayAndDrawEnvs(s32 w, s32 h) {}
void patchSelfModifyingCode(s32 a, s32 b, s32 c, s32 d) {}
void initDebugFontClut(u16 fg, u16 bg) {}
void initFontPalettes(s16 x, s16 y) {}
void initBattlingMenus(void) {}
void initBattlingSettings(void) {}
void freeBattlingScreenCopy(s32 mode) {}
void loadSequence(void* seq) {}
void initBattlingArena(void) {}
void initBattlingRingWall(u32** files) {}
void initBattlingSpriteEffects(u32** files) {}
void initBattlingFont(void** files) {}
void initBattlingTutorialCursor(u32** files) {}
void initBattlingPortraitSlots(void) {}
void initBattlingTutorialWindow(void) {}
void enterBattlingMainMenu(void) {}
void resetBattlingMatch(void) {}
void dealocateDialogWindow18MemorySub(DialogWindow18* w) {}
void mergeQueuedInputs(void) {}
void resetBattlingFire(void) {}
void initBattlingFire(void) {}
void freeBattlingFire(void) {}
void updateBattlingFire(void) {}
void drawBattlingFire(void* ot, s32 bright, s32 flash) {}
void drawBattlingGearSelect(void* ot, s32 mode) {}
void drawBattlingTextOverlay(void* ot) {}
void beginBattlingLayer(BattlingLayer* layer) {}
void addBattlingLayerToOt(BattlingLayer* layer) {}
void setBattlingArenaClearTiles(void) {}
void AddPrim(void* ot, void* p) {}
void LoadImage(RECT* rect, void* data) {}
s32 OpenTIM(u32* addr) { return 0; }
u16 GetClut(s32 x, s32 y) { return 0; }
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return 0; }
void SetDrawTPage(DR_TPAGE* p, s32 dfe, s32 dtd, s32 tpage) {}

/* ---- other modes and the fight loop, linked with the task but never reached ---- */

BattlingKernelState battlingProgress;
BattlingStageColors* battlingStageColors;
VECTOR battlingCameraPos, battlingCameraTarget, battlingViewOrigin;
MATRIX battlingIdentityMatrix;
CVECTOR fogNearColor;
s32 battlingDebugEnabled, battlingGlyphCount, battlingNarrowGroundView;
s32 battlingBackColorR, battlingBackColorG, battlingBackColorB;
POLY_G4 battlingBackdropGradient[2];
DR_TPAGE battlingDemoBlurTPages[4];
SPRT battlingDemoBlurSprites[6];
u8* battlingGroundSpanStarts;
u8* battlingGroundSpanEnds;
u8 battlingGroundTexInfo[0x30], pcScratchpad[1024];
const char* gteCaller;

void* createMusicInstance(void* musicFile) { return NULL; }
void startMusicInstance(void* instance, s32 vol, s32 duration) {}
void startMusicInstanceSub0(SoundInstance* instance) {}
void freeSoundInstance(SoundInstance* instance) {}
void unloadSequence(void* seq) {}
void setGameMode(s32 mode) {}
void bootGame(s32 mode) {}
s32 DrawSync(s32 mode) { return 0; }
s32 VSync(s32 mode) { return 0; }
void* pcModelBlockOf(void* raw) { return NULL; }
BattlingModel* createBattlingModel(void) { return NULL; }
void setBattlingNodeModel(BattlingNode* node, void* data) {}
void setupBattlingModelBlock(BattlingModel* model, ModelBlock* block) {}
void clearBattlingTextureOverride(void) {}
void clearBattlingVram(s32 wide) {}
void clearBattlingGlyphs(void) {}
void loadBattlingDemoGears(void) {}
s32 isBattlingMainMenuOpen(void) { return 0; }
void initBattlingTutorial(void) {}
void updateBattlingTutorial(void) {}
void updateBattlingMenus(void) {}
void updateBattlingVictoryScreen(BattlingScene* scene) {}
void updateBattlingFight(BattlingGear* a, BattlingGear* b) {}
void updateBattlingFightCamera(BattlingGear* a, BattlingGear* b) {}
void updateBattlingReplay(BattlingGear* a, BattlingGear* b) {}
void updateBattlingRoundResult(BattlingGear* a, BattlingGear* b) {}
void updateBattlingOrbitCamera(s32 mode) {}
void updateBattlingHitSparks(OTag* ot, MATRIX* m) {}
void updateBattlingSoundPositions(void) {}
void updateAndRenderTextForDialogWindow(DialogWindow18* w, void* ot, s32 buf) {}
void setDebugFontColor(s32 r, s32 g, s32 b) {}
void setDebugFontLineStart(s32 x, s32 y) {}
void setBattlingBlackClearTiles(void) {}
void setBattlingSceneCamera(BattlingScene* scene, VECTOR* eye, VECTOR* at) {}
void disableBattlingModelBackColor(void) {}
void renderBattlingNodeTree(BattlingNode* node) {}
void drawBattlingGearMoveInfo(BattlingGear* gear) {}
void drawBattlingAnalogWarning(void* ot) {}
void drawBattlingRingWall(OTag* ot, VECTOR* pos) {}
void drawBattlingEffects(MATRIX* m, OTag* ot) {}
void drawBattlingLineEffects(OTag* ot) {}
s32 canBattlingGearUseEther(BattlingGear* gear, s32 flag) { return 0; }
void applyBattlingStageColors(void) {}
void addPolyG4(OTag* ot, void* prim) {}
void setBattlingGroundView(s32 x, s32 z, s32 angle) {}
void setBattlingGroundViewNarrow(s32 x, s32 z, s32 angle) {}
s32 getBattlingGroundHeight(VECTOR* pos, s32 flag) { return 0; }
void getBattlingGroundNormal(SVECTOR* out) {}
void renderBattlingGround(OTag* ot, s32 x, s32 z) {}
void copyBattlingWords(void* dst, void* src, s32 size) {}
void pcWideBattlingGround(OTag* ot, s32 x, s32 z) {}
void pcWideBattlingDemo(OTag* ot) {}
void pcWideBattlingHud(OTag* ot) {}
void pcWideBattlingGlyphs(s32 first, s32 count, s32 side) {}
s32 ratan2(s32 y, s32 x) { return 0; }
void SetGeomScreen(s32 h) {}
MATRIX* CompMatrix(MATRIX* a, MATRIX* b, MATRIX* out) { return out; }
void MulRotationMatrix(u16 index, BattlingLight* light) {}
void gteLwc2(int reg, const void* addr) {}
void gteSwc2(int reg, void* addr) {}
void gteCtc2(int reg, u32 value) {}
void gteCommand(u32 command) {}
void gteSave(GteState* s) {}
void gteLoad(const GteState* s) {}
int gtePrecisionNclip(double* area) { return 0; }
int pcGeometryActive(void) { return 0; }
int pcGeometrySlivers(void) { return 0; }
void* pcGeometryAlloc(const void* packet, int bytes) { return NULL; }

/* ---- the checks ---- */

static void play(const SongCase* c) {
    SoundInstance* expected = c->load == FIELD || c->load == START ? &music : NULL;

    current = c;
    choices = selections = starts = tempoCount = heapUsed = 0;
    pMusic = c->load == FIELD ? &music : NULL;
    battlingMusic = NULL;
    battlingSpeedScale = 0x100;
    battlingFireFade = 0;
    memset(&battlingGear1, 0, sizeof battlingGear1);
    memset(&battlingGear2, 0, sizeof battlingGear2);
    battlingEntryParams = c->match ? 3 : 0; /* rematch or story fight, both with the fire */
    battlingEntryMatchType = c->match ? 3 : 0;
    battlingEntryGear1 = 0;
    battlingEntryGear2 = 1;

    pcArenaBattlingMusic();
    EXPECT(pcArenaBattlingSongChosen() == c->chosen);
    EXPECT(choices == (c->match || c->session != PC_ARENA_IDLE));
    EXPECT(selections == c->match);
    EXPECT(starts == (c->load == START || c->load == START_FAILED));
    EXPECT(pMusic == expected);
    EXPECT(tempoCount == 0);

    switch (setjmp(roundStart)) {
    case 0:
        battlingMainTask();
        EXPECTF(0, "task returned before the round started");
        return;
    case BAD_LOAD:
        return;
    }
    EXPECT(battlingGear1.m8FC_params == (BattlingGearParams*)gears[0].params);
    EXPECT(battlingGear2.m8FC_params == (BattlingGearParams*)gears[1].params);
    EXPECT(battlingMusic == expected);
    EXPECT(battlingFireFade == 0xFF && battlingFireAnimating == 1);
    EXPECT(battlingSpeedScale == 0x200);
    EXPECTF(tempoCount == c->fast, "expected %d tempo calls during load, got %d", c->fast, tempoCount);
    if (c->fast && tempoCount) {
        EXPECT(calls[0].instance == battlingMusic && calls[0].tempo == 0x158);
    }

    int atStart = tempoCount;
    for (int i = 0; battlingFireFade && i < 0xFF; i++) {
        fadeOutBattlingFire();
        if (battlingFireFade) {
            EXPECT(tempoCount == atStart && battlingSpeedScale == 0x200);
        }
    }
    EXPECT(battlingFireFade == 0 && battlingFireAnimating == 0);
    EXPECT(battlingSpeedScale == 0x100);
    EXPECTF(tempoCount == atStart + c->normal, "expected %d tempo calls at fade end, got %d", c->normal,
            tempoCount - atStart);
    if (c->normal && tempoCount > atStart) {
        EXPECT(calls[atStart].instance == expected && calls[atStart].tempo == 0x100);
    }
    int atEnd = tempoCount;
    fadeOutBattlingFire(); /* another frame must not restore the tempo twice */
    EXPECT(tempoCount == atEnd && battlingSpeedScale == 0x100);
}

int main(void) {
    /* The story takes the module's initial zero. Every other boot sets the choice itself. Switch songs
     * going into the session so a missed assignment there cannot inherit the right answer. */
    static const SongCase cases[] = {
        /* name, match, session, song, load, bank, flags, chosen, fast, normal */
        {"story",          0, PC_ARENA_IDLE, OTHER, FIELD,        0,    0,  0, 1, 1},
        {"match choice",   1, PC_ARENA_IDLE, OTHER, START,        7,    1,  1, 0, 1},
        {"match theme",    1, PC_ARENA_IDLE, THEME, START,        0xFF, 0,  0, 1, 1},
        {"session choice", 0, PC_ARENA_IN,   OTHER, FIELD,        0,    0,  1, 0, 1},
        {"session theme",  0, PC_ARENA_IN,   THEME, FIELD,        0,    0,  0, 1, 1},
        {"refused song",   1, PC_ARENA_IDLE, OTHER, REFUSED,      0,    0,  1, 0, 0},
        {"no music",       1, PC_ARENA_IDLE, THEME, START_FAILED, 0xFF, 0,  0, 0, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) play(&cases[i]);
    if (failures) {
        fprintf(stderr, "battlingsongtest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battlingsongtest: ok, %d checks\n", checks);
    return 0;
}
