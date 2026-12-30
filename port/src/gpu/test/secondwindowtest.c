/* Real SDL windows and software renderer, no display or Vulkan device. */
#include <SDL3/SDL.h>

#include "gpu/secondwindow.h"
#include "main/game_state.h"
#include "system/secondscreen.h"
#include "system/settings.h"
#include "test/env.h"
#include "ui/secondpanel.h"

static int checks, failures;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static SDL_Window* game;
SDL_Window* presentWindow(void) { return game; }

/* For the fullscreen checks, give the game a synthetic display so SDL's
 * real dummy display is the other one. */
static SDL_DisplayID gameDisplay;
static SDL_DisplayID* testDisplays(int* count) {
    if (!gameDisplay) return SDL_GetDisplays(count);
    SDL_DisplayID* ids = SDL_calloc(3, sizeof(*ids));
    if (ids) {
        ids[0] = gameDisplay;
        ids[1] = SDL_GetPrimaryDisplay();
    }
    if (count) *count = ids ? 2 : 0;
    return ids;
}

static SDL_DisplayID testDisplayForWindow(SDL_Window* w) {
    return gameDisplay && w == game ? gameDisplay : SDL_GetDisplayForWindow(w);
}

static enum { REFUSE_FULLSCREEN, REFUSE_POSITION } refuse;
static SDL_Window* positioned;
static int fullscreenRequests;

static bool testPosition(SDL_Window* w, int x, int y) {
    int center = SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetPrimaryDisplay());
    EXPECT(w != game && (SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN));
    EXPECT(x == center && y == center);
    positioned = w;
    /* Let SDL record the display even when the backend refuses the move. */
    return SDL_SetWindowPosition(w, x, y) && refuse != REFUSE_POSITION;
}

static bool testFullscreen(SDL_Window* w, bool on) {
    EXPECT(on && w == positioned && (SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN));
    positioned = NULL;
    fullscreenRequests++;
    return refuse != REFUSE_FULLSCREEN && SDL_SetWindowFullscreen(w, on);
}

#define SDL_GetDisplays testDisplays
#define SDL_GetDisplayForWindow testDisplayForWindow
#define SDL_SetWindowPosition testPosition
#define SDL_SetWindowFullscreen testFullscreen
#include "../secondwindow.c"
#undef SDL_SetWindowFullscreen
#undef SDL_SetWindowPosition
#undef SDL_GetDisplayForWindow
#undef SDL_GetDisplays

/* No disc or game. drawing() supplies the pictures for readback. */
GameState gameState;
u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;
int cdDiscSectorCount(void) { return 0; }
int pcArenaGameLoaded(void) { return 0; }
int l10nSerial(void) { return 0; }
void secondPanelLoad(void) {}
int secondPanelReady(void) { return 0; }
void secondPanelDraw(uint32_t* rgba, int scale, const SecondPanelValues* values) {
    (void)values;
    SDL_memset(rgba, 0, SECOND_PANEL_WIDTH * SECOND_PANEL_HEIGHT * scale * scale * sizeof(*rgba));
}

static int windows(int count, SDL_Window** other) {
    int n;
    SDL_Window** all = SDL_GetWindows(&n);
    CHECK(all && n == count);
    if (other) {
        *other = all[0] == game ? all[1] : all[0];
        CHECK(*other && *other != game);
    } else {
        CHECK(all[0] == game);
    }
    SDL_free(all);
    return 0;
}

static int fullscreen(void) {
    SDL_DisplayID target = SDL_GetPrimaryDisplay();
    CHECK(target);
    gameDisplay = target + 1;
    refuse = REFUSE_FULLSCREEN;
    secondScreenSetMode(SECOND_SCREEN_FULLSCREEN);
    secondScreenAfterEvents();
    CHECK(fullscreenRequests == 1 && !secondScreenOpen() && windows(1, NULL) == 0);
    CHECK(secondScreenMode() == SECOND_SCREEN_FULLSCREEN);

    /* No retry until the next change. This time only positioning fails. */
    refuse = REFUSE_POSITION;
    secondScreenVBlank();
    CHECK(fullscreenRequests == 1 && !secondScreenOpen());
    SDL_Event added = {.type = SDL_EVENT_DISPLAY_ADDED};
    CHECK(!secondWindowEvent(&added));
    secondScreenAfterEvents();
    SDL_Window* other;
    CHECK(secondScreenOpen() && windows(2, &other) == 0);
    CHECK(fullscreenRequests == 2 && SDL_GetDisplayForWindow(other) == target);
    CHECK((SDL_GetWindowFlags(other) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIDDEN)) == SDL_WINDOW_FULLSCREEN);
    CHECK(!(SDL_GetWindowFlags(game) & SDL_WINDOW_FULLSCREEN));
    secondScreenSetMode(SECOND_SCREEN_OFF);
    secondScreenAfterEvents();
    CHECK(!secondScreenOpen() && windows(1, NULL) == 0);
    gameDisplay = 0;
    return 0;
}

