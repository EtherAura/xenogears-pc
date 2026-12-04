#include "pc_wide.h"
#include "../../../test/check.h"

int pcWideView;
static int checks;
static int taggedDx;

void pcWidePrim(void* prim, int dx, unsigned int flags) {
    (void)prim;
    (void)flags;
    taggedDx = dx;
}

int main(void) {
    /* Margins in 320-wide field pixels. The native compass center is x=266. */
    static const struct {
        int viewMargin;
        int x4_3, x16_9, x21_9, xEdge;
    } cases[] = {
        {   0, 266, 266, 266, 266 }, /* 4:3 */
        {  56, 266, 322, 322, 322 }, /* 16:9 */
        { 120, 266, 322, 386, 386 }, /* 21:9 */
        { 268, 266, 322, 386, 534 }, /* 32:9 */
        {  20, 266, 286, 286, 286 }, /* between 4:3 and 16:9 */
    };
    for (unsigned int i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        pcWideView = cases[i].viewMargin;
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_4_3, pcWideView, 320, 8) == cases[i].x4_3);
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_16_9, pcWideView, 320, 8) == cases[i].x16_9);
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_21_9, pcWideView, 320, 8) == cases[i].x21_9);
        int dx = pcFieldCompassOffset(PC_FIELD_COMPASS_SCREEN_EDGE, pcWideView, 320, 8);
        CHECK(266 + dx == cases[i].xEdge);
        pcWideAnchorRight(NULL);
        CHECK(dx == taggedDx);
    }
    /* The field can switch to 640-wide output at four clocks per pixel. */
    CHECK(pcFieldCompassOffset(PC_FIELD_COMPASS_16_9, 240, 640, 4) == 108);
    CHECK(pcFieldCompassOffset(PC_FIELD_COMPASS_21_9, 108, 640, 4) == 108);
    printf("field-compass: %d checks passed\n", checks);
    return 0;
}
