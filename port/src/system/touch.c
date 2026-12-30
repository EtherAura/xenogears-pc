/*
 * The touch pad (touch.h; xg-mrj.3.8, xg-mrj.3.20). Each finger takes the
 * control it lands on and keeps it while it moves: on the D-pad its
 * direction follows the finger (eight ways, from the pad's centre), on the
 * face buttons it slides from one to the next; L1, L2, R1, R2, Select and
 * Start are held while touched; the menu button, the hotkey button and the
 * hotkey row act when the finger lifts on them. The layout is in hundredths
 * of the window's short side, so it keeps its proportions on any screen, and
 * smaller where the screen is too narrow or too low for it; the art is
 * port/src/ui/touchpad.cpp's.
 *
 * The layout with sticks (touch_pad_layout=sticks): a stick is pushed from
 * its own centre, as far as the finger is from it (the cap stops at the
 * stick's reach, the finger may go on). The left one presses the directions
 * the D-pad would (the game reads a digital pad); the right one is the
 * camera's (pad.c sampleCamera: the free camera and the first-person view of
 * port/src/system/freecam.c) and shows only while one of those is allowed,
 * with a button that holds the camera's way back to the game's view and one
 * that enters and leaves the first-person view at a touch.
 *
 * A display cutout (xg-mrj.3.13: a phone's camera hole, which the app draws
 * around: SDL lays the window into the cutout area) moves the controls that
 * would sit on it: the group they belong to (the left side, the right side,
 * the top middle, the bottom middle) moves as one, inward from its edge or
 * away from its border, as far as clears the cutout and a margin. Only the
 * cutout's own shape counts, not the whole band beside it that the safe area
 * gives, so a hole at the middle of a short edge moves nothing that is not
 * at that height. The shapes come from the activity on Android
 * (android.c androidCutouts) and from XG_TOUCH_CUTOUT elsewhere (tests:
 * "x,y,w,h[;x,y,w,h...]" in fractions of the window), read where the layout
 * is made (drawing, touches: a game run from a pad script has no touch
 * vblanks), again when the window, its safe area or the display's
 * orientation changes, and every two seconds besides (an event another loop
 * took, a phone turned half round).
 *
 * While the pad is in use the touches' mouse events (SDL makes a mouse of
 * the first finger) are dropped, or a tap would also be a click to the
 * mouse's pad (mouse.c). With the pad off, they go there as before.
 *
 * Over the settings menu (port/src/ui/menu.cpp) the pad is drawn too and
 * works as a controller does there (touchButtonHeld: the D-pad moves, the
 * confirm and cancel buttons choose and go back, Select shows the whole
 * description of an option and Start resets it, the menu button leaves). A
 * finger that lands on one of its controls is the pad's, with the
 * mouse SDL makes of it (that mouse's press comes before the finger's own
 * event, so it is told by where it lands); every other touch is the menu's
 * mouse, its taps and drags.
 */

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"
#include "touch.h"
#include "env.h"
#include "uihooks.h" /* the settings menu: uiIsOpen, uiRequestToggle */

/* port/src/extras/shell.cpp: weak, so tests and -DXG_EXTRAS=OFF link without it. */
extern int extrasIsOpen(void) __attribute__((weak));
extern void extrasRequestClose(void) __attribute__((weak));
/* port/src/system/pad.c: weak, so tests link this file alone. */
extern void padHotkey(int scancode, int mod) __attribute__((weak));
extern int padCameraFeatures(void) __attribute__((weak)); /* 1 the free camera, 2 the first-person view allowed, 4 on */
extern void padFirstPerson(void) __attribute__((weak));
extern int gameSpeedToggle(void) __attribute__((weak)); /* battlespeed.c */
extern int photoModeOn(void) __attribute__((weak)); /* photo_mode.c */
/* The line on the screen (secondtext.c), absent from the pad's own tests. */
extern int secondTextReady(void) __attribute__((weak));
extern void uiRequestSecondText(void) __attribute__((weak));
/* system/android.c: the display cutouts' rectangles (x0 y0 x1 y1 each) in the pixels of a view
 * of *w x *h; their count, or -1 while the activity has not reported its window's yet. */
extern int androidCutouts(float* rects, int max, float* w, float* h) __attribute__((weak));
extern unsigned hwVSyncCount(void) __attribute__((weak));
extern SDL_Window* presentWindow(void) __attribute__((weak)); /* GPU layer, absent from standalone tests */

#define B_L2 0x0001
#define B_R2 0x0002
#define B_L1 0x0004
#define B_R1 0x0008
#define B_TRIANGLE 0x0010
#define B_CIRCLE 0x0020
#define B_CROSS 0x0040
#define B_SQUARE 0x0080
#define B_SELECT 0x0100
#define B_START 0x0800
#define B_UP 0x1000
#define B_RIGHT 0x2000
#define B_DOWN 0x4000
#define B_LEFT 0x8000

#define FINGERS 10
#define MAX_CONTROLS 32

static const struct {
    const char* label;
    int scancode;
    int mod;
} hotkeys[] = {
    {"Save", SDL_SCANCODE_F7, 0},   {"Load", SDL_SCANCODE_F8, 0},   {"Slot", SDL_SCANCODE_F9, 0},
    {"Disc", SDL_SCANCODE_F2, 0},   {"Aspect", SDL_SCANCODE_F3, 0}, {"Scale", SDL_SCANCODE_F4, 0},
    {"Filter", SDL_SCANCODE_F5, 0}, {"Fill", SDL_SCANCODE_F6, 0},   {"Photo", SDL_SCANCODE_P, 0},
    {"Fast", SDL_SCANCODE_UNKNOWN, 0},
};
#define HOTKEYS ((int)(sizeof hotkeys / sizeof hotkeys[0]))
_Static_assert(HOTKEYS <= TOUCH_HOTKEY_SLOTS, "each hotkey needs a light");

static struct {
    SDL_FingerID id;
    int used;
    int control; /* index into the layout at the touch, or -1 */
    int kind, hotkey;
    float x, y;  /* the finger now, window pixels */
} fingers[FINGERS];

static int autoShown, rowOpen, recentreTap;
static float winW, winH;

/* The settings menu: the touch's mouse pressed on a control, its events the pad's until it lifts. */
static int menuMouseHeld;

static void releaseAll(void) {
    recentreTap = 0;
    for (int f = 0; f < FINGERS; f++) fingers[f].used = 0;
    menuMouseHeld = 0;
}

void touchCancelAll(void) {
    releaseAll();
}

/* The display cutouts, x0 y0 x1 y1 in fractions of the window (cutouts above). */
#define MAX_CUTOUTS 8
static float cutouts[MAX_CUTOUTS][4];
static int cutoutCount, cutoutsStale = 1;
static Uint64 cutoutsReadAt;

/* ---- settings ---------------------------------------------------------------------- */

