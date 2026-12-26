#ifndef BATTLECAM_LIMITS_H
#define BATTLECAM_LIMITS_H

/* Limits from sweeps of the command view around each arena. A floor or
 * wall may end at different angles to the left and right. A few sets
 * also expose the clear colour when looking too low or over the walls.
 * Angles are in degrees, distance in percent of the game's eye distance.
 * A zero pair means a full circle. Other zeros keep the usual ranges. */
typedef struct {
    unsigned char left, right, distance, low, high;
} BattleCameraLimits;

static inline BattleCameraLimits battleCameraLimits(int arena) {
    static const BattleCameraLimits limits[] = {
        /*      left right  far  low high */
        [0]  = {  48,  48, 105,  10,  55 },
        [1]  = {  60,  78, 110,   0,  42 },
        [4]  = {  42,  46, 100,  16,   0 },
        [5]  = {  90,  25, 100,  16,  45 },
        [6]  = {   0,   0,   0,  16,  40 },
        [8]  = {  32,  40, 105,  14,  65 },
        [9]  = {  30,  28, 100,  15,  35 },
        [10] = {  12,   6, 100,  15,  32 },
        [11] = {  32,  32, 100,  16,   0 },
        [13] = {  50,  50, 105,   0,  55 },
        [14] = {  26,   5, 100,  14,  50 },
        [15] = {  58,  30, 100,  16,   0 },
        [17] = {   7,  12, 100,  17,  45 },
        [18] = {  16,  50, 100,  16,  18 },
        [19] = {  20,  36, 100,  14,  30 },
        [21] = {  27,  25, 105,  14,   0 },
        [22] = {  24,  24, 100,  16,  55 },
        [23] = {   6,  32, 100,  16,  40 },
        [24] = {   6,  12, 100,  17,  45 },
        [26] = {  30,  46, 100,   0,  45 },
        [28] = {  14,  18, 110,  16,   0 },
        [29] = {  18,  18, 105,  14,  40 },
        [30] = {  40,  14, 100,  16,  55 },
        [31] = {  15,  16, 100,  16,  22 },
        [32] = {  20,  34, 100,  16,  50 },
        [34] = {   3,   3, 100,  16,  40 },
        [35] = {  20,  20, 105,  12,  35 },
        [36] = {  18,  18, 105,   0,  55 },
        [37] = {  40,  45, 100,  16,  40 },
        [38] = {  54,  54, 100,   0,  17 },
        [39] = {  22,  22, 100,  16,  18 },
        [40] = {   0,   0, 115,  16,   0 },
        [42] = {   0,   0, 110,  16,  45 },
        [48] = {  20,  15, 100,  16,  35 },
        [49] = {  42,   6, 100,  17,   0 },
        [50] = {  14,  14, 100,  16,  40 },
        [51] = {  40,  22, 100,  12,  17 },
        [52] = {  75, 100, 100,  16,  42 },
        [55] = { 100,  26, 110,  16,  45 },
        [56] = {  15,  15, 100,  16,  45 },
        [57] = {  40,  36, 100,  17,  40 },
        [58] = {   2,  60, 100,   0,  18 },
        [59] = {  36,  36, 100,  16,  45 },
        [60] = {  10,  12, 100,  17,   0 },
        [61] = {   0,   0, 100,  16,  18 },
        [62] = {  12,  10, 100,  16,  45 },
        [63] = {  50,  25, 100,  17,   0 },
        [64] = {   0,   0, 100,  15,  17 },
        [65] = {   0,   0, 100,  12,  17 },
        [66] = {   0,   0, 100,   0,  17 },
        [67] = {  32,  32, 105,  16,  40 },
        [73] = {  12,  10, 100,  17,  40 },
        [74] = {   0,   0,   0,  16,   0 },
    };
    if ((unsigned)arena >= sizeof limits / sizeof limits[0]) return (BattleCameraLimits){0};
    return limits[arena];
}

#endif
