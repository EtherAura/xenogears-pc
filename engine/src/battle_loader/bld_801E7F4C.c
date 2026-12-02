/* Battle loader transitions: the tile (mode 1) and wave (modes 2 and 4)
 * effects (twins in battle and battle_fx_screen_ripple). 0x801E7F4C-0x801E91E8;
 * gcc-2.7.2-cdk, ASPSX 2.56. */
#include "common.h"
#include "psyq.h"
#include "main/memory.h"
#include "main/task.h"
#include "main/filesystem.h"
#include "main/sprite.h"
#include "stack.h"
/* field_mecha/mecha.h (via battle/battle.h) declares the gear overlay's own
 * mainBattleSpriteCallback_phase3; this overlay has a different function at that address. */
#define mainBattleSpriteCallback_phase3 fieldMecha_func_801E6E48
#include "battle/battle.h"
#undef mainBattleSpriteCallback_phase3
#include "battle_loader/battle_loader.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_gameplay.h"
#include "pc_game.h"
#include "pc_host.h"

/* main */
extern u8 battleScriptLoaderTaskCreationInProgress;                   /* task allocation heap flag (Noah: battleScriptLoaderTaskCreationInProgress) */
TaskHeader* allocateUpdateTask(TaskHeader* owner, s32 size);
void freeUpdateTask(TaskHeader* task);
void registerSpriteCallback2Sub0(TaskHeader* task);
void allocateSavePointMeshDataSub0_callback(TaskHeader* task);
void clearShapeTransferEntry(void* data);
s32 addClamp255(s32 value, s32 delta);
void resetSpriteCallbacks(void);
void checkSoftReboot(void);
void startBattleLoadingDuringEffect2(void);
s32 waitReadCompletion(s32 mode);
void createRotationMatrix(SVECTOR* rot, MATRIX* m);
s32 getAngleCos(s32 angle);           /* cos */
s32 getAngleSin(s32 angle);           /* sin */
s32 uploadTextureToVram(s32* data, s16 mode, s16 x, s16 y, s16 mode2, s16 clutX, s16 clutY);
extern OTag* characterRenderingOT;
extern SpriteVramData createSavePointMeshData_mode5;
void initFieldEntitySub4Sub5Sub0(SpriteVramData* vram, void* bundle, Vec2s16 vramLocation, Vec2s16 clut, s32 unused);
void loadSequence(void* data);
u32 doPointerRelocation(u32* data);
s32 getSpriteNumVerticalStrides(s32* p);
void spriteActorSetPlayingAnimation(SpriteActorCore* actor, s32 animation);
void spriteActorSetDirection(SpriteActorCore* actor, s32 direction);
void setSpriteActorAngle(SpriteActorCore* actor, s16 angle);
void setFixedXZ(FP_VEC3* v, s32 x, s32 z);

/* battle */
extern s32 mainBattleSpriteCallback_phase5Var;
void createMechaLoadingTask(s32 entity);
void setBattleMechaVar2(void);
void battleLoaderTick(u8 step);            /* battle loader: Noah battleLoaderTick */
extern void* battleSpriteLoadTempBuffer;                /* battle sprite data (copy of config file 3's sprite data) */
void mechaInitEnvironmentMechaMesh(s32 entryId, u16 flags, void* pData2, void* pData1, s16 tpageX, s16 tpageY, s16 clutX, s16 clutY, SVECTOR* pPosition);
void initMechaForBattle(u32 entity);
extern s16 battleEnvTextureRectX;                  /* battle env texture rect x (Noah: battleEnvTextureRect*) */
extern s16 battleEnvTextureRectY;                  /* ... y */
extern s16 battleEnvTextureRectW;                  /* ... w */
extern s16 battleEnvTextureRectH;                  /* ... h */
void sampleBattleTerrainHeight(SpriteActorCore* core);
extern u8 currentBattleLoaderTransitionEffect;

