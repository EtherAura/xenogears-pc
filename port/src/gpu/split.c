#include "split.h"
#include "interpolation.h"
#include "system/env.h"

static int loaded;
static SplitView view;
static double place;

static double limited(double p) {
    return p < 0.03 ? 0.03 : p > 0.97 ? 0.97 : p;
}

SplitView splitParse(const char* text, double* position) {
    *position = 0.5;
    if (!text || (text[0] != '1' && text[0] != '2')) return SPLIT_OFF;
    if (text[1]) {
        if (text[1] != ',' || text[2] < '0' || text[2] > '9') return SPLIT_OFF;
        char* end;
        long percent = strtol(text + 2, &end, 10);
        if (*end || percent > 100) return SPLIT_OFF;
        *position = limited(percent / 100.0);
    }
    return text[0] == '1' ? SPLIT_LINE : SPLIT_OLD;
}

static void load(void) {
    if (loaded) return;
    view = splitParse(envText("XG_SPLIT"), &place);
    loaded = 1;
}

SplitView splitView(void) { load(); return view; }
double splitPlace(void) { load(); return place; }

static void changed(void) {
    gpuHostWrite(); /* the window may still hold the last picture */
    interpolationReset();
}

void splitSetView(SplitView v) {
    if (v != SPLIT_LINE && v != SPLIT_OLD) v = SPLIT_OFF;
    if (v == splitView()) return;
    view = v;
    changed();
}

void splitSetPlace(double p) {
    p = limited(p);
    if (p != p || p == splitPlace()) return;
    place = p;
    changed();
}

int splitColumn(const int32_t dest[4], const int32_t clip[4], int targetW) {
    int left = dest[0] > clip[0] ? dest[0] : clip[0];
    if (left < 0) left = 0;
    int64_t right = (int64_t)dest[0] + dest[2];
    int64_t end = (int64_t)clip[0] + clip[2];
    if (right > end) right = end;
    if (right > targetW) right = targetW;
    if (right <= left) return -1;
    return left + (int)((right - left) * splitPlace());
}

int splitInputColumn(int column, const int32_t dest[4], int inputW) {
    if (dest[2] <= 0 || inputW <= 0 || column < 0) return -1;
    return (int)(((int64_t)column - dest[0]) * inputW / dest[2]);
}

int splitThickness(int targetH) {
    int width = (int)(((int64_t)targetH + 180) / 360);
    return width < 2 ? 2 : width;
}