int touchMode(void) {
    settingsDescribe("touch_pad", "touch_pad: the touch pad over the game: auto (shown from a touch until a key or "
                                  "a controller is used), on, off");
    const char* s = settingsGet("touch_pad");
    if (s != NULL && SDL_strcasecmp(s, "on") == 0) return 1;
    if (s != NULL && SDL_strcasecmp(s, "off") == 0) return 0;
    if (s != NULL && SDL_strcasecmp(s, "auto") == 0) return 2;
#ifdef __ANDROID__
    return 2;
#else
    return 0;
#endif
}

void touchSetMode(int mode) {
    settingsSet("touch_pad", mode == 1 ? "on" : mode == 0 ? "off" : "auto");
    if (mode == 0 && touchMode() == 0) releaseAll();
}

/* The setting can also change without touchSetMode. */
static int touchDisabled(void) {
    if (touchMode() != 0) return 0;
    releaseAll();
    return 1;
}

int touchLayout(void) {
    settingsDescribe("touch_pad_layout", "touch_pad_layout: the touch pad's controls: buttons (the D-pad and the "
                                         "buttons), or sticks (a left stick for the directions as well and, with "
                                         "the free camera or the first-person view, a right stick for the camera)");
    const char* s = settingsGet("touch_pad_layout");
    return s != NULL && SDL_strcasecmp(s, "sticks") == 0;
}

void touchSetLayout(int layout) {
    settingsSet("touch_pad_layout", layout ? "sticks" : "buttons");
}

int touchOpacityPercent(void) {
    int v = settingsInt("touch_pad_opacity", 50);
    return v < 10 ? 10 : v > 100 ? 100 : v;
}

void touchSetOpacityPercent(int percent) {
    settingsSetInt("touch_pad_opacity", percent);
}

int touchSizePercent(void) {
    int v = settingsInt("touch_pad_size", 100);
    return v < 60 ? 60 : v > 140 ? 140 : v;
}

void touchSetSizePercent(int percent) {
    settingsSetInt("touch_pad_size", percent);
}

float touchOpacity(void) {
    return touchOpacityPercent() / 100.0f;
}

int touchShown(void) {
    int mode = touchMode();
    return mode == 1 || (mode == 2 && autoShown);
}

const char* touchHotkeyLabel(int hotkey) {
    return hotkey >= 0 && hotkey < HOTKEYS ? hotkeys[hotkey].label : NULL;
}

/* Physical slots keep their geometry, even around a camera cutout. The two
 * permutations are saved independently. A dash hides a position. */
_Static_assert(HOTKEYS == TOUCH_SHORTCUT_SLOTS && TOUCH_BUTTON_SLOTS == 10 && HOTKEYS == 10, "touch assignments");
static const char* const assignmentKeys[] = {"touch_buttons", "touch_shortcuts"};
static const char* const assignmentDefaults[] = {"0123456789", "012345678-"};
static const char* assignments(int shortcuts) {
    const char* saved = settingsGet(assignmentKeys[shortcuts]);
    if (!saved || strlen(saved) != 10) return assignmentDefaults[shortcuts];
    unsigned seen = 0;
    for (int i = 0; i < 10; ++i) {
        if (saved[i] == '-') continue;
        unsigned action = (unsigned)(saved[i] - '0');
        if (action >= 10 || (seen & (1u << action))) return assignmentDefaults[shortcuts];
        seen |= 1u << action;
    }
    return saved;
}

/* Keep the physical slot for cutouts, sliding between the face buttons, the
 * menu's reserved space and the clock. Only the label and command change. */
static int assignButtons(TouchControl* out, int n) {
    const char* slots = assignments(0);
    int kept = 0;
    for (int i = 0; i < n; i++) {
        TouchControl* c = &out[i];
        if (c->kind >= TOUCH_CROSS && c->kind <= TOUCH_START) {
            char a = slots[c->kind - TOUCH_CROSS];
            if (a == '-') continue;
            c->action = TOUCH_CROSS + (a - '0');
        }
        if (kept != i) out[kept] = *c;
        kept++;
    }
    return kept;
}

int touchAssignment(int shortcuts, int slot) {
    if ((unsigned)slot >= 10) return -1;
    char c = assignments(!!shortcuts)[slot];
    return c == '-' ? -1 : c - '0';
}

void touchAssign(int shortcuts, int slot, int action) {
    if ((unsigned)slot >= 10 || action < -1 || action >= 10) return;
    shortcuts = !!shortcuts;
    char slots[11];
    memcpy(slots, assignments(shortcuts), sizeof slots);
    char c = action < 0 ? '-' : (char)('0' + action);
    char* previous = c == '-' ? NULL : strchr(slots, c);
    if (previous) *previous = slots[slot];
    slots[slot] = c;
    releaseAll();
    settingsSet(assignmentKeys[shortcuts], slots);
    settingsSave();
}

void touchResetAssignments(void) {
    releaseAll();
    settingsUnset(assignmentKeys[0]);
    settingsUnset(assignmentKeys[1]);
    settingsSave();
}

/* ---- the layout -------------------------------------------------------------------- */

static void add(TouchControl* out, int* n, int max, int kind, int hotkey, float x, float y, float w, float h) {
    if (*n >= max) return;
    TouchControl* c = &out[(*n)++];
    c->kind = c->action = kind;
    c->hotkey = hotkey;
    c->x = x;
    c->y = y;
    c->w = w;
    c->h = h;
    c->pressed = 0;
    c->held = 0;
    c->sx = c->sy = 0;
    c->on = 0;
}

static unsigned short bitsOf(int kind) {
    switch (kind) {
    case TOUCH_CROSS: return B_CROSS;
    case TOUCH_CIRCLE: return B_CIRCLE;
    case TOUCH_SQUARE: return B_SQUARE;
    case TOUCH_TRIANGLE: return B_TRIANGLE;
    case TOUCH_L1: return B_L1;
    case TOUCH_L2: return B_L2;
    case TOUCH_R1: return B_R1;
    case TOUCH_R2: return B_R2;
    case TOUCH_SELECT: return B_SELECT;
    case TOUCH_START: return B_START;
    default: return 0;
    }
}

/* The directions for a point (dx, dy) from a centre, none within dead of it. */
static int directions(float dx, float dy, float dead) {
    if (dx * dx + dy * dy < dead * dead) return 0;
    int d = 0;
    float ax = fabsf(dx), ay = fabsf(dy);
    /* eight sectors: a diagonal within 22.5 degrees of 45 (tan 22.5 = 0.414) */
    if (ay > 0.414f * ax) d |= dy < 0 ? 1 : 4;
    if (ax > 0.414f * ay) d |= dx > 0 ? 2 : 8;
    return d;
}

#define DPAD_DEAD 0.18f  /* of the D-pad's half size */
#define STICK_DEAD 0.32f /* of the left stick's reach: no direction nearer its centre */
#define STICK_REACH 0.62f /* of a stick's radius: how far its cap goes */

static unsigned short dpadBits(int d) {
    return (unsigned short)((d & 1 ? B_UP : 0) | (d & 2 ? B_RIGHT : 0) | (d & 4 ? B_DOWN : 0) | (d & 8 ? B_LEFT : 0));
}

