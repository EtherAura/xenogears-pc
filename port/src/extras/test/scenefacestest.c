/* The winding of an exported trigger zone (scene_faces.h): both triangles of a
 * made-up zone face up and cover it, whichever corner it starts from. */
#include "scene_faces.h"

#include <stdio.h>

static int checks, failures;
static int first, tri; /* the case under test: the corner listed first, the triangle */
#define CHECK_CONTEXT fprintf(stderr, "from corner %d, triangle %d: ", first, tri)
#include "test/check.h"

typedef struct {
    int x, y, z;
} Point;

static const Point zone[4] = {{0, 7, 0}, {100, 7, 0}, {100, 7, 50}, {0, 7, 50}};

/* A corner of the zone in glTF's axes, as toGltf (mapscene.c) before the scale. */
static Point exported(int corner) {
    const Point* p = &zone[(first + corner) & 3];
    return (Point){p->x, -p->y, -p->z};
}

static Point minus(Point a, Point b) {
    return (Point){a.x - b.x, a.y - b.y, a.z - b.z};
}

static void facesUp(void) {
    for (tri = 0; tri < 2; tri++) {
        Point v0 = exported(xgZoneCorner(tri * 3));
        Point e = minus(exported(xgZoneCorner(tri * 3 + 1)), v0);
        Point f = minus(exported(xgZoneCorner(tri * 3 + 2)), v0);
        int nx = e.y * f.z - e.z * f.y, ny = e.z * f.x - e.x * f.z, nz = e.x * f.y - e.y * f.x;
        EXPECTF(ny == 5000, "the normal's y is %d", ny);
        EXPECTF(nx == 0 && nz == 0, "the normal's x and z are %d and %d", nx, nz);
    }
}

/* Every corner used, and only 0 and 2 (the diagonal) by both triangles. */
static void coversZone(void) {
    int used[2] = {0, 0};
    for (tri = 0; tri < 2; tri++) {
        int a = xgZoneCorner(tri * 3), b = xgZoneCorner(tri * 3 + 1), c = xgZoneCorner(tri * 3 + 2);
        EXPECTF(a != b && b != c && c != a, "corners %d, %d, %d", a, b, c);
        used[tri] = 1 << a | 1 << b | 1 << c;
    }
    EXPECTF((used[0] | used[1]) == 0xF, "corners used: %x and %x", used[0], used[1]);
    EXPECTF((used[0] & used[1]) == (1 << 0 | 1 << 2), "corners used: %x and %x", used[0], used[1]);
}

int main(void) {
    coversZone();
    for (first = 0; first < 2; first++) {
        facesUp();
    }
    if (failures) {
        fprintf(stderr, "scene faces: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("scene faces: %d checks passed\n", checks);
    return 0;
}
