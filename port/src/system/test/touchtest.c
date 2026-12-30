/* The touch pad (touch.c) on a window of SDL's dummy video driver: both
 * layouts on screens of several shapes and at several sizes (every control on
 * the screen, none over another), then fingers: the left stick's directions,
 * the right stick and the camera's buttons, and what shows with which of the
 * camera's features; last, display cutouts (XG_TOUCH_CUTOUT): no control on
 * one, the layout's rules kept, nothing moved by one that covers nothing;
 * then over the settings menu (touchMenuEvent): the fingers on controls and
 * their mouse the pad's, the others the menu's, the buttons held as the
 * menu reads them, a gameplay touch canceled in the menu, the menu button,
 * an automatic pad shown by a touch.
 * Focus loss and backgrounding release touches without firing lift actions.
 * Late events are ignored and finger IDs can be reused. After a resize and
 * cutout change during focus loss, the first touch uses the new layout
 * for each safe area, pixel size and orientation notification.
 * Settings stay in memory (XG_SETTINGS=none). */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system/photo.h"
#include "system/settings.h"
#include "system/touch.h"
#include "test/env.h"

static int secondChosen, lineOpen, secondRequests;
int secondTextReady(void) { return secondChosen && lineOpen; }
void uiRequestSecondText(void) { secondRequests++; }
static int features, toggles;
int padCameraFeatures(void) { return features; }
void padFirstPerson(void) { toggles++; }
static int menuOpen, menuToggles, hotkeyPresses, lastKey, lastMod;
static int extrasOpen, extrasCloses;
int uiIsOpen(void) { return menuOpen; }
void uiRequestToggle(void) { menuToggles++; }
int extrasIsOpen(void) { return extrasOpen; }
void extrasRequestClose(void) { extrasCloses++; }
void photoWant(void) { abort(); } /* the touch pad asks padHotkey */
static int fast;
int gameSpeedToggle(void) { ++fast; return 1; }
void padHotkey(int scancode, int mod) {
    lastKey = scancode;
    lastMod = mod;
    hotkeyPresses++;
}

static int checks, failures;
static char context[160];
#define CHECK_CONTEXT ((void)(context[0] != '\0' && fprintf(stderr, "%s: ", context)))
#include "test/check.h"

#define B_L1 0x0004
#define B_UP 0x1000
#define B_RIGHT 0x2000
#define B_DOWN 0x4000
#define B_LEFT 0x8000
#define B_CIRCLE 0x0020
#define B_CROSS 0x0040

static SDL_Window* window;
SDL_Window* presentWindow(void) { return window; }
static const float W = 2400, H = 1080;

static SDL_Point windowPixels(void) {
    SDL_Point size = {0};
    EXPECT(SDL_GetWindowSizeInPixels(window, &size.x, &size.y) && size.x > 0 && size.y > 0);
    return size;
}

static void finger(Uint32 type, int id, float x, float y) {
    SDL_Point size = windowPixels();
    if (size.x <= 0 || size.y <= 0) return;
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.tfinger.windowID = SDL_GetWindowID(window);
    e.tfinger.fingerID = (SDL_FingerID)(id + 1);
    e.tfinger.x = x / size.x;
    e.tfinger.y = y / size.y;
    touchEvent(&e);
}

/* The same over the settings menu: 1 when the pad takes it. */
static int menuFinger(Uint32 type, int id, float x, float y) {
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.tfinger.windowID = SDL_GetWindowID(window);
    e.tfinger.fingerID = (SDL_FingerID)(id + 1);
    e.tfinger.x = x / W;
    e.tfinger.y = y / H;
    return touchMenuEvent(&e);
}

/* A mouse event over the settings menu (the dummy driver's window: its coordinates are its
 * pixels), from the touch's mouse or another; 1 when the pad takes it. */
static int menuMouse(Uint32 type, SDL_MouseID which, float x, float y, int held) {
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        e.motion.windowID = SDL_GetWindowID(window);
        e.motion.which = which;
        e.motion.x = x;
        e.motion.y = y;
        e.motion.state = held ? SDL_BUTTON_LMASK : 0;
    } else {
        e.button.windowID = SDL_GetWindowID(window);
        e.button.which = which;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.x = x;
        e.button.y = y;
    }
    return touchMenuEvent(&e);
}

static int isRound(int kind) {
    return (kind >= TOUCH_CROSS && kind <= TOUCH_TRIANGLE) || kind == TOUCH_MENU || kind == TOUCH_HOTKEYS ||
           kind == TOUCH_STICK_LEFT || kind == TOUCH_STICK_RIGHT || kind == TOUCH_VIEW || kind == TOUCH_RECENTRE ||
           kind == TOUCH_SECOND_TEXT;
}

/* Whether two controls' figures share a point. */
static int overlap(const TouchControl* a, const TouchControl* b) {
    if (isRound(a->kind) && isRound(b->kind)) {
        float dx = a->x - b->x, dy = a->y - b->y, r = a->w / 2 + b->w / 2;
        return dx * dx + dy * dy < r * r;
    }
    if (isRound(b->kind)) {
        const TouchControl* t = a;
        a = b;
        b = t;
    }
    if (isRound(a->kind)) { /* a circle and a box: the box's nearest point */
        float nx = fmaxf(b->x - b->w / 2, fminf(a->x, b->x + b->w / 2));
        float ny = fmaxf(b->y - b->h / 2, fminf(a->y, b->y + b->h / 2));
        float dx = a->x - nx, dy = a->y - ny;
        return dx * dx + dy * dy < a->w / 2 * a->w / 2;
    }
    return fabsf(a->x - b->x) < (a->w + b->w) / 2 && fabsf(a->y - b->y) < (a->h + b->h) / 2;
}

/* Whether a control's figure (a round one's circle, the D-pad's plus, a box) meets a rectangle. */
static int onRect(const TouchControl* c, float x0, float y0, float x1, float y1) {
    if (isRound(c->kind)) {
        float nx = fmaxf(x0, fminf(c->x, x1)), ny = fmaxf(y0, fminf(c->y, y1));
        return (c->x - nx) * (c->x - nx) + (c->y - ny) * (c->y - ny) < c->w / 2 * c->w / 2;
    }
    if (c->kind == TOUCH_DPAD) {
        float arm = c->w * 0.175f, half = c->w / 2;
        return (c->x + arm > x0 && c->x - arm < x1 && c->y + half > y0 && c->y - half < y1) ||
               (c->x + half > x0 && c->x - half < x1 && c->y + arm > y0 && c->y - arm < y1);
    }
    return c->x + c->w / 2 > x0 && c->x - c->w / 2 < x1 && c->y + c->h / 2 > y0 && c->y - c->h / 2 < y1;
}

static const TouchControl* find(const TouchControl* cs, int n, int kind) {
    for (int i = 0; i < n; i++)
        if (cs[i].kind == kind) return &cs[i];
    return NULL;
}

/* After suspension only a fresh touch can hold a control (-1 for none). */
static void resumeChecks(int menus, int hotkeys, int active) {
    int stick = active == TOUCH_STICK_RIGHT, cross = active == TOUCH_CROSS, l1 = active == TOUCH_L1;
    float cx = 1, cy = 1;
    int back = 1;
    EXPECT(touchCamera(&cx, &cy, &back) == stick);
    if (stick) EXPECT(fabsf(cx) < 0.001f && fabsf(cy + 1) < 0.001f);
    else EXPECT(cx == 0 && cy == 0);
    EXPECT(back == 0);
    EXPECT(touchVBlank() == (cross ? B_CROSS : l1 ? B_L1 : 0));
    EXPECT(touchButtonHeld("cross") == cross);
    EXPECT(touchButtonHeld("l1") == l1);
    EXPECT(menuToggles == menus);
    EXPECT(hotkeyPresses == hotkeys);
    EXPECT(touchMode() == 2 && touchShown());

    TouchControl cs[32];
    SDL_Point size = windowPixels();
    int n = touchControls(cs, 32, size.x, size.y);
    EXPECT(find(cs, n, TOUCH_HOTKEY) != NULL);
    for (int i = 0; i < n; i++) {
        EXPECTF(cs[i].pressed == ((cross || l1) && cs[i].kind == active) &&
                cs[i].held == (stick && cs[i].kind == TOUCH_STICK_RIGHT),
                "kind %d hotkey %d, pressed %d held %d", cs[i].kind, cs[i].hotkey, cs[i].pressed, cs[i].held);
    }
}

/* Keep setup independent of any single notification under test. */
static int controlsWithCutout(TouchControl* cs, float width, const char* cutout) {
    const SDL_Event area = {.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED};
    const SDL_Event pixels = {.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED};
    EXPECT(testSetEnv("XG_TOUCH_CUTOUT", cutout) == 0);
    touchInputSeen(&area);
    touchInputSeen(&pixels);
    return touchControls(cs, 32, width, H);
}

static int resizeWindow(int width) {
    CHECK(SDL_SetWindowSize(window, width, (int)H));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST); /* Deliver only the event chosen by the test. */
    SDL_Point size = windowPixels();
    CHECK(size.x == width && size.y == H);
    return 0;
}

