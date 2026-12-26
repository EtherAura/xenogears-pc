/* The real settings store and vblank hook, with a window that counts each
 * call and checks what it is given. No video subsystem. */
#include <SDL3/SDL.h>

#include "gpu/secondwindow.h"
#include "system/secondscreen.h"
#include "system/settings.h"
#include "test/env.h"

static Uint64 ms;
#define SDL_GetTicks() ms
#include "../secondscreen.c"
#undef SDL_GetTicks

static int checks, failures;
#include "test/check.h"

static int opened, opens, closes, pictures;
static SDL_DisplayID displays[4] = {17}, gameDisplay = 17, target;
static int displayChange;
static int disc, loads, ready, playing, language;
static int width = 320, height = 224, expectedScale = 1;
static int draws, empty;
static SecondPanelValues drawn;

GameState gameState;
u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;
int cdDiscSectorCount(void) { return disc; }
int pcArenaGameLoaded(void) { return playing; }
int l10nSerial(void) { return language; }
int secondPanelReady(void) { return ready; }
void secondPanelLoad(void) {
    EXPECT(disc && opened);
    loads++;
}

void secondPanelDraw(uint32_t* rgba, int scale, const SecondPanelValues* values) {
    EXPECT(scale == expectedScale);
    draws++;
    empty = values == NULL;
    if (values) drawn = *values;
    for (int i = 0; i < 320 * 224 * scale * scale; i++) rgba[i] = 0xff101010;
}

SDL_DisplayID* secondWindowDisplays(SDL_DisplayID* game) {
    *game = gameDisplay;
    SDL_DisplayID* copy = SDL_malloc(sizeof displays);
    if (copy) SDL_memcpy(copy, displays, sizeof displays);
    return copy;
}

int secondWindowTakeDisplayChange(void) {
    int changed = displayChange;
    displayChange = 0;
    return changed;
}

int secondWindowOpen(SDL_DisplayID display) {
    EXPECT(!opened);
    EXPECT(!display || display != gameDisplay);
    target = display;
    opens++;
    opened = 1;
    return 1;
}

int secondWindowIsOpen(void) { return opened; }

void secondWindowSize(int* w, int* h) {
    EXPECT(opened);
    *w = width;
    *h = height;
}

void secondWindowClose(void) {
    EXPECT(opened);
    closes++;
    opened = 0;
}

