/* The local player's triangle in window pixels, including a wide and a cropped picture. */
#include <stdio.h>

#include "../minigame_mark.h"
#include "gpu/present_map.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static void checkMark(MinigameMark m, float mid, float tip, float sx, float sy) {
    CHECK(m.tip.x == mid && m.tip.y == tip);
    CHECK(m.left.x == mid - 3 * sx && m.right.x == mid + 3 * sx);
    CHECK(m.left.y == tip - 5 * sy && m.right.y == m.left.y);
}

int main(void) {
    const int plain[] = {0, 0, 320, 224};
    const int large[] = {26, 19, 960, 672};
    checkMark(minigameMarkPlace(160, 112, 1, 1, plain), 160, 108, 1, 1);
    checkMark(minigameMarkPlace(506, 355, 3, 3, large), 506, 343, 3, 3);
    checkMark(minigameMarkPlace(-40, 355, 3, 3, large), 35, 343, 3, 3);
    checkMark(minigameMarkPlace(1200, 355, 3, 3, large), 977, 343, 3, 3);
    checkMark(minigameMarkPlace(506, 20, 3, 3, large), 506, 34, 3, 3);
    checkMark(minigameMarkPlace(506, 800, 3, 3, large), 506, 691, 3, 3);

    /* Both the side margin and the extra lines above the 4:3 picture are visible. */
    const PresentMap wide = {{37, 19, 1040, 768}, 416, 256, 48, 16};
    float x, y;
    CHECK(presentMapToWindow(&wide, -24, -4, &x, &y));
    checkMark(minigameMarkPlace(x, y, 2.5f, 3, wide.dest), 97, 43, 2.5f, 3);

    /* Zoom cuts both ends of each axis off at the target. */
    const PresentMap zoom = {{-160, -96, 1280, 896}, 320, 224, 0, 0};
    const int visible[] = {0, 0, 960, 704};
    CHECK(presentMapToWindow(&zoom, 0, 0, &x, &y));
    checkMark(minigameMarkPlace(x, y, 4, 4, visible), 12, 20, 4, 4);
    CHECK(presentMapToWindow(&zoom, 320, 224, &x, &y));
    checkMark(minigameMarkPlace(x, y, 4, 4, visible), 948, 704, 4, 4);

    if (failures) return 1;
    printf("minigame_marktest: ok\n");
    return 0;
}