static int resumeLayoutChecks(void) {
    static const struct {
        Uint32 type;
        const char* name;
    } changes[] = {
        {SDL_EVENT_WINDOW_SAFE_AREA_CHANGED, "WINDOW_SAFE_AREA_CHANGED"},
        {SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, "WINDOW_PIXEL_SIZE_CHANGED"},
        {SDL_EVENT_DISPLAY_ORIENTATION, "DISPLAY_ORIENTATION"},
    };
    const SDL_Event lost = {.type = SDL_EVENT_WINDOW_FOCUS_LOST};
    const int held[] = {TOUCH_CROSS, TOUCH_MENU, TOUCH_HOTKEY, TOUCH_HOTKEYS};
    const int count = sizeof held / sizeof held[0];
    const int wide = 3200;
    const char* cutout = "0,0.13,0.10,0.09";
    int menus = menuToggles, hotkeys = hotkeyPresses;
    TouchControl before[32], after[32], resized[32];

    snprintf(context, sizeof context, "resize during focus loss");
    CHECK(touchMode() == 1 && touchLayout() == 0 && touchSizePercent() == 100);
    int n = touchControls(before, 32, W, H);
    const TouchControl* row = find(before, n, TOUCH_HOTKEYS);
    CHECK(row && !find(before, n, TOUCH_HOTKEY));
    touchSetMode(2);
    finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y);
    finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);

    /* Widening alone leaves L1 in place. The cutout must separate even the hit margins. */
    int m = controlsWithCutout(after, wide, cutout);
    const TouchControl* moved = find(after, m, TOUCH_L1);
    int p = controlsWithCutout(resized, wide, "");
    const TouchControl* plain = find(resized, p, TOUCH_L1);
    CHECK(moved && plain);
    EXPECT(moved->x - plain->x > (moved->w + plain->w) / 2 + 0.16f * (moved->h + plain->h));

    for (unsigned i = 0; i < sizeof changes / sizeof changes[0]; i++) {
        const SDL_Event changed = {.type = changes[i].type};
        for (int old = 0; old < 2; old++) {
            snprintf(context, sizeof context, "%s first touch at %s L1", changes[i].name, old ? "old" : "new");
            n = controlsWithCutout(before, W, "");
            resumeChecks(menus, hotkeys, -1);
            for (int f = 0; f < count; f++) {
                const TouchControl* c = find(before, n, held[f]);
                CHECK(c != NULL);
                finger(SDL_EVENT_FINGER_DOWN, f, c->x, c->y);
            }
            EXPECT(touchVBlank() == B_CROSS);
            n = touchControls(before, 32, W, H);
            const TouchControl* original = find(before, n, TOUCH_L1);
            CHECK(original && original->x == plain->x && original->y == plain->y);
            const TouchControl* target = old ? original : moved;
            int active = old ? -1 : TOUCH_L1;
            for (int f = 0; f < count; f++) {
                const TouchControl* c = find(before, n, held[f]);
                EXPECTF(c && c->pressed, "kind %d before focus loss", held[f]);
            }

            touchEvent(&lost);
            CHECK(resizeWindow(wide) == 0);
            CHECK(testSetEnv("XG_TOUCH_CUTOUT", cutout) == 0);
            /* The first down must read the cutout before any layout query or vblank. */
            touchInputSeen(&changed);
            finger(SDL_EVENT_FINGER_DOWN, count, target->x, target->y);
            resumeChecks(menus, hotkeys, active);
            for (int f = 0; f < count; f++) {
                const TouchControl* c = find(after, m, held[f]);
                CHECK(c != NULL);
                finger(SDL_EVENT_FINGER_MOTION, f, c->x + 1, c->y);
                resumeChecks(menus, hotkeys, active);
                finger(SDL_EVENT_FINGER_UP, f, c->x, c->y);
                resumeChecks(menus, hotkeys, active);
            }
            finger(SDL_EVENT_FINGER_UP, count, target->x, target->y);
            resumeChecks(menus, hotkeys, -1);
            CHECK(resizeWindow((int)W) == 0);
        }
    }
    n = controlsWithCutout(before, W, "");
    row = find(before, n, TOUCH_HOTKEYS);
    CHECK(row != NULL);
    finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y);
    finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);
    touchSetMode(1);
    n = touchControls(before, 32, W, H);
    EXPECT(find(before, n, TOUCH_HOTKEY) == NULL);
    context[0] = '\0';
    return 0;
}

/* Every control of this layout on a w x h screen: on it, and clear of the others.
 * When the second-language button is present, toggling it off must leave every other
 * control in the exact same place and size, and opening another line must put the
 * button back in the exact same place and size. */
static void layoutChecks(float w, float h) {
    TouchControl cs[32];
    int n = touchControls(cs, 32, w, h);
    EXPECT(n >= 13 && n <= 32);
    EXPECT((find(cs, n, TOUCH_SECOND_TEXT) != NULL) == secondTextReady());
    for (int i = 0; i < n; i++) {
        const TouchControl* c = &cs[i];
        EXPECTF(c->x - c->w / 2 >= 0 && c->x + c->w / 2 <= w && c->y - c->h / 2 >= 0 && c->y + c->h / 2 <= h,
                "control %d (kind %d) at %.0f,%.0f size %.0f x %.0f", i, c->kind, c->x, c->y, c->w, c->h);
        for (int k = i + 1; k < n; k++)
            EXPECTF(!overlap(c, &cs[k]), "kinds %d and %d", c->kind, cs[k].kind);
    }
    if (secondTextReady()) {
        int savedLine = lineOpen;
        TouchControl without[32], again[32];
        lineOpen = 0;
        int nw = touchControls(without, 32, w, h);
        EXPECT(find(without, nw, TOUCH_SECOND_TEXT) == NULL);
        EXPECT(n == nw + 1);
        int j = 0;
        for (int i = 0; i < n; i++) {
            if (cs[i].kind == TOUCH_SECOND_TEXT) continue;
            EXPECTF(j < nw && cs[i].kind == without[j].kind && cs[i].hotkey == without[j].hotkey &&
                    cs[i].x == without[j].x && cs[i].y == without[j].y &&
                    cs[i].w == without[j].w && cs[i].h == without[j].h,
                    "kind %d hotkey %d moved from (%.2f,%.2f %.2fx%.2f) to (%.2f,%.2f %.2fx%.2f)",
                    cs[i].kind, cs[i].hotkey, j < nw ? without[j].x : 0.0f, j < nw ? without[j].y : 0.0f,
                    j < nw ? without[j].w : 0.0f, j < nw ? without[j].h : 0.0f,
                    cs[i].x, cs[i].y, cs[i].w, cs[i].h);
            j++;
        }
        EXPECT(j == nw);
        lineOpen = savedLine;
        int na = touchControls(again, 32, w, h);
        const TouchControl* first = find(cs, n, TOUCH_SECOND_TEXT);
        const TouchControl* repeat = find(again, na, TOUCH_SECOND_TEXT);
        EXPECT(first != NULL && repeat != NULL);
        if (first != NULL && repeat != NULL)
            EXPECTF(first->x == repeat->x && first->y == repeat->y && first->w == repeat->w && first->h == repeat->h,
                    "second-language button moved between lines: (%.2f,%.2f %.2f) vs (%.2f,%.2f %.2f)",
                    first->x, first->y, first->w, repeat->x, repeat->y, repeat->w);
    }
}

/* The hotkeys keep their numbers and their names. Only visible buttons
 * count towards the width, so each row stays centred between L1 and R1. */
static int photoRow(float w, float h, int on) {
    static const char* const labels[] = {"Save", "Load", "Slot", "Disc", "Aspect", "Scale", "Filter", "Fill", "Photo"};
    TouchControl cs[32];
    int n = touchControls(cs, 32, w, h), seen = 0;
    float first = 0, last = 0;
    for (int i = 0; i < n; i++) {
        const TouchControl* c = &cs[i];
        if (c->kind != TOUCH_HOTKEY) continue;
        CHECK(c->hotkey == seen && seen < (int)SDL_arraysize(labels));
        CHECK(SDL_strcmp(touchHotkeyLabel(c->hotkey), labels[seen]) == 0);
        if (!seen) first = c->x;
        last = c->x;
        seen++;
        if (seen == (int)SDL_arraysize(labels) && w == W && h == H) {
            int before = hotkeyPresses;
            finger(SDL_EVENT_FINGER_DOWN, 0, c->x, c->y);
            CHECK(hotkeyPresses == before);
            finger(SDL_EVENT_FINGER_UP, 0, c->x, c->y);
            CHECK(hotkeyPresses == before + 1 && lastKey == SDL_SCANCODE_P && lastMod == 0);
            menuOpen = 1;
            CHECK(menuFinger(SDL_EVENT_FINGER_DOWN, 0, c->x, c->y));
            CHECK(menuFinger(SDL_EVENT_FINGER_UP, 0, c->x, c->y));
            menuOpen = 0;
            CHECK(hotkeyPresses == before + 1);
        }
    }
    CHECK(seen == (int)SDL_arraysize(labels) - !on);
    CHECK(fabsf(first + last - w) < 0.01f);
    return 0;
}

