/* The second window has its own SDL renderer. The streaming texture keeps
 * the last picture across exposes and resizes, even with vblanks paused. */
#include <SDL3/SDL.h>
#include <stdio.h>

#include "gpu.h"
#include "secondwindow.h"
#include "system/settings.h"

enum { WIDTH = 640, HEIGHT = 448 };

static SDL_Window* window;
static SDL_Renderer* renderer;
static SDL_Texture* picture;
static int failed;

void secondWindowClose(void) {
    if (picture) SDL_DestroyTexture(picture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    picture = NULL;
    renderer = NULL;
    window = NULL;
}

static void disable(void) {
    fprintf(stderr, "second window: %s, disabled for this run\n", SDL_GetError());
    secondWindowClose();
    failed = 1;
}

/* Prefer the right side. If neither side fits, use the edge with more
 * room, leaving the main window where it is. The compositor may override. */
static void position(SDL_PropertiesID props, SDL_Window* main) {
    SDL_Rect area;
    int x, y, w;
    if (!SDL_GetWindowPosition(main, &x, &y) || !SDL_GetWindowSize(main, &w, NULL) ||
        !SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(main), &area)) return;
    int left = x - area.x, right = area.x + area.w - (x + w);
    x += right >= WIDTH || right >= left ? w : -WIDTH;
    x = SDL_clamp(x, area.x, area.x + SDL_max(0, area.w - WIDTH));
    y = SDL_clamp(y, area.y, area.y + SDL_max(0, area.h - HEIGHT));
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
}

int secondWindowOpen(void) {
    if (window) return 1;
    if (failed) return 0;
    SDL_PropertiesID props = SDL_CreateProperties();
    if (props) {
        SDL_Window* main = presentWindow();
        if (main) {
            SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, SDL_GetWindowTitle(main));
            position(props, main);
        }
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, WIDTH);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, HEIGHT);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, false);
        window = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
    }
    if (window) renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer || !SDL_SetRenderVSync(renderer, 0)) {
        disable();
        return 0;
    }
    return 1;
}

int secondWindowIsOpen(void) {
    return window != NULL;
}

void secondWindowSize(int* w, int* h) {
    if (!window || !SDL_GetWindowSizeInPixels(window, w, h)) {
        *w = *h = 0;
    }
}

static void redraw(void) {
    if (!picture || (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED))) {
        return;
    }
    int w, h;
    secondWindowSize(&w, &h);
    if (w <= 0 || h <= 0) return;
    int scale = SDL_min(w / picture->w, h / picture->h);
    int dw = scale * picture->w, dh = scale * picture->h;
    if (!scale) { /* Below 1x, fit the whole picture. */
        float fit = SDL_min((float)w / picture->w, (float)h / picture->h);
        dw = (int)(fit * picture->w);
        dh = (int)(fit * picture->h);
    }
    SDL_FRect dst = {(w - dw) / 2, (h - dh) / 2, dw, dh};
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderTexture(renderer, picture, NULL, &dst);
    SDL_RenderPresent(renderer);
}

void secondWindowShow(const void* rgba, int w, int h) {
    if (!window) return;
    if (!picture || picture->w != w || picture->h != h) {
        if (picture) SDL_DestroyTexture(picture);
        picture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!picture || !SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_NEAREST) ||
            !SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE)) {
            disable();
            return;
        }
    }
    if (!SDL_UpdateTexture(picture, NULL, rgba, w * 4)) {
        disable();
        return;
    }
    redraw();
}

int secondWindowEvent(SDL_Event* e) {
    if (!window) return 0;
    if ((e->type >= SDL_EVENT_MOUSE_MOTION && e->type <= SDL_EVENT_MOUSE_WHEEL) ||
        (e->type >= SDL_EVENT_FINGER_DOWN && e->type <= SDL_EVENT_FINGER_CANCELED)) {
        return SDL_GetWindowFromEvent(e) == window;
    }
    if (e->type < SDL_EVENT_WINDOW_FIRST || e->type > SDL_EVENT_WINDOW_LAST ||
        e->type == SDL_EVENT_WINDOW_FOCUS_GAINED || e->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        return 0; /* Focus still drives rumble and touch. */
    }
    if (e->window.windowID != SDL_GetWindowID(window)) {
        /* SDL only sends QUIT for the last window. */
        if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            SDL_Window* main = presentWindow();
            if (main && e->window.windowID == SDL_GetWindowID(main)) e->type = SDL_EVENT_QUIT;
        }
        return 0;
    }
    switch (e->type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        secondWindowClose();
        settingsSet("second_screen", "off");
        settingsSave();
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        redraw();
        break;
    }
    return 1;
}