unsigned short touchDirectionBits(float x, float y) {
    return dpadBits(directions(x, y, 0));
}

static int isFace(int kind) {
    return kind >= TOUCH_CROSS && kind <= TOUCH_TRIANGLE;
}

static int isStick(int kind) {
    return kind == TOUCH_STICK_LEFT || kind == TOUCH_STICK_RIGHT;
}

float touchStickTravel(const TouchControl* stick) {
    return stick->w / 2 * STICK_REACH;
}

/* The layout's unit: a hundredth of the short side at the chosen size, less
 * where the layout would not fit (across: the two sides' controls and
 * Select and Start between them; down: the shoulders over the D-pad). */
static float unitOf(float w, float h, int sticks) {
    float u = (w < h ? w : h) / 100.0f * touchSizePercent() / 100.0f;
    float across = sticks ? 162 : 122, down = sticks ? 84 : 68;
    float side = 0;
    for (int k = 0; k < cutoutCount; k++) {
        if (cutouts[k][2] < 0.3f) {
            float inset = cutouts[k][2] * w;
            if (inset > side) side = inset;
        } else if (cutouts[k][0] > 0.7f) {
            float inset = (1.0f - cutouts[k][0]) * w;
            if (inset > side) side = inset;
        }
    }
    float usableW = w - 2 * side;
    if (usableW > 0 && across * u > usableW) u = usableW / across;
    if (down * u > h) u = h / down;
    return u;
}

int touchFittedSizePercent(float w, float h) {
    float full = (w < h ? w : h) / 100.0f;
    return full > 0 ? (int)(unitOf(w, h, touchLayout()) / full * 100 + 0.5f) : touchSizePercent();
}

/* XG_TOUCH_CUTOUT's rectangles, or the activity's (Android), as fractions of the window; said on
 * stderr when they change. */
static void readCutouts(void) {
    float before[MAX_CUTOUTS][4];
    int had = cutoutCount;
    memcpy(before, cutouts, sizeof before);
    cutoutsStale = 0;
    cutoutCount = 0;
    const char* env = envTextOf(SDL_getenv("XG_TOUCH_CUTOUT"));
    if (env != NULL) {
        const char* p = env;
        while (*p != '\0' && cutoutCount < MAX_CUTOUTS) {
            float x, y, cw, ch;
            if (sscanf(p, "%f,%f,%f,%f", &x, &y, &cw, &ch) == 4 && cw > 0 && ch > 0) {
                float* c = cutouts[cutoutCount++];
                c[0] = x, c[1] = y, c[2] = x + cw, c[3] = y + ch;
            }
            const char* next = strchr(p, ';');
            if (next == NULL) break;
            p = next + 1;
        }
    } else if (androidCutouts != NULL) {
        float rects[MAX_CUTOUTS * 4], vw = 0, vh = 0;
        int n = androidCutouts(rects, MAX_CUTOUTS, &vw, &vh);
        if (n < 0) cutoutsStale = 1; /* not reported yet: asked again at the next layout */
        if (vw <= 0 || vh <= 0) vw = winW, vh = winH;
        for (int i = 0; i < n && vw > 0 && vh > 0; i++) {
            float* c = cutouts[cutoutCount++];
            c[0] = rects[4 * i] / vw, c[1] = rects[4 * i + 1] / vh, c[2] = rects[4 * i + 2] / vw, c[3] = rects[4 * i + 3] / vh;
        }
    }
    if (cutoutCount != had || memcmp(before, cutouts, sizeof before) != 0) {
        fprintf(stderr, "touch: %d display cutout%s", cutoutCount, cutoutCount == 1 ? "" : "s");
        for (int i = 0; i < cutoutCount; i++)
            fprintf(stderr, "%s%.3f,%.3f-%.3f,%.3f", i ? "; " : ": ", cutouts[i][0], cutouts[i][1], cutouts[i][2], cutouts[i][3]);
        fputc('\n', stderr);
    }
}

/* The cutouts as the layout needs them: read when stale, else every two seconds. */
static void refreshCutouts(void) {
    Uint64 now = SDL_GetTicks();
    if (!cutoutsStale && now - cutoutsReadAt < 2000) return;
    cutoutsReadAt = now;
    readCutouts();
}

/* The layout's groups, each moved as one: 0 the left side, 1 the right side, 2 the top middle,
 * 3 the bottom middle. Never split by x-position, so a wide hotkey row or inward stick never
 * breaks across groups when a side cutout shifts one side. */
static int groupOf(const TouchControl* c) {
    switch (c->kind) {
    case TOUCH_DPAD:
    case TOUCH_STICK_LEFT:
    case TOUCH_L1:
    case TOUCH_L2:
        return 0;
    case TOUCH_CROSS:
    case TOUCH_CIRCLE:
    case TOUCH_SQUARE:
    case TOUCH_TRIANGLE:
    case TOUCH_STICK_RIGHT:
    case TOUCH_RECENTRE:
    case TOUCH_VIEW:
    case TOUCH_R1:
    case TOUCH_R2:
    case TOUCH_SECOND_TEXT:
        return 1;
    case TOUCH_HOTKEYS:
    case TOUCH_MENU:
    case TOUCH_HOTKEY:
        return 2;
    case TOUCH_SELECT:
    case TOUCH_START:
        return 3;
    default:
        return 2;
    }
}

static int isRoundKind(int kind) {
    return isFace(kind) || isStick(kind) || kind == TOUCH_MENU || kind == TOUCH_HOTKEYS || kind == TOUCH_VIEW ||
           kind == TOUCH_RECENTRE || kind == TOUCH_SECOND_TEXT;
}

/* Whether a control's own figure at (x, y) meets the rectangle c0..c1 x d0..d1: a round one's
 * circle, the D-pad's two arms (its square's corners are empty), the others' boxes. */
static int meets(const TouchControl* c, float x, float y, float c0, float c1, float d0, float d1) {
    if (isRoundKind(c->kind)) {
        float nx = x < c0 ? c0 : x > c1 ? c1 : x, ny = y < d0 ? d0 : y > d1 ? d1 : y, r = c->w / 2;
        return (x - nx) * (x - nx) + (y - ny) * (y - ny) < r * r;
    }
    float hw = c->w / 2, hh = c->h / 2;
    if (c->kind == TOUCH_DPAD) {
        float arm = c->w * 0.175f; /* touchpad.cpp's arm half width */
        return (x + arm > c0 && x - arm < c1 && y + hh > d0 && y - hh < d1) ||
               (x + hw > c0 && x - hw < c1 && y + arm > d0 && y - arm < d1);
    }
    return x + hw > c0 && x - hw < c1 && y + hh > d0 && y - hh < d1;
}

/* Each group as far from its edge or border as clears every cutout by margin (a move can meet
 * another cutout: a few rounds). TOUCH_SECOND_TEXT comes and goes with dialogue lines, so it
 * never moves the right side's permanent buttons; it takes the right side's own shift here and
 * clears cutouts on its own in placeSecondText(). */
