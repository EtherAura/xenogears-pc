package io.github.etheraura.xgport;

/** Pick the closest mode to 60 Hz at the current resolution, or 0 for no preference. */
final class RefreshMode {
    private RefreshMode() {}

    static int pick(int width, int height, int[] ids, int[] widths, int[] heights, float[] rates) {
        int id = 0;
        float nearest = Float.POSITIVE_INFINITY;
        for (int i = 0; i < ids.length; i++) {
            if (widths[i] != width || heights[i] != height) continue;
            // Compare the endpoints directly because 60.3f - 60f is slightly less than 0.3f.
            if (rates[i] <= 59.7f || rates[i] >= 60.3f) continue;
            float distance = Math.abs(rates[i] - 60f);
            if (distance < nearest) {
                nearest = distance;
                id = ids[i];
            }
        }
        return id;
    }
}
