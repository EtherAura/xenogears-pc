/* Keep contrast's line (scene_range.h): the whole loop on model pictures, as
 * light.comp's pass 26 measures them and its composite shows them. The line
 * brings the shown picture's ends and middle toward the game's, settles, and
 * does not depend on what was in view before: one made steep by a bright
 * desert once stayed so when a dark Gear came into it, and the Gear was black
 *  * all over. Nor does it follow a battle's impact light: it once turned the
 * picture down against one, and left the night black after every hit. */
#include <math.h>
#include <string.h>

#include "gpu/scene_range.h"
#include "test/check.h"

static int checks;

enum { PIXELS = 3000, BINS = 16, FRAMES = 300, DELAY = 3 }; /* light.comp RANGE_BINS; scene.c RANGE_DELAY */

/* A view, from its darkest pixel to its brightest: at this share of the picture, the light the game drew and the
 * light the effects show before the line; even in its square root between two points. */
typedef struct { float at, game, effects; } Point;
static const Point hazy[] = {{0, 0, 0.004f}, {0.05f, 0, 0.007f}, {0.5f, 0.03f, 0.034f}, {0.98f, 0.12f, 0.11f}, {1, 0.2f, 0.17f}};
static const Point pale[] = {{0, 0.0002f, 0.015f}, {0.02f, 0.002f, 0.02f}, {0.5f, 0.6f, 0.3f}, {0.98f, 0.8f, 0.6f}, {1, 0.9f, 0.9f}};
static const Point night[] = {{0, 0.0005f, 0}, {0.02f, 0.001f, 0.0003f}, {0.5f, 0.02f, 0.015f}, {0.98f, 0.3f, 0.25f}, {1, 0.5f, 0.5f}};
static const Point same[] = {{0, 0, 0}, {0.02f, 0.01f, 0.01f}, {0.5f, 0.1f, 0.1f}, {1, 0.8f, 0.8f}}; /* effects that change nothing */
static const Point desert[] = {{0, 0.12f, 0.28f}, {0.02f, 0.15f, 0.3f}, {0.5f, 0.5f, 0.4f}, {0.98f, 0.8f, 0.5f}, {1, 0.9f, 0.55f}};
static const Point gear[] = {{0, 0, 0.001f}, {0.03f, 0, 0.002f}, {0.12f, 0.02f, 0.02f}, {0.121f, 0.15f, 0.3f},
                             {0.5f, 0.5f, 0.4f}, {0.98f, 0.8f, 0.5f}, {1, 0.9f, 0.55f}};
/* A few lit leaves at night, blurred to a quarter of their middle; the black all round them is not measured. */
static const Point leaves[] = {{0, 0, 0}, {0.02f, 0.0002f, 0.0001f}, {0.5f, 0.042f, 0.0108f}, {0.98f, 0.26f, 0.21f}, {1, 0.4f, 0.35f}};
/* The night while a battle's impact light shines on it: the game's picture is the same. */
static const Point struck[] = {{0, 0.0005f, 0.004f}, {0.02f, 0.001f, 0.01f}, {0.5f, 0.02f, 0.12f}, {0.98f, 0.3f, 0.4f}, {1, 0.5f, 0.6f}};
static const Point *const views[] = {hazy, pale, night, same, desert, gear, leaves};
enum { VIEWS = sizeof(views) / sizeof(views[0]) };

/* As the picture holds a light: an 8-bit square root. */
static float stored(float light) {
    float s = roundf(sqrtf(fminf(fmaxf(light, 0), 1)) * 255) / 255;
    return s * s;
}

static float between(float a, float b, float t) {
    float s = sqrtf(a) + (sqrtf(b) - sqrtf(a)) * t;
    return s * s;
}

static float endAt(const int bins[BINS], float want) {
    float seen = 0;
    for (int k = 0; k < BINS; k++) {
        if (bins[k] > 0 && seen + (float)bins[k] >= want) return powf(((float)k + (want - seen) / (float)bins[k]) / BINS, 4);
        seen += (float)bins[k];
    }
    return 1;
}

