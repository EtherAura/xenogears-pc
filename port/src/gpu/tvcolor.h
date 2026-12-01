/*
 * TV colour (xg-bdf9): the picture's colours as a CRT television showed
 * them, applied where the present pass draws the picture
 * (shaders/present.frag), so with no shader preset it is what the window
 * shows, and with one it is the picture the preset is given (Source and
 * Original alike).
 *
 * A set took the console's R'G'B' signal through its knobs (tint and colour,
 * on the chroma), lit its own phosphors with it, and balanced them to its own
 * white with the three beams' drive. Consumer sets were bluer than a studio
 * monitor's D65: about 9300 K, the white of Japanese television and the
 * "cool" setting most sets shipped with. The model, two matrices:
 *
 *   knobs  on the signal (0..1, as sent): BT.601 luma, the colour-difference
 *          signals scaled as NTSC modulates them (SMPTE 170M: U = 0.492111
 *          (B' - Y'), V = 0.877283 (R' - Y')), turned by the tint (the
 *          subcarrier's phase) and scaled by the saturation (the colour knob)
 *   set    on light (the signal through the sRGB curve, so a grey stays the
 *          same grey and the tone is left to the display or the preset): the
 *          beams' drives, the phosphors' primaries with the set's white
 *          (the CIE daylight locus at that temperature, CIE 15) to XYZ, then
 *          XYZ to the display's BT.709 primaries with D65; scaled so the
 *          brightest channel of the set's white is 1
 *
 * Phosphors: SMPTE C (RP 145), the NTSC sets' and monitors' since 1979, or
 * the display's own (BT.709), where only the white and the knobs change.
 * Facts from the standards named; the code is this file's own.
 */
#ifndef PORT_GPU_TVCOLOR_H
#define PORT_GPU_TVCOLOR_H

#ifdef __cplusplus
extern "C" {
#endif

enum { TV_PHOSPHORS_CRT, TV_PHOSPHORS_DISPLAY };

typedef struct {
    float white;      /* the set's white, kelvin (daylight locus; 6504 is D65) */
    int phosphors;    /* TV_PHOSPHORS_* */
    float tint;       /* the hue knob, degrees: + greener, - redder */
    float saturation; /* the colour knob: 1 as sent, 0 grey */
    float drive[3];   /* the red, green and blue beams' drive, 1 full */
} TvColorParams;

/* present.frag's block: two 3x3 matrices as rows of 4 floats (the fourth 0):
 * words 0..11 the knobs' on the signal, 12..23 the set's on light. */
#define TV_COLOR_WORDS 24
void tvColorMatrices(const TvColorParams* p, float out[TV_COLOR_WORDS]);

/* The chromaticity of a white of `kelvin` on the CIE daylight locus
 * (4000..25000 K; clamped there). */
void tvColorWhitePoint(float kelvin, double* x, double* y);

/* The block applied to one colour, as present.frag does it (0..1 in and
 * out): the tests' and the tools' reference. */
void tvColorApply(const float block[TV_COLOR_WORDS], const float in[3], float out[3]);

#ifdef __cplusplus
}
#endif

#endif