static int assignmentChecks(void) {
    TouchControl pad[32];
    settingsSet("touch_buttons", "0000000000");
    settingsSet("touch_shortcuts", "98");
    CHECK(touchAssignment(0, 1) == 1 && touchAssignment(1, 0) == 0 && touchAssignment(1, 9) == -1);
    touchResetAssignments();
    for (int layout = 0; layout < 2; layout++) {
        touchSetLayout(layout);
        snprintf(context, sizeof context, "custom buttons, layout %d", layout);
        /* A shoulder action in a round position still slides to its neighbour.
         * The rectangular position stays put, including during menu navigation. */
        touchAssign(0, 0, 4);
        touchAssign(0, 1, 5);
        CHECK(touchAssignment(0, 4) == 0 && touchAssignment(0, 5) == 1);
        int n = controlsWithCutout(pad, W, "0,0.13,0.10,0.09");
        layoutChecks(W, H);
        const TouchControl* cross = find(pad, n, TOUCH_CROSS);
        const TouchControl* circle = find(pad, n, TOUCH_CIRCLE);
        const TouchControl* l1 = find(pad, n, TOUCH_L1);
        CHECK(cross && circle && l1 && cross->action == TOUCH_L1 && l1->action == TOUCH_CROSS);
        CHECK(!onRect(l1, 0, 0.13f * H, 0.10f * W, 0.22f * H));
        finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
        CHECK(touchVBlank() == B_L1 && touchButtonHeld("l1") && !touchButtonHeld("cross"));
        finger(SDL_EVENT_FINGER_MOTION, 0, circle->x, circle->y);
        CHECK(touchButtonHeld("l2") && !touchButtonHeld("l1"));
        finger(SDL_EVENT_FINGER_UP, 0, circle->x, circle->y);
        menuOpen = 1;
        CHECK(menuFinger(SDL_EVENT_FINGER_DOWN, 0, l1->x, l1->y));
        CHECK(menuFinger(SDL_EVENT_FINGER_MOTION, 0, circle->x, circle->y));
        CHECK(touchButtonHeld("cross") && !touchButtonHeld("l1"));
        touchAssign(0, 0, -1);
        menuOpen = 0;
        n = controlsWithCutout(pad, W, "");
        CHECK(!find(pad, n, TOUCH_CROSS) && touchVBlank() == 0);
        touchResetAssignments();
    }
    touchSetLayout(0);
    snprintf(context, sizeof context, "custom shortcuts");
    int n = touchControls(pad, 32, W, H);
    const TouchControl* opener = find(pad, n, TOUCH_HOTKEYS);
    CHECK(opener);
    const TouchControl row = *opener;
    finger(SDL_EVENT_FINGER_DOWN, 0, row.x, row.y);
    finger(SDL_EVENT_FINGER_UP, 0, row.x, row.y);
    touchAssign(1, 9, 9);
    photoModeSet(1);
    layoutChecks(1080, 1080);
    n = touchControls(pad, 32, W, H);
    int shown = 0;
    for (int i = 0; i < n; i++)
        if (pad[i].kind == TOUCH_HOTKEY) CHECK(pad[i].hotkey == shown++);
    CHECK(shown == TOUCH_SHORTCUT_SLOTS);
    photoModeSet(0);
    touchAssign(1, 0, 9);
    CHECK(touchAssignment(1, 9) == 0);
    n = touchControls(pad, 32, W, H);
    const TouchControl* ff = find(pad, n, TOUCH_HOTKEY);
    CHECK(ff && !strcmp(touchHotkeyLabel(ff->hotkey), "Fast"));
    finger(SDL_EVENT_FINGER_DOWN, 0, ff->x, ff->y);
    CHECK(!fast);
    finger(SDL_EVENT_FINGER_UP, 0, ff->x, ff->y);
    CHECK(fast == 1);
    finger(SDL_EVENT_FINGER_DOWN, 0, ff->x, ff->y);
    finger(SDL_EVENT_FINGER_CANCELED, 0, ff->x, ff->y);
    finger(SDL_EVENT_FINGER_DOWN, 0, ff->x, ff->y);
    finger(SDL_EVENT_FINGER_UP, 0, W / 2, H / 2);
    extrasOpen = 1;
    finger(SDL_EVENT_FINGER_DOWN, 0, ff->x, ff->y);
    finger(SDL_EVENT_FINGER_UP, 0, ff->x, ff->y);
    extrasOpen = 0;
    menuOpen = 1;
    CHECK(menuFinger(SDL_EVENT_FINGER_DOWN, 0, ff->x, ff->y));
    CHECK(menuFinger(SDL_EVENT_FINGER_UP, 0, ff->x, ff->y));
    menuOpen = 0;
    CHECK(fast == 1 && !hotkeyPresses);
    finger(SDL_EVENT_FINGER_DOWN, 0, row.x, row.y);
    finger(SDL_EVENT_FINGER_UP, 0, row.x, row.y);
    touchResetAssignments();
    CHECK(touchAssignment(1, 0) == 0 && touchAssignment(1, 9) == -1 && touchAssignment(0, 0) == 0);
    context[0] = '\0';
    return 0;
}

static void settingChecks(void) {
    snprintf(context, sizeof context, "touch settings defaults");
#ifndef __ANDROID__
    EXPECT(touchMode() == 0);
#endif
    EXPECT(touchLayout() == 0);
    EXPECT(touchSizePercent() == 100);
    EXPECT(touchOpacityPercent() == 50);
    EXPECT(fabsf(touchOpacity() - 0.5f) < 0.0001f);

    snprintf(context, sizeof context, "invalid touch settings");
    settingsSet("touch_pad", "bogus");
    settingsSet("touch_pad_layout", "bogus");
    settingsSet("touch_pad_size", "bogus");
    settingsSet("touch_pad_opacity", "bogus");
#ifndef __ANDROID__
    EXPECT(touchMode() == 0);
#endif
    EXPECT(touchLayout() == 0);
    EXPECT(touchSizePercent() == 100);
    EXPECT(touchOpacityPercent() == 50);
    EXPECT(fabsf(touchOpacity() - 0.5f) < 0.0001f);

    static const int sizeCases[][2] = {{59, 60}, {60, 60}, {140, 140}, {141, 140}, {10000, 140}, {-1, 60}};
    for (unsigned i = 0; i < sizeof sizeCases / sizeof sizeCases[0]; i++) {
        int input = sizeCases[i][0], expected = sizeCases[i][1];
        snprintf(context, sizeof context, "touch size %d, expected %d", input, expected);
        touchSetSizePercent(input);
        EXPECT(touchSizePercent() == expected);
    }

    static const int opacityCases[][2] = {{9, 10}, {10, 10}, {100, 100}, {101, 100}, {-1, 10}};
    for (unsigned i = 0; i < sizeof opacityCases / sizeof opacityCases[0]; i++) {
        int input = opacityCases[i][0], expected = opacityCases[i][1];
        snprintf(context, sizeof context, "touch opacity %d, expected %d", input, expected);
        touchSetOpacityPercent(input);
        EXPECT(touchOpacityPercent() == expected);
    }

    snprintf(context, sizeof context, "opacity from stored touch settings");
    settingsSet("touch_pad_opacity", "5");
    EXPECT(fabsf(touchOpacity() - 0.10f) < 0.0001f);
    settingsSet("touch_pad_opacity", "150");
    EXPECT(fabsf(touchOpacity() - 1.0f) < 0.0001f);
    context[0] = '\0';
}

