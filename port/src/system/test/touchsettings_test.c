/* The settings runner gives check its own directory and shares another
 * directory between the separate write and read processes. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "system/settings.h"
#include "system/touch.h"
#include "system/uihooks.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

int uiIsOpen(void) {
    return 0;
}

void uiRequestToggle(void) {
}

static int checkSavedValues(void) {
    CHECK(touchMode() == 2);
    CHECK(touchLayout() == 1);
    CHECK(touchSizePercent() == 125);
    CHECK(touchOpacityPercent() == 35);
    CHECK(touchAssignment(0, 0) == 4 && touchAssignment(0, 4) == 0);
    CHECK(touchAssignment(0, 1) == -1);
    CHECK(touchAssignment(1, 0) == 9 && touchAssignment(1, 9) == 0);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    const char* mode = argv[2];
    int check = strcmp(mode, "check") == 0;
    int write = strcmp(mode, "write") == 0;
    int read = strcmp(mode, "read") == 0;
    if (!check && !write && !read) {
        fprintf(stderr, "touchsettings_test: unknown mode '%s'\n", mode);
        return 2;
    }

    char path[1024];
    int length = SDL_snprintf(path, sizeof(path), "%s/settings.ini", argv[1]);
    CHECK(length >= 0 && length < (int)sizeof(path));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_unsetenv_unsafe("XG_TOUCH_PAD") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_TOUCH_PAD_LAYOUT") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_TOUCH_PAD_SIZE") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_TOUCH_PAD_OPACITY") == 0);

    if (check || write) {
        touchSetMode(2);
        touchSetLayout(1);
        touchSetSizePercent(125);
        touchSetOpacityPercent(35);
        touchAssign(0, 0, 4);
        touchAssign(0, 1, -1);
        touchAssign(1, 9, 9);
        touchAssign(1, 0, 9);
        CHECK(settingsSave());
    }
    if ((check || read) && checkSavedValues()) {
        return 1;
    }

    printf("touchsettings_test %s: %d checks passed\n", mode, checks);
    return 0;
}
