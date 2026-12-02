/* Screen shatter/ripple over 2x14x20 triangles with its own frame loop on a
 * scratch stack (a variant of battle's start effect).
 * gcc-2.7.2-cdk, ASPSX 2.56. */
#include "common.h"
#include "psyq.h"
#include "main/task.h"
#include "main/memory.h"
#include "stack.h"
#include "battle/battle.h"
#include "battle_fx_screen_ripple/battle_fx_screen_ripple.h"
#ifdef PLATFORM_PC
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_game.h"
#endif

/* main */
TaskHeader* allocateTaskPair(s32 size, TaskHeader* owner, void (*update)(TaskHeader*), void (*draw)(TaskHeader*), void (*del)(TaskHeader*));
void registerSpriteCallback2Sub0(TaskHeader* task);
void allocateSavePointMeshDataSub0_callback(TaskHeader* task);
void clearShapeTransferEntry(void* data);
void createRotationMatrix(SVECTOR* rot, MATRIX* m);
s32 getAngleSin(s32); /* sine */
s32 getAngleCos(s32); /* cosine */
s32 addClamp255(s32 value, s32 delta);
void SetPolyGT3(void* p);
extern s16 battleMechaPartyTextureLocations[6];
extern u8* shapeTransfertTableCurrentEntry;
/* this overlay */
extern u8 fxScreenRippleAnimatePhase;           /* 1: the "fly off" variant */
extern SVECTOR fxScreenRippleTriVertsTopLeft[3];
extern SVECTOR fxScreenRippleTriVertsBottomRight[3];
extern OTag* fxScreenRippleOT;        /* ordering table */
Fx08Effect* initFxScreenRipple(Fx08Effect* e);
void fxScreenRipple_update(TaskHeader* task);
void fxScreenRipple_draw(TaskHeader* task);
void freeFxScreenRipple(void* p);
Fx08Effect* createBattleStartEffect(void);
void runFxScreenRippleLoop(void);

#ifdef PLATFORM_PC
/* The wide picture's ripple (port/src/game/battle_fx_screen_ripple/wide_ripple.c):
 * its state, defined here as before (battle_fx_screen_ripple.h). */
WideRipple wideRipple;
#endif

void fxScreenRipple_update(TaskHeader* task) {
    Fx08Effect* e = (Fx08Effect*)task->m4_data;
    s32 i, j, k;
    SVECTOR v;
    s32 phase;

    if (fxScreenRippleAnimatePhase) {
        e->m48_speed++;
        e->m3C_phase = phase = e->m3C_phase + 0x80;
        e->m40_amplitude += 0x40;
        e->m44_frameCounter++;
        e->m4C_translation.vz -= 30;
#if VERSION_JP
        e->m3C_phase = (e->m48_speed >> 2) + phase;
#else
        e->m3C_phase = phase + (e->m48_speed >> 2);
#endif
        if (e->m44_frameCounter > 100) {
            e->m38_brightness -= 4;
        }
    } else {
        e->m48_speed += 10;
        e->m40_amplitude += 0x600;
        e->m44_frameCounter++;
        e->m5C_rotation.vz += 10;
        e->m4C_translation.vz -= e->m48_speed;
        if (e->m44_frameCounter > 24) {
            e->m38_brightness -= 20;
        }
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
            }
        }
    }
}

void fxScreenRipple_draw(TaskHeader* task) {
    Fx08Effect* e = (Fx08Effect*)task->m4_data;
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
        TransMatrix(&m, &e->m4C_translation);
        SetRotMatrix(&m);
        SetTransMatrix(&m);
        for (i = 0; i != 2; i++) {
            for (j = 0; j != 14; j++) {
                for (k = 0; k != 20; k++) {
                    Fx08Triangle* t = &e->m64_triangles[i][j][k];
                    SVECTOR* v = t->m54_vertices;
                    POLY_GT3* poly = &t->m4_poly[battleBssBlock.m8C84_oddOrEven];
                    for (l = 0; l != 3; l++) {
                        if (fxScreenRippleAnimatePhase) {
                            amp = e->m40_amplitude;
                            q = getAngleCos(e->m3C_phase + t->m6C_phase[l]);
                        } else {
                            amp = e->m40_amplitude;
                            q = getAngleSin(t->m6C_phase[l]);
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
                        AddPrim(&fxScreenRippleOT[z], poly);
                    }
                }
            }
        }
        PC_ONLY(pcWideRippleDraw(e));
    }
    SetGeomOffset(ofx, ofy);
    SetGeomScreen(h);
}

void freeFxScreenRipple(void* p) {
    DrawSync(0);
    freeHeap(p);
}

void fxScreenRipple_delete(TaskHeader* task) {
    registerSpriteCallback2Sub0(task + 1);
    allocateSavePointMeshDataSub0_callback(task);
    clearShapeTransferEntry(task);
}

Fx08Effect* createBattleStartEffect(void) {
    Fx08Effect* e = allocateHeap(PC_HEAP_OF(Fx08Effect, sizeof(Fx08Effect)), 1);
    e->m0_updateTask.m4_data = e;
    e->m1C_drawTask.m4_data = e;
    return initFxScreenRipple(e);
}