int main(int argc, char** argv) {
    int showPositions = argc > 1 && SDL_strcmp(argv[1], "--positions") == 0;
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_PHOTO_MODE", "") == 0);
    /* settingsGet ignores empty overrides. Update SDL's environment as well as the CRT's. */
    CHECK(testSetEnv("XG_TOUCH_PAD", "") == 0);
    CHECK(testSetEnv("XG_TOUCH_PAD_LAYOUT", "") == 0);
    CHECK(testSetEnv("XG_TOUCH_PAD_SIZE", "") == 0);
    CHECK(testSetEnv("XG_TOUCH_PAD_OPACITY", "") == 0);
    CHECK(testSetEnv("XG_TOUCH_BUTTONS", "") == 0);
    CHECK(testSetEnv("XG_TOUCH_SHORTCUTS", "") == 0);
    testSetEnv("SDL_VIDEO_DRIVER", "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    window = SDL_CreateWindow("touchtest", (int)W, (int)H, SDL_WINDOW_HIDDEN);
    if (window == NULL) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    settingChecks();
    touchSetMode(1);
    touchSetLayout(0);
    touchSetSizePercent(100);
    touchSetOpacityPercent(50);
    EXPECT(touchMode() == 1 && touchShown());
    EXPECT(touchLayout() == 0);

    CHECK(!assignmentChecks());

    /* Only for a line in another language. The finger belongs to the
     * window until it lifts, with no PS1 button or further vblank needed. */
    for (int layout = 0; layout < 2; layout++) {
        touchSetLayout(layout);
        float x = 0, y = 0;
        for (int flags = 3; flags >= 0; flags--) {
            secondChosen = flags & 1;
            lineOpen = flags & 2;
            TouchControl buttons[32];
            int count = touchControls(buttons, 32, W, H);
            const TouchControl* swap = find(buttons, count, TOUCH_SECOND_TEXT);
            CHECK((swap != NULL) == (flags == 3));
            int before = secondRequests;
            if (!swap) {
                /* Off, or nobody speaks: a finger in its place finds nothing there. */
                finger(SDL_EVENT_FINGER_DOWN, 0, x, y);
                EXPECT(secondRequests == before && !touchSecondTextHeld() && touchVBlank() == 0);
                finger(SDL_EVENT_FINGER_UP, 0, x, y);
                continue;
            }
            x = swap->x, y = swap->y;
            finger(SDL_EVENT_FINGER_DOWN, 0, x, y);
            EXPECT(secondRequests == before + 1 && touchSecondTextHeld() && touchVBlank() == 0);
            menuOpen = 1;
            count = touchControls(buttons, 32, W, H);
            swap = find(buttons, count, TOUCH_SECOND_TEXT);
            EXPECT(swap && swap->pressed);
            EXPECT(menuFinger(SDL_EVENT_FINGER_MOTION, 0, x - 100, y) && touchSecondTextHeld());
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, x, y) && !touchSecondTextHeld());
            count = touchControls(buttons, 32, W, H);
            EXPECT(!find(buttons, count, TOUCH_SECOND_TEXT));
            menuOpen = 0;
            finger(SDL_EVENT_FINGER_DOWN, 0, x, y);
            finger(SDL_EVENT_FINGER_CANCELED, 0, x, y);
            EXPECT(!touchSecondTextHeld() && secondRequests == before + 2);
        }
    }
    secondChosen = lineOpen = 1; /* on in all that follows */

    /* ---- the layouts, on phones, tablets and a square ---- */
    static const float screens[][2] = {{2400, 1080}, {2404, 1080}, {1920, 1080}, {1280, 800}, {1024, 768},
                                       {2208, 1840}, {1080, 1080}, {3120, 1440}, {800, 480}};
    static const int sizes[] = {60, 100, 140};
    for (int layout = 0; layout < 2; layout++) {
        touchSetLayout(layout);
        EXPECT(touchLayout() == layout);
        for (features = 0; features < 4; features++) {
            for (unsigned z = 0; z < sizeof sizes / sizeof sizes[0]; z++) {
                touchSetSizePercent(sizes[z]);
                for (unsigned s = 0; s < sizeof screens / sizeof screens[0]; s++) {
                    snprintf(context, sizeof context, "layout %d features %d size %d on %.0f x %.0f", layout, features,
                             sizes[z], screens[s][0], screens[s][1]);
                    layoutChecks(screens[s][0], screens[s][1]);
                    int fitted = touchFittedSizePercent(screens[s][0], screens[s][1]);
                    EXPECT(fitted > 0 && fitted <= sizes[z]);
                }
            }
        }
    }
    context[0] = '\0';
    /* a size that fits is the size drawn; one that does not is brought down */
    touchSetLayout(1);
    touchSetSizePercent(100);
    EXPECT(touchFittedSizePercent(2400, 1080) == 100);
    touchSetSizePercent(140);
    EXPECT(touchFittedSizePercent(1024, 768) < 140);
    touchSetSizePercent(100);

    /* ---- what the sticks' layout shows ---- */
    TouchControl cs[32];
    int n;
    touchSetLayout(0);
    features = 3;
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_STICK_LEFT) == NULL && find(cs, n, TOUCH_STICK_RIGHT) == NULL);
    EXPECT(find(cs, n, TOUCH_VIEW) == NULL && find(cs, n, TOUCH_RECENTRE) == NULL);
    touchSetLayout(1);
    features = 0; /* nothing for a right stick to turn: the left one alone */
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_STICK_LEFT) != NULL && find(cs, n, TOUCH_DPAD) != NULL);
    EXPECT(find(cs, n, TOUCH_STICK_RIGHT) == NULL && find(cs, n, TOUCH_VIEW) == NULL && find(cs, n, TOUCH_RECENTRE) == NULL);
    features = 1; /* the free camera: the stick and the way back */
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_STICK_RIGHT) != NULL && find(cs, n, TOUCH_RECENTRE) != NULL && find(cs, n, TOUCH_VIEW) == NULL);
    features = 2; /* the first-person view allowed: the stick and the eye */
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_STICK_RIGHT) != NULL && find(cs, n, TOUCH_RECENTRE) == NULL && find(cs, n, TOUCH_VIEW) != NULL);
    EXPECT(find(cs, n, TOUCH_VIEW) != NULL && !find(cs, n, TOUCH_VIEW)->on);
    features = 2 | 4;
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_VIEW) != NULL && find(cs, n, TOUCH_VIEW)->on);

    /* ---- the left stick: the directions, eight ways, none near its centre ---- */
    features = 3;
    n = touchControls(cs, 32, W, H);
    const TouchControl* left = find(cs, n, TOUCH_STICK_LEFT);
    const TouchControl* right = find(cs, n, TOUCH_STICK_RIGHT);
    const TouchControl* dpad = find(cs, n, TOUCH_DPAD);
    CHECK(left != NULL && right != NULL && dpad != NULL);
    float lx = left->x, ly = left->y, reach = touchStickTravel(left);
    float rx = right->x, ry = right->y;
    CHECK(reach > 0 && reach < left->w / 2);
    EXPECT(touchVBlank() == 0);
    finger(SDL_EVENT_FINGER_DOWN, 0, lx + reach, ly);
    EXPECT(touchVBlank() == B_RIGHT);
    EXPECT(touchStick().directions == B_RIGHT && !touchStick().dpad);
    EXPECT(fabsf(touchStick().x - 1) < 0.001f && fabsf(touchStick().y) < 0.001f);
    finger(SDL_EVENT_FINGER_MOTION, 0, lx + reach * 0.7f, ly - reach * 0.7f);
    EXPECT(touchButtonHeld("up") && touchStick().directions == B_RIGHT); /* only the vblank samples */
    EXPECT(touchVBlank() == (B_RIGHT | B_UP));
    EXPECT(fabsf(touchStick().x - 0.7f) < 0.001f && fabsf(touchStick().y + 0.7f) < 0.001f);
    finger(SDL_EVENT_FINGER_MOTION, 0, lx, ly - reach);
    EXPECT(touchVBlank() == B_UP);
    finger(SDL_EVENT_FINGER_MOTION, 0, lx - reach * 0.7f, ly + reach * 0.7f);
    EXPECT(touchVBlank() == (B_LEFT | B_DOWN));
    finger(SDL_EVENT_FINGER_MOTION, 0, lx + reach * 0.2f, ly + reach * 0.1f);
    EXPECT(touchVBlank() == 0);
    /* past its reach the finger keeps the stick, and the cap stops at the reach */
    finger(SDL_EVENT_FINGER_MOTION, 0, lx - reach * 5, ly);
    EXPECT(touchVBlank() == B_LEFT);
    n = touchControls(cs, 32, W, H);
    left = find(cs, n, TOUCH_STICK_LEFT);
    CHECK(left != NULL);
    EXPECT(left->held && fabsf(left->sx + 1) < 0.001f && fabsf(left->sy) < 0.001f);
    float cx, cy;
    int back;
    EXPECT(!touchCamera(&cx, &cy, &back) && cx == 0 && cy == 0 && !back); /* not the camera's */
    finger(SDL_EVENT_FINGER_UP, 0, lx - reach * 5, ly);
    EXPECT(touchVBlank() == 0);

    /* the D-pad is still a D-pad, with Cross under a second finger; where its margin
     * reaches under the stick, the stick has the touch */
    n = touchControls(cs, 32, W, H);
    const TouchControl* cross = find(cs, n, TOUCH_CROSS);
    CHECK(cross != NULL);
    finger(SDL_EVENT_FINGER_DOWN, 0, dpad->x, dpad->y + dpad->h * 0.4f);
    finger(SDL_EVENT_FINGER_DOWN, 1, cross->x, cross->y);
    EXPECT(touchVBlank() == (B_DOWN | B_CROSS));
    EXPECT(touchStick().dpad == B_DOWN && !touchStick().directions && !touchStick().x && !touchStick().y);
    finger(SDL_EVENT_FINGER_DOWN, 2, lx, ly + reach);
    EXPECT(touchVBlank() == (B_DOWN | B_CROSS));
    EXPECT(touchStick().dpad == B_DOWN && touchStick().directions == B_DOWN);
    finger(SDL_EVENT_FINGER_UP, 2, lx, ly + reach);
    finger(SDL_EVENT_FINGER_UP, 0, dpad->x, dpad->y + dpad->h * 0.4f);
    EXPECT(touchVBlank() == B_CROSS);
    finger(SDL_EVENT_FINGER_UP, 1, cross->x, cross->y);
    EXPECT(touchVBlank() == 0);
    finger(SDL_EVENT_FINGER_DOWN, 0, lx - left->w * 0.5f, ly - left->w * 0.2f);
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_STICK_LEFT)->held && find(cs, n, TOUCH_DPAD)->pressed == 0);
    finger(SDL_EVENT_FINGER_UP, 0, lx - left->w * 0.5f, ly - left->w * 0.2f);

    /* Cross stays held until both fingers on it lift. */
    finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
    finger(SDL_EVENT_FINGER_DOWN, 1, cross->x, cross->y);
    EXPECT(touchVBlank() == B_CROSS);
    finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
    EXPECT(touchVBlank() == B_CROSS);
    finger(SDL_EVENT_FINGER_UP, 1, cross->x, cross->y);
    EXPECT(touchVBlank() == 0);

    /* A finger with no window number uses the game layout even when a
     * narrower window was opened more recently. */
    SDL_Window* second = SDL_CreateWindow("second", 448, 640, SDL_WINDOW_HIDDEN);
    CHECK(second != NULL);
    SDL_Event down = {.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .fingerID = 1,
                                  .x = cross->x / W, .y = cross->y / H}};
    CHECK(touchEvent(&down));
    EXPECT(touchVBlank() == B_CROSS);
    down.type = SDL_EVENT_FINGER_UP;
    CHECK(touchEvent(&down));
    EXPECT(touchVBlank() == 0);
    SDL_DestroyWindow(second);

    /* On either side of the midpoint, both faces are in reach but only the nearer one wins. */
    n = touchControls(cs, 32, W, H);
    cross = find(cs, n, TOUCH_CROSS);
    const TouchControl* circle = find(cs, n, TOUCH_CIRCLE);
    left = find(cs, n, TOUCH_STICK_LEFT);
    right = find(cs, n, TOUCH_STICK_RIGHT);
    CHECK(cross != NULL && circle != NULL && left != NULL && right != NULL);
    const float fractions[] = {0.4f, 0.6f};
    const int expectedBits[] = {B_CROSS, B_CIRCLE};
    for (int i = 0; i < 2; i++) {
        float x = cross->x + fractions[i] * (circle->x - cross->x);
        float y = cross->y + fractions[i] * (circle->y - cross->y);
        snprintf(context, sizeof context, "Cross-Circle overlap at (%.2f, %.2f), expected bit 0x%04x",
                 x, y, (unsigned)expectedBits[i]);
        EXPECT(hypotf(x - cross->x, y - cross->y) < cross->w * 0.75f);
        EXPECT(hypotf(x - circle->x, y - circle->y) < circle->w * 0.75f);
        EXPECT(hypotf(x - left->x, y - left->y) > left->w / 2 * 1.12f);
        EXPECT(hypotf(x - right->x, y - right->y) > right->w / 2 * 1.12f);
        finger(SDL_EVENT_FINGER_DOWN, 0, x, y);
        EXPECT(touchVBlank() == expectedBits[i]);
        finger(SDL_EVENT_FINGER_UP, 0, x, y);
        EXPECT(touchVBlank() == 0);
    }
    context[0] = '\0';

    /* ---- the right stick: the camera's, no button of the game's ---- */
    finger(SDL_EVENT_FINGER_DOWN, 0, rx + reach * 0.5f, ry);
    EXPECT(touchVBlank() == 0);
    EXPECT(touchCamera(&cx, &cy, &back) && fabsf(cx - 0.5f) < 0.001f && fabsf(cy) < 0.001f && !back);
    finger(SDL_EVENT_FINGER_MOTION, 0, rx, ry - reach * 3);
    EXPECT(touchCamera(&cx, &cy, &back) && fabsf(cx) < 0.001f && fabsf(cy + 1) < 0.001f && !back);
    /* both sticks at once */
    finger(SDL_EVENT_FINGER_DOWN, 1, lx, ly + reach);
    EXPECT(touchVBlank() == B_DOWN);
    EXPECT(touchCamera(&cx, &cy, &back) && fabsf(cy + 1) < 0.001f);
    finger(SDL_EVENT_FINGER_UP, 0, rx, ry - reach * 3);
    finger(SDL_EVENT_FINGER_UP, 1, lx, ly + reach);
    EXPECT(!touchCamera(&cx, &cy, &back) && cx == 0 && cy == 0);

    /* Switching Off releases Cross and the camera stick, including after a settings reload. */
    for (int direct = 0; direct < 2; direct++) {
        snprintf(context, sizeof context, "touch Off via %s", direct ? "settings" : "touchSetMode");
        finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
        finger(SDL_EVENT_FINGER_DOWN, 1, rx + reach * 0.5f, ry);
        EXPECT(touchVBlank() == B_CROSS);
        EXPECT(touchButtonHeld("cross") == 1);
        EXPECT(touchCamera(&cx, &cy, &back) && fabsf(cx - 0.5f) < 0.001f);

        if (direct) settingsSet("touch_pad", "off");
        else touchSetMode(0);
        EXPECT(touchVBlank() == 0);
        EXPECT(touchButtonHeld("cross") == 0);
        EXPECT(!touchCamera(&cx, &cy, &back) && cx == 0 && cy == 0 && !back);
        finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
        finger(SDL_EVENT_FINGER_UP, 1, rx + reach * 0.5f, ry);

        touchSetMode(1);
        EXPECT(touchVBlank() == 0);
        EXPECT(touchButtonHeld("cross") == 0);
        EXPECT(!touchCamera(&cx, &cy, &back) && cx == 0 && cy == 0 && !back);
        finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
        EXPECT(touchVBlank() == B_CROSS);
        finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
        EXPECT(touchVBlank() == 0);
    }
    context[0] = '\0';

    /* The automatic pad and its open row stay visible, but all six fingers are released. */
    static const struct {
        Uint32 type;
        const char* name;
    } suspensions[] = {
        {SDL_EVENT_WINDOW_FOCUS_LOST, "WINDOW_FOCUS_LOST"},
        {SDL_EVENT_WILL_ENTER_BACKGROUND, "WILL_ENTER_BACKGROUND"},
    };
    for (unsigned s = 0; s < sizeof suspensions / sizeof suspensions[0]; s++) {
        const char* name = suspensions[s].name;
        int menus = menuToggles, hotkeys = hotkeyPresses;
        snprintf(context, sizeof context, "%s setup", name);
        const SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_A}};
        touchSetMode(2);
        touchInputSeen(&key);
        EXPECT(!touchShown() && !uiIsOpen());
        n = touchControls(cs, 32, W, H);
        const TouchControl* row = find(cs, n, TOUCH_HOTKEYS);
        CHECK(row != NULL);
        finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y);
        finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);
        EXPECT(touchMode() == 2 && touchShown());

        n = touchControls(cs, 32, W, H);
        right = find(cs, n, TOUCH_STICK_RIGHT);
        cross = find(cs, n, TOUCH_CROSS);
        row = find(cs, n, TOUCH_HOTKEYS);
        const TouchControl* held[] = {right, cross, find(cs, n, TOUCH_RECENTRE), find(cs, n, TOUCH_MENU),
                                      find(cs, n, TOUCH_HOTKEY), row};
        int count = sizeof held / sizeof held[0];
        for (int i = 0; i < count; i++) CHECK(held[i] != NULL);
        float travel = touchStickTravel(right);
        finger(SDL_EVENT_FINGER_DOWN, 0, right->x + travel * 0.5f, right->y);
        for (int i = 1; i < count; i++) finger(SDL_EVENT_FINGER_DOWN, i, held[i]->x, held[i]->y);
        EXPECT(touchCamera(&cx, &cy, &back) && fabsf(cx - 0.5f) < 0.001f && fabsf(cy) < 0.001f && back);
        EXPECT(touchVBlank() == B_CROSS && touchButtonHeld("cross") == 1);
        EXPECT(menuToggles == menus);
        EXPECT(hotkeyPresses == hotkeys);
        TouchControl live[32];
        int m = touchControls(live, 32, W, H);
        for (int i = 1; i < count; i++) {
            const TouchControl* c = find(live, m, held[i]->kind);
            EXPECTF(c && c->pressed, "kind %d before suspension", held[i]->kind);
        }

        snprintf(context, sizeof context, "%s", name);
        const SDL_Event event = {.type = suspensions[s].type};
        touchEvent(&event);
        resumeChecks(menus, hotkeys, -1);
        for (int i = 0; i < count; i++) {
            snprintf(context, sizeof context, "%s late motion on kind %d", name, held[i]->kind);
            finger(SDL_EVENT_FINGER_MOTION, i, held[i]->x + (i == 0 ? travel : 1), held[i]->y);
            resumeChecks(menus, hotkeys, -1);
        }
        /* Lift on each pending action, including the row button itself. */
        for (int i = 0; i < count; i++) {
            int cancel = held[i]->kind == TOUCH_STICK_RIGHT || held[i]->kind == TOUCH_RECENTRE;
            snprintf(context, sizeof context, "%s late %s on kind %d", name, cancel ? "cancel" : "up", held[i]->kind);
            finger(cancel ? SDL_EVENT_FINGER_CANCELED : SDL_EVENT_FINGER_UP, i, held[i]->x, held[i]->y);
            resumeChecks(menus, hotkeys, -1);
        }

        snprintf(context, sizeof context, "%s stick finger reused on Cross", name);
        finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
        resumeChecks(menus, hotkeys, TOUCH_CROSS);
        finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
        resumeChecks(menus, hotkeys, -1);
        snprintf(context, sizeof context, "%s Cross finger reused on stick", name);
        finger(SDL_EVENT_FINGER_DOWN, 1, right->x, right->y - travel);
        resumeChecks(menus, hotkeys, TOUCH_STICK_RIGHT);
        finger(SDL_EVENT_FINGER_UP, 1, right->x, right->y - travel);
        resumeChecks(menus, hotkeys, -1);

        m = touchControls(live, 32, W, H);
        if (find(live, m, TOUCH_HOTKEY) != NULL) {
            finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y);
            finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);
        }
    }
    touchSetMode(1);
    context[0] = '\0';

    /* ---- the camera's buttons ---- */
    n = touchControls(cs, 32, W, H);
    const TouchControl* recentre = find(cs, n, TOUCH_RECENTRE);
    const TouchControl* view = find(cs, n, TOUCH_VIEW);
    CHECK(recentre != NULL && view != NULL);
    float bx = recentre->x, by = recentre->y, vx = view->x, vy = view->y;
    finger(SDL_EVENT_FINGER_DOWN, 0, bx, by);
    EXPECT(touchCamera(&cx, &cy, &back) && back && cx == 0 && cy == 0);
    EXPECT(touchCamera(&cx, &cy, &back) && back); /* while held */
    EXPECT(touchVBlank() == 0);
    finger(SDL_EVENT_FINGER_UP, 0, bx, by);
    EXPECT(!touchCamera(&cx, &cy, &back) && !back);
    EXPECT(toggles == 0);
    finger(SDL_EVENT_FINGER_DOWN, 0, bx, by);
    finger(SDL_EVENT_FINGER_UP, 0, bx, by);
    EXPECT(touchCamera(&cx, &cy, &back) && back); /* a complete tap between samples */
    EXPECT(!touchCamera(&cx, &cy, &back) && !back);
    finger(SDL_EVENT_FINGER_DOWN, 0, bx, by);
    finger(SDL_EVENT_FINGER_CANCELED, 0, bx, by);
    EXPECT(!touchCamera(&cx, &cy, &back) && !back);
    finger(SDL_EVENT_FINGER_DOWN, 0, vx, vy);
    EXPECT(toggles == 1); /* at the touch */
    finger(SDL_EVENT_FINGER_MOTION, 0, vx + 2, vy);
    finger(SDL_EVENT_FINGER_UP, 0, vx + 2, vy);
    EXPECT(toggles == 1 && touchVBlank() == 0);

    /* with nothing for them to drive they are not there to touch */
    features = 0;
    finger(SDL_EVENT_FINGER_DOWN, 0, rx, ry - reach);
    finger(SDL_EVENT_FINGER_DOWN, 1, vx, vy);
    EXPECT(!touchCamera(&cx, &cy, &back) && toggles == 1 && touchVBlank() == 0);
    finger(SDL_EVENT_FINGER_UP, 0, rx, ry - reach);
    finger(SDL_EVENT_FINGER_UP, 1, vx, vy);

    /* ---- the hotkeys' row fits between the shoulders on a narrow screen ---- */
    features = 3;
    n = touchControls(cs, 32, W, H);
    const TouchControl* row = find(cs, n, TOUCH_HOTKEYS);
    CHECK(row != NULL);
    finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y);
    finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);
    n = touchControls(cs, 32, W, H);
    EXPECT(find(cs, n, TOUCH_HOTKEY) != NULL);

    /* Cancel the pad and its mouse together. Even lifts delivered later in gameplay
     * must leave the menu, the hotkey and the open row alone. */
    {
        snprintf(context, sizeof context, "cancel all touches");
        const TouchControl* held[] = {find(cs, n, TOUCH_CROSS), find(cs, n, TOUCH_MENU),
                                      find(cs, n, TOUCH_HOTKEY), row};
        CHECK(held[0] && held[1] && held[2]);
        menuOpen = 1;
        EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_TOUCH_MOUSEID, held[0]->x, held[0]->y, 1) == 1);
        for (int i = 0; i < 4; i++)
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, i, held[i]->x, held[i]->y) == 1);
        EXPECT(touchVBlank() == B_CROSS);
        EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, W / 2, H / 2, 1) == 1);
        touchCancelAll();
        EXPECT(!touchButtonHeld("cross") && touchVBlank() == 0);
        EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, W / 2, H / 2, 1) == 0);
        EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_TOUCH_MOUSEID, W / 2, H / 2, 0) == 0);
        menuOpen = 0;
        finger(SDL_EVENT_FINGER_MOTION, 0, held[0]->x, held[0]->y);
        EXPECT(touchVBlank() == 0);
        for (int i = 0; i < 4; i++) finger(SDL_EVENT_FINGER_UP, i, held[i]->x, held[i]->y);
        EXPECT(touchVBlank() == 0 && menuToggles == 0 && hotkeyPresses == 0);
        n = touchControls(cs, 32, W, H);
        EXPECT(find(cs, n, TOUCH_HOTKEY) != NULL);
    }
    CHECK(!photoModeOn());
    for (int on = 0; on <= 1; on++) {
        photoModeSet(on);
        for (int layout = 0; layout < 2; layout++) {
            touchSetLayout(layout);
            for (unsigned s = 0; s < SDL_arraysize(screens); s++) {
                snprintf(context, sizeof context, "row open, photo %d, layout %d on %.0f x %.0f", on, layout,
                         screens[s][0], screens[s][1]);
                layoutChecks(screens[s][0], screens[s][1]);
                CHECK(!photoRow(screens[s][0], screens[s][1], on));
            }
        }
    }
    photoModeSet(0);
    context[0] = '\0';

    /* ---- display cutouts: a camera hole at the middle of a short edge (as the Pixel 10 Pro XL's
     * in landscape, either way round), a notch at the top middle ---- */
    finger(SDL_EVENT_FINGER_DOWN, 0, row->x, row->y); /* the hotkeys' row closed again */
    finger(SDL_EVENT_FINGER_UP, 0, row->x, row->y);
    static const char* const holes[] = {
        "0.010,0.46,0.034,0.08",
        "0.956,0.46,0.034,0.08",
        "0.44,0,0.12,0.06",
        "0.010,0.46,0.034,0.08;0.956,0.46,0.034,0.08",
        "0,0.13,0.10,0.09",
        "0.90,0.13,0.10,0.09",
        "0,0.459,0.067,0.081",
        "0.933,0.459,0.067,0.081",
        "0,0.459,0.067,0.081;0.933,0.459,0.067,0.081",
    };
    static const float boxes[][2][4] = {
        {{0.010f, 0.46f, 0.044f, 0.54f}},
        {{0.956f, 0.46f, 0.990f, 0.54f}},
        {{0.44f, 0.0f, 0.56f, 0.06f}},
        {{0.010f, 0.46f, 0.044f, 0.54f}, {0.956f, 0.46f, 0.990f, 0.54f}},
        {{0.0f, 0.13f, 0.10f, 0.22f}},
        {{0.90f, 0.13f, 1.00f, 0.22f}},
        {{0.0f, 0.459f, 0.067f, 0.540f}},
        {{0.933f, 0.459f, 1.000f, 0.540f}},
        {{0.0f, 0.459f, 0.067f, 0.540f}, {0.933f, 0.459f, 1.000f, 0.540f}},
    };
    TouchControl plain[32];
    for (unsigned k = 0; k < sizeof holes / sizeof holes[0]; k++) {
        testSetEnv("XG_TOUCH_CUTOUT", holes[k]);
        SDL_Event changed;
        SDL_zero(changed);
        changed.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED;
        touchInputSeen(&changed);
        touchVBlank(); /* reads them */
        for (int layout = 0; layout < 2; layout++) {
            touchSetLayout(layout);
            for (features = 0; features < 4; features++) {
                for (unsigned z = 0; z < sizeof sizes / sizeof sizes[0]; z++) {
                    touchSetSizePercent(sizes[z]);
                    for (unsigned sc = 0; sc < sizeof screens / sizeof screens[0]; sc++) {
                        float sw = screens[sc][0], sh = screens[sc][1];
                        snprintf(context, sizeof context, "cutout %s, layout %d features %d size %d on %.0f x %.0f",
                                 holes[k], layout, features, sizes[z], sw, sh);
                        layoutChecks(sw, sh);
                        n = touchControls(cs, 32, sw, sh);
                        for (int i = 0; i < n; i++)
                            for (int b = 0; b < 2 && boxes[k][b][2] > 0; b++) {
                                const float* c = boxes[k][b];
                                EXPECTF(!onRect(&cs[i], c[0] * sw, c[1] * sh, c[2] * sw, c[3] * sh),
                                        "kind %d at %.0f,%.0f on the cutout", cs[i].kind, cs[i].x, cs[i].y);
                            }
                    }
                }
            }
        }
    }
    features = 3;
    context[0] = '\0';
    /* ---- hotkey row open under display cutouts (left, right, top, both sides) ---- */
    {
        static const float rowScreens[][2] = {{1024, 768}, {2400, 1080}, {2404, 1080}, {2340, 1080}};
        static const int rowSizes[] = {75, 100, 150};
        static const char* const rowHoles[] = {
            "0.010,0.46,0.034,0.08",
            "0.956,0.46,0.034,0.08",
            "0.44,0,0.12,0.06",
            "0.010,0.46,0.034,0.08;0.956,0.46,0.034,0.08",
            "0,0.13,0.10,0.09",
            "0.90,0.13,0.10,0.09",
            "0,0.459,0.067,0.081",
            "0.933,0.459,0.067,0.081",
            "0,0.459,0.067,0.081;0.933,0.459,0.067,0.081",
        };
        static const float rowBoxes[][2][4] = {
            {{0.010f, 0.46f, 0.044f, 0.54f}},
            {{0.956f, 0.46f, 0.990f, 0.54f}},
            {{0.44f, 0.0f, 0.56f, 0.06f}},
            {{0.010f, 0.46f, 0.044f, 0.54f}, {0.956f, 0.46f, 0.990f, 0.54f}},
            {{0.0f, 0.13f, 0.10f, 0.22f}},
            {{0.90f, 0.13f, 1.00f, 0.22f}},
            {{0.0f, 0.459f, 0.067f, 0.540f}},
            {{0.933f, 0.459f, 1.000f, 0.540f}},
            {{0.0f, 0.459f, 0.067f, 0.540f}, {0.933f, 0.459f, 1.000f, 0.540f}},
        };
        testSetEnv("XG_TOUCH_CUTOUT", "");
        SDL_Event changed;
        SDL_zero(changed);
        changed.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED;
        touchInputSeen(&changed);
        touchVBlank();
        touchSetLayout(0);
        touchSetSizePercent(100);
        n = touchControls(cs, 32, W, H);
        const TouchControl* toggle = find(cs, n, TOUCH_HOTKEYS);
        CHECK(toggle != NULL);
        finger(SDL_EVENT_FINGER_DOWN, 0, toggle->x, toggle->y);
        finger(SDL_EVENT_FINGER_UP, 0, toggle->x, toggle->y);
        for (unsigned k = 0; k < SDL_arraysize(rowHoles); k++) {
            testSetEnv("XG_TOUCH_CUTOUT", rowHoles[k]);
            touchInputSeen(&changed);
            touchVBlank();
            for (int photo = 0; photo <= 1; photo++) {
                photoModeSet(photo);
                for (int layout = 0; layout < 2; layout++) {
                    touchSetLayout(layout);
                    for (unsigned z = 0; z < SDL_arraysize(rowSizes); z++) {
                        touchSetSizePercent(rowSizes[z]);
                        for (unsigned sc = 0; sc < SDL_arraysize(rowScreens); sc++) {
                            float sw = rowScreens[sc][0], sh = rowScreens[sc][1];
                            snprintf(context, sizeof context,
                                     "row open cutout %s, photo %d layout %d size %d on %.0f x %.0f", rowHoles[k], photo,
                                     layout, rowSizes[z], sw, sh);
                            layoutChecks(sw, sh);
                            n = touchControls(cs, 32, sw, sh);
                            int hotCount = 0;
                            float rowY = -1, prevRight = -1;
                            for (int i = 0; i < n; i++) {
                                for (int b = 0; b < 2 && rowBoxes[k][b][2] > 0; b++) {
                                    const float* c = rowBoxes[k][b];
                                    EXPECTF(!onRect(&cs[i], c[0] * sw, c[1] * sh, c[2] * sw, c[3] * sh),
                                            "kind %d at %.0f,%.0f on the cutout", cs[i].kind, cs[i].x, cs[i].y);
                                }
                                if (cs[i].kind == TOUCH_HOTKEY) {
                                    if (rowY < 0) rowY = cs[i].y;
                                    EXPECTF(fabsf(cs[i].y - rowY) < 0.01f, "hotkey %d misaligned y", cs[i].hotkey);
                                    EXPECTF(cs[i].x - cs[i].w / 2 > prevRight, "hotkey %d overlapped previous",
                                            cs[i].hotkey);
                                    prevRight = cs[i].x + cs[i].w / 2;
                                    hotCount++;
                                }
                            }
                            EXPECT(hotCount == 8 + photo);
                        }
                    }
                }
            }
        }
        photoModeSet(0);
        testSetEnv("XG_TOUCH_CUTOUT", "");
        touchInputSeen(&changed);
        touchVBlank();
        touchSetLayout(0);
        touchSetSizePercent(100);
        n = touchControls(cs, 32, W, H);
        toggle = find(cs, n, TOUCH_HOTKEYS);
        CHECK(toggle != NULL);
        finger(SDL_EVENT_FINGER_DOWN, 0, toggle->x, toggle->y);
        finger(SDL_EVENT_FINGER_UP, 0, toggle->x, toggle->y);
    }
    context[0] = '\0';

    /* Second-language button landing on the Pixel's screen (2404 x 1080, hole on the left
     * or on the right, Buttons and Sticks) and fallback when all three primary places are blocked. */
    {
        const float pw = 2404.0f, ph = 1080.0f, u = 10.8f, margin = 1.5f * u;
        static const struct {
            const char* name;
            const char* cutout;
            float box[4];
        } sides[] = {
            {"left", "0,0.459,0.067,0.081", {0.0f, 0.459f, 0.067f, 0.540f}},
            {"right", "0.933,0.459,0.067,0.081", {0.933f, 0.459f, 1.000f, 0.540f}},
        };
        SDL_Event changed;
        SDL_zero(changed);
        changed.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED;
        touchSetSizePercent(100);
        for (int layout = 0; layout < 2; layout++) {
            touchSetLayout(layout);
            testSetEnv("XG_TOUCH_CUTOUT", "");
            touchInputSeen(&changed);
            touchVBlank();
            int baseN = touchControls(plain, 32, pw, ph);
            const TouchControl* baseBtn = find(plain, baseN, TOUCH_SECOND_TEXT);
            const TouchControl* baseCross = find(plain, baseN, TOUCH_CROSS);
            CHECK(baseBtn != NULL && baseCross != NULL);
            for (unsigned s = 0; s < SDL_arraysize(sides); s++) {
                snprintf(context, sizeof context, "Pixel %s hole, layout %d", sides[s].name, layout);
                testSetEnv("XG_TOUCH_CUTOUT", sides[s].cutout);
                touchInputSeen(&changed);
                touchVBlank();
                layoutChecks(pw, ph);
                n = touchControls(cs, 32, pw, ph);
                const TouchControl* btn = find(cs, n, TOUCH_SECOND_TEXT);
                const TouchControl* cross = find(cs, n, TOUCH_CROSS);
                CHECK(btn != NULL && cross != NULL);
                EXPECT(btn->w == baseBtn->w && btn->h == baseBtn->h);
                const float* b = sides[s].box;
                EXPECT(!onRect(btn, b[0] * pw - margin, b[1] * ph - margin, b[2] * pw + margin, b[3] * ph + margin));
                if (s == 0) {
                    EXPECT(btn->x == baseBtn->x && btn->y == baseBtn->y);
                    EXPECT(cross->x == baseCross->x && cross->y == baseCross->y);
                } else if (layout == 0) {
                    EXPECT(cross->x == baseCross->x && cross->y == baseCross->y);
                    EXPECT(fabsf(btn->x - baseBtn->x) < 0.01f);
                    EXPECT(btn->y < baseBtn->y && fabsf((baseBtn->y - btn->y) - 44.28f) < 0.5f);
                } else {
                    float rightShift = baseCross->x - cross->x;
                    EXPECT(rightShift > 100.0f);
                    EXPECT(fabsf((baseBtn->x - btn->x) - rightShift) < 0.01f && btn->y == baseBtn->y);
                }
                if (showPositions) {
                    float shift = baseCross->x - cross->x;
                    float move = hypotf(btn->x - (baseBtn->x - shift), btn->y - baseBtn->y);
                    printf("pixel %s %-7s: second=(%.1f, %.1f) d=%.1f edge=%.1f move=%.1f cross=(%.1f, %.1f) rightShift=%.1f\n",
                           sides[s].name, layout ? "sticks" : "buttons", btn->x, btn->y, btn->w,
                           pw - btn->x, move, cross->x, cross->y, shift);
                }
            }
        }
        /* Wide right cutout at 140% size where above, below and inward of the hole are all blocked
         * by R1, Circle and Triangle: the button still finds a free spot without moving others. */
        snprintf(context, sizeof context, "fallback cutout 0.85,0.40,0.15,0.15");
        touchSetLayout(0);
        touchSetSizePercent(140);
        testSetEnv("XG_TOUCH_CUTOUT", "0.85,0.40,0.15,0.15");
        touchInputSeen(&changed);
        touchVBlank();
        layoutChecks(pw, ph);
        n = touchControls(cs, 32, pw, ph);
        const TouchControl* btn = find(cs, n, TOUCH_SECOND_TEXT);
        CHECK(btn != NULL);
        EXPECT(!onRect(btn, 0.85f * pw, 0.40f * ph, 1.00f * pw, 0.55f * ph));
        testSetEnv("XG_TOUCH_CUTOUT", "");
        touchInputSeen(&changed);
        touchVBlank();
        touchSetSizePercent(100);
        context[0] = '\0';
    }

    /* the Pixel's hole, a little lower, on the stick layout's D-pad arm: it moves (so the checks above
     * are not met by chance) and clears it */
    {
        testSetEnv("XG_TOUCH_CUTOUT", "0.010,0.50,0.034,0.08");
        SDL_Event changed;
        SDL_zero(changed);
        changed.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED;
        touchInputSeen(&changed);
        touchVBlank();
        touchSetLayout(1);
        touchSetSizePercent(100);
        n = touchControls(cs, 32, 2992, 1344);
        const TouchControl* d = find(cs, n, TOUCH_DPAD);
        testSetEnv("XG_TOUCH_CUTOUT", "");
        touchInputSeen(&changed);
        touchVBlank();
        int m = touchControls(plain, 32, 2992, 1344);
        const TouchControl* before = find(plain, m, TOUCH_DPAD);
        CHECK(d != NULL && before != NULL);
        EXPECT(onRect(before, 0.010f * 2992, 0.50f * 1344, 0.044f * 2992, 0.58f * 1344));
        EXPECT(d->x > before->x && !onRect(d, 0.010f * 2992, 0.50f * 1344, 0.044f * 2992, 0.58f * 1344));
        EXPECT(d->x - before->x < 0.06f * 2992); /* clear of it, not across the screen */
    }
    /* a cutout that covers no control moves none */
    touchSetSizePercent(100);
    touchSetLayout(0);
    testSetEnv("XG_TOUCH_CUTOUT", "0.01,0.01,0.001,0.001");
    {
        SDL_Event changed;
        SDL_zero(changed);
        changed.type = SDL_EVENT_WINDOW_SAFE_AREA_CHANGED;
        touchInputSeen(&changed);
        touchVBlank();
        n = touchControls(cs, 32, W, H);
        testSetEnv("XG_TOUCH_CUTOUT", "");
        touchInputSeen(&changed);
        touchVBlank();
        int m = touchControls(plain, 32, W, H);
        EXPECT(n == m);
        for (int i = 0; i < n && i < m; i++) EXPECT(cs[i].x == plain[i].x && cs[i].y == plain[i].y);
    }

    if (resumeLayoutChecks()) return 1;

    /* A finger held in gameplay is still the pad's when the menu opens. */
    snprintf(context, sizeof context, "gameplay touch canceled in menu");
    n = touchControls(cs, 32, W, H);
    cross = find(cs, n, TOUCH_CROSS);
    CHECK(cross != NULL);
    finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
    menuOpen = 1;
    EXPECT(touchButtonHeld("cross") == 1);
    EXPECT(menuFinger(SDL_EVENT_FINGER_CANCELED, 0, cross->x, cross->y) == 1);
    EXPECT(touchButtonHeld("cross") == 0);
    menuOpen = 0;
    EXPECT(touchVBlank() == 0);
    context[0] = '\0';

    /* ---- over the settings menu: the pad's fingers and their mouse, the menu's the rest ---- */
    {
        snprintf(context, sizeof context, "menu");
        menuOpen = 1;
        touchSetLayout(0);
        touchSetSizePercent(100);
        TouchControl cs[32];
        int n = touchControls(cs, 32, W, H);
        const TouchControl *dpad = find(cs, n, TOUCH_DPAD), *cross = find(cs, n, TOUCH_CROSS);
        const TouchControl *start = find(cs, n, TOUCH_START), *menu = find(cs, n, TOUCH_MENU);
        EXPECT(dpad && cross && start && menu);
        float mx = W / 2, my = H / 2; /* the middle: the menu's, no control there */
        if (dpad && cross && start && menu) {
            EXPECT(touchButtonHeld("cross") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y) == 1);
            EXPECT(touchButtonHeld("cross") == 1 && touchButtonHeld("circle") == 0 && touchButtonHeld("up") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 1, dpad->x, dpad->y - dpad->h * 0.4f) == 1);
            EXPECT(touchButtonHeld("up") == 1 && touchButtonHeld("down") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_MOTION, 1, dpad->x, dpad->y + dpad->h * 0.4f) == 1);
            EXPECT(touchButtonHeld("up") == 0 && touchButtonHeld("down") == 1);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 1, dpad->x, dpad->y + dpad->h * 0.4f) == 1);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y) == 1);
            EXPECT(touchButtonHeld("cross") == 0 && touchButtonHeld("down") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 2, start->x, start->y) == 1);
            EXPECT(touchButtonHeld("start") == 1 && touchButtonHeld("select") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 2, start->x, start->y) == 1);
            EXPECT(touchButtonHeld("start") == 0 && touchButtonHeld("nonsense") == 0 && touchButtonHeld(NULL) == 0);

            /* a finger off the pad, and what it does later, is the menu's: a tap, a drag */
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 3, mx, my) == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_MOTION, 3, cross->x, cross->y) == 0);
            EXPECT(touchButtonHeld("cross") == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 3, cross->x, cross->y) == 0);

            /* the touch's mouse: a press on a control the pad's until it lifts, the others the menu's */
            EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, cross->x, cross->y, 0) == 1);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_TOUCH_MOUSEID, cross->x, cross->y, 1) == 1);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, mx, my, 1) == 1);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_TOUCH_MOUSEID, mx, my, 0) == 1);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, mx, my, 0) == 0);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_TOUCH_MOUSEID, mx, my, 1) == 0);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_MOTION, SDL_TOUCH_MOUSEID, cross->x, cross->y, 1) == 0); /* a drag */
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_TOUCH_MOUSEID, cross->x, cross->y, 0) == 0);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 1, cross->x, cross->y, 1) == 0); /* a real mouse */
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_UP, 1, cross->x, cross->y, 0) == 0);

            /* the menu button leaves the menu, at the lift on it */
            int before = menuToggles;
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, menu->x, menu->y) == 1);
            EXPECT(menuToggles == before);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, menu->x, menu->y) == 1);
            EXPECT(menuToggles == before + 1);

            /* an automatic pad hidden by a key: a touch is the menu's, and shows the pad again */
            touchSetMode(2);
            SDL_Event key;
            SDL_zero(key);
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.scancode = SDL_SCANCODE_A;
            touchInputSeen(&key);
            EXPECT(!touchShown());
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_TOUCH_MOUSEID, cross->x, cross->y, 1) == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y) == 0);
            EXPECT(touchShown() && touchButtonHeld("cross") == 0);
            EXPECT(menuMouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_TOUCH_MOUSEID, cross->x, cross->y, 0) == 0);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y) == 0);
            touchSetMode(1);
        }

        /* the first-person view's button: the game's camera, nothing while the menu is open */
        touchSetLayout(1);
        features = 3;
        n = touchControls(cs, 32, W, H);
        const TouchControl* view = find(cs, n, TOUCH_VIEW);
        EXPECT(view != NULL);
        if (view != NULL) {
            int before = toggles;
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, view->x, view->y) == 1);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, view->x, view->y) == 1);
            EXPECT(toggles == before);
        }
        menuOpen = 0;

        /* over Extras (standalone or from F1): Menu button closes Extras instead of toggling F1,
         * and View does not invoke first-person camera even when F1 is closed (--extras). */
        snprintf(context, sizeof context, "extras touch routing");
        extrasOpen = 1;
        n = touchControls(cs, 32, W, H);
        menu = find(cs, n, TOUCH_MENU);
        view = find(cs, n, TOUCH_VIEW);
        EXPECT(menu != NULL && view != NULL);
        if (menu != NULL && view != NULL) {
            int beforeMenu = menuToggles, beforeExtras = extrasCloses, beforeView = toggles;
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, menu->x, menu->y) == 1);
            EXPECT(extrasCloses == beforeExtras && menuToggles == beforeMenu);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, menu->x, menu->y) == 1);
            EXPECT(extrasCloses == beforeExtras + 1 && menuToggles == beforeMenu);
            EXPECT(menuFinger(SDL_EVENT_FINGER_DOWN, 0, view->x, view->y) == 1);
            EXPECT(menuFinger(SDL_EVENT_FINGER_UP, 0, view->x, view->y) == 1);
            EXPECT(toggles == beforeView);
        }
        extrasOpen = 0;
        context[0] = '\0';
    }

    {
        snprintf(context, sizeof context, "automatic pad input visibility");
        n = touchControls(cs, 32, W, H);
        cross = find(cs, n, TOUCH_CROSS);
        CHECK(cross != NULL);
        static const struct {
            SDL_Event event;
            const char* name;
            int hides;
        } inputs[] = {
            {{.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_AC_BACK}}, "Back", 0},
            {{.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .value = 16000}}, "axis +16000", 0},
            {{.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .value = -16000}}, "axis -16000", 0},
            {{.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .value = 16001}}, "axis +16001", 1},
            {{.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .value = -16001}}, "axis -16001", 1},
            {{.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .button = SDL_GAMEPAD_BUTTON_SOUTH}}, "button down", 1},
        };
        const SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_A}};

        touchSetMode(2);
        touchInputSeen(&key);
        EXPECT(!touchShown());
        finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
        finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
        EXPECT(touchShown());
        for (unsigned i = 0; i < sizeof inputs / sizeof inputs[0]; i++) {
            touchInputSeen(&inputs[i].event);
            EXPECTF(touchShown() == !inputs[i].hides, "after %s", inputs[i].name);
            if (inputs[i].hides) {
                finger(SDL_EVENT_FINGER_DOWN, 0, cross->x, cross->y);
                finger(SDL_EVENT_FINGER_UP, 0, cross->x, cross->y);
                EXPECTF(touchShown(), "after gameplay touch following %s", inputs[i].name);
            }
        }
        EXPECT(touchButtonHeld("cross") == 0);

        snprintf(context, sizeof context, "forced On pad input visibility");
        touchSetMode(1);
        EXPECT(touchShown());
        for (unsigned i = 0; i < sizeof inputs / sizeof inputs[0]; i++) {
            touchInputSeen(&inputs[i].event);
            EXPECTF(touchShown(), "after %s", inputs[i].name);
        }
        touchInputSeen(&key);
        EXPECT(touchShown());
        context[0] = '\0';
    }

    SDL_DestroyWindow(window);
    SDL_Quit();
    if (failures) {
        fprintf(stderr, "touchtest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("touchtest: %d checks passed\n", checks);
    return 0;
}
