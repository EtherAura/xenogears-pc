#ifndef XG_EXTRAS_MODEL_TRS_H
#define XG_EXTRAS_MODEL_TRS_H

#include <math.h>

/* Column j of r at right angles to the other two: the cross product of the
 * two that follow it, made unit length. Those two parallel: r unchanged. */
static inline void modelCrossColumn(float r[3][3], int j) {
    int a = (j + 1) % 3, b = (j + 2) % 3;
    float n[3];
    for (int i = 0; i < 3; i++) {
        int y = (i + 1) % 3, z = (i + 2) % 3;
        n[i] = r[y][a] * r[z][b] - r[z][a] * r[y][b];
    }
    float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-6f) return;
    for (int i = 0; i < 3; i++) {
        r[i][j] = n[i] / len;
    }
}

/* Rotation and scale of rows m (the GTE's: out = m . v): scale per column,
 * the rotation as a unit quaternion (x, y, z, w).
 *
 * A column of length 0 (a part flat on that axis) says nothing about the
 * rotation, so it is filled from the others; its scale stays 0. One missing:
 * the cross product of the other two. Two missing: an axis well away from the
 * known column, squared to it, then the cross product. All three missing: no
 * rotation. */
static inline void modelDecompose(const float m[3][3], float q[4], float s[3]) {
    float r[3][3];
    int missing = 0, known = 0, fill = 0;
    for (int j = 0; j < 3; j++) {
        s[j] = sqrtf(m[0][j] * m[0][j] + m[1][j] * m[1][j] + m[2][j] * m[2][j]);
        int there = s[j] > 1e-6f;
        for (int i = 0; i < 3; i++) {
            r[i][j] = there ? m[i][j] / s[j] : (i == j ? 1.0f : 0.0f);
        }
        if (there) {
            known = j;
        } else {
            fill = j;
            missing++;
        }
    }
    if (missing == 2) {
        int c = (known + 1) % 3;
        if (fabsf(r[c][known]) > 0.9f) c = (known + 2) % 3;
        float along = r[c][known], v[3];
        for (int i = 0; i < 3; i++) {
            v[i] = (i == c ? 1.0f : 0.0f) - along * r[i][known];
        }
        float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        for (int i = 0; i < 3; i++) {
            r[i][c] = v[i] / len;
        }
        fill = 3 - known - c;
    }
    if (missing == 1 || missing == 2) modelCrossColumn(r, fill);
    float det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
                r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    if (det < 0) {
        s[0] = -s[0];
        for (int i = 0; i < 3; i++) {
            r[i][0] = -r[i][0];
        }
    }
    float tr = r[0][0] + r[1][1] + r[2][2];
    if (tr > 0) {
        float k = sqrtf(tr + 1.0f) * 2;
        q[3] = 0.25f * k;
        q[0] = (r[2][1] - r[1][2]) / k;
        q[1] = (r[0][2] - r[2][0]) / k;
        q[2] = (r[1][0] - r[0][1]) / k;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        float k = sqrtf(1.0f + r[0][0] - r[1][1] - r[2][2]) * 2;
        q[3] = (r[2][1] - r[1][2]) / k;
        q[0] = 0.25f * k;
        q[1] = (r[0][1] + r[1][0]) / k;
        q[2] = (r[0][2] + r[2][0]) / k;
    } else if (r[1][1] > r[2][2]) {
        float k = sqrtf(1.0f + r[1][1] - r[0][0] - r[2][2]) * 2;
        q[3] = (r[0][2] - r[2][0]) / k;
        q[0] = (r[0][1] + r[1][0]) / k;
        q[1] = 0.25f * k;
        q[2] = (r[1][2] + r[2][1]) / k;
    } else {
        float k = sqrtf(1.0f + r[2][2] - r[0][0] - r[1][1]) * 2;
        q[3] = (r[1][0] - r[0][1]) / k;
        q[0] = (r[0][2] + r[2][0]) / k;
        q[1] = (r[1][2] + r[2][1]) / k;
        q[2] = 0.25f * k;
    }
    float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) {
        q[i] = len > 0 ? q[i] / len : (i == 3 ? 1.0f : 0.0f);
    }
}

#endif
