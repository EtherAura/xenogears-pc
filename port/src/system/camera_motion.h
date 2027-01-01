#ifndef PORT_CAMERA_MOTION_H
#define PORT_CAMERA_MOTION_H

#include <math.h>

/* Each axis eases into and out of motion over twelve vblanks (200 ms at
 * 60 Hz) with a C2-smooth raised-cosine bell filter (power-of-two sum 512
 * so 30 Hz and 60 Hz float steps agree bit-for-bit). Integrate the same
 * filter over all the vblanks in a frame: at 30 Hz a frame travels as far
 * as two at 60 Hz, even on a tap. The weights sum to one, so neither
 * steady speed nor a tap's total travel changes. easeReverse controls
 * direction reversals while keeping 30 Hz and 60 Hz bit-for-bit identical:
 * 0 cancels the opposing tail immediately, 1 keeps the full 12-tap filter
 * running through zero, and 2 halves opposing taps per vblank for a crisp
 * C1 brake through zero in ~3-4 vblanks. */
enum { CAMERA_MOTION_TAPS = 12, CAMERA_MOTION_SUM = 512 };

typedef struct {
    float turn[CAMERA_MOTION_TAPS], tilt[CAMERA_MOTION_TAPS], zoom[CAMERA_MOTION_TAPS];
} CameraMotion;

/* A click often deflects the stick. Give the return priority over any
 * axes already held until the player lets them go. The next gesture is
 * free to interrupt the return. Keep this latch across scripted shots. */
static inline void cameraResetInput(int* waitNeutral, int recenter, float* turn, float* tilt, float* zoom) {
    if (recenter || *waitNeutral) {
        *waitNeutral = *turn || *tilt || *zoom;
        *turn = *tilt = *zoom = 0;
    }
}

static inline float cameraAxis(float prev[CAMERA_MOTION_TAPS], float input, int ticks, int easeReverse) {
    static const double weights[CAMERA_MOTION_TAPS + 1] = {
        4.0, 12.0, 25.0, 42.0, 60.0, 74.0, 78.0, 74.0, 60.0, 42.0, 25.0, 12.0, 4.0
    };
    if (!ticks) return 0;
    if (!isfinite(input)) input = 0;
    if (!easeReverse) {
        double history = 0;
        for (int j = 0; j < CAMERA_MOTION_TAPS; j++) history += prev[j];
        if (input * history < 0) {
            for (int j = 0; j < CAMERA_MOTION_TAPS; j++) prev[j] = 0;
        }
    }
    double sum = 0;
    for (int i = 0; i < ticks; i++) {
        if (easeReverse == 2 && input != 0.0f) {
            for (int j = 0; j < CAMERA_MOTION_TAPS; j++) {
                if (prev[j] * input < 0.0f) prev[j] *= 0.5f;
            }
        }
        sum += weights[0] * input;
        for (int j = 0; j < CAMERA_MOTION_TAPS; j++) sum += weights[j + 1] * prev[j];
        for (int j = CAMERA_MOTION_TAPS - 1; j > 0; j--) prev[j] = prev[j - 1];
        prev[0] = input;
    }
    return (float)(sum / ((double)CAMERA_MOTION_SUM * ticks));
}

static inline void cameraSmoothAxes(CameraMotion* motion, int ticks, float* turn, float* tilt, float* zoom, int easeTurn) {
    *turn = cameraAxis(motion->turn, *turn, ticks, easeTurn);
    *tilt = cameraAxis(motion->tilt, *tilt, ticks, 0);
    *zoom = cameraAxis(motion->zoom, *zoom, ticks, 0);
}

static inline void cameraSmoothBraked(CameraMotion* motion, int ticks, float* turn, float* tilt, float* zoom) {
    *turn = cameraAxis(motion->turn, *turn, ticks, 2);
    *tilt = cameraAxis(motion->tilt, *tilt, ticks, 2);
    *zoom = cameraAxis(motion->zoom, *zoom, ticks, 2);
}

static inline void cameraSmooth(CameraMotion* motion, int ticks, float* turn, float* tilt, float* zoom) {
    cameraSmoothAxes(motion, ticks, turn, tilt, zoom, 0);
}

#endif
