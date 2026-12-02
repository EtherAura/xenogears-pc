/*
 * JV3 STATUS (round 21, JP variants). US: preset (gcc-2.7.2-cdk, ASPSX 2.56).
 * JP: gcc-2.6.3-psx, ASPSX 2.34, -G0, no divide checks (2.6.0 matches every
 * function except advanceCustomPolyPacket; 2.7.2-psx/cdk do not). Check with
 * work/agents/JV3/t.sh <file> gcc-2.6.3-psx (US via --as, JP explicit flags,
 * -I work/agents/JV3/include, JP symbols from jp_extra_symbols.txt).
 * Every fallback below is now ONE shared body (no #if VERSION_JP needed):
 *   updateBattleStartEffect OK us/jp   drawBattleStartEffectTask OK us/jp   renderBattleStartEffect OK us/jp
 *   createBattleStartEffectTask OK us/jp   createBattleStartEffect OK us/jp   battleStartEffect OK us/jp
 * JP symbols needed: see jp_extra_symbols.txt (pBattleStartEffectOT, battleBssBlock,
 * battleStartShardVertsTopLeft, battleStartShardVertsBottomRight).
 */
/*
 * Battle start effect (Noah battleStartEffect.cpp). 0x800B6F0C-0x800B7C28;
 * gcc-2.7.2-cdk, ASPSX 2.56.
 */
#include "common.h"
#include "psyq.h"
#include "gte.h"
#include "main/memory.h"
#include "main/task.h"
#include "main/filesystem.h"
#include "stack.h"
#include "battle/battle.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_gameplay.h"
#include "pc_arena.h"
#include "pc_game.h"
#include "pc_host.h"

/* main */
extern OTag* characterRenderingOT;
s32 addClamp255(s32 value, s32 delta);
TaskHeader* allocateTaskPair(s32 size, TaskHeader* owner, void (*update)(TaskHeader*), void (*draw)(TaskHeader*), void (*del)(TaskHeader*));
void registerSpriteCallback2Sub0(TaskHeader* task);
void allocateSavePointMeshDataSub0_callback(TaskHeader* task);
void clearShapeTransferEntry(void* data);
void resetSpriteCallbacks(void);
void checkSoftReboot(void);
void startBattleLoadingDuringEffect2(void);
void battleLoaderTick(u8 step);
MATRIX* RotMatrixZYX(SVECTOR* r, MATRIX* m); /* battle loader overlay; Noah: battleLoaderTick */

/* battle */
extern SVECTOR battleStartShardVertsTopLeft[3];
extern SVECTOR battleStartShardVertsBottomRight[3];
extern VECTOR effectGravity;
extern OTag* pBattleStartEffectOT;
sBattleStartEffect* initBattleStartEffect(sBattleStartEffect* e);
void renderBattleStartEffect(TaskHeader* task);
void updateBattleStartEffect(TaskHeader* task);
sBattleStartEffect* createBattleStartEffect(void);
void freeBattleStartEffect(void* p);

/* The wide picture's shards (port/src/game/battle/wide_shatter.c): their
 * state, defined here as before (battle/battle.h). */
WideShatter wideShatter[2];
s32 wideShatterMargin;   /* the next effect's capture */
s32 wideShatterLines[2]; /* and its extra lines above and below */
u32 wideShatterSeed;

void updateBattleStartEffect(TaskHeader* task) {
    sBattleStartEffect* e = (sBattleStartEffect*)task->m4_data;
    s32 i, j, k;
    SVECTOR v;
    s32 fade = pcGameplayDisableBattleFlashes() ? -3 : -6;

    e->m38_frameCounter++;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
                sBattleStartEffectSub* p = &e->m3C_triangleData[i][j][k];
                if (p->m64_delay != 0) {
                    p->m64_delay--;
                } else {
                    POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];
                    poly->r0 = addClamp255(poly->r0, fade);
                    poly->g0 = addClamp255(poly->g0, fade);
                    poly->b0 = addClamp255(poly->b0, fade);
                    v.vx = p->m68_velocity.vx >> 16;
                    v.vy = p->m68_velocity.vy >> 16;
                    v.vz = p->m68_velocity.vz >> 16;
                    p->m10_position.vx += v.vx;
                    p->m10_position.vy += v.vy;
                    p->m10_position.vz += v.vz;
                    p->m0_rotation.vx += p->m8_rotationStep.vx;
                    p->m0_rotation.vy += p->m8_rotationStep.vy;
                    p->m0_rotation.vz += p->m8_rotationStep.vz;
                    p->m68_velocity.vy -= p->m68_velocity.vy / 16;
                    p->m68_velocity.vx -= p->m68_velocity.vx / 16;
                    p->m68_velocity.vz -= p->m68_velocity.vz / 16;
                    p->m68_velocity.vy += p->m78_gravity;
                }
            }
        }
    }
    PC_ONLY(pcWideShatterUpdate(e));
}