static void avoidCutouts(TouchControl* cs, int n, float w, float h, float margin) {
    float shift[4] = {0, 0, 0, 0};
    for (int round = 0; round < 4 && cutoutCount > 0; round++) {
        int moved = 0;
        for (int i = 0; i < n; i++) {
            if (cs[i].kind == TOUCH_SECOND_TEXT) continue;
            int g = groupOf(&cs[i]);
            float x = cs[i].x + (g == 0 ? shift[0] : g == 1 ? -shift[1] : 0);
            float y = cs[i].y + (g == 2 ? shift[2] : g == 3 ? -shift[3] : 0);
            float x0 = x - cs[i].w / 2, x1 = x + cs[i].w / 2, y0 = y - cs[i].h / 2, y1 = y + cs[i].h / 2;
            for (int k = 0; k < cutoutCount; k++) {
                float c0 = cutouts[k][0] * w - margin, c1 = cutouts[k][2] * w + margin;
                float d0 = cutouts[k][1] * h - margin, d1 = cutouts[k][3] * h + margin;
                if (!meets(&cs[i], x, y, c0, c1, d0, d1)) continue;
                /* clear of the figure's whole box: simple, and never back onto the cutout */
                float need = g == 0 ? c1 - x0 : g == 1 ? x1 - c0 : g == 2 ? d1 - y0 : y1 - d0;
                if (need > 0) {
                    shift[g] += need;
                    moved = 1;
                    break;
                }
            }
        }
        if (!moved) break;
    }
    for (int i = 0; i < n; i++) {
        int g = groupOf(&cs[i]);
        if (g == 0) cs[i].x += shift[0];
        else if (g == 1) cs[i].x -= shift[1];
        else if (g == 2) cs[i].y += shift[2];
        else cs[i].y -= shift[3];
    }
}

/* Keep the hotkey row clear of shoulders/side controls and side cutouts after cutout shifts,
 * shrinking all hotkey buttons evenly when the corridor narrows. */
static void fitHotkeyRow(TouchControl* cs, int n, float w, float h, float u, float margin) {
    int first = -1, count = 0;
    for (int i = 0; i < n; i++) {
        if (cs[i].kind != TOUCH_HOTKEY) continue;
        if (first < 0) first = i;
        count++;
    }
    if (count == 0) return;
    float rowY = cs[first].y, rowH = cs[first].h;
    float rowTop = rowY - rowH / 2, rowBot = rowY + rowH / 2;
    float lo = 25 * u, hi = w - 25 * u;
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_SECOND_TEXT) continue;
        int g = groupOf(&cs[i]);
        if (g != 0 && g != 1) continue;
        if (cs[i].y + cs[i].h / 2 <= rowTop || cs[i].y - cs[i].h / 2 >= rowBot) continue;
        if (g == 0) {
            float edge = cs[i].x + cs[i].w / 2 + 2 * u;
            if (edge > lo) lo = edge;
        } else {
            float edge = cs[i].x - cs[i].w / 2 - 2 * u;
            if (edge < hi) hi = edge;
        }
    }
    for (int k = 0; k < cutoutCount; k++) {
        float c0 = cutouts[k][0] * w - margin, c1 = cutouts[k][2] * w + margin;
        float d0 = cutouts[k][1] * h - margin, d1 = cutouts[k][3] * h + margin;
        if (d1 <= rowTop || d0 >= rowBot) continue;
        if (c1 < w / 2) {
            if (c1 > lo) lo = c1;
        } else if (c0 > w / 2) {
            if (c0 < hi) hi = c0;
        }
    }
    float bw = 13 * u, gap = 1.5f * u, total = count * bw + (count - 1) * gap;
    float avail = hi - lo;
    if (total > avail && avail > 0) {
        bw *= avail / total;
        gap *= avail / total;
        total = avail;
    }
    float left = w / 2 - total / 2;
    if (left < lo) left = lo;
    if (left + total > hi) left = hi - total;
    int idx = 0;
    for (int i = 0; i < n; i++) {
        if (cs[i].kind != TOUCH_HOTKEY) continue;
        cs[i].w = bw;
        cs[i].x = left + bw / 2 + idx * (bw + gap);
        idx++;
    }
}

/* Whether a round TOUCH_SECOND_TEXT of diameter d at (x, y) is on the screen, clear of every
 * cutout (by margin, with meets()), and clear of every other control. */
static int secondTextClear(const TouchControl* cs, int n, int idx, float x, float y, float d,
                           float w, float h, float margin) {
    float r = d / 2;
    if (r <= 0 || x - r < 0 || x + r > w || y - r < 0 || y + r > h) return 0;
    TouchControl probe = cs[idx];
    probe.x = x;
    probe.y = y;
    probe.w = d;
    probe.h = d;
    for (int k = 0; k < cutoutCount; k++) {
        float c0 = cutouts[k][0] * w - margin, c1 = cutouts[k][2] * w + margin;
        float d0 = cutouts[k][1] * h - margin, d1 = cutouts[k][3] * h + margin;
        if (meets(&probe, x, y, c0, c1, d0, d1)) return 0;
    }
    for (int i = 0; i < n; i++) {
        if (i == idx) continue;
        const TouchControl* o = &cs[i];
        if (isRoundKind(o->kind)) {
            float dx = x - o->x, dy = y - o->y, rr = r + o->w / 2;
            if (dx * dx + dy * dy < rr * rr) return 0;
        } else {
            float x0 = o->x - o->w / 2, x1 = o->x + o->w / 2;
            float y0 = o->y - o->h / 2, y1 = o->y + o->h / 2;
            if (meets(&probe, x, y, x0, x1, y0, y1)) return 0;
        }
    }
    return 1;
}

typedef struct {
    int found;
    float x, y, dist2;
} SecondCandidate;

static void trySecondCandidate(SecondCandidate* best, const TouchControl* cs, int n, int idx,
                               float x0, float y0, float cx, float cy, float d,
                               float w, float h, float margin) {
    float dx = cx - x0, dy = cy - y0, dist2 = dx * dx + dy * dy;
    if (best->found && dist2 >= best->dist2) return;
    if (!secondTextClear(cs, n, idx, cx, cy, d, w, h, margin)) return;
    best->found = 1;
    best->x = cx;
    best->y = cy;
    best->dist2 = dist2;
}

/* Place TOUCH_SECOND_TEXT at diameter d as near to its usual place (x0, y0) as stays on screen
 * and clear of cutouts and other controls: first (x0, y0) itself; next the nearest free of just
 * above, just below or inward of each cutout it meets; if none of those fits, exact moves clearing
 * cutouts and controls from those spots (e.g. above/below from inward); last, a screen scan. */