/* this overlay */
extern s32* battleLoaderTexture;
extern OTag* battleTileEffectOT;                /* tile transition OT */
extern OTag* battleWaveEffectOT;                /* wave transition OT */
extern u8 isBattleWaveEffectMode3;
extern SVECTOR battleWaveTriVertsTopLeft[3];           /* wave triangle, first half */
extern SVECTOR battleWaveTriVertsBottomRight[3];           /* wave triangle, second half */
extern s32 battlePartyFileMapping[14][2];
extern u8 isBattleTileEffectMode4;
extern SVECTOR battleTileShardVertsTopLeft[3];           /* tile triangle, first half */
extern SVECTOR battleTileShardVertsBottomRight[3];           /* tile triangle, second half */
extern s16 battleSpriteX;
extern u8 battleSpriteWidthPerCharacter[12];

void loadBattleSpriteVram(sBattleSpriteConfigs* config);
void createEnemiesBattleSprites(void* config);
void createBattleSpriteActor(u32 entity, s32 visualBufferIndex, s32 animationId);
void setupPlayerSpriteLoadingCommands(LoadingBatchCommand* commands);
void startPlayableCharactersJumpToPosition(void);
void createBattlePlayerSpriteActors(void);
void mainBattleSpriteCallback_phase6(TaskHeader* task);
void mainBattleSpriteCallback_phase5(TaskHeader* task);
void mainBattleSpriteCallback_phase4(TaskHeader* task);
void uploadBattleLoaderTexture(void);
void mainBattleSpriteCallback_phase3(TaskHeader* task);
void mainBattleSpriteCallback_phase2(TaskHeader* task);
void mainBattleSpriteCallback_phase1(TaskHeader* task);
void createBattleSpriteLoadingTaskSub(void* config);
void renderBattleTileEffect(TaskHeader* task);
sBattleTileEffect* initBattleTileEffect(sBattleTileEffect* e);
void battleLoaderUpdateMode1(void);
sBattleTileEffect* createBattleTileEffect(void);
void freeBattleTileEffect(void* p);
void updateBattleTileEffect(TaskHeader* task);
sBattleWaveEffect* initBattleWaveEffect(sBattleWaveEffect* e);

/* The transitions' wide pieces (port/src/game/battle_loader/wide_loader.c):
 * their state, defined here as before (battle_loader/battle_loader.h). */
WideLoader wideLoader;

/* Tile transition update (Noah: MissingCode "tile animation" in battleLoaderUpdateMode1) */
void updateBattleTileEffect(TaskHeader* task) {
    sBattleTileEffect* e = (sBattleTileEffect*)task->m4_data;
    s32 i, j, k;
    SVECTOR unused; /* retail's frame has an unused 8-byte slot */

    e->m38_frameCounter++;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (k = 0; k != 10; k++) {
                sBattleStartEffectSub* p = &e->m3C_tiles[i][j][k];
                POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];
                poly->r0 = addClamp255(poly->r0, -3);
                poly->g0 = addClamp255(poly->g0, -3);
                poly->b0 = addClamp255(poly->b0, -3);
                if (isBattleTileEffectMode4 == 0) {
                    p->m10_position.vz -= 0x40;
                }
            }
        }
    }
    PC_ONLY(pcWideLoaderTileUpdate());
}

void drawBattleTileEffectTask(TaskHeader* task);
void drawBattleTileEffectTask(TaskHeader* task) {
    battleTileEffectOT = characterRenderingOT;
    renderBattleTileEffect(task);
}

/* Tile transition render (Noah: MissingCode "tile rendering" in battleLoaderUpdateMode1) */
void renderBattleTileEffect(TaskHeader* task) {
    sBattleTileEffect* e = (sBattleTileEffect*)task->m4_data;
    s32 ofx, ofy;
    s32 h;
    s32 i, j, k;

    ReadGeomOffset(&ofx, &ofy);
    h = ReadGeomScreen();
    SetGeomOffset(0xA0, 0x70);
    SetGeomScreen(0x200);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (k = 0; k != 10; k++) {
                sBattleStartEffectSub* s = &e->m3C_tiles[i][j][k];
                POLY_FT3* poly = &s->m24_poly[battleBssBlock.m8C84_oddOrEven];
                if (s->m10_position.vz > 0x3F) {
                    MATRIX m;
                    SVECTOR* v;
                    s32 p, flag;
                    createRotationMatrix(&s->m0_rotation, &m);
                    TransMatrix(&m, &s->m10_position);
                    SetRotMatrix(&m);
                    SetTransMatrix(&m);
                    if (i == 0) {
                        v = battleTileShardVertsTopLeft;
                    } else {
                        v = battleTileShardVertsBottomRight;
                    }
                    {
                        s32 depth = RotTransPers3(&v[0], &v[1], &v[2], (s32*)&poly->x0, (s32*)&poly->x1, (s32*)&poly->x2, &p, &flag) >> 6;
                        AddPrim(&battleTileEffectOT[depth], poly);
                    }
                }
            }
        }
    }
    PC_ONLY(pcWideLoaderTileRender(e));
    SetGeomOffset(ofx, ofy);
    SetGeomScreen(h);
}

