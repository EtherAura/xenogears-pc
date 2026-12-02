/*
 * The GTE (gte.c) and LIBGTE (libgte.c) against results measured in the Beetle
 * PSX core, the port's accuracy reference, run as a black box: gte_vectors.inc,
 * written by tools/beetle_gte.py from workloads of our own.
 *
 *   commands  every GTE command with each sf/lm combination, MVMVA in all 256
 *             forms, and a write of each data and control register, each from a
 *             loaded register file; all 64 registers read back (swc2 and mfc2 for
 *             the data registers, cfc2 for the control ones). The FLAG register
 *             is compared in every case, and the commands' expected results set
 *             each of its bits 12-31 somewhere.
 *   library   calls of the retail LIBGTE with random arguments, in the order they
 *             ran: the return value, every argument buffer and the 64 registers
 *             after each call.
 *
 * The replay issues the workloads' register traffic in the same order (ctc2 for
 * the control registers, then lwc2 for the data registers that are not derived).
 */

#include "gte_pc.h"
#include "psyq.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;
static const char* where = "";
static int item = -1;
#define CHECK_CONTEXT (item >= 0 ? fprintf(stderr, "%s %d: ", where, item) : 0)
#include "../../test/check.h" /* no port/src on this test's include path */

#include "gte_vectors.inc"

/* libgte.c's functions that include/psyq.h does not declare. */
void SetDQA(s32 iDqa);
void SetDQB(s32 iDqb);
void SetFarColor(s32 r, s32 g, s32 b);
void SetFogNearFar(s32 a, s32 b, s32 h);
MATRIX* MulMatrix2(MATRIX* m0, MATRIX* m1);
MATRIX* MatrixNormal(MATRIX* m, MATRIX* n);
void RotMatrixX(s32 r, MATRIX* m);
MATRIX* RotMatrixY(s32 r, MATRIX* m);
MATRIX* RotMatrixZYX(SVECTOR* r, MATRIX* m);
VECTOR* ApplyRotMatrix(SVECTOR* v0, VECTOR* v1);
VECTOR* ApplyRotMatrixLV(VECTOR* v0, VECTOR* v1);
s32 RotTrans(SVECTOR* v0, VECTOR* v1, s32* flag);
s32 RotAverageNclip4(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, SVECTOR* v3, s32* sxy0, s32* sxy1, s32* sxy2,
                     s32* sxy3, s32* p, s32* otz, s32* flag);
void LoadAverageShort12(SVECTOR* v0, SVECTOR* v1, s32 p0, s32 p1, SVECTOR* v2);
void NormalColorCol3(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, CVECTOR* v3, CVECTOR* v4, CVECTOR* v5, CVECTOR* v6);

enum { RET_NONE, RET_INT, RET_PTR };