static int trySecondTextAtSize(const TouchControl* cs, int n, int idx, float x0, float y0, float d,
                               float w, float h, float margin, SecondCandidate* best) {
    if (secondTextClear(cs, n, idx, x0, y0, d, w, h, margin)) {
        best->found = 1;
        best->x = x0;
        best->y = y0;
        best->dist2 = 0;
        return 1;
    }
    float r = d / 2, span = w > h ? w : h, eps = 5e-6f * span;
    if (eps < 1e-3f) eps = 1e-3f;
    TouchControl probe = cs[idx];
    probe.w = d;
    probe.h = d;
    float seeds[MAX_CUTOUTS * 3 + 1][2];
    int seedCount = 0;
    for (int k = 0; k < cutoutCount; k++) {
        float c0 = cutouts[k][0] * w - margin, c1 = cutouts[k][2] * w + margin;
        float d0 = cutouts[k][1] * h - margin, d1 = cutouts[k][3] * h + margin;
        if (!meets(&probe, x0, y0, c0, c1, d0, d1)) continue;
        float cand[3][2] = {
            {x0, d0 - r - eps},
            {x0, d1 + r + eps},
            {c0 - r - eps, y0},
        };
        for (int j = 0; j < 3; j++) {
            trySecondCandidate(best, cs, n, idx, x0, y0, cand[j][0], cand[j][1], d, w, h, margin);
            seeds[seedCount][0] = cand[j][0];
            seeds[seedCount][1] = cand[j][1];
            seedCount++;
        }
    }
    if (best->found) return 1;

    seeds[seedCount][0] = x0;
    seeds[seedCount][1] = y0;
    seedCount++;
    for (int s = 0; s < seedCount; s++) {
        float px = seeds[s][0], py = seeds[s][1];
        for (int k = 0; k < cutoutCount; k++) {
            float c0 = cutouts[k][0] * w - margin, c1 = cutouts[k][2] * w + margin;
            float d0 = cutouts[k][1] * h - margin, d1 = cutouts[k][3] * h + margin;
            trySecondCandidate(best, cs, n, idx, x0, y0, px, d0 - r - eps, d, w, h, margin);
            trySecondCandidate(best, cs, n, idx, x0, y0, px, d1 + r + eps, d, w, h, margin);
            trySecondCandidate(best, cs, n, idx, x0, y0, c0 - r - eps, py, d, w, h, margin);
            trySecondCandidate(best, cs, n, idx, x0, y0, c1 + r + eps, py, d, w, h, margin);
        }
        for (int i = 0; i < n; i++) {
            if (i == idx) continue;
            const TouchControl* o = &cs[i];
            if (isRoundKind(o->kind)) {
                float rr = r + o->w / 2 + eps;
                float dx = px - o->x, dy = py - o->y;
                float remX = rr * rr - dx * dx, remY = rr * rr - dy * dy;
                if (remX > 0) {
                    float sy = SDL_sqrtf(remX);
                    trySecondCandidate(best, cs, n, idx, x0, y0, px, o->y - sy, d, w, h, margin);
                    trySecondCandidate(best, cs, n, idx, x0, y0, px, o->y + sy, d, w, h, margin);
                }
                if (remY > 0) {
                    float sx = SDL_sqrtf(remY);
                    trySecondCandidate(best, cs, n, idx, x0, y0, o->x - sx, py, d, w, h, margin);
                    trySecondCandidate(best, cs, n, idx, x0, y0, o->x + sx, py, d, w, h, margin);
                }
            } else {
                trySecondCandidate(best, cs, n, idx, x0, y0, px, o->y - o->h / 2 - r - eps, d, w, h, margin);
                trySecondCandidate(best, cs, n, idx, x0, y0, px, o->y + o->h / 2 + r + eps, d, w, h, margin);
                trySecondCandidate(best, cs, n, idx, x0, y0, o->x - o->w / 2 - r - eps, py, d, w, h, margin);
                trySecondCandidate(best, cs, n, idx, x0, y0, o->x + o->w / 2 + r + eps, py, d, w, h, margin);
            }
        }
    }
    if (best->found) return 1;

    if (w >= d && h >= d) {
        float xLo = w > d + 2 * eps ? r + eps : w / 2;
        float xHi = w > d + 2 * eps ? w - r - eps : w / 2;
        float yLo = h > d + 2 * eps ? r + eps : h / 2;
        float yHi = h > d + 2 * eps ? h - r - eps : h / 2;
        float spanX = xHi - xLo, spanY = yHi - yLo;
        float step = r / 2, minStep = span / 48.0f;
        if (step < minStep) step = minStep;
        int nx = 0, ny = 0;
        if (spanX > 0) {
            float f = spanX / step;
            if (f > 48.0f) f = 48.0f;
            nx = (int)f;
            if ((float)nx < f) nx++;
        }
        if (spanY > 0) {
            float f = spanY / step;
            if (f > 48.0f) f = 48.0f;
            ny = (int)f;
            if ((float)ny < f) ny++;
        }
        for (int ix = 0; ix <= nx; ix++) {
            float cx = nx > 0 ? xLo + spanX * (float)ix / (float)nx : xLo;
            for (int iy = 0; iy <= ny; iy++) {
                float cy = ny > 0 ? yLo + spanY * (float)iy / (float)ny : yLo;
                trySecondCandidate(best, cs, n, idx, x0, y0, cx, cy, d, w, h, margin);
            }
        }
    }
    return best->found;
}

/* Place TOUCH_SECOND_TEXT alone after the permanent groups and hotkey row have their places;
 * only as a last resort shrink it so no other control ever moves for it. */
static void placeSecondText(TouchControl* cs, int n, float w, float h, float margin) {
    int idx = -1;
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_SECOND_TEXT) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return;
    float x0 = cs[idx].x, y0 = cs[idx].y, base = cs[idx].w;
    static const float scales[] = {1.0f, 0.85f, 0.72f, 0.60f, 0.48f, 0.36f, 0.25f, 0.15f};
    for (size_t s = 0; s < sizeof scales / sizeof scales[0]; s++) {
        float d = base * scales[s];
        SecondCandidate best = {0};
        if (trySecondTextAtSize(cs, n, idx, x0, y0, d, w, h, margin, &best)) {
            cs[idx].x = best.x;
            cs[idx].y = best.y;
            cs[idx].w = d;
            cs[idx].h = d;
            return;
        }
    }
}

int touchSecondTextHeld(void) {
    if (touchDisabled()) return 0;
    for (int i = 0; i < FINGERS; i++)
        if (fingers[i].used && fingers[i].kind == TOUCH_SECOND_TEXT) return 1;
    return 0;
}