/* Run for the game alone, then for each window with both open. CLOSE is
 * checked separately because it changes the window count or the event. */
static int events(SDL_WindowID id, int other) {
    SDL_Event displays[] = {{.type = SDL_EVENT_DISPLAY_ADDED}, {.type = SDL_EVENT_DISPLAY_REMOVED}};
    for (int i = 0; i < (int)SDL_arraysize(displays); i++) {
        Uint32 type = displays[i].type;
        CHECK(!secondWindowEvent(&displays[i]) && displays[i].type == type);
        CHECK(secondWindowTakeDisplayChange() && !secondWindowTakeDisplayChange());
    }
    for (Uint32 type = SDL_EVENT_WINDOW_FIRST; type <= SDL_EVENT_WINDOW_LAST; type++) {
        if (type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) continue;
        SDL_Event e = {.window = {.type = type, .windowID = id}};
        int focus = type == SDL_EVENT_WINDOW_FOCUS_GAINED || type == SDL_EVENT_WINDOW_FOCUS_LOST;
        CHECK(secondWindowEvent(&e) == (other && !focus));
        CHECK(e.type == type);
        CHECK(secondWindowTakeDisplayChange() == (!other && type == SDL_EVENT_WINDOW_DISPLAY_CHANGED));
    }
    SDL_Event pointer[] = {
        {.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = id}},
        {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = id}},
        {.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .windowID = id, .which = SDL_TOUCH_MOUSEID}},
        {.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .windowID = id}},
        {.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .windowID = id}},
        {.tfinger = {.type = SDL_EVENT_FINGER_MOTION, .windowID = id}},
        {.tfinger = {.type = SDL_EVENT_FINGER_UP, .windowID = id}},
        {.tfinger = {.type = SDL_EVENT_FINGER_CANCELED, .windowID = id}},
    };
    for (int i = 0; i < (int)SDL_arraysize(pointer); i++) {
        CHECK(secondWindowEvent(&pointer[i]) == other);
    }
    SDL_Event pass[] = {
        {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = id}},
        {.key = {.type = SDL_EVENT_KEY_UP, .windowID = id}},
        {.text = {.type = SDL_EVENT_TEXT_INPUT, .windowID = id}},
        {.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .which = id}},
        {.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_UP, .which = id}},
        {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .which = id}},
        {.gdevice = {.type = SDL_EVENT_GAMEPAD_ADDED, .which = id}},
        {.gdevice = {.type = SDL_EVENT_GAMEPAD_REMOVED, .which = id}},
        {.type = SDL_EVENT_QUIT},
    };
    for (int i = 0; i < (int)SDL_arraysize(pass); i++) {
        Uint32 type = pass[i].type;
        CHECK(!secondWindowEvent(&pass[i]) && pass[i].type == type);
    }
    return 0;
}

/* When given a retired window ID, also check that both its events get through. */
static int pollQuits(SDL_WindowID old) {
    SDL_Event e;
    int quits = 0, closes = 0, exposes = 0;
    while (SDL_PollEvent(&e)) {
        if (secondWindowEvent(&e)) continue;
        if (e.type == SDL_EVENT_QUIT) quits++;
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == old) closes++;
        if (e.type == SDL_EVENT_WINDOW_EXPOSED && e.window.windowID == old) exposes++;
    }
    if (old) EXPECT(closes == 1 && exposes == 1);
    return quits;
}