/* Calls LIBGTE function n with argument words a (buffers as host pointers). */
static int call(const char* n, const uintptr_t* a, uintptr_t* ret) {
#define P(i) ((void*)a[i])
#define S(i) ((s32)(u32)a[i])
#define INT(f, args)                                                                                                   \
    if (!strcmp(n, #f)) {                                                                                              \
        *ret = (u32)f args;                                                                                            \
        return RET_INT;                                                                                                \
    }
#define PTR(f, args)                                                                                                   \
    if (!strcmp(n, #f)) {                                                                                              \
        *ret = (uintptr_t)f args;                                                                                      \
        return RET_PTR;                                                                                                \
    }
#define NONE(f, args)                                                                                                  \
    if (!strcmp(n, #f)) {                                                                                              \
        f args;                                                                                                        \
        return RET_NONE;                                                                                               \
    }
    *ret = 0;
    PTR(ApplyMatrix, (P(0), P(1), P(2)))
    PTR(ApplyMatrixLV, (P(0), P(1), P(2)))
    PTR(ApplyMatrixSV, (P(0), P(1), P(2)))
    /* The PS1's ApplyRotMatrix and MatrixNormal return none of their arguments (measured: v0
     * is left 0, or a sum of the normalisation); no game code reads either result. */
    NONE(ApplyRotMatrix, (P(0), P(1)))
    PTR(ApplyRotMatrixLV, (P(0), P(1)))
    PTR(CompMatrix, (P(0), P(1), P(2)))
    NONE(InitGeom, ())
    NONE(LoadAverageShort12, (P(0), P(1), S(2), S(3), P(4)))
    NONE(MatrixNormal, (P(0), P(1)))
    PTR(MulMatrix, (P(0), P(1)))
    PTR(MulMatrix0, (P(0), P(1), P(2)))
    PTR(MulMatrix2, (P(0), P(1)))
    INT(NormalClip, (S(0), S(1), S(2)))
    NONE(NormalColor, (P(0), P(1)))
    NONE(NormalColor3, (P(0), P(1), P(2), P(3), P(4), P(5)))
    NONE(NormalColorCol, (P(0), P(1), P(2)))
    NONE(NormalColorCol3, (P(0), P(1), P(2), P(3), P(4), P(5), P(6)))
    NONE(OuterProduct0, (P(0), P(1), P(2)))
    NONE(OuterProduct12, (P(0), P(1), P(2)))
    NONE(PopMatrix, ())
    NONE(PushMatrix, ())
    NONE(ReadGeomOffset, (P(0), P(1)))
    INT(ReadGeomScreen, ())
    INT(RotAverage4, (P(0), P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9)))
    INT(RotAverageNclip4, (P(0), P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9), P(10)))
    NONE(RotMatrixX, (S(0), P(1)))
    PTR(RotMatrixY, (S(0), P(1)))
    PTR(RotMatrixYXZ, (P(0), P(1)))
    NONE(RotMatrixZ, (S(0), P(1)))
    PTR(RotMatrixZYX, (P(0), P(1)))
    INT(RotTrans, (P(0), P(1), P(2)))
    INT(RotTransPers, (P(0), P(1), P(2), P(3)))
    INT(RotTransPers3, (P(0), P(1), P(2), P(3), P(4), P(5), P(6), P(7)))
    INT(RotTransPers4, (P(0), P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9)))
    NONE(RotTransSV, (P(0), P(1), P(2)))
    PTR(ScaleMatrix, (P(0), P(1)))
    PTR(ScaleMatrixL, (P(0), P(1)))
    NONE(SetBackColor, (S(0), S(1), S(2)))
    NONE(SetColorMatrix, (P(0)))
    NONE(SetDQA, (S(0)))
    NONE(SetDQB, (S(0)))
    NONE(SetFarColor, (S(0), S(1), S(2)))
    NONE(SetFogNearFar, (S(0), S(1), S(2)))
    NONE(SetGeomOffset, (S(0), S(1)))
    NONE(SetGeomScreen, (S(0)))
    NONE(SetLightMatrix, (P(0)))
    PTR(SetMulMatrix, (P(0), P(1)))
    NONE(SetRotMatrix, (P(0)))
    NONE(SetTransMatrix, (P(0)))
    NONE(Square0, (P(0), P(1)))
    INT(SquareRoot0, (S(0)))
    PTR(TransMatrix, (P(0), P(1)))
    PTR(TransposeMatrix, (P(0), P(1)))
    INT(VectorNormal, (P(0), P(1)))
    NONE(VectorNormalS, (P(0), P(1)))
    NONE(VectorNormalSS, (P(0), P(1)))
    INT(ratan2, (S(0), S(1)))
    return -1;
#undef P
#undef S
#undef INT
#undef PTR
#undef NONE
}

static int derived(int reg) {
    return reg == 15 || reg == 28 || reg == 29 || reg == 31;
}

/* A register file as the workloads load it: control registers, then data registers. */
static void load(const u32 file[64]) {
    for (int i = 0; i < 32; i++) {
        gteCtc2(i, file[32 + i]);
    }
    for (int i = 0; i < 32; i++) {
        if (!derived(i)) {
            gteLwc2(i, &file[i]);
        }
    }
}

static void readBack(u32 out[64]) {
    for (int i = 0; i < 32; i++) {
        gteSwc2(i, &out[i]);
    }
    for (int i = 0; i < 32; i++) {
        out[32 + i] = gteCfc2(i);
    }
}

/* out = from with the change list at s applied; returns what follows it. */
static const u32* applyChanges(const u32* s, const u32 from[64], u32 out[64]) {
    u64 mask = s[0] | (u64)s[1] << 32;
    s += 2;
    memcpy(out, from, 64 * sizeof(u32));
    for (int i = 0; i < 64; i++) {
        if (mask >> i & 1) {
            out[i] = *s++;
        }
    }
    return s;
}

static int compareRegisters(const u32 expected[64], const u32 got[64], int mfc2) {
    int bad = 0;
    for (int i = 0; i < 64; i++) {
        EXPECTF(got[i] == expected[i], "%s %d: %08X, measured %08X", i < 32 ? "data" : "control", i & 31, got[i],
                expected[i]);
        bad += got[i] != expected[i];
    }
    for (int i = 0; mfc2 && i < 32; i++) {
        u32 v = gteMfc2(i);
        EXPECTF(v == expected[i], "mfc2 %d: %08X, measured %08X", i, v, expected[i]);
        bad += v != expected[i];
    }
    return bad;
}

static u32 base[GTEV_FILES][64];

