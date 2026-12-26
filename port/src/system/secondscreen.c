/* settings.ini: second_screen=off (default), window or fullscreen. */
#include <SDL3/SDL.h>

#include "arena.h"
#include "cd/cd.h"
#include "env.h"
#include "gpu/secondwindow.h"
#include "main/game_state.h"
#include "secondscreen.h"
#include "settings.h"
#include "ui/l10n.h"
#include "ui/secondpanel.h"

#ifndef __ANDROID__
extern u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;

static const char* const modes[] = {"off", "window", "fullscreen"};

int secondScreenMode(void) {
    const char* value = settingsGet("second_screen");
    for (int i = 0; value && i < (int)SDL_arraysize(modes); i++) {
        if (!SDL_strcasecmp(value, modes[i])) return i;
    }
    return SECOND_SCREEN_OFF;
}

void secondScreenSetMode(int mode) {
    if (mode < 0 || mode >= (int)SDL_arraysize(modes)) return;
    settingsSet("second_screen", modes[mode]);
    settingsSave();
}

int secondScreenOpen(void) {
    return secondWindowIsOpen();
}

/* SDL's list ends with zero. If the game's display is unknown or already
 * gone, wait for its new display before risking covering the game. */
static SDL_DisplayID chooseDisplay(const SDL_DisplayID* displays, SDL_DisplayID game) {
    SDL_DisplayID other = 0;
    int found = 0;
    for (int i = 0; displays && displays[i]; i++) {
        if (displays[i] == game) found = 1;
        else if (!other) other = displays[i];
    }
    return found ? other : 0;
}

static SDL_DisplayID otherDisplay(void) {
    SDL_DisplayID game;
    SDL_DisplayID* displays = secondWindowDisplays(&game);
    SDL_DisplayID other = chooseDisplay(displays, game);
    SDL_free(displays);
    return other;
}

int secondScreenMissingDisplay(void) {
    return secondScreenMode() == SECOND_SCREEN_FULLSCREEN && !otherDisplay();
}

typedef struct {
    int scale, ready, playing, language;
    SecondPanelValues values;
} Picture;

/* A new window always needs its first picture, even if it was just closed. */
static int applySetting(void) {
    static int described;
    static unsigned revision;
    static SDL_DisplayID target; /* zero for windowed */
    if (!secondWindowTakeDisplayChange() && described && revision == settingsRevision()) return 0;
    if (!described) {
        settingsDescribe("second_screen", "second_screen: off (default), window (beside the game) or fullscreen "
                                          "(fills another display)");
        described = 1;
    }
    revision = settingsRevision();
    int mode = envFlag("XG_HEADLESS") ? SECOND_SCREEN_OFF : secondScreenMode();
    SDL_DisplayID display = mode == SECOND_SCREEN_FULLSCREEN ? otherDisplay() : 0;
    int wanted = mode == SECOND_SCREEN_WINDOW || display;
    if (secondScreenOpen()) {
        if (wanted && target == display) return 0;
        secondWindowClose();
    }
    if (!wanted || !secondWindowOpen(display)) return 0;
    target = display;
    if (cdDiscSectorCount()) secondPanelLoad();
    return 1;
}

static Picture currentPicture(void) {
    Picture picture = {0};
    int w, h;
    secondWindowSize(&w, &h);
    picture.scale = SDL_clamp(SDL_min(w / SECOND_PANEL_WIDTH, h / SECOND_PANEL_HEIGHT), 1, SECOND_PANEL_MAX_SCALE);
    picture.ready = secondPanelReady();
    if (picture.ready) {
        picture.language = l10nSerial();
        picture.playing = pcArenaGameLoaded();
        if (picture.playing) {
            picture.values = (SecondPanelValues){g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds,
                                                 gameState.m1924_gold};
        }
    }
    return picture;
}

static void showPicture(int opened) {
    static Picture last;
    static Uint64 shown;
    static uint32_t pixels[SECOND_PANEL_WIDTH * SECOND_PANEL_HEIGHT * SECOND_PANEL_MAX_SCALE * SECOND_PANEL_MAX_SCALE];
    if (!secondScreenOpen()) return;
    /* Sample again once the limit expires. Only remember a picture we sent. */
    if (!opened && SDL_GetTicks() - shown < 33) return;
    Picture now = currentPicture();
    if (!opened && !SDL_memcmp(&now, &last, sizeof now)) return;
    secondPanelDraw(pixels, now.scale, now.playing ? &now.values : NULL);
    secondWindowShow(pixels, SECOND_PANEL_WIDTH * now.scale, SECOND_PANEL_HEIGHT * now.scale);
    last = now;
    shown = SDL_GetTicks();
}

void secondScreenAfterEvents(void) {
    if (applySetting()) showPicture(1);
}

void secondScreenVBlank(void) {
    showPicture(applySetting());
}
#endif