static int buildLayout(TouchControl* out, int max, float w, float h) {
    refreshCutouts();
    int n = 0, sticks = touchLayout();
    int camera = sticks && padCameraFeatures != NULL ? padCameraFeatures() : 0;
    float u = unitOf(w, h, sticks);
    if (!sticks) {
        float base = h - 27 * u;
        add(out, &n, max, TOUCH_DPAD, 0, 24 * u, base, 34 * u, 34 * u);
        float fx = w - 24 * u, d = 11.5f * u, size = 13 * u;
        add(out, &n, max, TOUCH_CROSS, 0, fx, base + d, size, size);
        add(out, &n, max, TOUCH_CIRCLE, 0, fx + d, base, size, size);
        add(out, &n, max, TOUCH_SQUARE, 0, fx - d, base, size, size);
        add(out, &n, max, TOUCH_TRIANGLE, 0, fx, base - d, size, size);
    } else {
        /* as on a pad with sticks: the D-pad and the buttons higher, a stick inward of and below each */
        float base = h - 42.5f * u, low = h - 19 * u, stick = 27 * u;
        add(out, &n, max, TOUCH_DPAD, 0, 21 * u, base, 28 * u, 28 * u);
        add(out, &n, max, TOUCH_STICK_LEFT, 0, 47 * u, low, stick, stick);
        float fx = w - 21.5f * u, d = 10.5f * u, size = 12.5f * u;
        add(out, &n, max, TOUCH_CROSS, 0, fx, base + d, size, size);
        add(out, &n, max, TOUCH_CIRCLE, 0, fx + d, base, size, size);
        add(out, &n, max, TOUCH_SQUARE, 0, fx - d, base, size, size);
        add(out, &n, max, TOUCH_TRIANGLE, 0, fx, base - d, size, size);
        if (camera & 3) {
            add(out, &n, max, TOUCH_STICK_RIGHT, 0, w - 47 * u, low, stick, stick);
            if (camera & 1) add(out, &n, max, TOUCH_RECENTRE, 0, w - 47 * u, h - 43 * u, 8.5f * u, 8.5f * u);
            if (camera & 2) add(out, &n, max, TOUCH_VIEW, 0, w - 63 * u, h - 36 * u, 8.5f * u, 8.5f * u);
        }
    }
    add(out, &n, max, TOUCH_L2, 0, 13 * u, 7 * u, 20 * u, 8.5f * u);
    add(out, &n, max, TOUCH_L1, 0, 13 * u, 17.5f * u, 20 * u, 8.5f * u);
    add(out, &n, max, TOUCH_R2, 0, w - 13 * u, 7 * u, 20 * u, 8.5f * u);
    add(out, &n, max, TOUCH_R1, 0, w - 13 * u, 17.5f * u, 20 * u, 8.5f * u);
    /* Halfway between the bottom of R1 and the top of Circle. A finger
     * that stopped the game keeps its button over the translated line. */
    if ((!uiIsOpen() || touchSecondTextHeld()) && !(extrasIsOpen && extrasIsOpen()) &&
        secondTextReady && secondTextReady()) {
        float y = (h - (sticks ? 27 : 12) * u) / 2;
        add(out, &n, max, TOUCH_SECOND_TEXT, 0, w - 9 * u, y, 9 * u, 9 * u);
    }
    add(out, &n, max, TOUCH_SELECT, 0, w / 2 - 10 * u, h - 6 * u, 15 * u, 6.5f * u);
    add(out, &n, max, TOUCH_START, 0, w / 2 + 10 * u, h - 6 * u, 15 * u, 6.5f * u);
    add(out, &n, max, TOUCH_HOTKEYS, 0, w / 2 - 6.5f * u, 6 * u, 9 * u, 9 * u);
    add(out, &n, max, TOUCH_MENU, 0, w / 2 + 6.5f * u, 6 * u, 9 * u, 9 * u);
    n = assignButtons(out, n);
    if (rowOpen) {
        /* A hidden button takes no room. Keep the indices that fingers and
         * labels use even if a button in the middle of the row goes away. */
        int shown[HOTKEYS], count = 0;
        const char* slots = assignments(1);
        for (int slot = 0; slot < HOTKEYS; slot++) {
            if (slots[slot] == '-') continue;
            int i = slots[slot] - '0';
            if (hotkeys[i].scancode == SDL_SCANCODE_P && (!photoModeOn || !photoModeOn())) continue;
            shown[count++] = i;
        }
        /* between the shoulders, narrower where the screen is */
        float bw = 13 * u, gap = 1.5f * u, total = count * bw + (count - 1) * gap, room = w - 50 * u;
        if (total > room && room > 0) {
            bw *= room / total;
            gap *= room / total;
            total = room;
        }
        for (int i = 0; i < count; i++)
            add(out, &n, max, TOUCH_HOTKEY, shown[i], w / 2 - total / 2 + bw / 2 + i * (bw + gap), 17 * u, bw, 7.5f * u);
    }
    avoidCutouts(out, n, w, h, 1.5f * u);
    fitHotkeyRow(out, n, w, h, u, 1.5f * u);
    placeSecondText(out, n, w, h, 1.5f * u);
    for (int i = 0; i < n; i++)
        if (out[i].kind == TOUCH_VIEW) out[i].on = (camera & 4) != 0;
    return n;
}

static int inside(const TouchControl* c, float x, float y, float margin) {
    if (isFace(c->kind) || c->kind == TOUCH_SECOND_TEXT) {
        float r = c->w / 2 + margin, dx = x - c->x, dy = y - c->y;
        return dx * dx + dy * dy <= r * r;
    }
    return fabsf(x - c->x) <= c->w / 2 + margin && fabsf(y - c->y) <= c->h / 2 + margin;
}

/* The control at (x, y): a stick by its circle, ahead of the others (the
 * D-pad's margin reaches under one); the face buttons by the nearest, the
 * others by their area and a margin of their size. */
static int hit(const TouchControl* cs, int n, float x, float y, int faceOnly) {
    int best = -1;
    float bestDist = 0;
    for (int i = 0; i < n && !faceOnly; i++) {
        const TouchControl* c = &cs[i];
        float dx = x - c->x, dy = y - c->y, r = c->w / 2 * 1.12f;
        if (isStick(c->kind) && dx * dx + dy * dy <= r * r) return i;
    }
    for (int i = 0; i < n; i++) {
        const TouchControl* c = &cs[i];
        int face = isFace(c->kind);
        if ((faceOnly && !face) || isStick(c->kind)) continue;
        if (face) {
            float dx = x - c->x, dy = y - c->y, dist = dx * dx + dy * dy, r = c->w * 0.75f;
            if (dist <= r * r && (best < 0 || dist < bestDist)) {
                best = i;
                bestDist = dist;
            }
        } else if (best < 0 && inside(c, x, y, (c->kind == TOUCH_DPAD ? 0.18f : 0.16f) * (c->w < c->h ? c->w : c->h))) {
            best = i;
        }
    }
    return best;
}

int touchControls(TouchControl* out, int max, float w, float h) {
    int n = buildLayout(out, max, w, h);
    float sx = winW > 0 ? w / winW : 1, sy = winH > 0 ? h / winH : 1;
    for (int f = 0; f < FINGERS; f++) {
        if (!fingers[f].used || fingers[f].control < 0) continue;
        for (int i = 0; i < n; i++) {
            TouchControl* c = &out[i];
            if (c->kind != fingers[f].kind || c->hotkey != fingers[f].hotkey) continue;
            float dx = fingers[f].x * sx - c->x, dy = fingers[f].y * sy - c->y;
            if (c->kind == TOUCH_DPAD) {
                c->pressed |= directions(dx, dy, DPAD_DEAD * c->w / 2);
            } else if (isStick(c->kind)) {
                float reach = touchStickTravel(c), len;
                dx /= reach;
                dy /= reach;
                len = sqrtf(dx * dx + dy * dy);
                if (len > 1) {
                    dx /= len;
                    dy /= len;
                }
                c->sx = dx;
                c->sy = dy;
                c->held = 1;
                if (c->kind == TOUCH_STICK_LEFT) c->pressed = directions(dx, dy, STICK_DEAD);
            } else {
                c->pressed = 1;
            }
        }
    }
    return n;
}