void drawBattleStartEffectTask(TaskHeader* task);
void drawBattleStartEffectTask(TaskHeader* task) {
    pBattleStartEffectOT = characterRenderingOT;
    renderBattleStartEffect(task);
}

void renderBattleStartEffect(TaskHeader* task) {
    sBattleStartEffect* e = (sBattleStartEffect*)task->m4_data;
    s32 ofx, ofy;
    s32 h;
    s32 i, j, k;

    ReadGeomOffset(&ofx, &ofy);
    h = ReadGeomScreen();
    SetGeomOffset(0xA0, 0x70);
    SetGeomScreen(0x200);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
                sBattleStartEffectSub* s = &e->m3C_triangleData[i][j][k];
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
                        v = battleStartShardVertsTopLeft;
                    } else {
                        v = battleStartShardVertsBottomRight;
                    }
                    {
                        s32 depth = RotTransPers3(&v[0], &v[1], &v[2], (s32*)&poly->x0, (s32*)&poly->x1, (s32*)&poly->x2, &p, &flag) >> 6;
                        PC_ONLY(pcWideShatterRest(s, poly));
                        AddPrim(&pBattleStartEffectOT[depth], poly);
                    }
                }
            }
        }
    }
    PC_ONLY(pcWideShatterRender(e));
    SetGeomOffset(ofx, ofy);
    SetGeomScreen(h);
}

void freeBattleStartEffect(void* p) {
    DrawSync(0);
    PC_ONLY(pcWideShatterFree(p));
    freeHeap(p);
}

void deleteBattleStartEffectTask(TaskHeader* task) {
    PC_ONLY(pcWideShatterFree(task));
    registerSpriteCallback2Sub0(task + 1);
    allocateSavePointMeshDataSub0_callback(task);
    clearShapeTransferEntry(task);
}

sBattleStartEffect* createBattleStartEffectTask(void);
sBattleStartEffect* createBattleStartEffectTask(void) {
    return initBattleStartEffect((sBattleStartEffect*)allocateTaskPair(PC_HEAP_OF(sBattleStartEffect, sizeof(sBattleStartEffect)), NULL, updateBattleStartEffect, drawBattleStartEffectTask, deleteBattleStartEffectTask));
}

sBattleStartEffect* createBattleStartEffect(void) {
    sBattleStartEffect* e = allocateHeap(PC_HEAP_OF(sBattleStartEffect, sizeof(sBattleStartEffect)), 1);
    e->m0_updateTask.m4_data = e;
    e->m1C_drawTask.m4_data = e;
    return initBattleStartEffect(e);
}

/* Noah: initBattleStartEffect (the screen-shatter triangles). Matching
 * notes: tx is declared in a block around the poly loop (its spill slot must
 * come after the loop-hoisted row values), the SquareRoot0 result gets its
 * own variable, angle += 0x600 is written inside the sum, len - 0x20 goes
 * through a block temp, and l = 0 is set ahead of the u/v values (dbr fills
 * rand's delay slot with it). */