static int queuedCloses(SDL_WindowID old) {
    SDL_Event mainClose = {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = SDL_GetWindowID(game)}};
    enum { SECOND_FIRST, MAIN_FIRST, WITH_UNRELATED, SECOND_ONLY, CASES };
    int quits[CASES];
    for (int order = 0; order < CASES; order++) {
        secondScreenSetMode(SECOND_SCREEN_WINDOW);
        secondScreenAfterEvents();
        SDL_Window* other;
        CHECK(secondScreenOpen() && windows(2, &other) == 0);
        /* Try the previous window's events both before and behind the close. */
        SDL_Event stale = {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = old}};
        SDL_Event expose = {.window = {.type = SDL_EVENT_WINDOW_EXPOSED, .windowID = old}};
        CHECK(SDL_PushEvent(&stale) && SDL_PushEvent(&expose));
        CHECK(pollQuits(old) == 0 && secondScreenOpen());

        /* Both requests arrive while SDL still sees two windows. */
        SDL_Event close = {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = SDL_GetWindowID(other)}};
        if (order == MAIN_FIRST) CHECK(SDL_PushEvent(&mainClose));
        CHECK(SDL_PushEvent(&close));
        if (order == SECOND_FIRST) CHECK(SDL_PushEvent(&mainClose));
        if (order == WITH_UNRELATED) CHECK(SDL_PushEvent(&stale) && SDL_PushEvent(&expose));
        CHECK(!SDL_HasEvent(SDL_EVENT_QUIT));
        quits[order] = pollQuits(order == WITH_UNRELATED ? old : 0);
        CHECK(!secondScreenOpen() && secondScreenMode() == SECOND_SCREEN_OFF);
        old = close.window.windowID;
    }
    EXPECTF(quits[SECOND_FIRST] == 1 && quits[MAIN_FIRST] == 1, "secondary first %d, main first %d",
            quits[SECOND_FIRST], quits[MAIN_FIRST]);
    CHECK(quits[WITH_UNRELATED] == 0 && quits[SECOND_ONLY] == 0);

    /* A later close of the last window comes with SDL's own quit. */
    SDL_Event quit = {.type = SDL_EVENT_QUIT};
    CHECK(SDL_PushEvent(&mainClose) && SDL_PushEvent(&quit));
    CHECK(pollQuits(0) == 1);

    secondScreenSetMode(SECOND_SCREEN_WINDOW);
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && pollQuits(0) == 0);
    secondScreenSetMode(SECOND_SCREEN_OFF);
    secondScreenAfterEvents();
    CHECK(!secondScreenOpen() && pollQuits(0) == 0);
    CHECK(!secondWindowEvent(&mainClose) && mainClose.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    return 0;
}

static SDL_Color pixels[224][320];

/* Check every output pixel, including all four edges of the black bars. */
static int readback(SDL_Renderer* r, int w, int h, int scale) {
    int width, height;
    secondWindowSize(&width, &height);
    CHECK(width == w && height == h);
    SDL_Surface* raw = SDL_RenderReadPixels(r, NULL);
    CHECK(raw && raw->w == w && raw->h == h);
    SDL_Surface* s = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    CHECK(s);
    int left = (w - 320 * scale) / 2, top = (h - 224 * scale) / 2;
    for (int y = 0; y < h; y++) {
        const Uint8* row = (const Uint8*)s->pixels + y * s->pitch;
        for (int x = 0; x < w; x++) {
            SDL_Color want = {0, 0, 0, 255};
            if (scale > 0 && x >= left && x < left + 320 * scale && y >= top && y < top + 224 * scale) {
                want = pixels[(y - top) / scale][(x - left) / scale];
            }
            if (SDL_memcmp(row + x * 4, &want, 4)) {
                fprintf(stderr, "secondwindowtest: wrong pixel at %d,%d of %dx%d\n", x, y, w, h);
                SDL_DestroySurface(s);
                return 1;
            }
        }
    }
    SDL_DestroySurface(s);
    return 0;
}