void freeBattleTileEffect(void* p) {
    DrawSync(0);
    freeHeap(p);
}

void deleteBattleTileEffectTask(TaskHeader* task) {
    registerSpriteCallback2Sub0(task + 1);
    allocateSavePointMeshDataSub0_callback(task);
    clearShapeTransferEntry(task);
}

sBattleTileEffect* createBattleTileEffect(void) {
    sBattleTileEffect* e = allocateHeap(PC_HEAP_OF(sBattleTileEffect, sizeof(sBattleTileEffect)), 1);
    e->m0_updateTask.m4_data = e;
    e->m1C_drawTask.m4_data = e;
    PC_ONLY(pcWideLoaderTileInit());
    return initBattleTileEffect(e);
}

#if VERSION_JP
sBattleTileEffect* initBattleTileEffect(sBattleTileEffect* e) {
    s32 i, j, k, l;
    s32 textureRow;
    s32 u;
    VECTOR unused0;
    SVECTOR unused1;
    MATRIX unused2;

    e->m38_frameCounter = 0;
    SquareRoot0(0x9500);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            textureRow = j;
            for (k = 0; k != 10; k++) {
                sBattleStartEffectSub* p = &e->m3C_tiles[i][j][k];

                p->m0_rotation.vx = 0;
                p->m0_rotation.vy = 0;
                p->m0_rotation.vz = 0;
                if (i == 0) {
                    p->m10_position.vx = (k * 0x10 - 0x4B) * 0x20;
                    p->m10_position.vy = (j * 0x10 - 0x33) * 0x20;
                    p->m10_position.vz = 0x2000;
                } else {
                    p->m10_position.vx = (k * 0x10 - 0x45) * 0x20;
                    p->m10_position.vy = (j * 0x10 - 0x2D) * 0x20;
                    p->m10_position.vz = 0x2000;
                }
                for (l = 0; l != 2; l++) {
                    POLY_FT3* poly = &p->m24_poly[l];
                    u = (k * 0x20) & 0x3F;
                    SetPolyFT3(poly);
                    SetShadeTex(poly, 0);
                    poly->r0 = 0x80;
                    poly->g0 = 0x80;
                    poly->b0 = 0x80;
                    poly->code |= 2;
                    poly->tpage = GetTPage(2, 1, k * 0x20 + 0x2C0, 0x100);
                    if (i == 0) {
                        poly->u0 = u;
                        poly->v0 = textureRow * 0x20;
                        poly->u1 = u + 0x20;
                        poly->v1 = textureRow * 0x20;
                        poly->u2 = u;
                        poly->v2 = textureRow * 0x20 + 0x20;
                    } else {
                        poly->u0 = u + 0x20;
                        poly->v0 = textureRow * 0x20;
                        poly->u1 = u + 0x20;
                        poly->v1 = textureRow * 0x20 + 0x20;
                        poly->u2 = u;
                        poly->v2 = textureRow * 0x20 + 0x20;
                    }
                }
            }
        }
    }
    return e;
}
#else
sBattleTileEffect* initBattleTileEffect(sBattleTileEffect* e) {
    s32 i, j, k, l;
    s32 u, v, u2, v2;
    VECTOR unused0;
    SVECTOR unused1;
    MATRIX unused2;

    e->m38_frameCounter = 0;
    SquareRoot0(0x9500);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (k = 0, v = j << 5; k != 10; k++) {
                sBattleStartEffectSub* p = &e->m3C_tiles[i][j][k];

                p->m0_rotation.vx = 0;
                p->m0_rotation.vy = 0;
                p->m0_rotation.vz = 0;
                if (i == 0) {
                    s32 y = j * 0x200;
                    p->m10_position.vx = (k * 0x10 - 0x4B) * 0x20;
                    p->m10_position.vy = y - 0x660;
                    p->m10_position.vz = 0x2000;
                } else {
                    s32 y = j * 0x200;
                    p->m10_position.vx = (k * 0x10 - 0x45) * 0x20;
                    p->m10_position.vy = y - 0x5A0;
                    p->m10_position.vz = 0x2000;
                }
                for (l = 0; l != 2; l++) {
                    POLY_FT3* poly = &p->m24_poly[l];
                    u = (k * 0x20) & 0x3F;
                    u2 = u + 0x20;
                    v2 = v + 0x20;
                    SetPolyFT3(poly);
                    SetShadeTex(poly, 0);
                    poly->r0 = 0x80;
                    poly->g0 = 0x80;
                    poly->b0 = 0x80;
                    poly->code |= 2;
                    poly->tpage = GetTPage(2, 1, k * 0x20 + 0x2C0, 0x100);
                    if (i == 0) {
                        poly->u0 = u;
                        poly->v0 = v;
                        poly->u1 = u2;
                        poly->v1 = v;
                        poly->u2 = u;
                        poly->v2 = v2;
                    } else {
                        poly->u0 = u2;
                        poly->v0 = v;
                        poly->u1 = u2;
                        poly->v1 = v2;
                        poly->u2 = u;
                        poly->v2 = v2;
                    }
                }
            }
        }
    }
    return e;
}
#endif