static void measure(const float *light, float *low, float *high, float *middle, float *black) {
    int bins[BINS] = {0};
    for (int i = 0; i < PIXELS; i++) {
        int k = (int)(sqrtf(sqrtf(light[i])) * BINS);
        bins[k < BINS ? k : BINS - 1]++;
    }
    *low = endAt(bins, RANGE_TAIL * PIXELS); *high = endAt(bins, (1 - RANGE_TAIL) * PIXELS);
    *middle = endAt(bins, 0.5f * PIXELS); *black = (float)bins[0] / PIXELS;
}

/* `frames` frames (FRAMES at most) of a view, on from `line`, at a share of the way (scene.c keepShare), with a battle's
 * impact light in them or not: the last one is returned, the first is in frame[0]. moves: how far any pixel moved from a frame to the next over the last hundred, in
 * 255ths. */
typedef struct { float m[RANGE_MEASURES], used[4]; } Frame;
static Frame frame[FRAMES];
static Frame lookFor(int frames, int impact, SceneRange *line, const Point *view, float share, float *moves) {
    static float game[PIXELS], effects[PIXELS], shown[PIXELS], last[PIXELS];
    *moves = 0;
    for (int i = 0; i < PIXELS; i++) {
        float at = ((float)i + 0.5f) / PIXELS;
        const Point *p = view;
        while (p[1].at < at) p++;
        float t = (at - p->at) / (p[1].at - p->at);
        game[i] = stored(between(p->game, p[1].game, t));
        effects[i] = between(p->effects, p[1].effects, t);
    }
    for (int f = 0; f < frames; f++) {
        float before[3];
        if (f >= DELAY) sceneRangeMove(line, frame[f - DELAY].m, frame[f - DELAY].used, impact, before);
        Frame *now = &frame[f];
        memset(now, 0, sizeof(*now));
        if (line->valid) {
            now->used[0] = line->middle;
            now->used[1] = 1 + share * (line->dark - 1);
            now->used[2] = 1 + share * (line->bright - 1);
            now->used[3] = line->middle + share * (line->target - line->middle);
        }
        memcpy(last, shown, sizeof(last));
        for (int i = 0; i < PIXELS; i++) {
            float l = effects[i];
            if (line->valid) l = now->used[3] + (l - now->used[0]) * (l < now->used[0] ? now->used[1] : now->used[2]);
            shown[i] = stored(l);
            if (f >= frames - 100) *moves = fmaxf(*moves, 255 * fabsf(sqrtf(shown[i]) - sqrtf(last[i])));
        }
        measure(game, &now->m[RANGE_GAME_DARK], &now->m[RANGE_GAME_BRIGHT], &now->m[RANGE_GAME_MIDDLE], &now->m[RANGE_GAME_BLACK]);
        measure(shown, &now->m[RANGE_SHOWN_DARK], &now->m[RANGE_SHOWN_BRIGHT], &now->m[RANGE_SHOWN_MIDDLE], &now->m[RANGE_SHOWN_BLACK]);
    }
    return frame[frames - 1];
}

static Frame look(SceneRange *line, const Point *view, float share, float *moves) {
    return lookFor(FRAMES, 0, line, view, share, moves);
}

/* How far the shown middle is from the game's, in 255ths. */
static float middleOff(const Frame *f) {
    return 255 * fabsf(sqrtf(f->m[RANGE_SHOWN_MIDDLE]) - sqrtf(f->m[RANGE_GAME_MIDDLE]));
}

/* What the line makes of plain black, in 255ths. */
static float blackShown(const Frame *f) {
    return 255 * sqrtf(fmaxf(f->used[3] - f->used[1] * f->used[0], 0));
}

