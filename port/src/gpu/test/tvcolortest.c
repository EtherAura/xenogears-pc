/* TV colour's matrices (tvcolor.c, xg-bdf9): the neutral settings change
 * nothing, greys stay grey under the knobs, the set's white and drives move
 * white the way a set's did, and Shevat's lavender barrier turns blue on a
 * worn set as it does in photographs of one. */
#include <math.h>
#include <stdio.h>

#include "gpu/tvcolor.h"

static int failures;

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            fprintf(stderr, "tvcolortest: line %d: ", __LINE__);                                                      \
            fprintf(stderr, __VA_ARGS__);                                                                             \
            fprintf(stderr, "\n");                                                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

static TvColorParams neutral(void) {
    TvColorParams p = {6504.0f, TV_PHOSPHORS_DISPLAY, 0.0f, 1.0f, {1.0f, 1.0f, 1.0f}};
    return p;
}

static void apply(const TvColorParams* p, float r, float g, float b, float out[3]) {
    float block[TV_COLOR_WORDS], in[3] = {r, g, b};
    tvColorMatrices(p, block);
    tvColorApply(block, in, out);
}

/* Hue in degrees (0 red, 120 green, 240 blue). */
static float hue(const float c[3]) {
    float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2])), d = mx - mn;
    if (d <= 0.0f) return 0.0f;
    float h = mx == c[0] ? fmodf((c[1] - c[2]) / d + 6.0f, 6.0f) : mx == c[1] ? (c[2] - c[0]) / d + 2.0f : (c[0] - c[1]) / d + 4.0f;
    return h * 60.0f;
}

int main(void) {
    /* The daylight locus at D65's temperature is D65. */
    double x, y;
    tvColorWhitePoint(6504.0f, &x, &y);
    CHECK(fabs(x - 0.3127) < 0.0005 && fabs(y - 0.3290) < 0.0005, "6504 K at %.4f, %.4f, not D65", x, y);
    tvColorWhitePoint(9300.0f, &x, &y);
    CHECK(x < 0.29 && y < 0.30, "9300 K at %.4f, %.4f: not bluer than D65", x, y);

    /* Neutral: every colour as it came (within half a step of 8 bits). */
    TvColorParams p = neutral();
    static const float samples[][3] = {{0, 0, 0}, {1, 1, 1}, {0.5f, 0.5f, 0.5f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1},
                                       {231 / 255.0f, 189 / 255.0f, 1}, {107 / 255.0f, 148 / 255.0f, 1}, {0.8f, 0.6f, 0.5f}};
    for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        float o[3];
        apply(&p, samples[i][0], samples[i][1], samples[i][2], o);
        for (int c = 0; c < 3; c++) {
            CHECK(fabsf(o[c] - samples[i][c]) < 0.5f / 255.0f, "neutral: sample %u channel %d %.4f -> %.4f", i, c,
                  samples[i][c], o[c]);
        }
    }

    /* The knobs leave greys alone; colour 0 leaves only grey. */
    p.tint = 30.0f;
    p.saturation = 1.5f;
    for (float v = 0.0f; v <= 1.0f; v += 0.25f) {
        float o[3];
        apply(&p, v, v, v, o);
        CHECK(fabsf(o[0] - v) < 0.002f && fabsf(o[1] - v) < 0.002f && fabsf(o[2] - v) < 0.002f,
              "knobs moved grey %.2f to %.4f %.4f %.4f", v, o[0], o[1], o[2]);
    }
    p = neutral();
    p.saturation = 0.0f;
    {
        float o[3];
        apply(&p, 0.8f, 0.3f, 0.1f, o);
        CHECK(fabsf(o[0] - o[1]) < 0.002f && fabsf(o[1] - o[2]) < 0.002f, "colour 0 left %.4f %.4f %.4f", o[0], o[1],
              o[2]);
    }

    /* The tint: + turns a skin tone greener, - redder (a set's hue knob). */
    {
        float base[3], green[3], red[3];
        p = neutral();
        apply(&p, 0.8f, 0.6f, 0.5f, base);
        p.tint = 20.0f;
        apply(&p, 0.8f, 0.6f, 0.5f, green);
        p.tint = -20.0f;
        apply(&p, 0.8f, 0.6f, 0.5f, red);
        CHECK(green[1] - green[0] > base[1] - base[0], "tint +20 not greener: %.3f %.3f %.3f", green[0], green[1],
              green[2]);
        CHECK(red[0] - red[1] > base[0] - base[1], "tint -20 not redder: %.3f %.3f %.3f", red[0], red[1], red[2]);
    }

    /* A cool set: white is blue at full and red below green; peak white
     * stays as bright as the display allows in blue. */
    {
        float o[3];
        p = neutral();
        p.white = 9300.0f;
        p.phosphors = TV_PHOSPHORS_CRT;
        apply(&p, 1, 1, 1, o);
        CHECK(o[2] > 0.999f && o[0] < o[1] && o[1] < o[2], "9300 K white %.4f %.4f %.4f", o[0], o[1], o[2]);
        /* a dimmer red drive takes red out of white */
        float weak[3];
        p.drive[0] = 0.5f;
        apply(&p, 1, 1, 1, weak);
        CHECK(weak[0] < o[0] - 0.05f && weak[2] > 0.999f, "red drive 0.5: white %.4f %.4f %.4f", weak[0], weak[1],
              weak[2]);
        /* drives in proportion change nothing */
        float half[3];
        p.drive[0] = p.drive[1] = p.drive[2] = 0.5f;
        apply(&p, 0.7f, 0.4f, 0.2f, half);
        p.drive[0] = p.drive[1] = p.drive[2] = 1.0f;
        apply(&p, 0.7f, 0.4f, 0.2f, o);
        CHECK(fabsf(half[0] - o[0]) < 0.001f && fabsf(half[1] - o[1]) < 0.001f && fabsf(half[2] - o[2]) < 0.001f,
              "equal drives changed the colour");
    }

    /* Shevat (field 423): the barrier's lavender over a cornflower sky. On a
     * worn, cool set the barrier turns blue like the sky behind it, and the
     * sky stays blue. */
    {
        float dome[3], sky[3];
        p = neutral();
        p.white = 9300.0f;
        p.phosphors = TV_PHOSPHORS_CRT;
        p.drive[0] = 0.6f;
        p.drive[1] = 0.85f;
        apply(&p, 231 / 255.0f, 189 / 255.0f, 1, dome);
        apply(&p, 107 / 255.0f, 148 / 255.0f, 1, sky);
        float hd = hue(dome), hs = hue(sky);
        CHECK(hd > 200.0f && hd < 250.0f, "worn set: barrier hue %.1f (%.3f %.3f %.3f), not blue", hd, dome[0],
              dome[1], dome[2]);
        CHECK(hs > 200.0f && hs < 250.0f, "worn set: sky hue %.1f, not blue", hs);
        float plain[3] = {231 / 255.0f, 189 / 255.0f, 1};
        CHECK(hue(plain) > 260.0f, "the barrier as sent is violet (hue %.1f)", hue(plain));
    }

    if (failures == 0) {
        printf("tvcolortest: ok\n");
    }
    return failures ? 1 : 0;
}
