#ifndef PORT_GPU_SCENE_ENV_H
#define PORT_GPU_SCENE_ENV_H

/*
 * XG_TILT_RADIUS read as the tilt-shift's radius override (scene.c, xg-i7nb4).
 *
 * vk_scene.c hands the radius to dof.comp in 16ths in the low 16 bits of
 * DofConstants.tilt (the shown rows in the high ones), so the largest radius
 * that fits is 0xFFFF / 16 = 4095.9375 PS1 pixels: (int32_t)(r * 16 + 0.5)
 * stays <= 0xFFFF and the float-to-int conversion stays defined. NaN or a
 * negative value is -1, no override; every other value is kept as it was.
 */

#include <math.h>

#define SCENE_TILT_MAX 4095.9375 /* 0xFFFF sixteenths */

static inline float sceneEnvTilt(double v) {
    if (!(v >= 0.0)) return -1.0f; /* NaN, negative */
    if (v > SCENE_TILT_MAX) return (float)SCENE_TILT_MAX;
    return (float)v;
}

/*
 * The depth-of-field and lighting numbers read from the environment
 * (XG_DOF_BAND/RADIUS/GAIN, XG_LIGHTING/GLOW/SHAFTS/LIGHT_GAIN; xg-wluu4):
 * NaN, an infinity or a negative value gives the caller's default (for the
 * -1.0 ones, not set); every other value is kept unchanged (0 stays 0, the
 * documented XG_DOF_BAND=1e9 stays 1e9).
 */
static inline double sceneEnvNumber(double v, double def) {
    if (!isfinite(v) || v < 0.0) return def; /* NaN, +-inf, negative */
    return v;
}

#endif
