/* TV colour's two matrices (tvcolor.h, xg-bdf9). */
#include "tvcolor.h"

#include <math.h>

#define PI 3.14159265358979323846

typedef double M3[3][3];

static void multiply(const M3 a, const M3 b, M3 out) {
    M3 r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
        }
    }
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out[i][j] = r[i][j];
        }
    }
}

/* By cofactors; the matrices here are never near singular. */
static void invert(const M3 m, M3 out) {
    double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    double c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    double c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    double k = det != 0.0 ? 1.0 / det : 0.0;
    out[0][0] = c00 * k;
    out[1][0] = c01 * k;
    out[2][0] = c02 * k;
    out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * k;
    out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * k;
    out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * k;
    out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * k;
    out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * k;
    out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * k;
}

/* Linear RGB on these primaries (x, y of red, green, blue) to XYZ, the white
 * (wx, wy) at luminance 1: each primary's XYZ at Y 1, scaled so the three
 * add up to the white (SMPTE RP 177's derivation). */
static void rgbToXyz(const double primaries[3][2], double wx, double wy, M3 out) {
    M3 p, inverse;
    for (int i = 0; i < 3; i++) {
        double x = primaries[i][0], y = primaries[i][1];
        p[0][i] = x / y;
        p[1][i] = 1.0;
        p[2][i] = (1.0 - x - y) / y;
    }
    invert(p, inverse);
    double white[3] = {wx / wy, 1.0, (1.0 - wx - wy) / wy};
    for (int i = 0; i < 3; i++) {
        double s = inverse[i][0] * white[0] + inverse[i][1] * white[1] + inverse[i][2] * white[2];
        for (int r = 0; r < 3; r++) {
            out[r][i] = p[r][i] * s;
        }
    }
}

void tvColorWhitePoint(float kelvin, double* x, double* y) {
    double t = kelvin < 4000.0f ? 4000.0 : kelvin > 25000.0f ? 25000.0 : (double)kelvin;
    double xd = t <= 7000.0 ? -4.6070e9 / (t * t * t) + 2.9678e6 / (t * t) + 0.09911e3 / t + 0.244063
                            : -2.0064e9 / (t * t * t) + 1.9018e6 / (t * t) + 0.24748e3 / t + 0.237040;
    *x = xd;
    *y = -3.0 * xd * xd + 2.870 * xd - 0.275;
}

static const double bt709[3][2] = {{0.640, 0.330}, {0.300, 0.600}, {0.150, 0.060}};
static const double smpteC[3][2] = {{0.630, 0.340}, {0.310, 0.595}, {0.155, 0.070}};
#define D65_X 0.3127
#define D65_Y 0.3290

/* BT.601 luma and the colour-difference signals as NTSC carries them. */
#define KR 0.299
#define KG 0.587
#define KB 0.114
#define U_SCALE 0.492111
#define V_SCALE 0.877283

void tvColorMatrices(const TvColorParams* p, float out[TV_COLOR_WORDS]) {
    /* The knobs: R'G'B' to Y'UV, U and V turned and scaled, back. */
    M3 yuv = {{KR, KG, KB},
              {-U_SCALE * KR, -U_SCALE * KG, U_SCALE * (1.0 - KB)},
              {V_SCALE * (1.0 - KR), -V_SCALE * KG, -V_SCALE * KB}};
    M3 back, knobs;
    invert(yuv, back);
    double a = p->tint * (PI / 180.0), s = p->saturation < 0.0f ? 0.0 : p->saturation;
    M3 turn = {{1.0, 0.0, 0.0}, {0.0, s * cos(a), -s * sin(a)}, {0.0, s * sin(a), s * cos(a)}};
    multiply(turn, yuv, knobs);
    multiply(back, knobs, knobs);

    /* The set: drives, its phosphors lit to its white, to the display's. */
    double wx, wy;
    tvColorWhitePoint(p->white, &wx, &wy);
    M3 set, display, toDisplay;
    rgbToXyz(p->phosphors == TV_PHOSPHORS_DISPLAY ? bt709 : smpteC, wx, wy, set);
    rgbToXyz(bt709, D65_X, D65_Y, display);
    invert(display, toDisplay);
    multiply(toDisplay, set, set);
    for (int c = 0; c < 3; c++) {
        double d = p->drive[c] < 0.0f ? 0.0 : p->drive[c];
        for (int r = 0; r < 3; r++) {
            set[r][c] *= d;
        }
    }
    double brightest = 0.0;
    for (int r = 0; r < 3; r++) {
        double w = set[r][0] + set[r][1] + set[r][2];
        brightest = w > brightest ? w : brightest;
    }
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            out[r * 4 + c] = (float)knobs[r][c];
            out[12 + r * 4 + c] = (float)(brightest > 0.0 ? set[r][c] / brightest : 0.0);
        }
        out[r * 4 + 3] = 0.0f;
        out[12 + r * 4 + 3] = 0.0f;
    }
}

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

void tvColorApply(const float block[TV_COLOR_WORDS], const float in[3], float out[3]) {
    float s[3], l[3];
    for (int r = 0; r < 3; r++) {
        const float* m = block + r * 4;
        s[r] = clamp01(m[0] * in[0] + m[1] * in[1] + m[2] * in[2]);
    }
    for (int i = 0; i < 3; i++) {
        l[i] = s[i] <= 0.04045f ? s[i] / 12.92f : powf((s[i] + 0.055f) / 1.055f, 2.4f);
    }
    for (int r = 0; r < 3; r++) {
        const float* m = block + 12 + r * 4;
        float v = clamp01(m[0] * l[0] + m[1] * l[1] + m[2] * l[2]);
        out[r] = v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1.0f / 2.4f) - 0.055f;
    }
}
