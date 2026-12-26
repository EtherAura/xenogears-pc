/* The gauntlet's stopwatch, with the actual touch layout and measured widths
 * supplied in place of ImGui. */
#include <string.h>
#include "system/gauntlet_clock.h"
#include "system/uihooks.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

int uiIsOpen(void) { return 0; }
void uiRequestToggle(void) {}

static int times(void) {
    char text[32];
    CHECK(!strcmp(gauntletTimeText(0, text, sizeof text), "0:00:00"));
    CHECK(!strcmp(gauntletTimeText(29, text, sizeof text), "0:00:00"));
    CHECK(!strcmp(gauntletTimeText(30, text, sizeof text), "0:00:01"));
    CHECK(!strcmp(gauntletTimeText(59, text, sizeof text), "0:00:01"));
    CHECK(!strcmp(gauntletTimeText(60, text, sizeof text), "0:00:01"));
    CHECK(!strcmp(gauntletTimeText(90, text, sizeof text), "0:00:02"));
    CHECK(!strcmp(gauntletTimeText(45195, text, sizeof text), "0:12:34"));
    CHECK(!strcmp(gauntletTimeText(215784, text, sizeof text), "1:00:00"));
    CHECK(!strcmp(gauntletTimeText(2157840, text, sizeof text), "10:00:00"));
    return 0;
}

/* The unit is skin::unitFor(w, h). Allow eight font pixels per character
 * here. In the game the font measures the actual translated line. */
static int place(int w, int h, int unit, int size, int fitsWithPad) {
    CHECK(gauntletClockSize(unit) == size);
    int elapsed = 7 * 8 * (size / 14), full = 22 * 8 * (size / 14);
    TouchControl controls[32];
    int count = touchControls(controls, 32, (float)w, (float)h);
    const TouchControl *menu = NULL, *r2 = NULL;
    for (int i = 0; i < count; i++) {
        if (controls[i].kind == TOUCH_MENU) menu = &controls[i];
        if (controls[i].kind == TOUCH_R2) r2 = &controls[i];
    }
    CHECK(menu && r2);
    for (int pad = 0; pad <= 1; pad++) {
        for (int best = 0; best <= 1; best++) {
            GauntletClockLayout at = gauntletClockPlace(w, h, unit, elapsed, best ? full : 0,
                                                       pad ? controls : NULL, pad ? count : 0);
            int end = at.x + (at.best ? full : elapsed);
            CHECK(at.best == (best && (!pad || fitsWithPad)));
            CHECK(at.x >= 0 && end <= w);
            CHECK(at.y == 4 * unit && at.y + size <= h * 16 / 240);
            if (pad) {
                CHECK(at.x > menu->x + menu->w / 2);
                CHECK(end == (int)floorf(r2->x - r2->w / 2) - 3 * unit);
            } else {
                CHECK(end == w - 16 * unit);
            }
        }
    }
    return 0;
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_TOUCH_PAD_LAYOUT", "buttons") == 0);
    CHECK(testSetEnv("XG_TOUCH_PAD_SIZE", "100") == 0);
    CHECK(testSetEnv("XG_TOUCH_CUTOUT", "") == 0);
    if (times() || place(640, 480, 1, 14, 0) || place(1280, 720, 2, 28, 1) || place(1280, 800, 2, 28, 1) ||
        place(2400, 1080, 3, 28, 1) || place(2208, 1840, 4, 42, 0)) return 1;
    printf("gauntlet clock: %d checks passed\n", checks);
    return 0;
}