static int drawing(SDL_Window* window) {
    SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    CHECK((flags & SDL_WINDOW_RESIZABLE) && (flags & SDL_WINDOW_NOT_FOCUSABLE));
    SDL_Renderer* r = SDL_GetRenderer(window);
    int sync;
    CHECK(r && SDL_GetRenderVSync(r, &sync) && sync == 0);
    for (int y = 0; y < 224; y++) {
        for (int x = 0; x < 320; x++) pixels[y][x] = (SDL_Color){x, y, x ^ y, 255};
    }
    secondWindowShow(pixels, 320, 224);
    CHECK(readback(r, 640, 448, 2) == 0);

    SDL_Event e = {.window = {.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, .windowID = SDL_GetWindowID(window)}};
    CHECK(SDL_SetWindowSize(window, 555, 381));
    CHECK(secondWindowEvent(&e));
    CHECK(readback(r, 555, 381, 1) == 0);
    CHECK(SDL_SetWindowSize(window, 801, 503));
    CHECK(secondWindowEvent(&e));
    CHECK(readback(r, 801, 503, 2) == 0);

    /* Clear the target so a missed redraw cannot pass on the last frame. */
    CHECK(SDL_RenderClear(r));
    e.type = SDL_EVENT_WINDOW_RESTORED;
    CHECK(secondWindowEvent(&e));
    CHECK(readback(r, 801, 503, 2) == 0);
    CHECK(SDL_HideWindow(window));
    CHECK(SDL_RenderClear(r));
    pixels[0][0] = (SDL_Color){253, 127, 3, 255};
    secondWindowShow(pixels, 320, 224);
    e.type = SDL_EVENT_WINDOW_EXPOSED;
    CHECK(secondWindowEvent(&e));
    CHECK(readback(r, 801, 503, 0) == 0); /* hidden, still clear */
    CHECK(SDL_ShowWindow(window));
    CHECK(secondWindowEvent(&e));
    CHECK(readback(r, 801, 503, 2) == 0);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    CHECK(testSetEnv("SDL_VIDEO_DRIVER", "dummy") == 0);
    CHECK(testSetEnv("SDL_RENDER_DRIVER", "software") == 0);
    CHECK(testSetEnv("XG_SETTINGS", argv[1]) == 0);
    CHECK(testSetEnv("XG_HEADLESS", "0") == 0);
    CHECK(testSetEnv("XG_SECOND_SCREEN", "") == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    game = SDL_CreateWindow("game", 320, 224, 0);
    CHECK(game);
    SDL_WindowID id = SDL_GetWindowID(game);
    SDL_Event close = {.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = id}};
    secondScreenVBlank();
    CHECK(windows(1, NULL) == 0);
    CHECK(events(id, 0) == 0);
    CHECK(!secondWindowEvent(&close) && close.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED);

    settingsSet("second_screen", "window");
    secondScreenVBlank();
    SDL_Window* other;
    CHECK(secondScreenOpen() && windows(2, &other) == 0);
    CHECK(events(id, 0) == 0);
    CHECK(events(SDL_GetWindowID(other), 1) == 0);
    CHECK(drawing(other) == 0);
    CHECK(!secondWindowEvent(&close) && close.type == SDL_EVENT_QUIT);
    CHECK(secondScreenOpen() && !SDL_strcmp(settingsGet("second_screen"), "window"));

    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = SDL_GetWindowID(other);
    CHECK(secondWindowEvent(&close));
    CHECK(!secondScreenOpen() && !SDL_strcmp(settingsGet("second_screen"), "off"));
    CHECK(secondScreenMode() == SECOND_SCREEN_OFF);
    char* saved = SDL_LoadFile(argv[1], NULL);
    CHECK(saved && SDL_strstr(saved, "# second_screen:") && SDL_strstr(saved, "second_screen=off"));
    CHECK(SDL_strstr(saved, "fullscreen"));
    SDL_free(saved);
    secondScreenVBlank();
    CHECK(windows(1, NULL) == 0);
    CHECK(queuedCloses(close.window.windowID) == 0);

    /* The dummy driver has only the game's display. Switch in both
     * directions, checking SDL's window list after each choice. */
    secondScreenSetMode(SECOND_SCREEN_WINDOW);
    secondScreenAfterEvents();
    CHECK(secondScreenOpen() && windows(2, &other) == 0);
    secondScreenSetMode(SECOND_SCREEN_FULLSCREEN);
    secondScreenAfterEvents();
    CHECK(!secondScreenOpen() && windows(1, NULL) == 0);
    CHECK(secondScreenMissingDisplay() && secondScreenMode() == SECOND_SCREEN_FULLSCREEN);
    CHECK(!(SDL_GetWindowFlags(game) & SDL_WINDOW_FULLSCREEN));
    CHECK(events(id, 0) == 0);
    secondScreenSetMode(SECOND_SCREEN_WINDOW);
    secondScreenVBlank();
    CHECK(secondScreenOpen() && windows(2, &other) == 0);
    CHECK(!(SDL_GetWindowFlags(other) & SDL_WINDOW_FULLSCREEN));
    secondScreenSetMode(SECOND_SCREEN_OFF);
    secondScreenVBlank();
    CHECK(!secondScreenOpen() && windows(1, NULL) == 0);
    CHECK(fullscreen() == 0);

    settingsSet("second_screen", "window");
    secondScreenVBlank();
    CHECK(secondScreenOpen() && windows(2, &other) == 0);
    CHECK(secondWindowOpen(0) && windows(2, &other) == 0); /* open twice, one second window */
    secondWindowClose();
    CHECK(windows(1, NULL) == 0);
    CHECK(!SDL_strcmp(settingsGet("second_screen"), "window")); /* shutdown keeps the choice */

    /* A renderer failure cleans up the new window. Even a working driver
     * later in this run must not cause another attempt. */
    CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "missing-renderer", SDL_HINT_OVERRIDE));
    CHECK(!secondWindowOpen(0) && !secondScreenOpen() && windows(1, NULL) == 0);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE));
    CHECK(!secondWindowOpen(0) && windows(1, NULL) == 0);
    CHECK(!SDL_strcmp(settingsGet("second_screen"), "window"));
    SDL_DestroyWindow(game);
    SDL_Quit();
    if (failures) return 1;
    printf("secondwindowtest: %d checks passed\n", checks);
    return 0;
}