sBattleStartEffect* initBattleStartEffect(sBattleStartEffect* e) {
    s32 base;
    s32 j;
    s32 i;
    s32 k;
    s32 l;
    s32 kx;
    VECTOR sq;
    SVECTOR rot;
    MATRIX m;
    u8 shade = pcGameplayDisableBattleFlashes() ? 0x80 : 0xFF;

    e->m38_frameCounter = 0;
    base = SquareRoot0(0x9500) << 10;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0, kx = 0; k != 20; k++, kx += 16) {
                sBattleStartEffectSub* p = &e->m3C_triangleData[i][j][k];
                s32 jx = j << 4;
                s32 dist, len, angle, angle2, r, r2, r3;
                s32 u, u2, v2;

                p->m0_rotation.vx = 0;
                p->m0_rotation.vy = 0;
                p->m0_rotation.vz = 0;
                if (i == 0) {
                    p->m10_position.vx = (kx - 0x9B) * 32;
                    p->m10_position.vy = j * 0x200 - 0xD60;
                    p->m10_position.vz = 0x4000;
                } else {
                    p->m10_position.vx = (kx - 0x95) * 32;
                    p->m10_position.vy = j * 0x200 - 0xCA0;
                    p->m10_position.vz = 0x4000;
                }
                effectGravity.vz = -0x1F40000;
                {
                    s32 rv = rand();
                    effectGravity.vz += ((rv / 1000) * 1000 - rv) << 16;
                }
                Square0(&p->m10_position, &sq);
                dist = SquareRoot0(sq.vx + sq.vy);
                p->m64_delay = (base / 32 - dist) / 2048;
                p->m64_delay = dist / 1024;
                angle = ratan2(p->m10_position.vy, p->m10_position.vx);
                r = rand();
                angle2 = (angle += 0x600) + r % 1024;
                len = (dist << 11) / base;
                r2 = rand();
                {
                    s32 t = len - 0x20;
                    len = t + r2 % 64;
                }
                rot.vx = 0;
                rot.vy = len;
                rot.vz = angle2;
                RotMatrixZYX(&rot, &m);
                ApplyMatrixLV(&m, &effectGravity, &p->m68_velocity);
                r3 = rand();
                p->m78_gravity = 0x70800 - (r3 % 1600) * 256;
                p->m8_rotationStep.vx = (rand() & 0xFF) - 0x7F;
                p->m8_rotationStep.vy = (rand() & 0xFF) - 0x7F;
                p->m8_rotationStep.vz = (rand() & 0x1FF) - 0xFF;
                {
                    s32 tx = kx;

                    l = 0;
                    u = kx & 0x3F;
                    u2 = u + 0x10;
                    v2 = jx + 0x10;
                    for (; l != 2; l++) {
                        POLY_FT3* poly = &p->m24_poly[l];
                        SetPolyFT3(poly);
                        SetShadeTex(poly, 0);
                        poly->r0 = shade;
                        poly->g0 = shade;
                        poly->b0 = shade;
                        poly->code &= ~2;
                        poly->tpage = GetTPage(2, 1, tx + 0x2C0, 0x100);
                        if (i == 0) {
                            poly->u0 = u;
                            poly->v0 = jx;
                            poly->u1 = u2;
                            poly->v1 = jx;
                            poly->u2 = u;
                            poly->v2 = v2;
                        } else {
                            poly->u0 = u2;
                            poly->v0 = jx;
                            poly->u1 = u2;
                            poly->v1 = v2;
                            poly->u2 = u;
                            poly->v2 = v2;
                        }
                    }
                }
            }
        }
    }
    PC_ONLY(pcWideShatterInit(e));
    return e;
}

/*
 * Enhanced, 60 Hz (battle60, xg-hbc.19.4): the battle start's shatter runs at
 * the native cadence, a frame every two vblanks (VSync(2)), the PS1 showing
 * each picture for two. Its state stays the Original's; between two frames
 * the picture halfway is drawn: inside the VSync(2) wait, once its first
 * vblank has come (libetc.c pcVSyncBetween, PC-only work: no stepped-clock
 * time, GTE put back), into the buffer on display, which the frame after
 * draws over whole. Shown is the frame before last (the frames are double
 * buffered), so what each frame drew is kept for two frames: every shard's
 * position, turn and colour (the margins' columns and the rows above and
 * below too), and the background's
 * level. The frame between draws the halfway position and turn (3D), colour
 * and background; the native frames show on their own vblanks as before.
 */
#define SHATTER60_MAIN (2 * 14 * 20)
#define SHATTER60_COLS (SHATTER60_MAIN + 2 * 14 * 2 * WIDE_SHATTER_COLS)
#define SHATTER60_ALL (SHATTER60_COLS + 2 * 2 * WIDE_SHATTER_ROW_COLS)
typedef struct {
    VECTOR pos;
    SVECTOR rot;
    s32 colour;
} Shatter60Shard;
static Shatter60Shard shatter60[3][SHATTER60_ALL]; /* by frame, mod 3 */
static s32 shatter60Frames;                       /* frames drawn since the effect began */
static sBattleStartEffect* shatter60Effect;
static POLY_FT3 shatter60Polys[SHATTER60_ALL];
static OTag shatter60OT[0x1000];

