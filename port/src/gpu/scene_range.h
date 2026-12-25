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
} SceneRange;

/* A light as it was before the line (middle, dark gain (0: none), bright gain, target) it was shown through. */
static inline float sceneRangeUndo(float light, const float used[4]) {
    if (used[1] <= 0 || used[2] <= 0) return light;
    return light < used[3] ? used[0] - (used[3] - light) / used[1] : used[0] + (light - used[3]) / used[2];
}

static inline float sceneRangeGain(float gain) {
    return gain < RANGE_GAIN_LEAST ? RANGE_GAIN_LEAST : gain > RANGE_GAIN_MOST ? RANGE_GAIN_MOST : gain;
}

/* One frame's measure, and the line that frame was shown with, move the line a sixth of the way (called in frame
 * order). shown: the ends and the middle before that line, for the log. */
static inline void sceneRangeMove(SceneRange *line, const float m[RANGE_MEASURES], const float used[4], float shown[3]) {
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
    if (!line->valid) *line = (SceneRange){1, mid1, mid1, 1.0f, 1.0f};
    line->middle += (mid1 - line->middle) / RANGE_EASE;
    line->target += (target - line->target) / RANGE_EASE;
    line->dark += (dark - line->dark) / RANGE_EASE;
    line->bright += (bright - line->bright) / RANGE_EASE;
    shown[0] = lo1; shown[1] = hi1; shown[2] = mid1;
}

#endif