static int commandCases(void) {
    u32 got[64], expected[64];
    u32 flags = 0;
    u64 numbers = 0;
    int commands = 0, bad = 0;
    const u32* s = gtevCases;
    where = "case";
    for (item = 0; item < GTEV_CASES; item++) {
        u32 head = *s++, value = *s++;
        int op = head & 0x3FF, file = head >> 10 & 0x3F;
        CHECK(op < GTEV_OPS && file < GTEV_FILES);
        u32 kind = gtevOps[op] >> 28, word = gtevOps[op] & 0x0FFFFFFF;
        s = applyChanges(s, base[file], expected);
        load(gtevFiles[file]);
        if (kind == 1) {
            gteCommand(word);
            flags |= expected[32 + 31];
            numbers |= 1ull << (word & 0x3F);
            commands++;
        } else if (kind == 2) {
            gteMtc2(word, value);
        } else if (kind == 3) {
            gteCtc2(word, value);
        }
        readBack(got);
        if (compareRegisters(expected, got, 1)) {
            fprintf(stderr, "  (case %d: %s %07X, file %d, value %08X)\n", item,
                    kind == 0 ? "none" : kind == 1 ? "command" : kind == 2 ? "mtc2" : "ctc2", word, file, value);
            bad++;
        }
    }
    item = -1;
    CHECK(s == gtevCases + sizeof gtevCases / sizeof gtevCases[0]);
    /* What the sample covers: the 22 command numbers, every FLAG bit that can be set. */
    CHECK(__builtin_popcountll(numbers) == 22);
    CHECK((flags & 0xFFFFF000u) == 0xFFFFF000u);
    printf("GTE commands: %d cases (%d commands), %d differ\n", GTEV_CASES, commands, bad);
    return 0;
}

static int libraryCalls(void) {
    static u32 buffers[12][8];
    u32 after[12][8], got[64], expected[64], before[64];
    uintptr_t argv[12];
    int bad = 0, haveBefore = 0;
    const u32* s = gtevCalls;
    where = "call";
    for (item = 0; item < GTEV_CALLS; item++) {
        u32 head = *s++, bufferMask = *s++;
        int fn = head & 0xFF, file = (head >> 8 & 0xFF) - 1, argc = head >> 16 & 0xF;
        int returnsArg = head >> 20 & 1, retArg = head >> 24 & 0xF;
        CHECK(fn < GTEV_FUNCTIONS && file < GTEV_FILES && argc <= 12);
        for (int i = 0; i < argc; i++) {
            if (bufferMask >> i & 1) {
                memcpy(buffers[i], s, sizeof buffers[i]);
                memcpy(after[i], s, sizeof after[i]);
                s += 8;
                u32 changed = *s++;
                for (int j = 0; j < 8; j++) {
                    if (changed >> j & 1) {
                        after[i][j] = *s++;
                    }
                }
                argv[i] = (uintptr_t)buffers[i];
            } else {
                argv[i] = *s++;
            }
        }
        u32 v0 = *s++;
        if (file >= 0) {
            load(gtevFiles[file]);
            memcpy(before, base[file], sizeof before);
        } else {
            CHECK(haveBefore);
        }
        s = applyChanges(s, before, expected);
        uintptr_t ret;
        int kind = call(gtevFunctions[fn], argv, &ret);
        CHECK(kind >= 0); /* a function this test does not know */
        readBack(got);
        int wrong = compareRegisters(expected, got, 0);
        for (int i = 0; i < argc; i++) {
            for (int j = 0; (bufferMask >> i & 1) && j < 8; j++) {
                EXPECTF(buffers[i][j] == after[i][j], "argument %d word %d: %08X, measured %08X", i, j,
                        buffers[i][j], after[i][j]);
                wrong += buffers[i][j] != after[i][j];
            }
        }
        if (kind == RET_INT) {
            EXPECTF((u32)ret == v0, "returned %08X, measured %08X", (u32)ret, v0);
            wrong += (u32)ret != v0;
        } else if (kind == RET_PTR) {
            EXPECTF(returnsArg && ret == argv[retArg], "returned %p, not the argument the PS1 returned (%d)",
                    (void*)ret, returnsArg ? retArg : -1);
            wrong += !(returnsArg && ret == argv[retArg]);
        }
        if (wrong) {
            fprintf(stderr, "  (call %d: %s, file %d)\n", item, gtevFunctions[fn], file);
            bad++;
        }
        memcpy(before, expected, sizeof before);
        haveBefore = 1;
    }
    item = -1;
    CHECK(s == gtevCalls + sizeof gtevCalls / sizeof gtevCalls[0]);
    printf("LIBGTE: %d calls of %d functions, %d differ\n", GTEV_CALLS, GTEV_FUNCTIONS, bad);
    return 0;
}

int main(void) {
    GteState zero = {0};
    gteLoad(&zero);
    const u32* s = gtevBaseChanges;
    for (int f = 0; f < GTEV_FILES; f++) {
        s = applyChanges(s, gtevFiles[f], base[f]);
    }
    CHECK(s == gtevBaseChanges + sizeof gtevBaseChanges / sizeof gtevBaseChanges[0]);
    if (commandCases() || libraryCalls()) {
        return 1;
    }
    printf("GTE vectors: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
