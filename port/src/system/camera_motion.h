#ifndef PORT_CAMERA_MOTION_H
#define PORT_CAMERA_MOTION_H

#include <math.h>

/* Each axis eases into and out of motion over four vblanks. Integrate
 * the same 1:4:6:4:1 filter over all the vblanks in a frame: at 30 Hz
 * a frame travels as far as two at 60 Hz, even on a tap. The weights
 * sum to one, so neither the speed nor a tap's total travel changes.
 * Reverse immediately instead of finishing a turn the player cancelled. */
typedef struct {
    float turn[4], tilt[4], zoom[4];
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

static inline float cameraAxis(float prev[4], float input, int ticks) {
    if (!ticks) return 0;
    if (!isfinite(input)) input = 0;
    if (input * (prev[0] + prev[1] + prev[2] + prev[3]) < 0)
        prev[0] = prev[1] = prev[2] = prev[3] = 0;
    double sum = 0;
    for (int i = 0; i < ticks; i++) {
        sum += input + 4.0 * prev[0] + 6.0 * prev[1] + 4.0 * prev[2] + prev[3];
        prev[3] = prev[2];
        prev[2] = prev[1];
        prev[1] = prev[0];
        prev[0] = input;
    }
    return (float)(sum / (16 * ticks));
}

static inline void cameraSmooth(CameraMotion* motion, int ticks, float* turn, float* tilt, float* zoom) {
    *turn = cameraAxis(motion->turn, *turn, ticks);
    *tilt = cameraAxis(motion->tilt, *tilt, ticks);
    *zoom = cameraAxis(motion->zoom, *zoom, ticks);
}

#endif
