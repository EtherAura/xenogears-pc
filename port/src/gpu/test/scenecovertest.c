/* A painted view's scale (scene_cover.h): the painting reaches both sides of
 * the 16:9 picture on every frame width, and a text box drawn after the scene
 * keeps its place, wholly on the screen. */
#include <math.h>

#include "gpu/scene_cover.h"
#include "test/check.h"

static int checks;

enum { PICTURE = 320, ROWS = 224, HIDDEN = 8, EDGE = 12 };

/* Half a w:h screen's width, PS1 pixels of a 320-wide picture. */
static float screenHalf(int w, int h) { return 1920.0f * (float)w / (float)h / 8.0f / 2.0f; }

/* The margin wide.c draws each side of the picture: whole fours. */
static int marginOf(int w, int h) { return ((int)ceilf(screenHalf(w, h) - PICTURE / 2) + 3) & ~3; }

static int near(float a, float b, float by) { return fabsf(a - b) <= by; }

static int screen(int w, int h, float zoom, int n) {
    int margin = marginOf(w, h), width = PICTURE + 2 * margin;
    float half = screenHalf(w, h), shown = screenHalf(16, 9), middle = sceneCoverMiddle(width, 0);
    int wider = half > shown + 0.5f; /* the 16:9 picture in the middle, black beside it */
    float left = middle - shown, right = middle + shown;
    float reach = shown / zoom + 1.0f; /* the painting, a pixel past what is needed (COVER_MARGIN) */
    SceneCover c = {.zoom = zoom, .half = wider ? shown : 0, .hidden = HIDDEN};
    SceneCoverMap m;
    CHECK(sceneCoverMap(&c, width, ROWS, n, &m) == (zoom > 1.0f || wider));

    /* The painting's edges reach the 16:9 picture's sides, and no farther out
     * than a pixel's scale past them. */
    CHECK(sceneCoverPlace(middle, zoom, middle - reach) <= left);
    CHECK(sceneCoverPlace(middle, zoom, middle + reach) >= right);
    CHECK(near(sceneCoverPlace(middle, zoom, middle - reach), left, zoom + 0.01f));

    /* The columns shown: the whole frame at 16:9, else the 16:9 picture to a pixel. */
    if (wider) {
        CHECK((float)m.left <= left * (float)n && (float)m.left > left * (float)n - 1.01f);
        CHECK((float)m.right >= right * (float)n && (float)m.right < right * (float)n + 1.01f);
    } else {
        CHECK(m.left == 0 && m.right == width * n);
    }
    CHECK(m.left + m.right == width * n);

    /* Each pixel on the screen takes a point of the painting, the point the
     * scale brings there, and its neighbours were kept. */
    float middleY = sceneCoverMiddle(ROWS, HIDDEN);
    for (int d = m.left; d < m.right; d++) {
        float at = sceneCoverSource(m.startX, m.step, d);
        float x = ((float)d + 0.5f) / (float)n;
        CHECK(near(sceneCoverPlace(middle, zoom, at / (float)n), x, 0.01f));
        if (x > left && x < right) CHECK(at / (float)n > middle - reach && at / (float)n < middle + reach);
        int i = (int)floorf(at - 0.5f);
        CHECK((i >= m.x || m.x == 0) && (i + 1 < m.x + m.w || m.x + m.w == width * n));
        CHECK((int)floorf(at) >= m.x && (int)floorf(at) < m.x + m.w);
    }
    for (int d = 0; d < ROWS * n; d++) {
        float at = sceneCoverSource(m.startY, m.step, d);
        CHECK(near(sceneCoverPlace(middleY, zoom, at / (float)n), ((float)d + 0.5f) / (float)n, 0.01f));
        CHECK((int)floorf(at) >= m.y && (int)floorf(at) < m.y + m.h);
    }
    CHECK(m.x >= 0 && m.y >= 0 && m.x + m.w <= width * n && m.y + m.h <= ROWS * n);

    /* A text box as far out as the field puts one (game/field/wide.c
     * pcFieldDialogDx), and the PS1 picture's own: drawn after the scene, so
     * where it was drawn is where it is shown, on the screen's inside. */
    const float box[2][4] = {{EDGE, 12, (float)(width - EDGE), 76},
                             {(float)(margin + EDGE), 140, (float)(margin + PICTURE - EDGE), 204}};
    for (int k = 0; k < 2; k++) {
        CHECK(box[k][0] >= middle - half && box[k][2] <= middle + half);
        CHECK(box[k][1] >= 0 && box[k][3] <= ROWS - HIDDEN);
    }
    CHECK(box[1][0] > left && box[1][2] < right); /* the PS1's own: over the 16:9 picture */
    /* Scaled with the scene, the first one left the 16:9 screen. */
    if (zoom > 1.3f && !wider) CHECK(sceneCoverPlace(middle, zoom, box[0][0]) < middle - half);
    return 0;
}

int main(void) {
    static const int screens[][2] = {{16, 9}, {21, 9}, {32, 9}};
    static const int scales[] = {1, 2, 4, 9};
    for (int s = 0; s < 3; s++)
        for (int k = 0; k < 4; k++) {
            CHECK(screen(screens[s][0], screens[s][1], 1.3297f, scales[k]) == 0);
            CHECK(screen(screens[s][0], screens[s][1], 1.0f, scales[k]) == 0);
        }

    /* As drawn: no painted view, or one that needs no scale and no black. */
    SceneCoverMap m;
    CHECK(!sceneCoverMap(&(SceneCover){0, 0, 0}, 432, 224, 4, &m));
    CHECK(!sceneCoverMap(&(SceneCover){0, 200, 0}, 432, 224, 4, &m));
    CHECK(!sceneCoverMap(&(SceneCover){1, 0, 8}, 432, 224, 4, &m));
    CHECK(!sceneCoverMap(&(SceneCover){1, 216, 0}, 432, 224, 4, &m)); /* all of it shown */
    CHECK(!sceneCoverMap(&(SceneCover){1.5f, 0, 0}, 0, 224, 4, &m));

    /* Black beside the picture without a scale: every pixel its own. */
    CHECK(sceneCoverMap(&(SceneCover){1, 100, 0}, 432, 224, 3, &m));
    CHECK(m.left == 348 && m.right == 948 && m.step == 1 && m.startX == 0 && m.startY == 0);
    CHECK(m.x == 347 && m.w == 602 && m.y == 0 && m.h == 672);
    printf("scenecovertest: %d checks passed\n", checks);
    return 0;
}
