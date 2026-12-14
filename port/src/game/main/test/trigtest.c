/* The sine/cosine table readers (trig.c: getAngleCos, getAngleSin, createRotationMatrix) on a hand-built table, and
 * misc.c's clearMemoryRange and setBattlingMainTaskIndex. The table here is synthetic: a few entries with values
 * picked so that each check tells the first half from the second and shows the 0xFFF mask; nothing from the disc. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "psyq.h"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* What trig.c and misc.c link against. */
s16 rcossin_tbl[0x1000 * 2];
s32 battlingMainTaskIndex;
void logToScreen(const char* fmt, ...) { (void)fmt; }

MATRIX* createRotationMatrix(SVECTOR* r, MATRIX* m);
s32 getAngleCos(s32 angle);
s32 getAngleSin(s32 angle);
void clearMemoryRange(uptr start, uptr end);
void setBattlingMainTaskIndex(s32 index);

/* Entry i is {first half, second half} = rcossin_tbl[2i], rcossin_tbl[2i + 1]. */
static void entry(int i, s16 first, s16 second) {
    rcossin_tbl[i * 2] = first;
    rcossin_tbl[i * 2 + 1] = second;
}

static void buildTable(void) {
    int i;
    /* every other entry a value no check expects */
    for (i = 0; i < 0x2000; i++) rcossin_tbl[i] = (s16)0x7A5A;
    entry(0, 0, 4096);
    entry(0x400, 4096, 0);    /* a quarter turn */
    entry(0xFFF, -11, 4095);
    entry(1, 6, 4094);
    entry(0x123, 1111, 3943); /* non-round values, for the rounding case */
}

static void wraps(void) {
    static const s32 zeros[] = { 0, 0x1000, -0x1000, 0x2000, -0x2000, 0x7FFFF000 };
    unsigned i;
    for (i = 0; i < sizeof(zeros) / sizeof(zeros[0]); i++) {
        CHECK(getAngleCos(zeros[i]) == 0);
        CHECK(getAngleSin(zeros[i]) == 4096);
    }
    CHECK(getAngleCos(-1) == -11);
    CHECK(getAngleSin(-1) == 4095);
    CHECK(getAngleCos(0x1FFF) == -11);
    CHECK(getAngleSin(0x1FFF) == 4095);
    CHECK(getAngleCos(0x1123) == 1111);
    CHECK(getAngleSin(0x1123) == 3943);
    CHECK(getAngleCos(-0x1000 + 1) == 6);
    CHECK(getAngleSin(-0x1000 + 1) == 4094);
    CHECK(getAngleCos(0x1400) == 4096);
    CHECK(getAngleSin(0x1400) == 0);
}

static void halves(void) {
    static const s32 angles[] = { 0, 1, 0x123, 0x400, 0xFFF, 0x1001, -0xC00 };
    unsigned i;
    for (i = 0; i < sizeof(angles) / sizeof(angles[0]); i++) {
        s32 a = angles[i];
        /* getAngleCos reads the first half (rcossin_tbl's sine) and getAngleSin the second: swapped names */
        CHECK(getAngleCos(a) == rcossin_tbl[(a & 0xFFF) * 2]);
        CHECK(getAngleSin(a) == rcossin_tbl[(a & 0xFFF) * 2 + 1]);
    }
    CHECK(getAngleCos(1) == 6 && getAngleSin(1) == 4094);
    CHECK(getAngleCos(0x123) == 1111 && getAngleSin(0x123) == 3943);
    /* an entry the builder left alone */
    CHECK(getAngleCos(0x200) == 0x7A5A && getAngleSin(0x200) == 0x7A5A);
}

static int matrixIs(const MATRIX* m, const s16 want[3][3]) {
    int i, j;
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            if (m->m[i][j] != want[i][j]) {
                fprintf(stderr, "  m[%d][%d] = %d, want %d\n", i, j, m->m[i][j], want[i][j]);
                return 0;
            }
        }
    }
    return 1;
}

static MATRIX* rotation(s16 vx, s16 vy, s16 vz, MATRIX* m) {
    SVECTOR r;
    memset(&r, 0, sizeof(r));
    r.vx = vx;
    r.vy = vy;
    r.vz = vz;
    memset(m, 0x5C, sizeof(*m));
    return createRotationMatrix(&r, m);
}