/*
 * Enhanced, 60 Hz (battle60, xg-hbc.19.4): the scripted battles' transitions
 * (modes 1-4: the tiles flying at the camera or fading, the wave) run a frame
 * every two vblanks (VSync(2)), as the battle start's shatter
 * (src/battle/b_800B6F0C.c, the same method): the state stays the Original's,
 * and inside the wait, at its first vblank (libetc.c pcVSyncBetween, no
 * stepped-clock time), the picture halfway between the two frames before is
 * drawn into the buffer on display, by the effect's own render into the
 * buffer half that frame no longer needs, from halfway values put in and
 * taken back: the tiles' depth and colour (their colours count down in the
 * per-buffer primitives, so they are put back), the wave's phase, amplitude,
 * brightness and position. Their background stays black (modes 1-4 start it
 * at 0).
 */
#define TILE60_MAIN (2 * 7 * 10)
#define TILE60_ALL (TILE60_MAIN + 2 * 7 * 2 * WIDE_TILE_COLS)
typedef struct {
    s32 vz;
    u8 r, g, b;
} Loader60Tile;
typedef struct {
    s32 brightness, phase, amplitude;
    VECTOR position;
} Loader60Wave;
static Loader60Tile loader60Tiles[3][TILE60_ALL]; /* by frame, mod 3 */
static Loader60Wave loader60Waves[3];
static s32 loader60Frames;
static sBattleTileEffect* loader60Tile;
static sBattleWaveEffect* loader60Wave;
static OTag loader60OT[0x1000];

static sBattleStartEffectSub* loader60TileOf(sBattleTileEffect* e, s32 n) {
    s32 cols = 2 * WIDE_TILE_COLS, c;

    if (n < TILE60_MAIN) {
        return &e->m3C_tiles[n / 70][(n / 10) % 7][n % 10];
    }
    n -= TILE60_MAIN;
    c = n % cols;
    return c < 2 * wideLoader.tileCols ? &wideLoader.tiles[n / (7 * cols)][(n / cols) % 7][c] : NULL;
}