/* Shard n: the game's, then the margins' columns, then the rows above and
 * below. tri: which triangle; wideX, wideY: its texels' place from the
 * capture's corner; height: how tall in half pixels (32, but for the rows). */
static sBattleStartEffectSub* shatter60Sub(sBattleStartEffect* e, s32 n, s32* tri, s32* wideX, s32* wideY, s32* height) {
    WideShatter* w;
    s32 cols, i, j, c;

    *wideX = *wideY = 0;
    *height = 32;
    if (n < SHATTER60_MAIN) {
        *tri = n / (14 * 20);
        return &e->m3C_triangleData[n / (14 * 20)][(n / 20) % 14][n % 20];
    }
    w = pcWideShatterOf(e);
    if (w == NULL) {
        return NULL;
    }
    if (n >= SHATTER60_COLS) {
        n -= SHATTER60_COLS;
        i = n / (2 * WIDE_SHATTER_ROW_COLS);
        j = (n / WIDE_SHATTER_ROW_COLS) % 2;
        c = n % WIDE_SHATTER_ROW_COLS;
        if (w->lines[j] <= 0 || c >= 20 + 2 * w->cols) {
            return NULL;
        }
        *tri = i;
        *wideX = pcWideShatterRowX(w, c);
        *wideY = j == 0 ? -w->lines[0] : 0xE0;
        *height = pcWideShatterRowHeight(w, j);
        return &w->rows[i][j][c];
    }
    n -= SHATTER60_MAIN;
    cols = 2 * WIDE_SHATTER_COLS;
    i = n / (14 * cols);
    j = (n / cols) % 14;
    c = n % cols;
    if (c >= 2 * w->cols) {
        return NULL;
    }
    *tri = i;
    *wideX = pcWideShatterX(w, c);
    return &w->t[i][j][c];
}

/* After the frame's update and render: what it drew. */
static void shatter60Record(sBattleStartEffect* e) {
    Shatter60Shard* h = shatter60[shatter60Frames % 3];
    s32 n, tri, x, y, lines;

    for (n = 0; n < SHATTER60_ALL; n++) {
        sBattleStartEffectSub* p = shatter60Sub(e, n, &tri, &x, &y, &lines);
        if (p == NULL) {
            continue;
        }
        h[n].pos = p->m10_position;
        h[n].rot = p->m0_rotation;
        h[n].colour = p->m24_poly[battleBssBlock.m8C84_oddOrEven].r0;
    }
    shatter60Frames++;
}

static s16 shatter60Angle(s16 a, s16 b) {
    return (s16)(a + (s16)(b - a) / 2);
}

/* Inside the frame's VSync(2), at its first vblank: the picture halfway
 * between the two frames before it, into the buffer on display. */