/* ---- fingers ------------------------------------------------------------------------ */

static void windowSize(SDL_WindowID id) {
    SDL_Window* win = id ? SDL_GetWindowFromID(id) : NULL;
    if (!win && presentWindow) win = presentWindow();
    if (win == NULL) {
        int count = 0;
        SDL_Window** all = SDL_GetWindows(&count);
        win = all != NULL && count > 0 ? all[0] : NULL;
        SDL_free(all);
    }
    int w = 0, h = 0;
    if (win != NULL && SDL_GetWindowSizeInPixels(win, &w, &h) && w > 0 && h > 0) {
        winW = (float)w;
        winH = (float)h;
    }
}

static void fingerDown(SDL_FingerID id, float x, float y) {
    autoShown = 1;
    int f = 0;
    while (f < FINGERS && fingers[f].used && fingers[f].id != id) f++;
    if (f == FINGERS) return;
    TouchControl cs[MAX_CONTROLS];
    int n = buildLayout(cs, MAX_CONTROLS, winW, winH);
    int i = hit(cs, n, x, y, 0);
    fingers[f].id = id;
    fingers[f].used = 1;
    fingers[f].control = i;
    fingers[f].kind = i >= 0 ? cs[i].kind : -1;
    fingers[f].hotkey = i >= 0 ? cs[i].hotkey : 0;
    fingers[f].x = x;
    fingers[f].y = y;
    /* at the touch, as a key; not while the settings menu or extras are open (the game's camera) */
    if (i >= 0 && !uiIsOpen() && !(extrasIsOpen != NULL && extrasIsOpen())) {
        if (cs[i].kind == TOUCH_VIEW && padFirstPerson != NULL) padFirstPerson();
        if (cs[i].kind == TOUCH_RECENTRE) recentreTap = 1;
        if (cs[i].kind == TOUCH_SECOND_TEXT && uiRequestSecondText) uiRequestSecondText();
    }
}

static void fingerMove(SDL_FingerID id, float x, float y) {
    for (int f = 0; f < FINGERS; f++) {
        if (!fingers[f].used || fingers[f].id != id) continue;
        fingers[f].x = x;
        fingers[f].y = y;
        int k = fingers[f].kind;
        if (isFace(k)) {
            /* sliding over the face buttons: the one under the finger now */
            TouchControl cs[MAX_CONTROLS];
            int n = buildLayout(cs, MAX_CONTROLS, winW, winH);
            int i = hit(cs, n, x, y, 1);
            if (i >= 0) fingers[f].kind = cs[i].kind;
        }
    }
}

static void fingerUp(SDL_FingerID id, float x, float y, int cancelled) {
    for (int f = 0; f < FINGERS; f++) {
        if (!fingers[f].used || fingers[f].id != id) continue;
        fingers[f].used = 0;
        int k = fingers[f].kind;
        if (cancelled && k == TOUCH_RECENTRE) recentreTap = 0;
        if (cancelled || (k != TOUCH_MENU && k != TOUCH_HOTKEYS && k != TOUCH_HOTKEY)) continue;
        TouchControl cs[MAX_CONTROLS];
        int n = buildLayout(cs, MAX_CONTROLS, winW, winH);
        int i = hit(cs, n, x, y, 0);
        if (i < 0 || cs[i].kind != k || cs[i].hotkey != fingers[f].hotkey) continue; /* lifted elsewhere */
        if (k == TOUCH_MENU) {
            if (extrasIsOpen != NULL && extrasIsOpen()) {
                if (extrasRequestClose != NULL) extrasRequestClose();
            } else {
                uiRequestToggle();
            }
        } else if (k == TOUCH_HOTKEYS) {
            rowOpen = !rowOpen;
        } else if (k == TOUCH_HOTKEY) {
            int key = hotkeys[cs[i].hotkey].scancode;
            if (key == SDL_SCANCODE_UNKNOWN) {
                if (gameSpeedToggle && !uiIsOpen() && !(extrasIsOpen && extrasIsOpen())) gameSpeedToggle();
                continue;
            }
            if (!padHotkey) continue;
            if (key == SDL_SCANCODE_P && (uiIsOpen() || (extrasIsOpen && extrasIsOpen()))) continue;
            padHotkey(key, hotkeys[cs[i].hotkey].mod);
        }
    }
}

int touchEvent(const SDL_Event* e) {
    switch (e->type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        if (touchDisabled()) return 0;
        windowSize(e->tfinger.windowID);
        if (e->type == SDL_EVENT_FINGER_DOWN) {
            fingerDown(e->tfinger.fingerID, e->tfinger.x * winW, e->tfinger.y * winH);
        } else if (e->type == SDL_EVENT_FINGER_MOTION) {
            fingerMove(e->tfinger.fingerID, e->tfinger.x * winW, e->tfinger.y * winH);
        } else {
            fingerUp(e->tfinger.fingerID, e->tfinger.x * winW, e->tfinger.y * winH,
                     e->type == SDL_EVENT_FINGER_CANCELED);
        }
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        return e->motion.which == SDL_TOUCH_MOUSEID && touchMode() != 0;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->type == SDL_EVENT_MOUSE_BUTTON_UP && e->button.which == SDL_TOUCH_MOUSEID) {
            menuMouseHeld = 0; /* the menu closed while it was held */
        }
        return e->button.which == SDL_TOUCH_MOUSEID && touchMode() != 0;
    case SDL_EVENT_MOUSE_WHEEL:
        return e->wheel.which == SDL_TOUCH_MOUSEID && touchMode() != 0;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        releaseAll(); /* no finger lifts while the app is away */
        return 0;
    default:
        return 0;
    }
}

/* ---- over the settings menu ------------------------------------------------------- */

/* The control at a point of the window (its pixels), or -1. */
static int controlAt(float x, float y) {
    TouchControl cs[MAX_CONTROLS];
    int n = buildLayout(cs, MAX_CONTROLS, winW, winH);
    return hit(cs, n, x, y, 0);
}

/* Whether a mouse event's point (window coordinates) is on a control. */
static int mouseOnControl(SDL_WindowID id, float x, float y) {
    windowSize(id);
    SDL_Window* win = SDL_GetWindowFromID(id);
    float density = win != NULL ? SDL_GetWindowPixelDensity(win) : 1.0f;
    if (density <= 0) density = 1.0f;
    return controlAt(x * density, y * density) >= 0;
}

