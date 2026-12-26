#ifndef PORT_EXTRAS_GIF_TIMING_H
#define PORT_EXTRAS_GIF_TIMING_H

#include <math.h>

/* Browsers often stretch a one-hundredth delay. Sample the fewest whole
 * ticks that take at least two hundredths. Round elapsed time, carrying
 * the fraction into the next picture so a long move keeps its speed. */
typedef struct {
    int ticks;
    double hundredths, carry;
    int elapsed, sawSequence, done;
} XgGifTiming;

static inline XgGifTiming xgGifTiming(double ticksPerSecond) {
    int ticks = (int)ceil(ticksPerSecond / 50.0);
    XgGifTiming timing = {ticks, ticks * 100.0 / ticksPerSecond, 0.5, 0, 0, 0};
    return timing;
}

/* A simple pose has no sequence controller. An active sequence ending
 * or the viewer reaching its tick limit holds the last picture for half
 * a second. The whole clip, hold included, fits in twenty seconds. */
static inline int xgGifDelay(XgGifTiming* timing, int active, int atLimit) {
    if (timing->done) return 0;
    if (active) timing->sawSequence = 1;
    timing->done = atLimit || (timing->sawSequence && !active);
    int delay = 50;
    if (!timing->done) {
        timing->carry += timing->hundredths;
        delay = (int)timing->carry;
        timing->carry -= delay;
    }
    int left = 2000 - timing->elapsed;
    if (left <= delay + 1) { /* never leave a one-hundredth tail */
        delay = left;
        timing->done = 1;
    }
    timing->elapsed += delay;
    return delay;
}

#endif
