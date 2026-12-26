/* settings.ini: second_screen=off (default) or window. */
#include <SDL3/SDL.h>

#include "env.h"
#include "gpu/secondwindow.h"
#include "secondscreen.h"
#include "settings.h"

int secondScreenOpen(void) {
    return secondWindowIsOpen();
}

void secondScreenVBlank(void) {
#ifndef __ANDROID__
    static int described;
    static unsigned revision;
    if (described && revision == settingsRevision()) return;
    if (!described) {
        settingsDescribe("second_screen", "second_screen: off (default) or window (a second window beside the game)");
        described = 1;
    }
    revision = settingsRevision();
    const char* value = settingsGet("second_screen");
    if (!value || SDL_strcasecmp(value, "window") != 0 || envFlag("XG_HEADLESS")) {
        if (secondScreenOpen()) secondWindowClose();
        return;
    }
    if (!secondScreenOpen() && secondWindowOpen()) {
        /* The texture keeps this picture until the window closes. */
        enum { W = 320, H = 224 };
        static SDL_Color dark[W * H];
        for (int i = 0; i < W * H; i++) dark[i] = (SDL_Color){16, 16, 16, 255};
        secondWindowShow(dark, W, H);
    }
#endif
}
