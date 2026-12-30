/*
 * Keep contrast's line (scene.c keepShare, xg-rgcf.5.32): how one frame's
 * measure of the picture moves the line the next frames' light goes through.
 * Light below the line's middle takes one gain, light above it another, and
 * the middle itself goes to its target.
 */
#ifndef PORT_GPU_SCENE_RANGE_H
#define PORT_GPU_SCENE_RANGE_H

#define RANGE_EASE 6.0f
#define RANGE_GAIN_MOST 2.5f  /* a line never steeper than this */
#define RANGE_GAIN_LEAST 0.5f /* nor flatter than this */
#define RANGE_LEAST 0.02f     /* (light) a picture with less range than this is left as it is */
#define RANGE_TAIL 0.02f      /* an end is where this share of the picture lies beyond it (light.comp RANGE_TAIL) */
#define RANGE_CUT_RATE 10.0f  /* a dark end the line cut to black is taken as this much darker (sceneRangeMove): */
#define RANGE_CUT_MOST 0.2f   /* a tenth for each hundredth of the picture cut, a fifth at most */

/* What light.comp's pass 26 measures of a frame: the ends and the middle, as
 * light, of the picture the game drew and of the one shown (through the line
 * that frame had), and how much of each is black (0..1). */
enum {
    RANGE_GAME_DARK, RANGE_GAME_BRIGHT, RANGE_SHOWN_DARK, RANGE_SHOWN_BRIGHT,
    RANGE_GAME_MIDDLE, RANGE_SHOWN_MIDDLE, RANGE_GAME_BLACK, RANGE_SHOWN_BLACK,
    RANGE_MEASURES
};

typedef struct {
    int valid;                          /* measured at least once since it started over */
    float middle, target, dark, bright; /* its middle, where that goes, the gains below and above it */
    int plain;                          /* a picture without a battle's impact light was measured since then: */
    float game[3], effects[3];          /* the dark end, middle and bright end of the last one, as the game drew it and
                                         * as the effects left it before the line */
} SceneRange;

/* A light as it was before the line (middle, dark gain (0: none), bright gain, target) it was shown through. */
static inline float sceneRangeUndo(float light, const float used[4]) {
    if (used[1] <= 0 || used[2] <= 0) return light;
    return light < used[3] ? used[0] - (used[3] - light) / used[1] : used[0] + (light - used[3]) / used[2];
}

static inline float sceneRangeGain(float gain) {
    return gain < RANGE_GAIN_LEAST ? RANGE_GAIN_LEAST : gain > RANGE_GAIN_MOST ? RANGE_GAIN_MOST : gain;
}

/* What the effects make of a light the game drew, as they did in the last picture without an impact light. */
static inline float sceneRangePlain(const SceneRange *line, float light) {
    const float *from = line->game, *to = line->effects;
    int end = light < from[1] ? 0 : 2;
    float run = from[end] - from[1], out = to[1] + (light - from[1]) * (run * run > 1e-8f ? (to[end] - to[1]) / run : 1);
    return out > 0 ? out : 0;
}

/* One frame's measure, and the line that frame was shown with, move the line a sixth of the way (called in frame
 * order). impact: a battle's impact light (scene_battle.h) shone in it. shown: the ends and the middle before that
 * line, for the log.
 *
 * An impact light is no part of the range to keep. At night it lifts the picture's middle to eight times its light,
 * and the line took that back: the light sank to two thirds while it shone, and when it went out the line cut
 * everything below that middle to black, the fighters too, for most of a second (xg-rgcf.5.71). The game's own picture
 * has no such light, so while one shines the line goes by that picture, and by what the effects did before the hit. */
static inline void sceneRangeMove(SceneRange *line, const float m[RANGE_MEASURES], const float used[4], int impact,
                                  float shown[3]) {
    float lo0 = m[RANGE_GAME_DARK], hi0 = m[RANGE_GAME_BRIGHT], mid0 = m[RANGE_GAME_MIDDLE];
    float lo1 = sceneRangeUndo(m[RANGE_SHOWN_DARK], used), hi1 = sceneRangeUndo(m[RANGE_SHOWN_BRIGHT], used);
    float mid1 = sceneRangeUndo(m[RANGE_SHOWN_MIDDLE], used);
    /* A dark end cut to black by the line was no lighter than what the line makes black: that is all it says. Taken
     * as that light, it asks for the very line that cut it, so a line once too steep stayed so: a Gear that came into
     * a bright desert was black all over. It is taken as darker, the more so the more was cut, until the dark end
     * shows again or the picture is no blacker than the game drew it. (By a fixed step, the line swung about there.) */
    float black = m[RANGE_GAME_BLACK] > RANGE_TAIL ? m[RANGE_GAME_BLACK] : RANGE_TAIL;
    float cut = RANGE_CUT_RATE * (m[RANGE_SHOWN_BLACK] - black);
    if (cut > 0 && lo1 > 0) lo1 *= 1 - (cut < RANGE_CUT_MOST ? cut : RANGE_CUT_MOST);
    if (lo1 < 0) lo1 = 0; /* (a light under black: only the measure's steps) */
    if (!line->valid) line->plain = 0;
    if (impact && line->plain) {
        lo1 = sceneRangePlain(line, lo0);
        mid1 = sceneRangePlain(line, mid0);
        hi1 = sceneRangePlain(line, hi0);
    }
    float target = mid1, dark = 1.0f, bright = 1.0f;
    if (hi0 - lo0 >= RANGE_LEAST && hi1 - lo1 >= RANGE_LEAST && mid1 > lo1 && mid1 < hi1) {
        float low = lo0 < lo1 ? lo0 : lo1, high = hi0 > hi1 ? hi0 : hi1;
        target = mid0 > low && mid0 < high ? mid0 : mid1;
        /* Black stays as dark as the game's dark end: where even the steepest line would lift it past that, the middle
         * stops short. (A few lit leaves at night: the black forest round them came out a dark blue.) */
        float reach = lo0 + RANGE_GAIN_MOST * mid1;
        if (target > reach) target = reach;
        dark = sceneRangeGain((target - low) / (mid1 - lo1));
        bright = sceneRangeGain((high - target) / (hi1 - mid1));
    }
    if (!line->valid) *line = (SceneRange){.valid = 1, .middle = mid1, .target = mid1, .dark = 1.0f, .bright = 1.0f};
    if (!impact) {
        line->plain = 1;
        line->game[0] = lo0; line->game[1] = mid0; line->game[2] = hi0;
        line->effects[0] = lo1; line->effects[1] = mid1; line->effects[2] = hi1;
    }
    line->middle += (mid1 - line->middle) / RANGE_EASE;
    line->target += (target - line->target) / RANGE_EASE;
    line->dark += (dark - line->dark) / RANGE_EASE;
    line->bright += (bright - line->bright) / RANGE_EASE;
    shown[0] = lo1; shown[1] = hi1; shown[2] = mid1;
}

#endif
