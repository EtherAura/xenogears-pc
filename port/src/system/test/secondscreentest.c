/* The real settings store and vblank hook, with a window that counts each
 * call and checks what it is given. No video subsystem. */
#include <SDL3/SDL.h>

#include "gpu/secondwindow.h"
#include "system/secondscreen.h"
#include "system/settings.h"
#include "test/env.h"

static int checks, failures;
#include "test/check.h"

static int opened, opens, closes, pictures;

int secondWindowOpen(void) {
    EXPECT(!opened);
    opens++;
    opened = 1;
    return 1;
}

int secondWindowIsOpen(void) { return opened; }

void secondWindowClose(void) {
    EXPECT(opened);
    closes++;
    opened = 0;
}

void secondWindowShow(const void* rgba, int w, int h) {
    pictures++;
    EXPECT(opened);
    EXPECT(w == 320 && h == 224 && rgba);
    if (!rgba || w != 320 || h != 224) return;
    const Uint8* p = rgba;
    EXPECT(p[0] < 64 && p[1] < 64 && p[2] < 64 && p[3] == 255);
    for (int i = 1; i < w * h; i++) {
        if (SDL_memcmp(p, p + i * 4, 4)) {
            EXPECTF(0, "pixel %d differs from the first", i);
            break;
        }
    }
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_SECOND_SCREEN", "") == 0);
    CHECK(testSetEnv("XG_HEADLESS", "0") == 0);
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && !opens && !pictures);
    settingsSet("second_screen", "off");
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && !opens && !closes);

    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(secondScreenOpen() && opens == 1 && pictures == 1);
    for (int i = 0; i < 120; i++) secondScreenVBlank();
    settingsSetInt("window_width", 800); /* a new revision, same choice */
    secondScreenVBlank();
    CHECK(secondScreenOpen() && opens == 1 && pictures == 1 && !closes);

    settingsSet("second_screen", "unknown");
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && closes == 1);
    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(secondScreenOpen() && opens == 2 && pictures == 2);
    settingsSet("second_screen", "off");
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && closes == 2);

    CHECK(testSetEnv("XG_HEADLESS", "1") == 0);
    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && opens == 2 && closes == 2 && pictures == 2);
    if (failures) return 1;
    printf("secondscreentest: %d checks passed\n", checks);
    return 0;
}
