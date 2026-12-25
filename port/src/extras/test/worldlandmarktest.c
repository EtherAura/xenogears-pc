/* The map viewer's place of a world map landmark (mapsview_place.h): the
 * stored x and z with their signs kept, wrapped into the map, on made-up
 * places. */
#include "mapsview_place.h"

#include <stdio.h>

static int checks, failures;
static int at; /* the case under test */
#define CHECK_CONTEXT fprintf(stderr, "case %d: ", at)
#include "test/check.h"

typedef struct {
    int vx, vz, chunksX, chunksZ;
    int x, z;
} Case;

static const Case cases[] = {
    /* Within the map: as stored. */
    {100, 3000, 16, 16, 100, 3000},
    {20000, 31000, 16, 16, 20000, 31000},
    {0, 0, 16, 16, 0, 0},
    {32767, 32767, 16, 16, 32767, 32767},
    /* Past an edge: from the other one. */
    {5, -16, 16, 16, 5, 32752},
    {-8, 40, 16, 16, 32760, 40},
    {32768, 0, 16, 16, 0, 0},
    {-32768, -1, 16, 16, 0, 32767},
    /* A map that is not square: each axis by its own size. */
    {5000, -1000, 2, 1, 904, 1048},
    /* No size: as stored. */
    {-8, -16, 0, 0, -8, -16},
};

int main(void) {
    for (at = 0; at < (int)(sizeof(cases) / sizeof(cases[0])); at++) {
        const Case* c = &cases[at];
        int x = 0x55555555, z = 0x55555555;
        mapsLandmarkPlace(c->vx, c->vz, c->chunksX, c->chunksZ, &x, &z);
        EXPECTF(x == c->x && z == c->z, "%d, %d on %d x %d chunks is at %d, %d, not %d, %d", c->vx, c->vz, c->chunksX,
                c->chunksZ, x, z, c->x, c->z);
    }
    if (failures) {
        fprintf(stderr, "world map landmarks: %d of %d places failed\n", failures, checks);
        return 1;
    }
    printf("world map landmarks: %d places passed\n", checks);
    return 0;
}