static void shatter60Between(void) {
    sBattleStartEffect* e = shatter60Effect;
    s32 f = shatter60Frames - 1; /* the frame just built, not drawn yet */
    Shatter60Shard* a;
    Shatter60Shard* b;
    GteState gte;
    DRAWENV env;
    s32 ofx, ofy, h, n, tri, x, y, lines, k, cur;

    if (e == NULL || f < 2) {
        return;
    }
    a = shatter60[(f - 2) % 3];
    b = shatter60[(f - 1) % 3];
    gteSave(&gte);
    ReadGeomOffset(&ofx, &ofy);
    h = ReadGeomScreen();
    SetGeomOffset(0xA0, 0x70);
    SetGeomScreen(0x200);
    ClearOTagR(shatter60OT, 0x1000);
    pcWideStash(1);
    for (n = 0; n < SHATTER60_ALL; n++) {
        sBattleStartEffectSub* p = shatter60Sub(e, n, &tri, &x, &y, &lines);
        POLY_FT3* poly = &shatter60Polys[n];
        SVECTOR* v;
        SVECTOR rv[3];
        VECTOR pos;
        SVECTOR rot;
        MATRIX m;
        s32 depth, pz, flag, colour;

        if (p == NULL || (n >= SHATTER60_MAIN && pcWideView == 0 && pcVerticalCull == 0)) {
            continue;
        }
        v = tri == 0 ? battleStartShardVertsTopLeft : battleStartShardVertsBottomRight;
        if (lines != 32) {
            /* A row's triangle: the game's, as tall as the row. */
            for (k = 0; k != 3; k++) {
                rv[k] = v[k];
                rv[k].vy = v[k].vy * lines / 32;
            }
            v = rv;
        }
        pos.vx = a[n].pos.vx + (b[n].pos.vx - a[n].pos.vx) / 2;
        pos.vy = a[n].pos.vy + (b[n].pos.vy - a[n].pos.vy) / 2;
        pos.vz = a[n].pos.vz + (b[n].pos.vz - a[n].pos.vz) / 2;
        if (pos.vz <= 0x3F) {
            continue;
        }
        rot.vx = shatter60Angle(a[n].rot.vx, b[n].rot.vx);
        rot.vy = shatter60Angle(a[n].rot.vy, b[n].rot.vy);
        rot.vz = shatter60Angle(a[n].rot.vz, b[n].rot.vz);
        colour = (a[n].colour + b[n].colour) / 2;
        *poly = p->m24_poly[0];
        poly->r0 = poly->g0 = poly->b0 = (u8)colour;
        createRotationMatrix(&rot, &m);
        if (n < SHATTER60_MAIN) {
            TransMatrix(&m, &pos);
            SetRotMatrix(&m);
            SetTransMatrix(&m);
            depth = RotTransPers3(&v[0], &v[1], &v[2], (s32*)&poly->x0, (s32*)&poly->x1, (s32*)&poly->x2, &pz, &flag) >> 6;
            AddPrim(&shatter60OT[depth], poly);
            pcWidePrim(poly, 0, PC_WIDE_HANDLED);
        } else {
            pcWideSetMatrix(&m, &pos);
            depth = pcWideRotTransPers3(&v[0], &v[1], &v[2], &poly->x0, &poly->x1, &poly->x2, &flag) >> 6;
            AddPrim(&shatter60OT[depth], poly);
            pcWidePrimTex2D(poly, 0, PC_WIDE_ONLY, x, y);
        }
        if (a[n].pos.vx == b[n].pos.vx && a[n].pos.vy == b[n].pos.vy && a[n].pos.vz == b[n].pos.vz) {
            /* At rest in both frames: on whole pixels (pcWideShatterRest). */
            gtePrecisionForget(&poly->x0);
            gtePrecisionForget(&poly->x1);
            gtePrecisionForget(&poly->x2);
        }
    }
    /* The background: the frame before last's (its buffer's level, faded
     * after this wait) and the last frame's, halfway. */
    cur = battleBssBlock.m8C84_oddOrEven;
    env = battleBssBlock.mB70_renderStructs[cur].m0_drawEnv;
    env.r0 = (u8)((env.r0 + battleBssBlock.mB70_renderStructs[1 - cur].m0_drawEnv.r0) / 2);
    env.g0 = (u8)((env.g0 + battleBssBlock.mB70_renderStructs[1 - cur].m0_drawEnv.g0) / 2);
    env.b0 = (u8)((env.b0 + battleBssBlock.mB70_renderStructs[1 - cur].m0_drawEnv.b0) / 2);
    PutDrawEnv(&env);
    DrawOTag(&shatter60OT[0xFFF]);
    pcWideStash(0);
    SetGeomOffset(ofx, ofy);
    SetGeomScreen(h);
    gteLoad(&gte);
}

