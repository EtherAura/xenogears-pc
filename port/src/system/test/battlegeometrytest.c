#include "common.h"
#include "psyq.h"

static int checks;
static int failures;
#include "test/check.h"

s32 computeVectorDistance(VECTOR* a, VECTOR* b);
s32 computeSVectorDistance(SVECTOR* a, SVECTOR* b);
void computeDirectionAngles(SVECTOR* a, SVECTOR* b, SVECTOR* out);
void evaluateCurvePoint(s32 seg, s32 row, SVECTOR* v, VECTOR* out);
void drawCurveThroughPoints(s32 n, SVECTOR* pts, void (*draw)(VECTOR*, VECTOR*));

static s32 weights[5 * 8][4] = {
    [0] = {16384}, [1] = {16384}, [2] = {16384}, [3] = {16384},
    [4] = {16384}, [5] = {16384}, [6] = {16384}, [7] = {0, 16384},
    [8] = {2048, 2048, 2048, 2048},
    [32] = {0, 0, 0, 16384}, [33] = {0, 0, 0, 16384},
    [34] = {0, 0, 0, 16384}, [35] = {0, 0, 0, 16384},
    [36] = {0, 0, 0, 16384}, [37] = {0, 0, 0, 16384},
    [38] = {0, 0, 0, 16384}, [39] = {0, 0, 0, 16384},
};
s32 (*pCurveSegmentWeights)[4] = weights;
s32 spriteTrailSegmentIndex;

typedef struct {
    s32 x, y, z;
} XYZ;

static struct {
    XYZ from, to;
} lines[16];
static int lineCount;

static XYZ xyzShort(SVECTOR v) {
    return (XYZ){v.vx, v.vy, v.vz};
}

static void expectXYZ(XYZ got, XYZ want) {
    EXPECTF(got.x == want.x && got.y == want.y && got.z == want.z,
            "got (%d, %d, %d), expected (%d, %d, %d)",
            got.x, got.y, got.z, want.x, want.y, want.z);
}

static void collectLine(VECTOR* from, VECTOR* to) {
    if (lineCount < (int)(sizeof(lines) / sizeof(lines[0]))) {
        lines[lineCount].from = (XYZ){from->vx, from->vy, from->vz};
        lines[lineCount].to = (XYZ){to->vx, to->vy, to->vz};
    }
    lineCount++;
}

static void checkDistances(void) {
    static const struct {
        s16 x, y, z;
        s32 distance;
    } cases[] = {
        {0, 0, 0, 0},
        {-7, 0, 0, 7},
        {-3, 4, -12, 13},
    };
    VECTOR zero = {0};
    SVECTOR shortZero = {0};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        VECTOR point = {cases[i].x, cases[i].y, cases[i].z, 0};
        SVECTOR shortPoint = {cases[i].x, cases[i].y, cases[i].z, 0};
        EXPECT(computeVectorDistance(&point, &zero) == cases[i].distance);
        EXPECT(computeVectorDistance(&zero, &point) == cases[i].distance);
        EXPECT(computeSVectorDistance(&shortPoint, &shortZero) == cases[i].distance);
        EXPECT(computeSVectorDistance(&shortZero, &shortPoint) == cases[i].distance);
    }
}

static void checkAngles(void) {
    static const struct {
        SVECTOR delta;
        XYZ angles;
    } cases[] = {
        {{ 1,  0,  0, 0}, {0,     0,     0}},
        {{ 0,  0,  1, 0}, {0,  1024,     0}},
        {{-1,  0,  0, 0}, {0,  2048,     0}},
        {{ 0,  0, -1, 0}, {0, -1024,     0}},
        {{ 0,  1,  0, 0}, {0,     0,  1024}},
        {{ 0, -1,  0, 0}, {0,     0, -1024}},
    };
    SVECTOR origin = {11, -22, 33, 0};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SVECTOR point = {origin.vx + cases[i].delta.vx, origin.vy + cases[i].delta.vy,
                         origin.vz + cases[i].delta.vz, 0};
        SVECTOR out = {99, 99, 99, 0};
        computeDirectionAngles(&point, &origin, &out);
        expectXYZ(xyzShort(out), cases[i].angles);
    }
}

static void checkSamples(void) {
    SVECTOR points[] = {{-2, 3, 5, 0}, {7, -11, 13, 0}, {17, 19, -23, 0}, {29, -31, 37, 0}};
    SVECTOR fractions[] = {{1, -1, 3, 0}, {1, -1, 3, 0}, {1, -1, 3, 0}, {1, -1, 3, 0}};
    VECTOR out;

    evaluateCurvePoint(0, 0, points, &out);
    expectXYZ((XYZ){out.vx, out.vy, out.vz}, xyzShort(points[0]));
    evaluateCurvePoint(0, 7, points, &out);
    expectXYZ((XYZ){out.vx, out.vy, out.vz}, xyzShort(points[1]));

    // Each GPF12 product shifts (0.5, -0.5, 1.5) to (0, -1, 1) before summation.
    evaluateCurvePoint(1, 0, fractions, &out);
    expectXYZ((XYZ){out.vx, out.vy, out.vz}, (XYZ){0, -1, 1});
}

static void checkTrail(s32 count) {
    SVECTOR points[5] = {
        {-2, 3, 5, 0}, {7, -11, 13, 0}, {17, 19, -23, 0}, {29, -31, 37, 0}, {-41, 43, 47, 0},
    };
    XYZ first = xyzShort(points[0]);
    XYZ second = xyzShort(points[1]);
    XYZ last = count > 0 ? xyzShort(points[count - 1]) : first;
    int expectedCount = count < 2 ? 0 : count == 2 ? 1 : 16;

    spriteTrailSegmentIndex = 99;
    lineCount = 0;
    drawCurveThroughPoints(count, points, collectLine);
    EXPECTF(spriteTrailSegmentIndex == 0, "n=%d, trail index=%d", count, spriteTrailSegmentIndex);
    EXPECTF(lineCount == expectedCount, "n=%d, got %d callbacks, expected %d",
            count, lineCount, expectedCount);
    if (lineCount != expectedCount || count < 2) {
        return;
    }
    if (count == 2) {
        expectXYZ(lines[0].from, first);
        expectXYZ(lines[0].to, second);
        return;
    }

    for (s32 i = count; i < 5; i++) {
        expectXYZ(xyzShort(points[i]), last);
    }
    for (int i = 0; i < 6; i++) {
        expectXYZ(lines[i].from, first);
        expectXYZ(lines[i].to, first);
    }
    expectXYZ(lines[6].from, first);
    expectXYZ(lines[6].to, second);
    expectXYZ(lines[7].from, second);
    expectXYZ(lines[7].to, last);
    for (int i = 8; i < 16; i++) {
        expectXYZ(lines[i].from, last);
        expectXYZ(lines[i].to, last);
    }
}

int main(void) {
    InitGeom();
    checkDistances();
    checkAngles();
    checkSamples();
    for (s32 n = 0; n <= 5; n++) {
        checkTrail(n);
    }

    if (failures == 0) {
        printf("battle geometry: %d checks passed\n", checks);
    }
    return failures != 0;
}