/* After the frame's update and render: what it drew. */
void pcLoader60Record(void) {
    s32 slot = loader60Frames % 3, n;

    if (loader60Tile != NULL) {
        for (n = 0; n < TILE60_ALL; n++) {
            sBattleStartEffectSub* p = loader60TileOf(loader60Tile, n);
            if (p != NULL) {
                POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];
                loader60Tiles[slot][n].vz = p->m10_position.vz;
                loader60Tiles[slot][n].r = poly->r0;
                loader60Tiles[slot][n].g = poly->g0;
                loader60Tiles[slot][n].b = poly->b0;
            }
        }
    }
    if (loader60Wave != NULL) {
        loader60Waves[slot].brightness = loader60Wave->m38_brightness;
        loader60Waves[slot].phase = loader60Wave->m3C_phase;
        loader60Waves[slot].amplitude = loader60Wave->m40_amplitude;
        loader60Waves[slot].position = loader60Wave->m4C_position;
    }
    loader60Frames++;
}

void renderBattleWaveEffect(TaskHeader* task); /* below; called before its definition (clang rejects the implicit int) */

/* Inside the frame's VSync(2), at its first vblank. */
static void loader60Between(void) {
    s32 f = loader60Frames - 1, cur = battleBssBlock.m8C84_oddOrEven, prev = 1 - cur, n;
    static Loader60Tile kept[TILE60_ALL];
    Loader60Wave keptWave;
    OTag* keptOT;
    GteState gte;
    DRAWENV env;

    if (f < 2 || (loader60Tile == NULL && loader60Wave == NULL)) {
        return;
    }
    gteSave(&gte);
    ClearOTagR(loader60OT, 0x1000);
    pcWideStash(1);
    battleBssBlock.m8C84_oddOrEven = prev; /* the half the frame on display used: drawn already */
    if (loader60Tile != NULL) {
        Loader60Tile* a = loader60Tiles[(f - 2) % 3];
        Loader60Tile* b = loader60Tiles[(f - 1) % 3];
        for (n = 0; n < TILE60_ALL; n++) {
            sBattleStartEffectSub* p = loader60TileOf(loader60Tile, n);
            if (p != NULL) {
                POLY_FT3* poly = &p->m24_poly[prev];
                kept[n].vz = p->m10_position.vz;
                kept[n].r = poly->r0;
                kept[n].g = poly->g0;
                kept[n].b = poly->b0;
                p->m10_position.vz = a[n].vz + (b[n].vz - a[n].vz) / 2;
                poly->r0 = (u8)((a[n].r + b[n].r) / 2);
                poly->g0 = (u8)((a[n].g + b[n].g) / 2);
                poly->b0 = (u8)((a[n].b + b[n].b) / 2);
            }
        }
        keptOT = battleTileEffectOT;
        battleTileEffectOT = loader60OT;
        renderBattleTileEffect((TaskHeader*)loader60Tile);
        battleTileEffectOT = keptOT;
        for (n = 0; n < TILE60_ALL; n++) {
            sBattleStartEffectSub* p = loader60TileOf(loader60Tile, n);
            if (p != NULL) {
                p->m10_position.vz = kept[n].vz;
                p->m24_poly[prev].r0 = kept[n].r;
                p->m24_poly[prev].g0 = kept[n].g;
                p->m24_poly[prev].b0 = kept[n].b;
            }
        }
    } else {
        Loader60Wave* a = &loader60Waves[(f - 2) % 3];
        Loader60Wave* b = &loader60Waves[(f - 1) % 3];
        sBattleWaveEffect* e = loader60Wave;
        keptWave.brightness = e->m38_brightness;
        keptWave.phase = e->m3C_phase;
        keptWave.amplitude = e->m40_amplitude;
        keptWave.position = e->m4C_position;
        e->m38_brightness = a->brightness + (b->brightness - a->brightness) / 2;
        e->m3C_phase = a->phase + (b->phase - a->phase) / 2;
        e->m40_amplitude = a->amplitude + (b->amplitude - a->amplitude) / 2;
        e->m4C_position.vx = a->position.vx + (b->position.vx - a->position.vx) / 2;
        e->m4C_position.vy = a->position.vy + (b->position.vy - a->position.vy) / 2;
        e->m4C_position.vz = a->position.vz + (b->position.vz - a->position.vz) / 2;
        keptOT = battleWaveEffectOT;
        battleWaveEffectOT = loader60OT;
        renderBattleWaveEffect((TaskHeader*)e); /* the vertices' depth: recomputed by every render */
        battleWaveEffectOT = keptOT;
        e->m38_brightness = keptWave.brightness;
        e->m3C_phase = keptWave.phase;
        e->m40_amplitude = keptWave.amplitude;
        e->m4C_position = keptWave.position;
    }
    battleBssBlock.m8C84_oddOrEven = cur;
    env = battleBssBlock.mB70_renderStructs[cur].m0_drawEnv;
    PutDrawEnv(&env);
    DrawOTag(&loader60OT[0xFFF]);
    pcWideStash(0);
    gteLoad(&gte);
}

