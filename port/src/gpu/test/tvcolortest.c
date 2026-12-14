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

    /* The clamp to 4000..25000 K (tvcolor.h) and the seam at 7000 K where the
     * locus changes formula. Expected values worked out from tvcolor.c's own
     * formulas: 4000 K on the <= 7000 K branch,
     *   x = -4.6070e9/t^3 + 2.9678e6/t^2 + 99.11/t + 0.244063 = 0.3823436,
     *   y = -3x^2 + 2.870x - 0.275 = 0.3837663;
     * 25000 K on the > 7000 K branch,
     *   x = -2.0064e9/t^3 + 1.9018e6/t^2 + 247.48/t + 0.237040 = 0.2498537, y = 0.2547995;
     * 7000 K on the first branch, x = 0.3053574, y = 0.3216463. 7000.001f is
     * 7000.0009765625 as a float, so it takes the second branch: x = 0.30535695,
     * y = 0.3216459, within 1e-5 of 7000 K (the two formulas nearly meet there). */
    tvColorWhitePoint(3000.0f, &x, &y);
    CHECK(fabs(x - 0.382344) < 1e-5 && fabs(y - 0.383766) < 1e-5, "3000 K at %.6f, %.6f, not clamped to 4000 K", x, y);
    tvColorWhitePoint(4000.0f, &x, &y);
    CHECK(fabs(x - 0.382344) < 1e-5 && fabs(y - 0.383766) < 1e-5, "4000 K at %.6f, %.6f", x, y);
    tvColorWhitePoint(30000.0f, &x, &y);
    CHECK(fabs(x - 0.249854) < 1e-5 && fabs(y - 0.254799) < 1e-5, "30000 K at %.6f, %.6f, not clamped to 25000 K", x,
          y);
    tvColorWhitePoint(25000.0f, &x, &y);
    CHECK(fabs(x - 0.249854) < 1e-5 && fabs(y - 0.254799) < 1e-5, "25000 K at %.6f, %.6f", x, y);
    {
        double x7, y7;
        tvColorWhitePoint(7000.0f, &x7, &y7);
        CHECK(fabs(x7 - 0.3053574) < 1e-5 && fabs(y7 - 0.3216463) < 1e-5, "7000 K at %.7f, %.7f", x7, y7);
        CHECK(7000.001f > 7000.0f, "7000.001f is not above 7000 (would not take the > 7000 K branch)");
        tvColorWhitePoint(7000.001f, &x, &y);
        /* the first formula there would give x = 0.30535742, 4.6e-7 away */
        CHECK(fabs(x - 0.30535695) < 1e-7, "7000.001 K x %.8f: not the > 7000 K branch", x);
        CHECK(fabs(x - x7) < 1e-5 && fabs(y - y7) < 1e-5, "7000.001 K at %.7f, %.7f vs 7000 K at %.7f, %.7f: a jump at the seam",
              x, y, x7, y7);
    }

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

    /* The clamps (tvcolor.c): a negative saturation counts as 0 and a
     * negative drive as 0, so their blocks are bit-identical to those of 0. */
    {
        float clamped[TV_COLOR_WORDS], zero[TV_COLOR_WORDS];
        TvColorParams a = neutral(), b = neutral();
        a.saturation = -1.0f;
        b.saturation = 0.0f;
        tvColorMatrices(&a, clamped);
        tvColorMatrices(&b, zero);
        for (int w = 0; w < TV_COLOR_WORDS; w++) {
            CHECK(clamped[w] == zero[w], "saturation -1: word %d %.9g, saturation 0 gives %.9g", w, clamped[w], zero[w]);
        }
        a = neutral();
        b = neutral();
        a.drive[0] = -0.5f;
        b.drive[0] = 0.0f;
        tvColorMatrices(&a, clamped);
        tvColorMatrices(&b, zero);
        for (int w = 0; w < TV_COLOR_WORDS; w++) {
            CHECK(clamped[w] == zero[w], "drive[0] -0.5: word %d %.9g, drive[0] 0 gives %.9g", w, clamped[w], zero[w]);
        }
    }

    /* Every drive 0: nothing lights, the set half of the block is all zeros
     * and white comes out black exactly (the sRGB encode of 0 is 0). */
    {
        float block[TV_COLOR_WORDS], in[3] = {1.0f, 1.0f, 1.0f}, o[3];
        p = neutral();
        p.drive[0] = p.drive[1] = p.drive[2] = 0.0f;
        tvColorMatrices(&p, block);
        for (int w = 12; w < TV_COLOR_WORDS; w++) {
            CHECK(block[w] == 0.0f, "drives 0: set word %d is %.9g, not 0", w, block[w]);
        }
        tvColorApply(block, in, o);
        CHECK(o[0] == 0.0f && o[1] == 0.0f && o[2] == 0.0f, "drives 0: white came out %.9g %.9g %.9g, not black",
              o[0], o[1], o[2]);
    }

    /* The block's layout (tvcolor.h): rows of four, the fourth word of each
     * row 0. tvcolor.c:119-120 stores 0.0f there, so exactly 0. */
    {
        static const int pad[] = {3, 7, 11, 15, 19, 23};
        float block[TV_COLOR_WORDS];
        TvColorParams sets[2];
        sets[0] = neutral();
        sets[1] = neutral();
        sets[1].white = 9300.0f;
        sets[1].phosphors = TV_PHOSPHORS_CRT;
        for (int s = 0; s < 2; s++) {
            tvColorMatrices(&sets[s], block);
            for (unsigned i = 0; i < sizeof(pad) / sizeof(pad[0]); i++) {
                CHECK(block[pad[i]] == 0.0f, "%s: padding word %d is %.9g, not 0", s ? "9300 K CRT" : "neutral", pad[i],
                      block[pad[i]]);
            }
        }
    }

    /* Neutral knobs: tint 0 and saturation 1 make turn the identity, so knobs
     * is back * yuv (tvcolor.c:89-93), yuv's inverse times yuv: the identity,
     * to double rounding and then the float store. */
    {
        float block[TV_COLOR_WORDS];
        p = neutral();
        tvColorMatrices(&p, block);
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                float want = r == c ? 1.0f : 0.0f;
                CHECK(fabsf(block[r * 4 + c] - want) < 1e-5f, "neutral knobs word %d is %.9g, not %g", r * 4 + c,
                      block[r * 4 + c], want);
            }
        }
    }

    /* The set's white balance: the row sums of words 12..23, the set's
     * matrix applied to white (1, 1, 1) of light. With every drive 1
     * (tvcolor.c:103-108), set * (1,1,1) = toDisplay * (phosphors to XYZ) *
     * (1,1,1); rgbToXyz (tvcolor.c:45-61) scales the three primaries so they
     * add up to the white (wx/wy, 1, (1-wx-wy)/wy), so the sums are
     * toDisplay times the set's white in XYZ, whatever the phosphors. Then
     * :109-117 divide by the largest sum. tvColorWhitePoint (:63-69) and
     * toDisplay (BT.709 with D65 inverted, about
     *   ( 3.2410 -1.5374 -0.4986 / -0.9692 1.8760 0.0416 / 0.0556 -0.2040 1.0570)),
     * worked in double:
     *   9300 K:  x 0.2831450, y 0.2971129, XYZ (0.9529880, 1, 1.4127361),
     *            sums (0.846817, 1.010996, 1.342260) -> (0.630889, 0.753205, 1)
     *   4000 K:  x 0.3823436, y 0.3837663, XYZ (0.9962930, 1, 0.6094598),
     *            sums (1.387689, 0.935643, 0.495629) -> (1, 0.674245, 0.357161)
     *   25000 K: x 0.2498537, y 0.2547995, XYZ (0.9805895, 1, 1.9440656),
     *            sums (0.671346, 1.006323, 1.905395) -> (0.352339, 0.528144, 1)
     *   6504 K:  x 0.3127141, y 0.3291191, XYZ (0.9501547, 1, 1.0882591),
     *            sums (0.999422, 1.000259, 0.999139) -> (0.999163, 1, 0.998881)
     * (6504 K's locus point is a hair off D65's 0.3127, 0.3290, so the white
     * is not quite (1, 1, 1).) */
    {
        static const struct {
            float white;
            int phosphors;
            float sum[3];
        } balance[] = {
            {9300.0f, TV_PHOSPHORS_CRT, {0.630889f, 0.753205f, 1.0f}},
            {4000.0f, TV_PHOSPHORS_DISPLAY, {1.0f, 0.674245f, 0.357161f}},
            {25000.0f, TV_PHOSPHORS_DISPLAY, {0.352339f, 0.528144f, 1.0f}},
            {6504.0f, TV_PHOSPHORS_CRT, {0.999163f, 1.0f, 0.998881f}},
        };
        for (unsigned i = 0; i < sizeof(balance) / sizeof(balance[0]); i++) {
            float block[TV_COLOR_WORDS];
            p = neutral();
            p.white = balance[i].white;
            p.phosphors = balance[i].phosphors;
            tvColorMatrices(&p, block);
            for (int r = 0; r < 3; r++) {
                const float* m = block + 12 + r * 4;
                float sum = m[0] + m[1] + m[2];
                CHECK(fabsf(sum - balance[i].sum[r]) < 1e-4f, "%.0f K %s: row %d sums to %.6f, not %.6f",
                      balance[i].white, balance[i].phosphors == TV_PHOSPHORS_CRT ? "CRT" : "display", r, sum,
                      balance[i].sum[r]);
            }
        }
    }

    if (failures == 0) {
        printf("tvcolortest: ok\n");
    }
    return failures ? 1 : 0;
}