static void matrices(void) {
    static const s16 identity[3][3] = { { 4096, 0, 0 }, { 0, 4096, 0 }, { 0, 0, 4096 } };
    /* Each from trig.c's formula with the table above, worked by hand. */
    static const s16 aboutX[3][3] = { { 4096, 0, 0 }, { 0, 0, -4096 }, { 0, 4096, 0 } };
    static const s16 aboutY[3][3] = { { 0, 0, 4096 }, { 0, 4096, 0 }, { -4096, 0, 0 } };
    static const s16 aboutZ[3][3] = { { 0, -4096, 0 }, { 4096, 0, 0 }, { 0, 0, 4096 } };
    /* All three angles 0x123 (s = 1111, c = 3943). The arithmetic shift rounds toward minus infinity:
     * -(s * c) >> 12 = -4380673 >> 12 = -1070 (truncation, or negating after the shift, gives -1069);
     * a = (c * -s) >> 12 = -1070, b = (s * -s) >> 12 = -1234321 >> 12 = -302;
     * m10 = 1069 - (-1188770 >> 12 = -291) = 1360, m11 = 3795 + (-335522 >> 12 = -82) = 3713,
     * m20 = (-4219010 >> 12 = -1031) + 301 = -730, m21 = 1069 - (-1190786 >> 12 = -291) = 1360. */
    static const s16 rounded[3][3] = { { 3795, -1070, 1111 }, { 1360, 3713, -1070 }, { -730, 1360, 3795 } };
    MATRIX m;
    MATRIX before;

    CHECK(rotation(0, 0, 0, &m) == &m);
    CHECK(matrixIs(&m, identity));
    /* the translation is not written */
    memset(&before, 0x5C, sizeof(before));
    CHECK(memcmp(m.t, before.t, sizeof(m.t)) == 0);
    /* whole turns are angle 0 */
    CHECK(rotation(0x1000, -0x1000, 0x2000, &m) == &m);
    CHECK(matrixIs(&m, identity));

    CHECK(rotation(0x400, 0, 0, &m) == &m);
    CHECK(matrixIs(&m, aboutX));
    CHECK(rotation(0, 0x400, 0, &m) == &m);
    CHECK(matrixIs(&m, aboutY));
    CHECK(rotation(0, 0, 0x400, &m) == &m);
    CHECK(matrixIs(&m, aboutZ));
    /* the same quarter turns through the mask */
    rotation(0x1400, 0, 0, &m);
    CHECK(matrixIs(&m, aboutX));
    rotation(0, -0xC00, 0, &m);
    CHECK(matrixIs(&m, aboutY));

    rotation(0x123, 0x123, 0x123, &m);
    CHECK(matrixIs(&m, rounded));
}

#define GUARD 0xA5C3E1F7u

static void fill(u32* a, int n) {
    int i;
    for (i = 0; i < n; i++) a[i] = GUARD ^ (u32)i;
}

static void clears(void) {
    u32 a[8];
    int i;

    /* start == end: nothing */
    fill(a, 8);
    clearMemoryRange((uptr)&a[3], (uptr)&a[3]);
    for (i = 0; i < 8; i++) CHECK(a[i] == (GUARD ^ (u32)i));

    /* start + 1 through end inclusive; the start word is kept */
    fill(a, 8);
    clearMemoryRange((uptr)&a[1], (uptr)&a[4]);
    CHECK(a[0] == (GUARD ^ 0u));
    CHECK(a[1] == (GUARD ^ 1u));
    CHECK(a[2] == 0 && a[3] == 0 && a[4] == 0);
    for (i = 5; i < 8; i++) CHECK(a[i] == (GUARD ^ (u32)i));

    /* one word */
    fill(a, 8);
    clearMemoryRange((uptr)&a[5], (uptr)&a[6]);
    for (i = 0; i < 8; i++) CHECK(a[i] == (i == 6 ? 0u : (GUARD ^ (u32)i)));
}

static void taskIndex(void) {
    battlingMainTaskIndex = -1;
    setBattlingMainTaskIndex(7);
    CHECK(battlingMainTaskIndex == 7);
    setBattlingMainTaskIndex(0);
    CHECK(battlingMainTaskIndex == 0);
}

int main(void) {
    buildTable();
    wraps();
    halves();
    matrices();
    clears();
    taskIndex();
    printf("trigtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