/* The loop's start and end (tile, wave or NULL), and its VSync(2). */
void pcLoader60Begin(sBattleTileEffect* tile, sBattleWaveEffect* wave) {
    loader60Tile = tile;
    loader60Wave = wave;
    loader60Frames = 0;
}

void pcLoader60VSync(void) {
    pcVSyncBetween(pcGameplayBattle60() && (loader60Tile != NULL || loader60Wave != NULL) ? loader60Between : NULL);
    VSync(2);
    pcVSyncBetween(NULL);
}

/* Noah: battleLoaderUpdateMode1 (tile transition while the battle loads) */
void battleLoaderUpdateMode1(void) {
    s32 counter;
    s32 state;
    s32 n;
    u16* buf;
    u16* p;
    RECT r;
    s32 i;
    sBattleTileEffect* e;

    counter = 0x52;
    resetSpriteCallbacks();
    state = 1;
    n = 0;
    buf = allocateHeap(0x30000, 1);
    p = buf;
    r.x = 0;
    r.y = 0;
    r.w = 0x140;
    r.h = 0xE0;
    StoreImage(&r, (u32*)buf);
    DrawSync(0);
    for (i = 0; i != 0x14000; i++) {
        *p++ |= 0x8000;
    }
    r.x = 0x2C0;
    r.y = 0x100;
    r.w = 0x140;
    r.h = 0xE0;
    LoadImage(&r, buf);
    DrawSync(0);
    PC_ONLY(pcWideLoaderCapture());
    freeHeap(buf);
    battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
    ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
    battleBssBlock.m8C84_oddOrEven = 0;
    battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg = 1;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.isbg = 1;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = 0;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = 0;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = 0;
    e = createBattleTileEffect();
    pcLoader60Begin(e, NULL);
    while (counter != 0 || state != 5) {
        if (counter > 0) {
            counter--;
        }
        battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
        battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
        ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
        battleBssBlock.m8C84_oddOrEven = 1 - battleBssBlock.m8C84_oddOrEven;
        battleTileEffectOT = battleBssBlock.m8C54_currentOT;
        if (isCDBusy() == 0) {
            switch (state) {
            case 0:
                break;
            case 2:
                startBattleLoadingDuringEffect2();
                state++;
                break;
            case 1:
            case 3:
            case 4:
                battleLoaderTick(n);
                n++;
                state++;
                break;
            }
        }
        checkSoftReboot();
        STACK_SWITCH(PSX_SCRATCH(0x1F8003FC));
        updateBattleTileEffect((TaskHeader*)e);
        renderBattleTileEffect((TaskHeader*)e);
        STACK_RESTORE();
        pcLoader60Record(); /* Enhanced, 60 Hz (above) */
        DrawSync(0);
        pcLoader60VSync();
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0, -0xC);
        PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);
        PutDrawEnv(&battleBssBlock.m8C50_currentRenderStruct->m0_drawEnv);
        DrawOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF]);
    }
    pcLoader60Begin(NULL, NULL);
    freeBattleTileEffect(e);
    SetDispMask(0);
    waitReadCompletion(0);
    battleLoaderTick(3);
}


void battleLoaderUpdateMode4(void);
void battleLoaderUpdateMode4(void) {
    isBattleTileEffectMode4 = 1;
    battleLoaderUpdateMode1();
}