void secondWindowShow(const void* rgba, int w, int h) {
    pictures++;
    EXPECT(opened);
    EXPECT(w == 320 * expectedScale && h == 224 * expectedScale && rgba);
    if (!rgba || w != 320 * expectedScale || h != 224 * expectedScale) return;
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
    for (int i = 0; i < 120; i++) {
        ms += 17;
        secondScreenVBlank();
    }
    settingsSetInt("window_width", 800); /* a new revision, same choice */
    secondScreenVBlank();
    CHECK(secondScreenOpen() && opens == 1 && pictures == 1 && !closes);
    CHECK(!loads && empty);
    disc = 100; /* inserting a disc alone does not open the window again */
    ms += 33;
    secondScreenVBlank();
    CHECK(!loads && pictures == 1);
    disc = 0;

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
    CHECK(!loads);

    /* A failed read is not retried until the next opening. */
    CHECK(testSetEnv("XG_HEADLESS", "0") == 0);
    disc = 100;
    settingsSet("second_screen", "off");
    secondScreenVBlank();
    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(opens == 3 && pictures == 3 && loads == 1 && empty);
    ms += 100;
    settingsSetInt("window_width", 900);
    secondScreenVBlank();
    CHECK(pictures == 3 && loads == 1);
    settingsSet("second_screen", "off");
    secondScreenVBlank();
    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(opens == 4 && pictures == 4 && loads == 2);

    ready = 1; /* the menu got the look later, still at the title */
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 5 && empty);
    gameState.m1924_gold = 123;
    g_playTimeHours = 9;
    g_playTimeMinutes = 15;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 5 && empty);
    playing = 1;
    secondScreenVBlank();
    CHECK(pictures == 6 && !empty && drawn.hours == 9 && drawn.minutes == 15 && !drawn.seconds && drawn.money == 123);
    ms += 1000;
    secondScreenVBlank();
    CHECK(pictures == 6);
    g_playTimeSeconds++;
    secondScreenVBlank();
    CHECK(pictures == 7 && drawn.seconds == 1);

    ms += 10;
    gameState.m1924_gold = 456;
    secondScreenVBlank();
    ms += 22;
    gameState.m1924_gold = 789;
    secondScreenVBlank();
    CHECK(pictures == 7 && drawn.money == 123);
    ms++;
    secondScreenVBlank();
    CHECK(pictures == 8 && drawn.money == 789);
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 8);
    language++;
    secondScreenVBlank();
    CHECK(pictures == 9);

    width = 1500;
    height = 671;
    expectedScale = 2;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 10);
    width = 1400;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 10); /* still 2x */
    height = 672;
    expectedScale = 3;
    secondScreenVBlank();
    CHECK(pictures == 11);
    width = 1600;
    height = 1120;
    expectedScale = 4;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 12);
    width = 250;
    expectedScale = 1;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 13);
    playing = 0;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 14 && empty);
    g_playTimeHours = g_playTimeMinutes = g_playTimeSeconds = gameState.m1924_gold = 0;
    playing = 1;
    ms += 33;
    secondScreenVBlank();
    CHECK(pictures == 15 && !empty && !drawn.hours && !drawn.minutes && !drawn.seconds && !drawn.money);
    CHECK(loads == 2 && draws == pictures);

    /* Window to fullscreen with just the game's display. No setting changes
     * during hotplug or moves, even with vblanks paused in the menu. */
    CHECK(!target && !secondScreenMissingDisplay());
    CHECK(!chooseDisplay(displays, gameDisplay) && !chooseDisplay(NULL, gameDisplay));
    secondScreenSetMode(SECOND_SCREEN_FULLSCREEN);
    unsigned revision = settingsRevision();
    secondScreenAfterEvents();
    CHECK(!secondScreenOpen() && secondScreenMissingDisplay());
    CHECK(!SDL_strcmp(settingsGet("second_screen"), "fullscreen"));

    displays[1] = 42;
    CHECK(chooseDisplay(displays, 17) == 42 && chooseDisplay(displays, 42) == 17);
    displayChange = 1;
    secondScreenVBlank();
    CHECK(secondScreenOpen() && target == 42 && !secondScreenMissingDisplay() && pictures == 16);
    displays[2] = 9;
    CHECK(chooseDisplay(displays, 17) == 42 && chooseDisplay(displays, 9) == 17);
    CHECK(!chooseDisplay(displays, 0) && !chooseDisplay(displays, 99));
    displayChange = 1;
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && target == 42 && pictures == 16); /* still the first free display */
    gameDisplay = 42;
    displayChange = 1;
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && target == 17 && pictures == 17);

    displays[0] = 9; /* unplug the target with another still free */
    displays[2] = 0;
    displayChange = 1;
    secondScreenVBlank();
    CHECK(secondScreenOpen() && target == 9 && pictures == 18);
    displays[0] = 42;
    displays[1] = 0;
    displayChange = 1;
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && secondScreenMissingDisplay());
    CHECK(secondScreenMode() == SECOND_SCREEN_FULLSCREEN && settingsRevision() == revision);
    displays[1] = 53;
    displayChange = 1;
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && target == 53 && pictures == 19 && settingsRevision() == revision);

    secondScreenSetMode(SECOND_SCREEN_WINDOW);
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && !target && pictures == 20);
    secondScreenSetMode(SECOND_SCREEN_FULLSCREEN);
    secondScreenVBlank();
    CHECK(secondScreenOpen() && target == 53 && pictures == 21);
    secondScreenSetMode(SECOND_SCREEN_OFF);
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && opens == closes && draws == pictures);
    if (failures) return 1;
    printf("secondscreentest: %d checks passed\n", checks);
    return 0;
}