static int fingerTracked(SDL_FingerID id) {
    for (int f = 0; f < FINGERS; f++)
        if (fingers[f].used && fingers[f].id == id) return 1;
    return 0;
}

int touchMenuEvent(const SDL_Event* e) {
    if (touchDisabled()) return 0;
    switch (e->type) {
    case SDL_EVENT_FINGER_DOWN: {
        int shown = touchShown();
        windowSize(e->tfinger.windowID);
        if (!shown || controlAt(e->tfinger.x * winW, e->tfinger.y * winH) < 0) {
            autoShown = 1; /* a touch shows an automatic pad, here too; this one is the menu's */
            return 0;
        }
        return touchEvent(e);
    }
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        return fingerTracked(e->tfinger.fingerID) ? touchEvent(e) : 0;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.which != SDL_TOUCH_MOUSEID || !touchShown() ||
            !mouseOnControl(e->button.windowID, e->button.x, e->button.y)) {
            return 0;
        }
        menuMouseHeld = 1;
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.which != SDL_TOUCH_MOUSEID || !menuMouseHeld) return 0;
        menuMouseHeld = 0;
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        if (e->motion.which != SDL_TOUCH_MOUSEID) return 0;
        if (menuMouseHeld) return 1;
        /* the motion SDL sends to a touch's point before its press: none for a press on a control */
        return e->motion.state == 0 && touchShown() && mouseOnControl(e->motion.windowID, e->motion.x, e->motion.y);
    default:
        return 0;
    }
}

void touchInputSeen(const SDL_Event* e) {
    switch (e->type) {
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED: /* the cutouts, read again at the next vblank */
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_DISPLAY_ORIENTATION:
        cutoutsStale = 1;
        windowSize(0);
        break;
    case SDL_EVENT_KEY_DOWN:
        /* a keyboard (a key of the game's or a hotkey); the system's Back stays with the touches */
        if (e->key.scancode != SDL_SCANCODE_AC_BACK) autoShown = 0;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        autoShown = 0;
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.value > 16000 || e->gaxis.value < -16000) autoShown = 0;
        break;
    default:
        break;
    }
}

/* ---- the scripted touches (XG_TOUCH_SCRIPT) ---------------------------------------- */

typedef struct {
    unsigned vblank;
    int what; /* 0 down, 1 move, 2 up */
    int finger;
    float x, y;
} Step;

static Step* steps;
static int stepCount, stepAt, scriptRead;

static void readScript(void) {
    scriptRead = 1;
    const char* path = envTextOf(SDL_getenv("XG_TOUCH_SCRIPT"));
    if (path == NULL) return;
    FILE* f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "touch: cannot open %s\n", path);
        return;
    }
    char line[200], what[8];
    int cap = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        Step s;
        if (line[0] == '#' || sscanf(line, "%u %7s %d %f %f", &s.vblank, what, &s.finger, &s.x, &s.y) != 5) continue;
        s.what = strcmp(what, "down") == 0 ? 0 : strcmp(what, "move") == 0 ? 1 : strcmp(what, "up") == 0 ? 2 : -1;
        if (s.what < 0) continue;
        if (stepCount == cap) {
            cap = cap ? cap * 2 : 32;
            Step* grown = realloc(steps, (size_t)cap * sizeof *steps);
            if (grown == NULL) break;
            steps = grown;
        }
        steps[stepCount++] = s;
    }
    fclose(f);
    fprintf(stderr, "touch: %d scripted touches from %s\n", stepCount, path);
}

static void runScript(void) {
    if (!scriptRead) readScript();
    unsigned now = hwVSyncCount != NULL ? hwVSyncCount() : 0;
    while (stepAt < stepCount && steps[stepAt].vblank <= now) {
        const Step* s = &steps[stepAt++];
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = s->what == 0 ? SDL_EVENT_FINGER_DOWN : s->what == 1 ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
        e.tfinger.fingerID = (SDL_FingerID)(s->finger + 1);
        e.tfinger.x = s->x;
        e.tfinger.y = s->y;
        if (uiIsOpen() || (extrasIsOpen != NULL && extrasIsOpen())) continue; /* the menu/extras take their own script */
        touchEvent(&e);
    }
}

/* The buttons the fingers hold now. */
static unsigned short heldBits(TouchStick* stick) {
    if (winW <= 0) windowSize(0);
    unsigned short bits = 0;
    TouchControl cs[MAX_CONTROLS];
    int n = touchControls(cs, MAX_CONTROLS, winW, winH);
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_STICK_LEFT || cs[i].kind == TOUCH_DPAD) {
            unsigned short dirs = dpadBits(cs[i].pressed);
            bits |= dirs;
            if (stick && cs[i].kind == TOUCH_STICK_LEFT) {
                stick->x = cs[i].sx;
                stick->y = cs[i].sy;
                stick->directions = dirs;
            } else if (stick) {
                stick->dpad = dirs;
            }
        } else if (cs[i].pressed) {
            bits |= bitsOf(cs[i].action);
        }
    }
    return bits;
}

static TouchStick leftStick;

unsigned short touchVBlank(void) {
    runScript();
    leftStick = (TouchStick){0};
    if (touchDisabled()) return 0;
    return heldBits(&leftStick);
}

TouchStick touchStick(void) { return leftStick; }

int touchButtonHeld(const char* name) {
    if (touchDisabled()) return 0;
    static const struct {
        const char* name;
        unsigned short bit;
    } buttons[] = {
        {"up", B_UP},         {"down", B_DOWN}, {"left", B_LEFT}, {"right", B_RIGHT},   {"cross", B_CROSS},
        {"circle", B_CIRCLE}, {"square", B_SQUARE}, {"triangle", B_TRIANGLE}, {"l1", B_L1}, {"r1", B_R1},
        {"l2", B_L2},         {"r2", B_R2},     {"start", B_START}, {"select", B_SELECT},
    };
    int any = 0;
    for (int f = 0; f < FINGERS && !any; f++) any = fingers[f].used && fingers[f].control >= 0;
    if (!any || name == NULL) return 0;
    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (strcmp(buttons[i].name, name) == 0) return (heldBits(NULL) & buttons[i].bit) != 0;
    }
    return 0;
}

int touchCamera(float* x, float* y, int* recentre) {
    *x = *y = 0;
    *recentre = 0;
    int tap = recentreTap;
    recentreTap = 0;
    if (touchDisabled()) return 0;
    int any = tap;
    for (int f = 0; f < FINGERS; f++)
        any |= fingers[f].used && (fingers[f].kind == TOUCH_STICK_RIGHT || fingers[f].kind == TOUCH_RECENTRE);
    if (!any) return 0;
    TouchControl cs[MAX_CONTROLS];
    int n = touchControls(cs, MAX_CONTROLS, winW, winH);
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_STICK_RIGHT && cs[i].held) {
            *x = cs[i].sx;
            *y = cs[i].sy;
        } else if (cs[i].kind == TOUCH_RECENTRE && (cs[i].pressed || tap)) {
            *recentre = 1;
        }
    }
    return *x != 0 || *y != 0 || *recentre;
}