/* Wave transition update (updateBattleWaveEffect) */
void updateBattleWaveEffect(TaskHeader* task);
void updateBattleWaveEffect(TaskHeader* task) {
    sBattleWaveEffect* e = (sBattleWaveEffect*)task->m4_data;
    s32 i, j, k;
    SVECTOR unused; /* retail's frame has an unused 8-byte slot */

    if (isBattleWaveEffectMode3 != 0) {
        e->m48_speed++;
        e->m3C_phase += 0xA0;
        e->m44_frameCounter++;
        e->m4C_position.vz -= 0x3C;
        if (e->m44_frameCounter > 0x42) {
            e->m38_brightness -= 0x18;
        } else {
            e->m40_amplitude += 0x80;
        }
    } else {
        e->m48_speed += 0xA;
        e->m40_amplitude += 0x600;
        e->m44_frameCounter++;
        e->m4C_position.vz -= e->m48_speed;
        if (e->m44_frameCounter > 0x18) {
            e->m38_brightness -= 0x14;
        }
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
            }
        }
    }
}

void renderBattleWaveEffect(TaskHeader* task) {
    sBattleWaveEffect* e = (sBattleWaveEffect*)task->m4_data;
    s32 ofx, ofy;
    s32 h;
    s32 j, i, k, l;
    s32 r, z;
    s32 amp;
    s32 q;

    ReadGeomOffset(&ofx, &ofy);
    h = ReadGeomScreen();
    SetGeomOffset(0xA0, 0x70);
    SetGeomScreen(0x200);
    {
        MATRIX m;
        s32 p, flag;

        createRotationMatrix(&e->m5C_rotation, &m);
        TransMatrix(&m, &e->m4C_position);
        SetRotMatrix(&m);
        SetTransMatrix(&m);
        for (i = 0; i != 2; i++) {
            for (j = 0; j != 14; j++) {
                for (k = 0; k != 20; k++) {
                    sBattleWaveTriangle* t = &e->m64_triangles[i][j][k];
                    SVECTOR* v = t->m54_vertices;
                    POLY_GT3* poly = &t->m4_poly[battleBssBlock.m8C84_oddOrEven];
                    for (l = 0; l != 3; l++) {
                        if (isBattleWaveEffectMode3) {
                            amp = e->m40_amplitude;
                            q = getAngleCos(e->m3C_phase + t->m6C_distance[l]);
                        } else {
                            amp = e->m40_amplitude;
                            q = getAngleSin(t->m6C_distance[l]);
                        }
                        q *= amp;
                        r = q / 4096;
                        {
                            s32 vz = r >> 2;
                            v[l].vz = vz;
                        }
                        r >>= 7;
                        r = r + e->m38_brightness;
                        if (r < 0) {
                            r = 0;
                        }
                        if (r >= 0x100) {
                            r = 0xFF;
                        }
                        switch (l) {
                        case 0:
                            poly->r0 = poly->g0 = poly->b0 = r;
                            break;
                        case 1:
                            poly->r1 = poly->g1 = poly->b1 = r;
                            break;
                        case 2:
                            poly->r2 = poly->g2 = poly->b2 = r;
                            break;
                        }
                    }
                    z = RotTransPers3(&v[0], &v[1], &v[2],
                                      (s32*)&poly->x0, (s32*)&poly->x1, (s32*)&poly->x2, &p, &flag);
                    z >>= 6;
                    if (!(flag & 0x8000)) {
                        AddPrim(&battleWaveEffectOT[z], poly);
                    }
                }
            }
        }
        PC_ONLY(pcWideLoaderWaveRender(e));
    }
    SetGeomOffset(ofx, ofy);
    SetGeomScreen(h);
}

void freeBattleWaveEffect(void* p) {
    DrawSync(0);
    freeHeap(p);
}

void deleteBattleWaveEffectTask(TaskHeader* task) {
    registerSpriteCallback2Sub0(task + 1);
    allocateSavePointMeshDataSub0_callback(task);
    clearShapeTransferEntry(task);
}

sBattleWaveEffect* createBattleStartEffect(void);
sBattleWaveEffect* createBattleStartEffect(void) {
    sBattleWaveEffect* e = allocateHeap(PC_HEAP_OF(sBattleWaveEffect, sizeof(sBattleWaveEffect)), 1);
    e->m0_updateTask.m4_data = e;
    e->m1C_drawTask.m4_data = e;
    PC_ONLY(pcWideLoaderWaveInit());
    return initBattleWaveEffect(e);
}

