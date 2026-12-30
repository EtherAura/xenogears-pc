/* Comparison view, without a device. */
#include <stdlib.h>
#include "gpu/split.h"

static int checks, writes, resets;
#include "test/check.h"

void gpuHostWrite(void) { ++writes; }
void interpolationReset(void) { ++resets; }

int main(void) {
    double p;
    CHECK(splitParse("1", &p) == SPLIT_LINE && p == 0.5);
    CHECK(splitParse("2", &p) == SPLIT_OLD && p == 0.5);
    CHECK(splitParse("1,30", &p) == SPLIT_LINE && p == 0.3);
    CHECK(splitParse("2,75", &p) == SPLIT_OLD && p == 0.75);
    CHECK(splitParse("1,0", &p) == SPLIT_LINE && p == 0.03);
    CHECK(splitParse("1,100", &p) == SPLIT_LINE && p == 0.97);
    const char* bad[] = {NULL, "", "0", "3", "on", "11", "1,", "2,z", "1,30x", "1,3,7", "1,-5", "1,120"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
        CHECK(splitParse(bad[i], &p) == SPLIT_OFF && p == 0.5);

    static char first[] = "XG_SPLIT=1,30", next[] = "XG_SPLIT=2";
    CHECK(!putenv(first));
    CHECK(splitPlace() == 0.3);
    CHECK(!putenv(next));
    CHECK(splitView() == SPLIT_LINE && splitPlace() == 0.3);
    splitSetView(SPLIT_LINE);
    splitSetPlace(0.3);
    CHECK(!writes && !resets);

    const int32_t window[] = {0, 0, 1000, 600}, fit[] = {100, 0, 800, 600};
    const int32_t zoom[] = {-200, 0, 1600, 600}, crop[] = {200, 0, 600, 600};
    CHECK(splitColumn(window, window, 1000) == 300);
    CHECK(splitColumn(fit, window, 1000) == 340);
    CHECK(splitColumn(zoom, zoom, 1000) == 300);
    CHECK(splitColumn(zoom, crop, 1000) == 380);
    CHECK(splitColumn(fit, window, 100) == -1);
    CHECK(splitColumn(fit, window, 101) == 100);
    CHECK(splitInputColumn(340, fit, 320) == 96);
    CHECK(splitInputColumn(300, zoom, 320) == 100);
    CHECK(splitInputColumn(301, zoom, 320) == 100);
    CHECK(splitInputColumn(75000, (int32_t[]){0, 0, 100000, 1}, 80000) == 60000);
    CHECK(splitThickness(200) == 2 && splitThickness(720) == 2);
    CHECK(splitThickness(900) == 3 && splitThickness(2160) == 6);

    splitSetPlace(-1);
    splitSetPlace(0);
    CHECK(splitPlace() == 0.03 && writes == 1 && resets == 1);
    splitSetPlace(2);
    splitSetPlace(0.97);
    CHECK(splitPlace() == 0.97 && writes == 2 && resets == 2);
    splitSetView(SPLIT_OLD);
    splitSetView(SPLIT_OLD);
    CHECK(splitView() == SPLIT_OLD && writes == 3 && resets == 3);
    splitSetView(SPLIT_OFF);
    CHECK(splitView() == SPLIT_OFF && writes == 4 && resets == 4);
    splitSetPlace(0.5);
    CHECK(splitColumn(fit, window, 1000) == 500 && writes == 5 && resets == 5);
    printf("splittest: %d checks passed\n", checks);
    return 0;
}
