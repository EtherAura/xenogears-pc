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
#ifdef PLATFORM_PC
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_gameplay.h"
#include "pc_arena.h"
#include "pc_game.h"
#endif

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

#ifdef PLATFORM_PC
/* The wide picture's shards (port/src/game/battle/wide_shatter.c): their
 * state, defined here as before (battle/battle.h). */
WideShatter wideShatter[2];
s32 wideShatterMargin;   /* the next effect's capture */
s32 wideShatterLines[2]; /* and its extra lines above and below */
u32 wideShatterSeed;
#endif

void updateBattleStartEffect(TaskHeader* task) {
    sBattleStartEffect* e = (sBattleStartEffect*)task->m4_data;
    s32 i, j, k;
    SVECTOR v;
#ifdef PLATFORM_PC
    s32 fade = pcGameplayDisableBattleFlashes() ? -3 : -6;
#endif

    e->m38_frameCounter++;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
                sBattleStartEffectSub* p = &e->m3C_triangleData[i][j][k];
                if (p->m64_delay != 0) {
                    p->m64_delay--;
                } else {
                    POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];
#ifdef PLATFORM_PC
                    poly->r0 = addClamp255(poly->r0, fade);
                    poly->g0 = addClamp255(poly->g0, fade);
                    poly->b0 = addClamp255(poly->b0, fade);
#else
                    poly->r0 = addClamp255(poly->r0, -6);
                    poly->g0 = addClamp255(poly->g0, -6);
                    poly->b0 = addClamp255(poly->b0, -6);
#endif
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
#ifdef PLATFORM_PC
    u8 shade = pcGameplayDisableBattleFlashes() ? 0x80 : 0xFF;
#endif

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
#ifdef PLATFORM_PC
                        poly->r0 = shade;
                        poly->g0 = shade;
                        poly->b0 = shade;
#else
                        poly->r0 = 0xFF;
                        poly->g0 = 0xFF;
                        poly->b0 = 0xFF;
#endif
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
#ifdef PLATFORM_PC
    s32 menuMargin = pcArenaUploadMenuShatter();
    if (menuMargin >= 0) {
        pcWideShatterCapture(menuMargin);
    } else {
#endif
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
#ifdef PLATFORM_PC
    {
        RECT s = {0, 0, 0x140, 0xE0};
        pcWideShatterCapture(pcWideCaptureMask(&s, 0x2C0, 0x100));
    }
#endif
    freeHeap(buf);
#ifdef PLATFORM_PC
    }
#endif
    battleBssBlock.m8C50_currentRenderStruct = (battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0]) ? &battleBssBlock.mB70_renderStructs[1] : &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.m8C54_currentOT = battleBssBlock.m8C50_currentRenderStruct->m70_ot;
    ClearOTagR(battleBssBlock.m8C54_currentOT, 0x1000);
    battleBssBlock.m8C84_oddOrEven = 0;
    battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.isbg = 1;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.isbg = 1;
#ifdef PLATFORM_PC
    {
        u8 bg = pcGameplayDisableBattleFlashes() ? 0 : 0xFF;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = bg;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = bg;
        battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = bg;
        battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = bg;
    }
#else
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.r0 = 0xFF;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.r0 = 0xFF;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.g0 = 0xFF;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.g0 = 0xFF;
    battleBssBlock.mB70_renderStructs[0].m0_drawEnv.b0 = 0xFF;
    battleBssBlock.mB70_renderStructs[1].m0_drawEnv.b0 = 0xFF;
#endif
    e = createBattleStartEffect();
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
        DrawSync(0);
        VSync(2);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.r0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.g0, -0xC);
        battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0 = addClamp255(battleBssBlock.mB70_renderStructs[battleBssBlock.m8C84_oddOrEven].m0_drawEnv.b0, -0xC);
        PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);
        PutDrawEnv(&battleBssBlock.m8C50_currentRenderStruct->m0_drawEnv);
        DrawOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF]);
        PC_ONLY(pcArenaGlassShatterStarted());
    }
    freeBattleStartEffect(e);
    SetDispMask(0);
    waitReadCompletion(0);
    battleLoaderTick(3);
}

#ifdef PLATFORM_PC
/* A Battle arena match into Battling from the menu (include/pc_arena.h,
 * port/src/system/arena.c): the menu's picture shatters as a battle's start
 * shatters the field, before Battling sets itself up (battlingMain), so the
 * match opens like a battle instead of with the boot logo. The effect and the
 * loop are battleStartEffect's (its 0x56 frames, the white flash fading behind
 * the shards), with nothing loading behind it: the battle's draw environments
 * and this module's effect, which Battling's own memory does not hold. Nothing
 * without the match's menu picture (the kernel then holds no picture either:
 * pcArenaHoldBattleIntro). */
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
        DrawSync(0);
        VSync(2);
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
    freeBattleStartEffect(e); /* the display stays on: Battling never turns it on itself */
}
#endif