sBattleWaveEffect* initBattleWaveEffect(sBattleWaveEffect* e) {
    s32 j;
    s32 i;
    s32 l;
    s32 k;
    VECTOR sq;

    if (isBattleWaveEffectMode3 != 0) {
        e->m44_frameCounter = 0;
        e->m40_amplitude = 0x400;
        e->m38_brightness = 0x80;
        e->m48_speed = 0x40;
        e->m3C_phase = 0x700;
    } else {
        e->m38_brightness = 0x80;
        e->m44_frameCounter = 0;
        e->m40_amplitude = 0;
        e->m48_speed = 0x40;
        e->m3C_phase = 0;
    }
    SquareRoot0(0x9500);
    e->m4C_position.vx = 0;
    e->m4C_position.vy = 0;
    e->m4C_position.vz = 0x2000;
    e->m5C_rotation.vx = 0;
    e->m5C_rotation.vy = 0;
    e->m5C_rotation.vz = 0;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            s32 y = j << 4;

            for (k = 0; k != 20; k++) {
                sBattleWaveTriangle* t = &e->m64_triangles[i][j][k];
                SVECTOR* src;
                s32 v2;

                if (i == 0) {
                    src = battleWaveTriVertsTopLeft;
                } else {
                    src = battleWaveTriVertsBottomRight;
                }
                for (l = 0, v2 = (y - 101) * 16; l != 3; l++) {
                    SVECTOR* v = WAVE_VERTEX(t, l);

                    v->vx = src[l].vx;
                    v->vy = src[l].vy;
                    v->vz = src[l].vz;
                    if (i == 0) {
                        t->m54_vertices[l].vx += (k * 16 - 155) * 16;
                        t->m54_vertices[l].vy += (y - 107) * 16;
                    } else {
                        t->m54_vertices[l].vx += (k * 16 - 149) * 16;
                        t->m54_vertices[l].vy += v2;
                    }
                    v = WAVE_VERTEX(t, l);
                    sq.vx = v->vx;
                    sq.vy = v->vy;
                    sq.vz = v->vz;
                    Square0(&sq, &sq);
                    if (isBattleWaveEffectMode3) {
                        t->m6C_distance[l] = SquareRoot0(sq.vx + sq.vy) * 2;
                    } else {
                        t->m6C_distance[l] = SquareRoot0(sq.vx + sq.vy) * 3 / 5;
                    }
                }
                {
                    s32 u, u2;

                    for (l = 0; l != 2; l++) {
                        POLY_GT3* poly = &t->m4_poly[l];
                        u = (k * 16) & 0x3F;
                        u2 = u + 16;
                        v2 = y + 16;

                        SetPolyGT3(poly);
                        SetShadeTex(poly, 0);
                        poly->r0 = 0x80;
                        poly->g0 = 0x80;
                        poly->b0 = 0x80;
                        poly->r1 = 0x80;
                        poly->g1 = 0x80;
                        poly->b1 = 0x80;
                        poly->r2 = 0x80;
                        poly->g2 = 0x80;
                        poly->b2 = 0x80;
                        poly->code |= 2;
                        poly->tpage = GetTPage(2, 0, k * 16 + 0x2C0, 0x100);
                        if (i == 0) {
                            poly->u0 = u;
                            poly->v0 = y;
                            poly->u1 = u2;
                            poly->v1 = y;
                            poly->u2 = u;
                            /* The nested do/while (0) only weights v2 for the register
                             * allocator (flow counts refs by loop depth): retail gives v2 s3,
                             * ahead of u2 (s4) and l (s5). Cross-jumping merges both copies. */
                            do { do { do { do { do { poly->v2 = v2; } while (0); } while (0); } while (0); } while (0); } while (0);
                        } else {
                            poly->u0 = u2;
                            poly->v0 = y;
                            poly->u1 = u2;
                            poly->v1 = v2;
                            poly->u2 = u;
                            do { do { do { do { do { poly->v2 = v2; } while (0); } while (0); } while (0); } while (0); } while (0);
                        }
                    }
                }
            }
        }
    }
    return e;
}

