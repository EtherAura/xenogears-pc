/* The last picture's display and window pixels, including the wide margins. */
#include <math.h>
#include <stdio.h>

#include "../present_map.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static int roundTrip(const PresentMap* m, float dx, float dy) {
    float x, y, backX, backY;

    return presentMapToWindow(m, dx, dy, &x, &y) && presentMapToDisplay(m, x, y, &backX, &backY) &&
           fabsf(backX - dx) < 0.0001f && fabsf(backY - dy) < 0.0001f;
}

int main(void) {
    const PresentMap plain = {{80, 24, 960, 672}, 320, 224, 0, 0};
    const PresentMap wide = {{37, 19, 1040, 768}, 416, 256, 48, 16};
    const PresentMap zoom = {{-47, -21, 1459, 857}, 426, 240, 53, 8};
    const PresentMap empty = {0};
    float x, y;

    CHECK(!presentMapToWindow(&empty, 160, 112, &x, &y));
    CHECK(!presentMapToDisplay(&empty, 0, 0, &x, &y));
    /* (100 + 48) * 2.5 + 37 across, (64 + 16) * 3 + 19 down. */
    CHECK(presentMapToWindow(&wide, 100, 64, &x, &y) && x == 407 && y == 259);
    CHECK(presentMapToDisplay(&wide, 407, 259, &x, &y) && x == 100 && y == 64);
    CHECK(roundTrip(&plain, 160, 112));
    CHECK(roundTrip(&wide, -48, -16));
    CHECK(roundTrip(&wide, 340.5f, 230.75f));
    CHECK(roundTrip(&zoom, 90.25f, 120.5f));

    if (failures) return 1;
    printf("presentmaptest: ok\n");
    return 0;
}