void battleStartEffect(void);
void battleStartEffect(void) {
    s32 counter;
    s32 state;
    s32 n;
    u16* buf;
    u16* p;
    RECT r;
    s32 i;
    sBattleStartEffect* e;

    counter = 0x56;
    resetSpriteCallbacks();
    state = 1;
    n = 0;
    s32 menuMargin = pcArenaUploadMenuShatter();
    if (menuMargin >= 0) {
        pcWideShatterCapture(menuMargin);
    } else {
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
    {
        RECT s = {0, 0, 0x140, 0xE0};
        pcWideShatterCapture(pcWideCaptureMask(&s, 0x2C0, 0x100));
    }
    freeHeap(buf);
    }
    battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
    ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
    battleBssBlock.m8C84_oddOrEven = 0;
    battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg = 1;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.isbg = 1;
    {
        u8 bg = pcGameplayDisableBattleFlashes() ? 0 : 0xFF;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = bg;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = bg;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = bg;
    }
    e = createBattleStartEffect();
    shatter60Effect = e;
    shatter60Frames = 0;
    while (counter != 0 || state != 5) {
        if (counter > 0) {
            counter--;
        }
        battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
        battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
        ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
        battleBssBlock.m8C84_oddOrEven = 1 - battleBssBlock.m8C84_oddOrEven;
        pBattleStartEffectOT = battleBssBlock.m8C54_currentOT;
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
        updateBattleStartEffect((TaskHeader*)e);
        renderBattleStartEffect((TaskHeader*)e);
        STACK_RESTORE();
        shatter60Record(e); /* Enhanced, 60 Hz (above) */
        DrawSync(0);
        pcVSyncBetween(pcGameplayBattle60() ? shatter60Between : NULL);
        VSync(2);
        pcVSyncBetween(NULL);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0, -0xC);
        PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);
        PutDrawEnv(&battleBssBlock.m8C50_currentRenderStruct->m0_drawEnv);
        DrawOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF]);
        PC_ONLY(pcArenaGlassShatterStarted());
    }
    shatter60Effect = NULL;
    freeBattleStartEffect(e);
    SetDispMask(0);
    waitReadCompletion(0);
    battleLoaderTick(3);
}

/* A Battle arena match into Battling from the menu (include/pc_arena.h,
 * port/src/system/arena.c): the menu's picture shatters as a battle's start
 * shatters the field, before Battling sets itself up (battlingMain), so the
 * match opens like a battle instead of with the boot logo. The effect and the
 * loop are battleStartEffect's (its 0x56 frames, the white flash fading behind
 * the shards, the 60 Hz picture between), with nothing loading behind it: the
 * battle's draw environments and this module's effect, which Battling's own
 * memory does not hold. Nothing without the match's menu picture (the kernel
 * then holds no picture either: pcArenaHoldBattleIntro). */
void initBattleDefDrawContext(void);

void pcBattleShatterMenu(void) {
    s32 counter = 0x56;
    sBattleStartEffect* e;
    s32 margin = pcArenaUploadMenuShatter();
    u8 bg = pcGameplayDisableBattleFlashes() ? 0 : 0xFF;
    s32 i;

    if (margin < 0) {
        return;
    }
    pcWideShatterCapture(margin);
    initBattleDefDrawContext();
    battleBssBlock.m8C84_oddOrEven = 0;
    battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
    for (i = 0; i < 2; i++) {
        battleBssBlock.mB70_renderStructs[i].m0_drawEnv.isbg = 1;
        battleBssBlock.mB70_renderStructs[i].m0_drawEnv.r0 = bg;
        battleBssBlock.mB70_renderStructs[i].m0_drawEnv.g0 = bg;
        battleBssBlock.mB70_renderStructs[i].m0_drawEnv.b0 = bg;
    }
    e = createBattleStartEffect();
    shatter60Effect = e;
    shatter60Frames = 0;
    SetDispMask(1); /* the kernel's boot showed no logo to turn it on */
    while (counter != 0) {
        counter--;
        battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
        battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
        ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
        battleBssBlock.m8C84_oddOrEven = 1 - battleBssBlock.m8C84_oddOrEven;
        pBattleStartEffectOT = battleBssBlock.m8C54_currentOT;
        checkSoftReboot();
        STACK_SWITCH(PSX_SCRATCH(0x1F8003FC));
        updateBattleStartEffect((TaskHeader*)e);
        renderBattleStartEffect((TaskHeader*)e);
        STACK_RESTORE();
        shatter60Record(e);
        DrawSync(0);
        pcVSyncBetween(pcGameplayBattle60() ? shatter60Between : NULL);
        VSync(2);
        pcVSyncBetween(NULL);
        {
            DRAWENV* env = &battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv;
            env->r0 = addClamp255(env->r0, -0xC);
            env->g0 = addClamp255(env->g0, -0xC);
            env->b0 = addClamp255(env->b0, -0xC);
        }
        PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);
        PutDrawEnv(&battleBssBlock.m8C50_currentRenderStruct->m0_drawEnv);
        DrawOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF]);
        pcArenaGlassShatterStarted();
    }
    shatter60Effect = NULL;
    freeBattleStartEffect(e); /* the display stays on: Battling never turns it on itself */
}
