/* The GTE's and LIBGTE's saved numbers (gte.c, libgte.c) from a hostile state (system/test/statehostile.h): the
 * registers, the fractional projected vertices (precise[3]) and the matrix stack's depth (matrixStackTop).
 *
 * After each load the fractional vertices are checked and used as gp0.c uses them (subpixel snap and perspective
 * division by z), GTE commands run on whatever registers were loaded, and matrices are pushed and popped. */
#include <math.h>

#include "../gte.c"
#include "../libgte.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

enum { PROJECTED, FULL_STACK, EMPTY_STACK, SITUATIONS };

static void setupScene(void) {
    MATRIX m = {
        {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
        {0, 0, 512},
    };
    SVECTOR v[3] = {{-64, -48, 128, 0}, {80, -32, 192, 0}, {16, 72, 256, 0}};
    InitGeom();
    SetGeomOffset(160, 120);
    SetGeomScreen(512);
    SetRotMatrix(&m);
    SetTransMatrix(&m);
    gtePrecisionEnable(1);
    gte_ldv3(&v[0], &v[1], &v[2]);
    gte_rtpt();
}

static void play(void) {
    precisionStateLoaded();
    matrixStackTop = 0;
    memset(matrixStack, 0, sizeof matrixStack);
    memset(precise, 0, sizeof precise);
    if (situation == EMPTY_STACK) {
        InitGeom();
        gtePrecisionEnable(0);
        return;
    }
    setupScene();
    int pushes = situation == FULL_STACK ? MATRIX_STACK_DEPTH : 3;
    for (int i = 0; i < pushes; i++) PushMatrix();
    EXPECT(precise[0].valid && precise[1].valid && precise[2].valid);
}

static void io(XgState* s) {
    gteStateIo(s);
    libgteStateIo(s);
}

static void ranges(void) {
    EXPECT(matrixStackTop >= 0 && matrixStackTop <= MATRIX_STACK_DEPTH);
    for (int i = 0; i < 3; i++) {
        EXPECT(!precise[i].valid || preciseNear(&precise[i]));
    }
}

/* Use the restored GTE and LIBGTE state as a frame of the game does. */
static void run(void) {
    static const u32 cmds[] = {
        GTE_RTPS, GTE_RTPT, GTE_NCLIP, GTE_AVSZ3, GTE_AVSZ4, GTE_OP(1), GTE_SQR(1),
        GTE_MVMVA(1, 0, 0, 0, 0), GTE_MVMVA(0, 3, 3, 2, 1), GTE_NCS, GTE_NCCS, GTE_NCDS,
        0x0D80420, 0x118043F, 0x0F80416, 0x138041C, 0x0780414, GTE_DPCS, 0x0F8002A,
        0x0680029, GTE_INTPL, GTE_GPF(1), GTE_GPL(1),
    };
    u32 xy[3];
    double area = 0;
    volatile int snapped = 0;

    gtePrecisionEnable(1);
    if (gtePrecisionNclip(&area)) {
        EXPECT(isfinite(area));
    }
    /* Store SXY0..2 so precision.c records precise[0..2], then use them as gp0.c does. */
    for (int i = 0; i < 3; i++) {
        GtePrecise pr;
        gteSwc2(12 + i, &xy[i]);
        if (gtePrecisionLookup(&xy[i], xy[i], &pr)) {
            float fx = (float)(floor(pr.x * 256.0 + 0.5) * (1.0 / 256.0));
            float fy = (float)(floor(pr.y * 256.0 + 0.5) * (1.0 / 256.0));
            float depth = (float)pr.z;
            float q = 4096.0f / depth;
            EXPECT(isfinite(fx) && isfinite(fy) && depth > 0.0f && isfinite(depth) && isfinite(q));
            snapped += (int)floorf(fx) + (int)floorf(fy);
        }
    }
    (void)snapped;

    /* Matrix stack operations: any out-of-range matrixStackTop indexes past matrixStack. */
    PushMatrix();
    PopMatrix();
    PopMatrix();
    PushMatrix();

    /* Run GTE commands on the loaded registers. */
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        gteCommand(cmds[i]);
    }
    SVECTOR rot = {512, 256, 128, 0};
    MATRIX a, b;
    RotMatrixYXZ(&rot, &a);
    VectorNormal(&(VECTOR){100, -200, 300, 0}, &(VECTOR){0});
    MatrixNormal(&a, &b);
    EXPECT(SquareRoot0(1024) == 32);
    ratan2(100, 100);
}

static void loaded(int in) {
    if (!in) return;
    ranges();
    run();
}

int main(void) {
    static const double reals[] = {0.0, -0.0, -1.0, 1e-300, 1e-40, 1e-7, 1e10, 1e300, -1e300, NAN, INFINITY, -INFINITY};
    static const int tops[] = {INT32_MIN, -100, -1, 0, 1, 19, 20, 21, 100, INT32_MAX};

    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        EXPECT(stateSame(io));
        ranges();
        hostileTake(io);
        EXPECT(hostileLoad(io, 0));
        loaded(1);
        for (int i = 0; i < 600; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            loaded(hostileLoad(io, seed));
        }
        /* Targeted mutations of precise[i].x, .y, .z and matrixStackTop. */
        for (int slot = 0; slot < 3; slot++) {
            size_t base = (size_t)slot * sizeof(GtePrecise);
            for (size_t k = 0; k < sizeof reals / sizeof reals[0]; k++) {
                seed = 500000 + (uint64_t)situation * 10000 + (uint64_t)slot * 100 + k;
                loaded(stateWith(io, "precise", base + offsetof(GtePrecise, x), &reals[k], sizeof reals[0]));
                loaded(stateWith(io, "precise", base + offsetof(GtePrecise, y), &reals[k], sizeof reals[0]));
                loaded(stateWith(io, "precise", base + offsetof(GtePrecise, z), &reals[k], sizeof reals[0]));
            }
        }
        for (size_t k = 0; k < sizeof tops / sizeof tops[0]; k++) {
            seed = 800000 + (uint64_t)situation * 100 + k;
            loaded(stateWith(io, "matrixStackTop", 0, &tops[k], sizeof tops[0]));
        }
    }
    printf("gtehostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
