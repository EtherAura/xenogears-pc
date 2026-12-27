// Relative progress from the edge of the sharp range to full blur.
// Start with zero slope on either side of focus. The radius stays below
// the linear ramp until it meets the same maximum at the same depth.
float defocusRamp(float progress) {
    float t = clamp(progress, 0.0, 1.0);
    return t * t * (2.0 - t);
}