Fx08Effect* initFxScreenRipple(Fx08Effect* e) {
    s32 j;
    s32 i;
    s32 k;
    s32 l;
    VECTOR sq;

    if (fxScreenRippleAnimatePhase) {
        e->m44_frameCounter = 0;
        e->m38_brightness = 0x80;
        e->m40_amplitude = 0;
        e->m48_speed = 0x40;
    } else {
        e->m38_brightness = 0x80;
        e->m44_frameCounter = 0;
        e->m40_amplitude = 0;
        e->m48_speed = 0x40;
    }
    e->m3C_phase = 0;
    SquareRoot0(0x9500);
    e->m4C_translation.vx = 0;
    e->m4C_translation.vy = 0;
    e->m4C_translation.vz = 0x2000;
    e->m5C_rotation.vx = 0;
    e->m5C_rotation.vy = 0;
    e->m5C_rotation.vz = 0;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            s32 y = j << 4;

            for (k = 0; k != 20; k++) {
                Fx08Triangle* t = &e->m64_triangles[i][j][k];
                SVECTOR* src;
                s32 v2;

                if (i == 0) {
                    src = fxScreenRippleTriVertsTopLeft;
                } else {
                    src = fxScreenRippleTriVertsBottomRight;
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
                    if (fxScreenRippleAnimatePhase) {
                        t->m6C_phase[l] = SquareRoot0(sq.vx + sq.vy) * 2;
                    } else {
                        t->m6C_phase[l] = SquareRoot0(sq.vx + sq.vy) * 3 / 5;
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


void playFxScreenRipple(void) {
    u8* buf = allocateHeap(0x2000, 0);

    STACK_SWITCH(buf + 0x1F00);
    runFxScreenRippleLoop();
    STACK_RESTORE();
    freeHeap(buf);
}

void runFxScreenRippleLoop(void) {
    s32 counter;
    u8 rgb[3];
    s32 x;
    u16* saved0;
    u16* saved1;
    u16* buf;
    u16* p;
    s32 i;
    u8 isbg;
    Fx08Effect* e;
    POLY_F4* poly;

    /* retail keeps x, saved0 and saved1 in stack slots allocated before r */
    (void)&x;
    (void)&saved0;
    (void)&saved1;
    {
    RECT r;
    counter = 0xA4;
    saved0 = allocateHeap(0x8000, 1);
    saved1 = allocateHeap(0x8000, 1);
    r.x = battleMechaPartyTextureLocations[2];
    r.y = battleMechaPartyTextureLocations[3];
    r.w = 0x40;
    r.h = 0x100;
    StoreImage(&r, (u32*)saved0);
    r.x = battleMechaPartyTextureLocations[4];
    r.y = battleMechaPartyTextureLocations[5];
    r.w = 0x40;
    r.h = 0x100;
    StoreImage(&r, (u32*)saved1);
    DrawSync(0);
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
    PC_ONLY(pcWideRippleInit());
    freeHeap(buf);
    battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
    ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
    rgb[0] = battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0;
    rgb[1] = battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0;
    rgb[2] = battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0;
    isbg = battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg;
    battleBssBlock.m8C84_oddOrEven = 0;
    battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.isbg = 0;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = 0;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = 0;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = 0;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = 0;
    e = createBattleStartEffect();
    while (counter != 0) {
        if (counter > 0) {
            counter--;
        }
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0, -0xC);
        battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
        battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
        ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
        battleBssBlock.m8C84_oddOrEven = 1 - battleBssBlock.m8C84_oddOrEven;
        fxScreenRippleOT = battleBssBlock.m8C54_currentOT;
        DrawSync(0);
        VSync(2);
        fxScreenRipple_update((TaskHeader*)e);
        fxScreenRipple_draw((TaskHeader*)e);
        PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);
        PutDrawEnv(&battleBssBlock.m8C50_currentRenderStruct->m0_drawEnv);
        DrawOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF]);
    }
    DrawSync(0);
    VSync(2);
    ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
    DrawSync(0);
    VSync(2);
    r.x = battleMechaPartyTextureLocations[2];
    r.y = battleMechaPartyTextureLocations[3];
    r.w = 0x40;
    r.h = 0x100;
    LoadImage(&r, saved0);
    r.x = battleMechaPartyTextureLocations[4];
    r.y = battleMechaPartyTextureLocations[5];
    r.w = 0x40;
    r.h = 0x100;
    LoadImage(&r, saved1);
    freeHeap(saved0);
    freeHeap(saved1);
    DrawSync(0);
    PC_ONLY(pcWideKeepMargins(0));
    r.x = 0;
    r.y = 0;
    r.w = 0x140;
    r.h = 0x1C0;
    ClearImage(&r, 0, 0, 0);
    DrawSync(0);
    VSync(2);
    poly = (POLY_F4*)shapeTransfertTableCurrentEntry;
    shapeTransfertTableCurrentEntry += sizeof(POLY_F4);
    SetPolyF4(poly);
    poly->r0 = 0;
    poly->g0 = 0;
    poly->b0 = 0;
    poly->x0 = 0;
    poly->y0 = 0;
    poly->x1 = 0x140;
    poly->y1 = 0;
    poly->x2 = 0;
    poly->y2 = 0xF0;
    poly->x3 = 0x140;
    poly->y3 = 0xF0;
    AddPrim(&battleBssBlock.m8C54_currentOT[0xFFE], poly);
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.isbg = isbg;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg = isbg;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = rgb[0];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = rgb[0];
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = rgb[1];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = rgb[1];
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = rgb[2];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = rgb[2];
    freeFxScreenRipple(e);
    }
}