int main(void) {
    static const float shares[] = {0.4f, 0.7f, 1.0f}; /* scene.c keepShare */
    float moves;
    for (int s = 0; s < 3; s++) for (int v = 0; v < VIEWS; v++) {
        /* A view on its own: settled, nearer the game than the effects left it, and no blacker. */
        SceneRange fresh = {0};
        Frame own = look(&fresh, views[v], shares[s], &moves);
        CHECK(moves <= 1.01f);
        CHECK(views[v] == leaves ? middleOff(&own) < middleOff(&frame[0]) /* as near as black lets it */
                                 : middleOff(&own) <= (1.1f - shares[s]) * middleOff(&frame[0]) + 1);
        CHECK(blackShown(&own) <= 255 * sqrtf(own.m[RANGE_GAME_DARK]) + 0.5f);
        CHECK(255 * sqrtf(own.m[RANGE_SHOWN_DARK]) <= 255 * sqrtf(fmaxf(frame[0].m[RANGE_SHOWN_DARK], own.m[RANGE_GAME_DARK])) + 1.5f);
        float black = fmaxf(own.m[RANGE_GAME_BLACK], RANGE_TAIL) + 0.005f;
        CHECK(own.m[RANGE_SHOWN_BLACK] <= black);
        CHECK(own.used[1] >= RANGE_GAIN_LEAST && own.used[1] <= RANGE_GAIN_MOST);
        CHECK(views[v] != same || (fabsf(own.used[1] - 1) < 0.02f && fabsf(own.used[2] - 1) < 0.02f));

        /* The same view after each other one: about the same line, and no blacker than the game either. */
        for (int w = 0; w < VIEWS; w++) {
            SceneRange line = {0};
            look(&line, views[w], shares[s], &moves);
            Frame after = look(&line, views[v], shares[s], &moves);
            CHECK(moves <= 1.01f);
            CHECK(fabsf(after.used[1] - own.used[1]) < 0.1f && fabsf(after.used[2] - own.used[2]) < 0.02f);
            CHECK(fabsf(after.used[0] - own.used[0]) < 0.005f && fabsf(after.used[3] - own.used[3]) < 0.005f);
            CHECK(after.m[RANGE_SHOWN_BLACK] <= black);
            CHECK(blackShown(&after) <= 255 * sqrtf(after.m[RANGE_GAME_DARK]) + 0.5f);
        }
    }

    /* A hit at night: its light is shown as the effects drew it, and the first picture after it is the night again, no
     * darker and no blacker than before the hit; the same for a second hit a few frames later. */
    for (int s = 0; s < 3; s++) {
        SceneRange line = {0};
        Frame calm = look(&line, night, shares[s], &moves);
        for (int hit = 0; hit < 2; hit++) {
            Frame lit = lookFor(45, 1, &line, struck, shares[s], &moves);
            CHECK(lit.m[RANGE_SHOWN_MIDDLE] >= 0.95f * frame[0].m[RANGE_SHOWN_MIDDLE] && lit.m[RANGE_SHOWN_MIDDLE] > 0.1f);
            lookFor(5, 0, &line, night, shares[s], &moves);
            for (int f = 0; f < 5; f++) {
                CHECK(fabsf(sqrtf(frame[f].m[RANGE_SHOWN_MIDDLE]) - sqrtf(calm.m[RANGE_SHOWN_MIDDLE])) * 255 <= 1.5f);
                CHECK(frame[f].m[RANGE_SHOWN_BLACK] <= calm.m[RANGE_SHOWN_BLACK] + 0.01f);
            }
        }
        /* The camera turns to another view while the light shines: the line still settles as on its own there. */
        SceneRange fresh = {0};
        Frame own = look(&fresh, gear, shares[s], &moves);
        lookFor(45, 1, &line, gear, shares[s], &moves);
        Frame after = look(&line, gear, shares[s], &moves);
        CHECK(fabsf(after.used[1] - own.used[1]) < 0.1f && fabsf(after.used[3] - own.used[3]) < 0.005f);
        /* A battle that opens in such a light has nothing to go by but the picture. */
        SceneRange first = {0};
        lookFor(45, 1, &first, struck, shares[s], &moves);
        CHECK(first.valid && !first.plain);
        after = look(&first, night, shares[s], &moves);
        CHECK(fabsf(after.used[1] - calm.used[1]) < 0.1f && fabsf(after.used[3] - calm.used[3]) < 0.005f);
    }

    /* A picture with nothing drawn, and one of a single colour: left as they are. */
    float before[3], empty[RANGE_MEASURES] = {0}, flat[RANGE_MEASURES] = {0.2f, 0.21f, 0.3f, 0.31f, 0.205f, 0.305f, 0, 0};
    SceneRange none = {0}, plain = {0};
    const float off[4] = {0};
    sceneRangeMove(&none, empty, off, 0, before);
    sceneRangeMove(&plain, flat, off, 0, before);
    CHECK(none.valid && none.dark == 1 && none.bright == 1 && none.middle == none.target);
    CHECK(plain.dark == 1 && plain.bright == 1 && plain.middle == plain.target);
    printf("scene_rangetest: %d checks\n", checks);
    return 0;
}
