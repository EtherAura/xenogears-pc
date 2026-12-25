/* The map viewer's list of world maps (mapsview_modes.h): the mode each entry
 * starts in, and the list itself, the story stages of a made-up table and
 * then the special maps of modes 8 to 18. */
#include "mapsview_modes.h"

#include <stdio.h>

static int checks, failures;
static const char* at = ""; /* the list under test */
#define CHECK_CONTEXT fprintf(stderr, "%s: ", at)
#include "test/check.h"

#define UNTOUCHED 0x55555555

static const unsigned short fourStages[] = {0, 10, 20, 30, 0xFFFF};
static const unsigned short nineStages[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 0xFFFF};

static void mode(int progress, int want) {
    int got = mapsWorldMode(progress);

    EXPECTF(got == want, "%d starts in mode %d, not %d", progress, got, want);
}

/* The list at most max long: `stages` story stages 10 apart, then the special
 * maps from -8 down, `want` entries in all and nothing written past them. */
static void list(const char* name, const unsigned short* mapping, int stages, int max, int want) {
    int out[24];
    int i, n;

    at = name;
    for (i = 0; i < 24; i++) {
        out[i] = UNTOUCHED;
    }
    n = mapsWorldStageList(mapping, out, max);
    EXPECTF(n == want, "%d entries, not %d", n, want);
    for (i = 0; i < 24; i++) {
        int value = i >= want ? UNTOUCHED : i < stages ? i * 10 : -8 - (i - stages);
        EXPECTF(out[i] == value, "entry %d is %d, not %d", i, out[i], value);
    }
}

int main(void) {
    at = "modes";
    mode(0, 1);
    mode(100, 1);
    mode(-7, 1);
    mode(-8, 8);
    mode(-15, 15);
    mode(-16, 16);
    mode(-17, 17);
    mode(-18, 18);
    mode(-19, 1);

    list("four stages", fourStages, 4, 20, 15);          /* the last -18 */
    list("four stages, room for 4", fourStages, 4, 4, 4); /* the last 30 */
    list("nine stages", nineStages, 9, 20, 20);          /* the tenth -8, the last -18 */
    list("nine stages, room for 17", nineStages, 9, 17, 17); /* the last -15 */

    if (failures) {
        fprintf(stderr, "world map stages: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("world map stages: %d checks passed\n", checks);
    return 0;
}
