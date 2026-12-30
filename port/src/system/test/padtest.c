/* Real SDL virtual devices exercise profile persistence and input boundaries.
 * Run write, read, script and script2 in separate processes, with the same
 * directory; script-delayed, script-port2-only, script-hotkeys, script-malformed-mask, script-empty,
 * script-eof-complete, script-eof-incomplete, script-replay, replay-missed,
 * replay-live, state-restore, touch-restore, touch-sampling, log-state-restore, log-first-poll, ini, camera,
 * field-camera, mouse-wheel, mouse-field-exit, mouse-stale-wait, mouse-drag-threshold,
 * mouse-world-drag, mouse-battle-confirm, mouse-confirm-timeout, mouse-state-load, follow, stick, script-stick and keyboard
 * each use their own directory.
 * Each keyboard persistence case shares a directory across its write and read processes. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "field/field.h"
#include "game/menu/shortcut.h"
#include "system/env.h" /* XG_TEST_HOOKS */
#include "system/gamestack.h"
#include "system/pad.h"
#include "system/photo.h"
#include "system/savestate.h"
#include "system/mouse.h"
#include "system/settings.h"
#include "system/system.h"
#include "system/touch.h"
#include "system/uihooks.h"
#include "test/env.h"
#include "gpu/shaders/prompt.glsl"
#include "pc_perfectworks.h"
#include "pc_pad.h"
#include "pc_partylead.h"
#include "pc_gameplay.h"
#include "pc_arena.h"
#include "pc_wide.h"

static uint32_t testVSyncCount;
void hwSafePoint(void) {}
uint32_t hwVSyncCount(void) { return testVSyncCount; }

struct XgState {
    int loading;
    uint8_t* bytes;
    size_t capacity;
    size_t cursor;
};
int xgStateLoading(const XgState* s) { return s->loading; }

enum { FIXTURE_STATE_SLOT = 4 };
static int saveRequests, loadRequests;
static int lastSaveSlot, lastLoadSlot = -1;
int stateSelectedSlot(void) { return FIXTURE_STATE_SLOT; }
void stateRequestSave(int slot) { saveRequests++; lastSaveSlot = slot; }
void stateRequestLoad(int slot) { loadRequests++; lastLoadSlot = slot; }

/* Follow and the touch tests enable a Select shortcut owner to record the live buttons. */
static bool testSelectChord, testRewind, testBattleSpeed;
int rewindWaitsForSelect(void) { return testRewind; }
int battleSpeedWaitsForSelect(void) { return testBattleSpeed; }
static unsigned shortcutButtons;
static unsigned swapControl, swapTaken, speedButtons;
static int swapKeys, peekKeys;
unsigned secondTextSwapButton(void) { return swapControl; }
unsigned secondTextSwapPad(unsigned buttons) {
    if ((buttons & swapControl) == swapControl) swapTaken = swapControl;
    return swapTaken &= buttons;
}
static unsigned speedChord, peekChord;
static int speedSteps, peeks, speedKeys;
int battleSpeedKey(int scancode, int mod) {
    if (scancode != SDL_SCANCODE_TAB || mod) return 0;
    speedKeys++;
    return 1;
}
unsigned battleSpeedPad(unsigned buttons) {
    unsigned down = buttons & ~speedButtons;
    speedButtons = buttons;
    if (!(speedChord & down) || (buttons & speedChord) != speedChord) return 0;
    speedSteps++;
    return speedChord;
}
unsigned secondTextPad(unsigned buttons, unsigned stepped) {
    static unsigned last;
    unsigned down = buttons & ~last;
    last = buttons;
    if ((peekChord & stepped) || !(peekChord & down) || (buttons & peekChord) != peekChord) return 0;
    peeks++;
    return peekChord;
}
int secondTextKey(int scancode, int mod) {
    if (scancode != SDL_SCANCODE_T) return 0;
    if (mod & SDL_KMOD_CTRL) swapKeys++;
    else peekKeys++;
    return 1;
}
int statePadHoldsSelect(void) { return testSelectChord; }
void statePad(unsigned buttons) {
    if (testSelectChord) shortcutButtons = buttons;
}

/* slowdown.c's replay, fixture-controlled: off (no log vblank, nothing missed)
 * unless a replay mode turns it on; the log's clock is this run's vblank
 * plus fixtureReplayOffset. */
/* Perfect Works on the disc (perfectworks.c is not linked here; pad.c's declarations are weak): its JPN
 * controls while set. */
static int testPwJpControls;
int pcPerfectWorks(int feature) { return feature == PW_JP_CONTROLS && testPwJpControls; }
int perfectWorksJapaneseControlsData(void) { return testPwJpControls; }
extern int padCameraFeatures(void);
extern int padRewindComboHeld(void);
static int battleCamera;
int pcBattleCameraShown(void) { return battleCamera; }

static int fixtureReplay, fixtureMissed;
static int64_t fixtureReplayOffset;
int slowdownLogVBlank(int64_t* n) {
    if (!fixtureReplay) return 0;
    *n = (int64_t)testVSyncCount + fixtureReplayOffset;
    return 1;
}
int slowdownBiosMissed(void) { return fixtureMissed; }
/* The settings menu (system/uihooks.h): closed unless a test takes an event or simulates a close. */
static int testMenuClosed;
static Uint32 testMenuEvent;
static int menuToggles;
void uiRequestToggle(void) { menuToggles++; }
/* Where the event poll runs (xg-loou; the follow mode's last part): pad.c's test hook calls pollProbe just
 * before each SDL_PollEvent, and the menu's uiEvent here sees each event pad.c hands on. */
static int pollWatch, pollRuns, pollOnGame, pollOffMain, pollPresses, pollPressesOffGame;
static volatile int pollMarker; /* a local's address taken in each function */
static int onGameStack(const void* p) {
    uintptr_t a = (uintptr_t)p, base = (uintptr_t)gameStackBase();
    return a >= base && a < base + gameStackSize();
}
#if XG_TEST_HOOKS
void padTestPollProbe(void (*fn)(void)); /* pad.c */
static void pollProbe(void) {
    volatile int here = 0;
    pollRuns++;
    pollOnGame += onGameStack((const void*)&here);
    pollOffMain += !SDL_IsMainThread();
    pollMarker = here;
}
/* And where a controller is opened and closed: just before each SDL_OpenGamepad (1) and SDL_CloseGamepad (0). */
static int deviceOpens, deviceCloses, deviceOnGame, deviceOffMain;
void padTestDeviceProbe(void (*fn)(int opening)); /* pad.c */
static void deviceProbe(int opening) {
    volatile int here = 0;
    if (opening) deviceOpens++;
    else deviceCloses++;
    deviceOnGame += onGameStack((const void*)&here);
    deviceOffMain += !SDL_IsMainThread();
    pollMarker = here;
}
/* And where the wait runs: just before each SDL_WaitEventTimeout. */
static int waitRuns, waitOnGame, waitOffMain;
void padTestWaitProbe(void (*fn)(void)); /* pad.c */
static void waitProbe(void) {
    volatile int here = 0;
    waitRuns++;
    waitOnGame += onGameStack((const void*)&here);
    waitOffMain += !SDL_IsMainThread();
    pollMarker = here;
}
#endif
int uiEvent(const SDL_Event* e) {
    volatile int here = 0;
    if (pollWatch && e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        pollPresses++;
        pollPressesOffGame += !onGameStack((const void*)&here);
        pollMarker = here;
    }
    if (testMenuEvent && e->type == testMenuEvent) {
        testMenuEvent = 0;
        return 1;
    }
    return 0;
}
int uiVBlank(void) { int closed = testMenuClosed; testMenuClosed = 0; return closed; }
/* arena.c's pad 2 player (Battling's PLAYER1 VS PLAYER2, a versus battle): pad.c then keeps each pad's
 * controller; otherwise the controller played last is pad 1 */
static int testPad2Playing;
int pcArenaPad2Playing(void) { return testPad2Playing; }
static int testPartyPlaying, testPartyKeyboard, partyKeyboardQueries;
int pcPartyPad2Playing(void) { return testPartyPlaying; }
int pcPartyKeyboard2(void) {
    partyKeyboardQueries++;
    return testPartyKeyboard && padProfileDevice(0) != 0;
}
static int stickWalk, online, versus, arena, match, intro;
int pcArenaPadsHeld(void) { return intro; }
int pcGameplayStickWalk(void) { return stickWalk; }
int pcVersusSession(void) { return versus; }
int pcArenaSession(void) { return arena; }
int pcArenaMatchOn(void) { return match; }
static int menuOpen, displayKeys, fullscreenToggles, photoRequests;
int uiIsOpen(void) { return menuOpen; }
static int treasureRequests, waitingOnline;
int uiTextSwapBlocked(void) { return menuOpen; }
int netplayWaiting(void) { return waitingOnline; }
void uiRequestExtras(const char* viewer) {
    treasureRequests += !strcmp(viewer, "treasure-quick") ? 1 : 100;
}
void photoWant(void) { photoRequests++; }
int diagnosticsHotkey(int scancode, int mod) { return 0; }
int shaderPresetHotkey(int scancode, int mod) { return 0; }
void quitNow(void) { exit(3); }
static int inPhoto, deferredQuit;
void quitRequest(void) { deferredQuit++; }
SDL_Window* presentWindow(void) { return NULL; }
void photoTick(void) {}
int photoActive(void) { return inPhoto; }
int cdSwapRequest(void) { return 0; }
void presentShowNote(const char* s) {}
void presentNotice(const char* fmt, ...) {}
void presentNoticeWhy(const char* why, const char* fmt, ...) {}
void presentCycleAspect(void) { displayKeys++; }
static int scaleCycles, upscaleToggles;
void presentCycleScale(void) { scaleCycles++; }
void hiresToggleUpscale(void) { upscaleToggles++; }
void presentCycleFilter(void) {}
void presentCycleFill(void) {}
void presentToggleFullscreen(void) { fullscreenToggles++; }
void presentWindowEvent(const SDL_Event* e) {}
/* Only the menu and battle confirm fixtures enable pointing. */
static bool fixtureMenuPoint;
static MousePlan fixtureMenuPlan;
static int fixtureMenuCursor, fixtureMenuChecks;
static bool fixtureBattlePoint;
static MousePlan fixtureBattlePlan;
static int fixtureSelectedTarget, fixtureBattleChecks;
int presentWindowToDisplay(float x, float y, float* dx, float* dy) {
    if (!fixtureMenuPoint && !fixtureBattlePoint) return 0;
    *dx = x;
    *dy = y;
    return 1;
}
static int testWideMode;
int pcWideGetMode(void) { return testWideMode; }
int mouseMenuPoint(float x, float y, MousePlan* plan) {
    if (!fixtureMenuPoint) return 0;
    *plan = fixtureMenuPlan;
    return 1;
}
int mouseMenuCheck(int kind, int arg) {
    if (!fixtureMenuPoint) return 1;
    fixtureMenuChecks++;
    return kind == MOUSE_CHECK_MENU_ENTRY && fixtureMenuCursor == arg;
}
int mouseBattlePoint(float x, float y, MousePlan* plan) {
    if (!fixtureBattlePoint) return 0;
    *plan = fixtureBattlePlan;
    return 1;
}
int mouseBattleCheck(int target) {
    fixtureBattleChecks++;
    return !fixtureBattlePoint || fixtureSelectedTarget == target;
}
FieldBss_800AF880 fieldSceneState;
/* An idle room. In the US setup the player can exchange Triangle and Square. */
int portGameMode(void) { return 1; }
int menuShortcutInMenu(void) { return 0; }
u8 g_menuDisabled;
s32 g_menuIdToOpen = 0xff, playerCanRun = 1;
s16 worldmapExitVar0, worldmapExitVar1;
s32 worldmapFadeRunning, worldMapGearMode;
#if !VERSION_JP
static int menuOnSquare;
s16 remapPadButtons(s32 bit) {
    return menuOnSquare && (bit == 0x10 || bit == 0x80) ? bit ^ 0x90 : bit;
}
#endif
void rumbleGamePoll(float* large, float* small) { *large = *small = 0; } /* rumble.c's enhanced sources */
void rumbleGameResetSounds(void) {}
/* In the stick test, echo the local player's word. */
int netplayActive(void) { return online; }
void netplayPace(void) {}
void netplayIdle(void) {}
static unsigned netLocal, netRemote;
void netplayFrame(unsigned local, unsigned* port1, unsigned* port2) {
    netLocal = local;
    *port1 = local;
    *port2 = netRemote;
}
void InitPAD(void*, s32, void*, s32);
void StartPAD(void);
void StopPAD(void);
/* SDL's keyboard state, owned by the test: pad.c reads the keys through this
 * definition, which the link takes before the SDL library's. Nothing is held
 * unless a live sample holds it (fixtureKeys). */
static const bool noKeys[SDL_SCANCODE_COUNT];
static const bool* fixtureKeys;
const bool* SDLCALL SDL_GetKeyboardState(int* numkeys) {
    if (numkeys != NULL) *numkeys = SDL_SCANCODE_COUNT;
    return fixtureKeys != NULL ? fixtureKeys : noKeys;
}
static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    /* Existing load-only tests exercise the side effects without copying state. */
    if (s->bytes == NULL)
        return;
    if (n > s->capacity - s->cursor) {
        fprintf(stderr, "pad state fixture ran out of bytes at %s\n", tag);
        exit(1);
    }
    if (s->loading)
        memcpy(p, s->bytes + s->cursor, n);
    else
        memcpy(s->bytes + s->cursor, p, n);
    s->cursor += n;
}

static SDL_JoystickID device(const char* name, Uint16 vendor, Uint16 product, const char* type) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.name = name;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    if (!id) return 0;
    char guid[33], mapping[600];
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
    snprintf(mapping, sizeof(mapping), "%s,%s,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,"
             "rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,"
             "leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,type:%s,", guid, name, type);
    if (!SDL_SetGamepadMapping(id, mapping)) return 0;
    return id;
}

static void notify(Uint32 type, SDL_JoystickID id) {
    SDL_Event e = {0};
    e.type = type;
    e.gdevice.which = id;
    padDeviceEvent(&e);
}

static int setting(const char* key, const char* value) {
    const char* v = settingsGet(key);
    return v != NULL && strcmp(v, value) == 0;
}

static bool savedBackgroundInput(const char* path, const char* expected) {
    FILE* ini = fopen(path, "r");
    if (ini == NULL) return false;

    bool matches = false;
    char line[256];
    while (fgets(line, sizeof(line), ini) != NULL) {
        char value[16], extra;
        if (sscanf(line, " pad_background = %15s %c", value, &extra) == 1) {
            matches = strcmp(value, expected) == 0;
            break;
        }
    }
    fclose(ini);
    return matches;
}

/* A comma key bound to Cross, alone or after V: the main one, or the keypad's. */
static int keyboardPersist(bool write, bool pair, bool keypad) {
    const SDL_Scancode comma = keypad ? SDL_SCANCODE_KP_COMMA : SDL_SCANCODE_COMMA;
    const SDL_Scancode otherComma = keypad ? SDL_SCANCODE_COMMA : SDL_SCANCODE_KP_COMMA;
    const char* saved = keypad ? (pair ? "V,KeypadComma" : "KeypadComma") : (pair ? "V,Comma" : "Comma");
    if (write) {
        settingsSet("key_select", "Backspace, Left Shift");
        padSetKey(5, 0, SDL_SCANCODE_UNKNOWN);
        padSetKey(4, 0, pair ? SDL_SCANCODE_V : comma);
        if (pair) padSetKey(4, 1, comma);
        CHECK(setting("key_cross", saved));
        CHECK(setting("key_circle", "none"));
    } else {
        CHECK(padKey(4, 0) == (pair ? SDL_SCANCODE_V : comma));
        CHECK(padKey(4, 1) == (pair ? comma : SDL_SCANCODE_UNKNOWN));
        CHECK(setting("key_cross", saved));
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE);
        CHECK(padKey(13, 1) == SDL_SCANCODE_LSHIFT);
        CHECK(padKey(5, 0) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(5, 1) == SDL_SCANCODE_UNKNOWN);

        bool keys[SDL_SCANCODE_COUNT] = {0};
        keys[comma] = true;
        CHECK(padKeyboardButtons(keys) == 0x0040);
        keys[comma] = false;
        keys[otherComma] = true;
        CHECK(padKeyboardButtons(keys) == 0);
        keys[otherComma] = false;
        keys[SDL_SCANCODE_V] = true;
        CHECK(padKeyboardButtons(keys) == (pair ? 0x0040 : 0));
    }
    printf("pad keyboard persistence: %d checks passed\n", checks);
    return 0;
}

/* The keypad comma typed into settings.ini by hand, in lower case. */
static int keyboardTypedKeypadComma(bool write) {
    if (write) {
        settingsSet("key_cross", "V, keypadcomma");
        settingsSave();
    } else {
        CHECK(padKey(4, 0) == SDL_SCANCODE_V);
        CHECK(padKey(4, 1) == SDL_SCANCODE_KP_COMMA);
        bool keys[SDL_SCANCODE_COUNT] = {0};
        keys[SDL_SCANCODE_KP_COMMA] = true;
        CHECK(padKeyboardButtons(keys) == 0x0040);
    }
    CHECK(setting("key_cross", "V, keypadcomma"));
    printf("pad keyboard typed keypad comma: %d checks passed\n", checks);
    return 0;
}

static int keyboardTransfer(bool write, const char* path) {
    if (write) {
        CHECK(padKey(4, 0) == SDL_SCANCODE_X && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE && padKey(13, 1) == SDL_SCANCODE_RSHIFT);
        padSetKey(4, 0, SDL_SCANCODE_BACKSPACE);
    }
    CHECK(padKey(4, 0) == SDL_SCANCODE_BACKSPACE);
    CHECK(padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
    CHECK(padKey(13, 0) == SDL_SCANCODE_RSHIFT);
    CHECK(padKey(13, 1) == SDL_SCANCODE_UNKNOWN);

    FILE* ini = fopen(path, "r");
    CHECK(ini != NULL);
    bool cross = false, select = false;
    char line[256];
    while (fgets(line, sizeof(line), ini) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strcmp(line, "key_cross=Backspace") == 0) cross = true;
        if (strcmp(line, "key_select=Right Shift") == 0) select = true;
    }
    fclose(ini);
    CHECK(cross);
    CHECK(select);
    printf("pad keyboard transfer: %d checks passed\n", checks);
    return 0;
}

static void neutral(SDL_Joystick* j) {
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) {
        SDL_SetJoystickVirtualAxis(j, a, a >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? SDL_JOYSTICK_AXIS_MIN : 0);
    }
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) SDL_SetJoystickVirtualButton(j, b, false);
    SDL_UpdateJoysticks();
}

static int fieldCamera(void) {
    enum { R1 = 0x0008 };
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_camera", "1");
    testWideMode = PC_WIDE_FIELD;

    SDL_Event button = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = SDL_GetTicksNS(), .button = SDL_BUTTON_RIGHT } };
    mouseEvent(&button);
    /* With no window, 320 units span two turns at the fallback width of 960. */
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION,
        .timestamp = SDL_GetTicksNS(), .state = SDL_BUTTON_RMASK, .x = 320.0f, .xrel = 320.0f } };
    mouseEvent(&motion);
    button.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.timestamp = SDL_GetTicksNS();
    button.button.x = motion.motion.x;
    mouseEvent(&button);

    CHECK(mouseVBlank() == R1);
    /* The first turn starts the dolly. Its second held vblank still emits R1. */
    fieldSceneState.m176_cameraDollyVar0 = 8;
    CHECK(mouseVBlank() == R1);
    /* The first two releases are the gap. The rest must wait for the dolly. */
    for (int remaining = 7; remaining > 0; remaining--) {
        fieldSceneState.m176_cameraDollyVar0 = remaining;
        CHECK(mouseVBlank() == 0);
    }
    fieldSceneState.m176_cameraDollyVar0 = 0;
    CHECK(mouseVBlank() == R1);
    CHECK(mouseVBlank() == R1);
    for (int frame = 0; frame < 3; frame++) CHECK(mouseVBlank() == 0);

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    CHECK(SDL_InitSubSystem(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("field drag threshold", 962, 64, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    int width = 0, height = 0;
    CHECK(SDL_GetWindowSize(window, &width, &height) && width == 962);
    button.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.timestamp = SDL_GetTicksNS();
    button.button.windowID = SDL_GetWindowID(window);
    button.button.x = 0.0f;
    mouseEvent(&button);
    /* This displacement equals 962 / 6 in float. */
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.x = motion.motion.xrel = 160.333328f;
    mouseEvent(&motion);
    button.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.timestamp = SDL_GetTicksNS();
    button.button.x = motion.motion.x;
    mouseEvent(&button);
    CHECK(mouseVBlank() == R1);
    CHECK(mouseVBlank() == R1);
    for (int frame = 0; frame < 3; frame++) CHECK(mouseVBlank() == 0);
    SDL_DestroyWindow(window);

    SDL_Quit();
    printf("pad field camera: %d checks passed\n", checks);
    return 0;
}

#if XG_TEST_HOOKS
/* The game's side of a vblank, on the game's stack as kernelMain runs (main.c gameStackRun), on SDL's main
 * thread: padVBlank's event poll runs off that stack, on the thread's own (xg-loou: SDL's pump runs Java on
 * Android, which CheckJNI refuses from the game's stack), and the input is the same. No SDL_UpdateJoysticks
 * here: the controller's new state and its event come through SDL's pump inside the poll alone, and pad.c
 * still handles each event on the game's stack. */
static SDL_Joystick* pollPad;
static const uint8_t *pollFirst, *pollSecond;
static int pollFailed;

static int pollGame(void) {
    volatile int here = 0;
    CHECK(gameStackActive() && onGameStack((const void*)&here) && SDL_IsMainThread());
    padTestPollProbe(pollProbe);
    CHECK(SDL_SetJoystickVirtualButton(pollPad, SDL_GAMEPAD_BUTTON_SOUTH, false));
    padVBlank();
    CHECK(pollFirst[3] == 0xff);
    CHECK(pollRuns > 0); /* the poll ran, */
    CHECK(pollOnGame == 0); /* never on the game's stack, */
    CHECK(pollOffMain == 0); /* on SDL's main thread */
    int runs = pollRuns;
    pollWatch = 1;
    CHECK(SDL_SetJoystickVirtualButton(pollPad, SDL_GAMEPAD_BUTTON_EAST, true));
    padVBlank();
    pollWatch = 0;
    CHECK(pollFirst[3] == (uint8_t)~pcPadRegionalButtons(0x20)); /* the press, in the vblank that polled it */
    CHECK(pollRuns >= runs + 2 && pollOnGame == 0 && pollOffMain == 0); /* its event's poll and the empty one */
    CHECK(pollPresses == 1 && pollPressesOffGame == 0); /* its event handled once, on the game's stack */
    CHECK(gameStackActive() && onGameStack((const void*)&here)); /* and the game goes on, on its own */
    CHECK(SDL_SetJoystickVirtualButton(pollPad, SDL_GAMEPAD_BUTTON_EAST, false));
    padVBlank();
    CHECK(pollFirst[3] == 0xff && pollOnGame == 0);
    padTestPollProbe(NULL);
    pollMarker = here;
    return 0;
}

/* The first controller's Circle, pressed and let go, in the vblanks that poll it, the game on its own stack. */
static int devicePress(void) {
    volatile int here = 0;
    CHECK(SDL_SetJoystickVirtualButton(pollPad, SDL_GAMEPAD_BUTTON_EAST, true));
    padVBlank();
    CHECK(pollFirst[0] == 0x00 && pollFirst[3] == (uint8_t)~pcPadRegionalButtons(0x20));
    CHECK(SDL_SetJoystickVirtualButton(pollPad, SDL_GAMEPAD_BUTTON_EAST, false));
    padVBlank();
    CHECK(pollFirst[0] == 0x00 && pollFirst[3] == 0xff);
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    pollMarker = here;
    return 0;
}

/* A second controller comes and goes while the game runs on its stack: pad.c's own event pump opens it and
 * closes it, once each, off that stack and on SDL's main thread (xg-loou), the game goes on on its own, and the
 * first controller plays throughout. */
static int deviceGame(void) {
    volatile int here = 0;
    SDL_JoystickID one = padProfileDevice(0);
    CHECK(gameStackActive() && onGameStack((const void*)&here) && SDL_IsMainThread());
    CHECK(one != 0 && padProfileDevice(1) == 0 && pollSecond[0] == 0xff);
    padTestDeviceProbe(deviceProbe);
    SDL_JoystickID two = device("Second gamepad", 0xc0de, 0x0001, "ps4");
    CHECK(two != 0 && two != one);
    CHECK(deviceOpens == 0); /* not before the pump */
    padVBlank();
    CHECK(deviceOpens == 1 && deviceCloses == 0); /* opened once, */
    CHECK(deviceOnGame == 0); /* off the game's stack, */
    CHECK(deviceOffMain == 0); /* on SDL's main thread */
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    CHECK(padProfileDevice(0) == one && padProfileDevice(1) == two && pollSecond[0] == 0x00);
    if (devicePress()) return 1;
    CHECK(SDL_DetachVirtualJoystick(two));
    CHECK(deviceCloses == 0);
    padVBlank();
    CHECK(deviceOpens == 1 && deviceCloses == 1); /* and closed once, */
    CHECK(deviceOnGame == 0); /* the same */
    CHECK(deviceOffMain == 0);
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    CHECK(padProfileDevice(0) == one && padProfileDevice(1) == 0 && pollSecond[0] == 0xff);
    if (devicePress()) return 1;
    CHECK(deviceOpens == 1 && deviceCloses == 1);
    padTestDeviceProbe(NULL);
    pollMarker = here;
    return 0;
}

/* The poll the Extras share and the menu's background wait (padPollEvent, padWaitEvent; xg-loou), called from
 * the game's stack: SDL's calls run off it, on SDL's main thread, and give what SDL gives. */
static int eventGame(void) {
    volatile int here = 0;
    int data = 0;
    SDL_Event e, sent;
    CHECK(gameStackActive() && onGameStack((const void*)&here) && SDL_IsMainThread());
    const Uint32 type = SDL_RegisterEvents(1);
    CHECK(type != 0);
    while (padPollEvent(&e)) {} /* what the vblanks above left */
    padTestPollProbe(pollProbe);
    padTestWaitProbe(waitProbe);
    pollRuns = pollOnGame = pollOffMain = 0;
    SDL_zero(sent);
    sent.type = type;
    sent.user.windowID = 7;
    sent.user.code = 0x1234;
    sent.user.data1 = &data;
    sent.user.data2 = &checks;
    CHECK(SDL_PushEvent(&sent));

    CHECK(padWaitEvent(50)); /* an event is there: the wait says so, */
    CHECK(waitRuns == 1 && waitOnGame == 0 && waitOffMain == 0); /* off the game's stack, on the main thread, */
    CHECK(gameStackActive() && onGameStack((const void*)&here)); /* the game back on its own, */
    CHECK(SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, type, type) == 1); /* and takes none */

    SDL_zero(e);
    CHECK(padPollEvent(&e)); /* the poll takes it, as it was pushed */
    CHECK(pollRuns == 1 && pollOnGame == 0 && pollOffMain == 0);
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    CHECK(e.type == type && e.user.windowID == 7 && e.user.code == 0x1234);
    CHECK(e.user.data1 == &data && e.user.data2 == &checks);
    CHECK(SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, type, type) == 0);

    CHECK(!padPollEvent(&e)); /* and an empty queue gives none */
    CHECK(pollRuns == 2 && pollOnGame == 0 && pollOffMain == 0);
    CHECK(waitRuns == 1);
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    padTestPollProbe(NULL);
    padTestWaitProbe(NULL);
    pollMarker = here;
    return 0;
}

static void pollEntry(void) {
    pollFailed = pollGame() || deviceGame() || eventGame();
}
#endif

static int mouseWheel(void) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    uint8_t first[8] = {0};
    InitPAD(first, sizeof(first), NULL, 0);
    StartPAD();
    padVBlank(); /* clear the startup input latch with the pad released */

    const struct {
        SDL_MouseWheelDirection direction;
        unsigned horizontal, vertical;
    } cases[] = {
        {SDL_MOUSEWHEEL_NORMAL, 0x2000, 0x1000}, /* right, up */
        {SDL_MOUSEWHEEL_FLIPPED, 0x8000, 0x4000} /* left, down */
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        /* Interleave the halves so the two axes must retain separate remainders. */
        const struct {
            float x, y;
            unsigned buttons;
        } steps[] = {
            {0.5f, 0.0f, 0},
            {0.0f, 0.5f, 0},
            {0.5f, 0.0f, cases[i].horizontal},
            {0.0f, 0.5f, cases[i].vertical}
        };
        for (size_t j = 0; j < sizeof(steps) / sizeof(steps[0]); j++) {
            SDL_Event wheel = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL,
                .x = steps[j].x, .y = steps[j].y, .direction = cases[i].direction } };
            CHECK(SDL_PushEvent(&wheel));
            /* Sample the four-frame hold, then watch through the gap and
             * one more frame so a duplicate queued pulse would be visible. */
            for (int frame = 0; frame < 9; frame++) {
                ++testVSyncCount;
                padVBlank();
                unsigned buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                CHECK(buttons == (frame < 4 ? steps[j].buttons : 0));
            }
        }
    }

    StopPAD();
    SDL_Quit();
    printf("pad mouse wheel: %d checks passed\n", checks);
    return 0;
}

static int mouseFieldExit(void) {
    enum { L1 = 0x0004, R1 = 0x0008, up = 0x1000 };
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_camera", "1");
    testWideMode = PC_WIDE_FIELD;

    /* Keep all presses fresh so none can disappear by ageing out. */
    const Uint64 at = SDL_GetTicksNS();
    SDL_Event down = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = at, .button = SDL_BUTTON_RIGHT } };
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION,
        .timestamp = at, .state = SDL_BUTTON_RMASK, .x = 320.0f, .xrel = 320.0f } };
    SDL_Event release = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_UP,
        .timestamp = at, .button = SDL_BUTTON_RIGHT, .x = 320.0f } };
    SDL_Event wheel = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .timestamp = at, .y = 1.0f } };
    SDL_Event side = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = at, .button = SDL_BUTTON_X2 } };

    /* Two turns at the fallback width of 960. Leave halfway through the first hold. */
    mouseEvent(&down);
    mouseEvent(&motion);
    mouseEvent(&release);
    CHECK(mouseVBlankAt(at) == R1);
    fieldSceneState.m176_cameraDollyVar0 = 8;
    testWideMode = PC_WIDE_MENU;
    int failures = 0;
    unsigned bits = mouseVBlankAt(at);
    EXPECTF(bits == 0, "first menu sample got %#x", bits);
    mouseEvent(&wheel);
    for (int frame = 0; frame < 4; frame++) {
        bits = mouseVBlankAt(at);
        EXPECTF(bits == up, "wheel sample %d got %#x", frame, bits);
    }
    if (failures) return 1;
    for (int frame = 0; frame < 5; frame++) CHECK(mouseVBlankAt(at) == 0);

    testWideMode = PC_WIDE_FIELD;
    fieldSceneState.m176_cameraDollyVar0 = 0;
    for (int frame = 0; frame < 48; frame++) CHECK(mouseVBlankAt(at) == 0);
    mouseEvent(&down);
    motion.motion.x = motion.motion.xrel = release.button.x = -160.0f;
    mouseEvent(&motion);
    mouseEvent(&release);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(at) == L1);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(at) == 0);

    /* A brief menu during a side press must also forget a queued turn and
     * half a turn of motion, preserving the side press, its gap and the wheel. */
    mouseEvent(&side);
    CHECK(mouseVBlankAt(at) == R1);
    mouseEvent(&down);
    motion.motion.x = motion.motion.xrel = 240.0f;
    mouseEvent(&motion);
    mouseEvent(&wheel);
    testWideMode = PC_WIDE_MENU;
    CHECK(mouseVBlankAt(at) == R1);
    testWideMode = PC_WIDE_FIELD;
    motion.motion.x = release.button.x = 320.0f;
    motion.motion.xrel = 80.0f;
    mouseEvent(&motion);
    mouseEvent(&release);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(at) == R1);
    for (int frame = 0; frame < 4; frame++) CHECK(mouseVBlankAt(at) == 0);
    for (int frame = 0; frame < 4; frame++) CHECK(mouseVBlankAt(at) == up);
    for (int frame = 0; frame < 8; frame++) CHECK(mouseVBlankAt(at) == 0);

    testWideMode = PC_WIDE_MENU;
    mouseEvent(&side);
    for (int frame = 0; frame < 4; frame++) CHECK(mouseVBlankAt(at) == R1);
    for (int frame = 0; frame < 5; frame++) CHECK(mouseVBlankAt(at) == 0);

    /* Stay in the field. A lost release must not turn the camera on the
     * next motion, and neither the held nor the queued notch may survive. */
    const struct {
        Uint32 type;
        const char* name;
    } interruptions[] = {
        {SDL_EVENT_WINDOW_FOCUS_LOST, "focus loss"},
        {SDL_EVENT_WINDOW_MINIMIZED, "minimize"},
        {SDL_EVENT_WILL_ENTER_BACKGROUND, "background"},
    };
    testWideMode = PC_WIDE_FIELD;
    Uint64 now = at;
    wheel.wheel.y = 2.0f;
    motion.motion.x = motion.motion.xrel = release.button.x = 160.0f;
    for (size_t i = 0; i < sizeof interruptions / sizeof interruptions[0]; i++) {
        for (int scroll = 0; scroll <= 1; scroll++) {
            if (scroll) {
                wheel.wheel.timestamp = now;
                mouseEvent(&wheel);
                CHECK(mouseVBlankAt(now) == up);
            } else {
                down.button.timestamp = now;
                mouseEvent(&down); /* no button-up while away */
            }

            /* Exercise the pump both when the menu passes the event on
             * and when it takes it. The menu must still see it either way. */
            SDL_Event stop = { .type = interruptions[i].type };
            if (scroll) testMenuEvent = stop.type;
            CHECK(SDL_PushEvent(&stop));
            padPumpEvents();
            CHECK(testMenuEvent == 0);

            now += SDL_MS_TO_NS(10);
            SDL_Event gain = { .window = { .type = SDL_EVENT_WINDOW_FOCUS_GAINED, .timestamp = now } };
            mouseEvent(&gain);
            motion.motion.state = 0;
            motion.motion.timestamp = now;
            mouseEvent(&motion);
            for (int frame = 0; frame < 16; frame++) {
                bits = mouseVBlankAt(now);
                EXPECTF(bits == 0, "%s during %s, sample %d got %#x", interruptions[i].name,
                        scroll ? "wheel" : "right press", frame, bits);
            }

            /* The refocusing click is guarded. After 250 ms one sixth
             * of the fallback width gives exactly one two-sample turn. */
            side.button.timestamp = now;
            mouseEvent(&side);
            CHECK(mouseVBlankAt(now) == 0);
            now += SDL_MS_TO_NS(300);
            down.button.timestamp = motion.motion.timestamp = release.button.timestamp = now;
            motion.motion.state = SDL_BUTTON_RMASK;
            mouseEvent(&down);
            mouseEvent(&motion);
            mouseEvent(&release);
            for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(now) == R1);
            for (int frame = 0; frame < 3; frame++) CHECK(mouseVBlankAt(now) == 0);
        }
    }
    SDL_Quit();
    if (failures) return 1;
    printf("pad mouse field exit: %d checks passed\n", checks);
    return 0;
}

static int mouseStaleWait(void) {
    enum { right = 0x2000 };
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_camera", "1");
    testWideMode = PC_WIDE_FIELD;

    /* One field turn at the fallback width of 960. */
    const Uint64 at = 1;
    const Uint64 step = SDL_NS_PER_SECOND / 60;
    SDL_Event down = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = at, .button = SDL_BUTTON_RIGHT } };
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION,
        .timestamp = at, .state = SDL_BUTTON_RMASK, .x = 160.0f, .xrel = 160.0f } };
    SDL_Event release = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_UP,
        .timestamp = at, .button = SDL_BUTTON_RIGHT, .x = 160.0f } };

    int failures = 0;
    for (int idleFirst = 0; idleFirst <= 1; idleFirst++) {
        mouseCancelInput();
        fieldSceneState.m176_cameraDollyVar0 = 8;
        mouseEvent(&down);
        mouseEvent(&motion);
        mouseEvent(&release);
        /* Wait longer than an ordinary press may wait, then let the turn expire. */
        for (int frame = 0; frame < 9; frame++) CHECK(mouseVBlankAt(at + frame * step) == 0);
        fieldSceneState.m176_cameraDollyVar0 = 0;
        Uint64 now = at + 2 * SDL_NS_PER_SECOND;
        if (idleFirst) {
            CHECK(mouseVBlankAt(now) == 0);
            now += step;
        }
        SDL_Event wheel = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .timestamp = now, .x = 1.0f } };
        mouseEvent(&wheel);
        /* Only the wheel pulse, even past its gap and the field turn's wait limit. */
        for (int frame = 0; frame < 48; frame++) {
            unsigned bits = mouseVBlankAt(now + frame * step);
            EXPECTF(bits == (frame < 4 ? right : 0), "wheel %s, sample %d got %#x",
                    idleFirst ? "after idle sample" : "behind turn", frame, bits);
        }
    }
    SDL_Quit();
    if (failures) return 1;
    printf("pad mouse stale wait: %d checks passed\n", checks);
    return 0;
}

static int mouseDragThreshold(void) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_camera", "1");
    testWideMode = PC_WIDE_FIELD;
    const unsigned short cancel = strcmp(padCancelButton(), "cross") == 0 ? 0x0040 : 0x0020;

    /* As in fieldCamera, no focus event precedes these synthetic presses. */
    SDL_Event button = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = SDL_GetTicksNS(), .button = SDL_BUTTON_RIGHT } };
    mouseEvent(&button);
    CHECK(mouseVBlank() == 0);
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION,
        .timestamp = SDL_GetTicksNS(), .state = SDL_BUTTON_RMASK, .x = 5.0f, .xrel = 5.0f } };
    mouseEvent(&motion);
    CHECK(mouseVBlank() == 0);
    button.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.timestamp = SDL_GetTicksNS();
    button.button.x = motion.motion.x;
    mouseEvent(&button);

    /* Check the cancel hold and drain its four-frame gap plus one idle frame. */
    for (int frame = 0; frame < 4; frame++) CHECK(mouseVBlank() == cancel);
    for (int frame = 0; frame < 5; frame++) CHECK(mouseVBlank() == 0);

    button.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.timestamp = SDL_GetTicksNS();
    button.button.x = 0.0f;
    mouseEvent(&button);
    CHECK(mouseVBlank() == 0);
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.x = motion.motion.xrel = 3.0f;
    mouseEvent(&motion);
    CHECK(mouseVBlank() == 0);
    /* Six units of travel with zero net displacement. */
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.x = 0.0f;
    motion.motion.xrel = -3.0f;
    mouseEvent(&motion);
    CHECK(mouseVBlank() == 0);
    button.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.timestamp = SDL_GetTicksNS();
    mouseEvent(&button);
    for (int frame = 0; frame < 9; frame++) CHECK(mouseVBlank() == 0);

    SDL_Quit();
    printf("pad mouse drag threshold: %d checks passed\n", checks);
    return 0;
}

static int mouseWorldDrag(void) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_camera", "1");
    testWideMode = PC_WIDE_WORLDMAP;

    const struct {
        float distance;
        unsigned short bits;
        int holds;
    } cases[] = {
        {32.0f, 0x0008, 3},   /* R1 */
        {-32.0f, 0x0004, 3},  /* L1 */
        {1920.0f, 0x0008, 90}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        /* No window ID, so each press uses the 960-unit fallback width. */
        SDL_Event button = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
            .timestamp = SDL_GetTicksNS(), .button = SDL_BUTTON_RIGHT } };
        mouseEvent(&button);
        CHECK(mouseVBlank() == 0);
        SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION,
            .timestamp = SDL_GetTicksNS(), .state = SDL_BUTTON_RMASK,
            .x = cases[i].distance, .xrel = cases[i].distance } };
        mouseEvent(&motion);
        button.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
        button.button.timestamp = SDL_GetTicksNS();
        button.button.x = motion.motion.x;
        mouseEvent(&button);

        for (int frame = 0; frame < cases[i].holds; frame++) CHECK(mouseVBlank() == cases[i].bits);
        CHECK(mouseVBlank() == 0);
    }

    SDL_Quit();
    printf("pad mouse world drag: %d checks passed\n", checks);
    return 0;
}

static int mouseBattleConfirm(void) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_point", "0");
    settingsSet("mouse_target", "1");
    const unsigned short right = 0x2000;
    const unsigned short confirm = strcmp(padConfirmButton(), "cross") == 0 ? 0x0040 : 0x0020;
    fixtureBattlePoint = true;
    fixtureBattlePlan = (MousePlan){ .bits = { right }, .count = 1, .confirm = 1,
        .check = MOUSE_CHECK_TARGET, .checkArg = 3 };
    fixtureSelectedTarget = 2;

    SDL_Event button = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = SDL_GetTicksNS(), .button = SDL_BUTTON_LEFT } };
    mouseEvent(&button);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlank() == right);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlank() == 0);

    /* The move's release gap has elapsed, but the selected target still differs. */
    for (int frame = 0; frame < 3; frame++) CHECK(mouseVBlank() == 0);
    fixtureSelectedTarget = fixtureBattlePlan.checkArg;
    for (int frame = 0; frame < 4; frame++) CHECK(mouseVBlank() == confirm);
    /* Drain the confirm gap and watch past the end of another full pulse. */
    for (int frame = 0; frame < 12; frame++) CHECK(mouseVBlank() == 0);

    SDL_Quit();
    printf("pad mouse battle confirm: %d checks passed\n", checks);
    return 0;
}

static int mouseConfirmTimeout(void) {
    enum { up = 0x1000, down = 0x4000 };
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_point", "1");
    testWideMode = PC_WIDE_MENU;
    fixtureMenuPoint = true;
    fixtureMenuCursor = 0;
    fixtureMenuPlan = (MousePlan){ .bits = { up }, .count = 1, .confirm = 1,
        .check = MOUSE_CHECK_MENU_ENTRY, .checkArg = 1 };

    /* Keep both events fresh while sampling the move, its gap and the cursor checks. */
    const Uint64 at = SDL_GetTicksNS();
    SDL_Event button = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN,
        .timestamp = at, .button = SDL_BUTTON_LEFT } };
    mouseEvent(&button);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(at) == up);
    for (int frame = 0; frame < 2; frame++) CHECK(mouseVBlankAt(at) == 0);

    fixtureMenuCursor = 2; /* The keyboard moved past command 1. */
    for (int frame = 0; frame < 8; frame++) CHECK(mouseVBlankAt(at) == 0);
    CHECK(fixtureMenuChecks == 8);
    SDL_Event wheel = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .timestamp = at, .y = -1.0f } };
    mouseEvent(&wheel);
    CHECK(mouseVBlankAt(at) == 0); /* The ninth check drops the confirm. */
    CHECK(fixtureMenuChecks == 9);

    /* Only the wheel's four Down samples, then silence past another full pulse. */
    int failures = 0;
    for (int frame = 0; frame < 16; frame++) {
        unsigned bits = mouseVBlankAt(at);
        EXPECTF(bits == (frame < 4 ? down : 0), "wheel sample %d got %#x", frame, bits);
    }
    SDL_Quit();
    if (failures) return 1;
    printf("pad mouse confirm timeout: %d checks passed\n", checks);
    return 0;
}

/* Button centre as a fraction of the window, for fingers and touch scripts. */
static bool touchCentre(SDL_Window* window, int kind, SDL_FPoint* point) {
    int w, h;
    if (!SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) return false;
    TouchControl controls[32];
    int n = touchControls(controls, SDL_arraysize(controls), w, h);
    for (int i = 0; i < n; i++) {
        if (controls[i].kind != kind) continue;
        *point = (SDL_FPoint){controls[i].x / w, controls[i].y / h};
        return true;
    }
    return false;
}

static bool pushFinger(SDL_Window* window, SDL_EventType type, int kind) {
    SDL_FPoint point;
    if (!touchCentre(window, kind, &point)) return false;
    SDL_Event e = { .tfinger = { .type = type, .windowID = SDL_GetWindowID(window),
        .touchID = 1, .fingerID = 1, .x = point.x, .y = point.y } };
    return SDL_PushEvent(&e);
}

static bool pushLeftButton(SDL_Window* window, SDL_FPoint point, SDL_MouseID which, bool down) {
    int w, h;
    if (!SDL_GetWindowSize(window, &w, &h)) return false;
    SDL_WindowID id = SDL_GetWindowID(window);
    Uint64 at = SDL_GetTicksNS();
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .timestamp = at,
        .windowID = id, .which = which, .state = down ? 0 : SDL_BUTTON_LMASK, .x = point.x * w, .y = point.y * h } };
    SDL_Event button = { .button = { .type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP,
        .timestamp = at, .windowID = id, .which = which, .button = SDL_BUTTON_LEFT, .down = down,
        .x = point.x * w, .y = point.y * h } };
    return SDL_PushEvent(&motion) && SDL_PushEvent(&button);
}

enum { BTN_CROSS = 0x0040, BTN_CIRCLE = 0x0020 };

static unsigned touchFaceButtons(void) {
    return (touchButtonHeld("cross") ? BTN_CROSS : 0) | (touchButtonHeld("circle") ? BTN_CIRCLE : 0);
}

static bool touchSample(uint8_t* first, unsigned raw, unsigned buttons) {
    /* Only the game's packet uses the regional face-button convention. */
    uint8_t packet[] = {0x00, 0x41, 0xff, 0xff};
    if (buttons) packet[3] = (uint8_t)~pcPadRegionalButtons(buttons);
    memset(first, 0x5a, sizeof(packet));
    shortcutButtons = ~0u;
    padVBlank();
    unsigned held = touchFaceButtons();
    if (held != raw || shortcutButtons != buttons || memcmp(first, packet, sizeof(packet)) != 0) {
        fprintf(stderr, "touch %04x, shortcuts %04x, port 1 %02x %02x %02x %02x\n",
                held, shortcutButtons, first[0], first[1], first[2], first[3]);
        return false;
    }
    return true;
}

static bool restorePad(XgState* state) {
    state->loading = 1;
    state->cursor = 0;
    padStateIo(state);
    return state->cursor == state->capacity;
}

/* Run each sequence twice. Raw samples use one fixed instant, while padVBlank
 * samples the mouse itself on SDL's clock. */
static void mouseLoadEvent(uint8_t* first, SDL_Event* e) {
    e->common.timestamp = first ? SDL_GetTicksNS() : 1;
    mouseEvent(e);
}

static bool mouseSamples(uint8_t* first, int frames, unsigned expected) {
    int failures = 0;
    if (first) expected = pcPadRegionalButtons(expected);
    for (int frame = 0; frame < frames; frame++) {
        unsigned bits;
        if (first) {
            memset(first, 0x5a, 4);
            ++testVSyncCount;
            padVBlank();
            EXPECT(first[0] == 0 && first[1] == 0x41);
            bits = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
        } else {
            bits = mouseVBlankAt(1);
        }
        EXPECTF(bits == expected, "%s sample %d got %#x, expected %#x",
                first ? "port 1" : "raw", frame, bits, expected);
    }
    return failures == 0;
}

static bool saveMousePad(XgState* state, uint8_t* first) {
    mouseCancelInput();
    fixtureBattlePoint = false;
    testWideMode = 0;
    if (!mouseSamples(first, 1, 0)) return false;
    state->loading = 0;
    state->cursor = 0;
    padStateIo(state);
    state->capacity = state->cursor;
    return state->cursor > 0;
}

static bool loadMousePad(XgState* state, uint8_t* first) {
    if (!restorePad(state)) return false;
    mouseStateLoaded();
    /* padStateIo sets heldAfterMenu. Port 1 needs a neutral sample before live input can reach it. */
    return !first || mouseSamples(first, 1, 0);
}

static int mouseLoadCases(uint8_t* first) {
    enum { L1 = 0x0004, R1 = 0x0008, up = 0x1000, right = 0x2000 };
    const unsigned confirm = strcmp(padConfirmButton(), "cross") == 0 ? BTN_CROSS : BTN_CIRCLE;
    uint8_t saved[64];
    XgState state = {.bytes = saved, .capacity = sizeof(saved)};
    SDL_Event click = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT } };
    int failures = 0;

    /* Watch past three whole presses, then repeat the gap case without letting an old gap elapse. */
    enum { HOLD, GAP, IMMEDIATE };
    for (int phase = HOLD; phase <= IMMEDIATE; phase++) {
        CHECK(saveMousePad(&state, first));
        mouseLoadEvent(first, &click);
        CHECK(mouseSamples(first, phase == HOLD ? 2 : 4, confirm));
        if (phase != HOLD) CHECK(mouseSamples(first, 1, 0));
        if (phase != IMMEDIATE) {
            mouseLoadEvent(first, &click);
            mouseLoadEvent(first, &click);
        }
        CHECK(loadMousePad(&state, first));
        if (phase != IMMEDIATE) {
            EXPECTF(mouseSamples(first, 25, 0), "load in %s", phase == HOLD ? "hold" : "gap");
        }
        mouseLoadEvent(first, &click);
        EXPECT(mouseSamples(first, 4, confirm));
        EXPECT(mouseSamples(first, 9, 0));
    }

    CHECK(saveMousePad(&state, first));
    fixtureBattlePoint = true;
    fixtureBattlePlan = (MousePlan){ .bits = { right }, .count = 1, .confirm = 1,
        .check = MOUSE_CHECK_TARGET, .checkArg = 3 };
    fixtureSelectedTarget = 2;
    fixtureBattleChecks = 0;
    mouseLoadEvent(first, &click);
    CHECK(mouseSamples(first, 2, right));
    CHECK(mouseSamples(first, 2, 0));
    CHECK(mouseSamples(first, 3, 0));
    CHECK(fixtureBattleChecks == 3);
    CHECK(loadMousePad(&state, first));
    fixtureSelectedTarget = 3;
    EXPECT(mouseSamples(first, 12, 0));
    EXPECT(fixtureBattleChecks == 3);

    /* A move would itself clear the wait. Start the fresh plan with its confirm. */
    fixtureBattlePlan.count = 0;
    fixtureBattlePlan.checkArg = 4;
    fixtureBattleChecks = 0;
    mouseLoadEvent(first, &click);
    EXPECT(mouseSamples(first, 8, 0));
    EXPECT(fixtureBattleChecks == 8);
    fixtureSelectedTarget = 4;
    EXPECT(mouseSamples(first, 4, confirm));
    EXPECT(mouseSamples(first, 5, 0));

    SDL_Event down = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_RIGHT } };
    SDL_Event motion = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .state = SDL_BUTTON_RMASK } };
    SDL_Event release = { .button = { .type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_RIGHT } };
    for (int drag = 0; drag <= 1; drag++) {
        CHECK(saveMousePad(&state, first));
        testWideMode = PC_WIDE_WORLDMAP;
        mouseLoadEvent(first, &down);
        /* At width 960, 32 units give three holds. Two moves of 2 stay below the drag threshold. */
        motion.motion.x = motion.motion.xrel = drag ? 32.0f : 2.0f;
        mouseLoadEvent(first, &motion);
        CHECK(mouseSamples(first, 1, drag ? R1 : 0));
        CHECK(loadMousePad(&state, first));
        /* Even if both remaining holds survived, let the pad see a release before more motion. */
        EXPECT(mouseSamples(first, 3, 0));
        motion.motion.x += motion.motion.xrel;
        mouseLoadEvent(first, &motion);
        EXPECT(mouseSamples(first, 3, 0));
        release.button.x = motion.motion.x;
        mouseLoadEvent(first, &release);
        EXPECT(mouseSamples(first, 9, 0));

        mouseLoadEvent(first, &down);
        motion.motion.x = motion.motion.xrel = -32.0f;
        mouseLoadEvent(first, &motion);
        release.button.x = motion.motion.x;
        mouseLoadEvent(first, &release);
        EXPECT(mouseSamples(first, 3, L1));
        EXPECT(mouseSamples(first, 9, 0));
    }

    for (int horizontal = 0; horizontal <= 1; horizontal++) {
        CHECK(saveMousePad(&state, first));
        SDL_Event wheel = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL,
            .x = horizontal ? 0.5f : 0, .y = horizontal ? 0 : 0.5f } };
        mouseLoadEvent(first, &wheel);
        CHECK(mouseSamples(first, 1, 0));
        CHECK(loadMousePad(&state, first));
        mouseLoadEvent(first, &wheel);
        EXPECT(mouseSamples(first, 9, 0));
        mouseLoadEvent(first, &wheel);
        EXPECT(mouseSamples(first, 4, horizontal ? right : up));
        EXPECT(mouseSamples(first, 9, 0));
    }
    return failures != 0;
}

static int mouseStateLoad(void) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    settingsSet("mouse_game", "1");
    settingsSet("mouse_point", "0");
    settingsSet("mouse_target", "1");
    settingsSet("mouse_camera", "1");
    uint8_t first[4];
    InitPAD(first, sizeof(first), NULL, 0);
    StartPAD();
    int failed = mouseLoadCases(NULL);
    failed |= mouseLoadCases(first);
    StopPAD();
    SDL_Quit();
    if (failed) return 1;
    printf("pad mouse state load: %d checks passed\n", checks);
    return 0;
}

static int touchRestore(void) {
    CHECK(testSetEnv("XG_TOUCH_PAD", "") == 0);
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_TOUCH_SCRIPT"));
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("touch restore", 1280, 720, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    touchSetMode(1);
    CHECK(touchShown());

    uint8_t first[4], saved[64];
    XgState state = {.bytes = saved, .capacity = sizeof(saved)};
    InitPAD(first, sizeof(first), NULL, 0);
    StartPAD();
    testSelectChord = true;
    CHECK(touchSample(first, 0, 0));

    /* A picture uses up Home. Overwrite the axes too so that putting
     * back just the button would not suffice. */
    bool keys[SDL_SCANCODE_COUNT] = {
        [SDL_SCANCODE_HOME] = true, [SDL_SCANCODE_L] = true, [SDL_SCANCODE_K] = true, [SDL_SCANCODE_O] = true,
    };
    float turn, tilt, zoom;
    int recenter;
    fixtureKeys = keys;
    padVBlank();
    fixtureKeys = NULL;
    padCameraHold(0);
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(turn == 1 && tilt == -1 && zoom == 1 && recenter == 1);
    padVBlank();
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(!turn && !tilt && !zoom && !recenter);
    padCameraHold(1);
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(turn == 1 && tilt == -1 && zoom == 1 && recenter == 1);
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(turn == 1 && tilt == -1 && zoom == 1 && !recenter);

    padStateIo(&state);
    CHECK(state.cursor > 0);
    state.capacity = state.cursor;

    /* Before any load, Cross reaches both the game and the shortcut hook. */
    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_CROSS));
    CHECK(touchSample(first, BTN_CROSS, BTN_CROSS));

    /* A held finger survives loads, even when only events run between them. */
    for (int i = 0; i < 2; i++) {
        CHECK(restorePad(&state));
        CHECK(touchSample(first, BTN_CROSS, 0));
        CHECK(touchSample(first, BTN_CROSS, 0));
    }
    CHECK(restorePad(&state));
    padPumpEvents();
    CHECK(touchFaceButtons() == BTN_CROSS);
    CHECK(restorePad(&state));
    CHECK(touchSample(first, BTN_CROSS, 0));

    /* Sliding to another button never gives the pad a neutral sample. */
    CHECK(pushFinger(window, SDL_EVENT_FINGER_MOTION, TOUCH_CIRCLE));
    CHECK(touchSample(first, BTN_CIRCLE, 0));
    CHECK(touchSample(first, BTN_CIRCLE, 0));
    CHECK(restorePad(&state));
    CHECK(touchSample(first, BTN_CIRCLE, 0));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_CIRCLE));
    CHECK(touchSample(first, 0, 0));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_CROSS));
    CHECK(touchSample(first, BTN_CROSS, BTN_CROSS));

    /* Rewind pumps the release between loads, before the next vblank. */
    CHECK(restorePad(&state));
    CHECK(touchFaceButtons() == BTN_CROSS);
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_CROSS));
    padPumpEvents();
    CHECK(touchFaceButtons() == 0);
    CHECK(restorePad(&state));
    CHECK(touchFaceButtons() == 0);
    CHECK(touchSample(first, 0, 0));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_CIRCLE));
    CHECK(touchSample(first, BTN_CIRCLE, BTN_CIRCLE));

    /* While a picture is up, releases must not leave a finger stuck,
     * hotkeys cannot load a game and closing the window only requests
     * shutdown. quitNow above would exit the test immediately. */
    inPhoto = 1;
    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F8}};
    SDL_Event close = {.type = SDL_EVENT_QUIT};
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_CIRCLE));
    menuOpen = 1;
    SDL_Event aspect = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F3}};
    SDL_Event scale = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F4}};
    SDL_Event upscale = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F4, .mod = SDL_KMOD_LSHIFT}};
    SDL_Event upscaleR = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F4, .mod = SDL_KMOD_RSHIFT}};
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&aspect) && SDL_PushEvent(&scale) && SDL_PushEvent(&upscale) &&
          SDL_PushEvent(&upscaleR));
    padPumpEvents();
    CHECK(touchFaceButtons() == 0 && loadRequests == 0);
    CHECK(displayKeys == 1 && scaleCycles == 1 && upscaleToggles == 0);
    menuOpen = 0;
    inPhoto = 0;
    CHECK(SDL_PushEvent(&upscale) && SDL_PushEvent(&upscaleR));
    padPumpEvents();
    CHECK(upscaleToggles == 2);
    inPhoto = 1;
    CHECK(SDL_PushEvent(&close));
    padPumpEvents();
    CHECK(deferredQuit == 1);
    inPhoto = 0;

    testSelectChord = false;
    SDL_DestroyWindow(window);
    SDL_Quit();
    printf("pad touch restore: %d checks passed\n", checks);
    return 0;
}

static bool touchSamples(uint8_t* first, int frames, unsigned raw, unsigned buttons) {
    for (int frame = 0; frame < frames; frame++) {
        ++testVSyncCount;
        if (!touchSample(first, raw, buttons)) {
            fprintf(stderr, "vblank %u: expected touch %04x, buttons %04x\n", (unsigned)testVSyncCount, raw, buttons);
            return false;
        }
    }
    return true;
}

/* Both Enter keys play Start. Only the key used for fullscreen is taken until its release. */
static int fullscreenInputs(uint8_t* first) {
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    const SDL_Scancode enter[] = {SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER};
    padSetKey(12, 0, enter[0]);
    padSetKey(12, 1, enter[1]);
    bool keys[SDL_SCANCODE_COUNT] = {0};
    fixtureKeys = keys;
    int failures = 0;
    for (int i = 0; i < 2; i++) {
        const SDL_Scancode chord = enter[i], other = enter[1 - i], alt = SDL_SCANCODE_LALT;
        const struct {
            SDL_Scancode key;
            enum { DOWN, REPEAT, UP, MENU_UP } action;
            int toggles;
            unsigned buttons;
        } steps[] = {
            {alt, DOWN, 0, 0},
            {chord, DOWN, 1, 0},
            {chord, REPEAT, 1, 0},
            {alt, UP, 1, 0},
            {other, DOWN, 1, 0x0800},
            {other, UP, 1, 0},
            {chord, MENU_UP, 1, 0},
            {chord, DOWN, 1, 0x0800},
            {chord, UP, 1, 0},
            /* Both keys used for fullscreen. Releasing one must leave the other taken. */
            {alt, DOWN, 1, 0},
            {chord, DOWN, 2, 0},
            {other, DOWN, 3, 0},
            {chord, UP, 3, 0},
            {alt, UP, 3, 0},
            {other, UP, 3, 0},
        };
        fullscreenToggles = 0;
        for (size_t j = 0; j < SDL_arraysize(steps); j++) {
            bool down = steps[j].action == DOWN || steps[j].action == REPEAT;
            keys[steps[j].key] = down;
            SDL_Event e = {.key = {.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP,
                .scancode = steps[j].key, .down = down, .repeat = steps[j].action == REPEAT,
                .mod = keys[alt] ? SDL_KMOD_LALT : SDL_KMOD_NONE}};
            if (steps[j].action == MENU_UP) testMenuEvent = SDL_EVENT_KEY_UP;
            CHECK(SDL_PushEvent(&e));
            memset(first, 0x5a, 4);
            padVBlank();
            CHECK(testMenuEvent == 0);
            CHECK(first[0] == 0 && first[1] == 0x41);
            unsigned buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
            EXPECTF(buttons == steps[j].buttons && fullscreenToggles == steps[j].toggles,
                    "Alt+%s step %zu: got %04x and %d toggles, expected %04x and %d",
                    SDL_GetScancodeName(chord), j + 1, buttons, fullscreenToggles, steps[j].buttons, steps[j].toggles);
        }
    }
    fixtureKeys = NULL;
    SDL_Quit();
    return failures;
}

/* P, a repeat, modifiers, the menu and a binding, through the event pump.
 * Select and Circle use the same live sample as all the other shortcuts. */
static int photoInputs(uint8_t* first) {
    CHECK(testSetEnv("XG_PHOTO_MODE", "") == 0);
    CHECK(!photoModeOn());
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    SDL_Event p = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_P, .down = true}};
    CHECK(SDL_PushEvent(&p));
    padVBlank();
    CHECK(!photoRequests);
    photoModeSet(1);
    CHECK(setting("photo_mode", "1"));
    CHECK(SDL_PushEvent(&p));
    p.key.repeat = true;
    CHECK(SDL_PushEvent(&p));
    padVBlank();
    CHECK(photoRequests == 1);
    p.key.repeat = false;
    p.key.mod = SDL_KMOD_SHIFT;
    CHECK(SDL_PushEvent(&p));
    padVBlank();
    p.key.mod = 0;
    menuOpen = 1;
    CHECK(SDL_PushEvent(&p));
    padVBlank();
    menuOpen = 0;
    CHECK(photoRequests == 1);

    bool keys[SDL_SCANCODE_COUNT] = {0};
    fixtureKeys = keys;
    padSetKey(4, 0, SDL_SCANCODE_P);
    keys[SDL_SCANCODE_P] = true;
    CHECK(SDL_PushEvent(&p));
    padVBlank();
    CHECK(photoRequests == 1 && first[3] == (uint8_t)~pcPadRegionalButtons(BTN_CROSS));
    keys[SDL_SCANCODE_P] = false;
    keys[SDL_SCANCODE_BACKSPACE] = true; /* Select */
    padVBlank();
    CHECK(photoRequests == 1 && first[2] == 0xff);
    keys[padKey(5, 0)] = true; /* Circle */
    padVBlank();
    CHECK(photoRequests == 2 && first[2] == 0xff && first[3] == 0xff);
    keys[SDL_SCANCODE_BACKSPACE] = false;
    padVBlank();
    CHECK(photoRequests == 2 && first[2] == 0xff && first[3] == 0xff);
    keys[SDL_SCANCODE_BACKSPACE] = true;
    padVBlank();
    CHECK(photoRequests == 2 && first[2] == 0xff && first[3] == 0xff);
    /* Circle still belongs to the first photo. Only a fresh Circle
     * with Select down can take another. */
    keys[padKey(5, 0)] = false;
    padVBlank();
    keys[padKey(5, 0)] = true;
    padVBlank();
    CHECK(photoRequests == 3 && first[2] == 0xff && first[3] == 0xff);
    XgState back = {.loading = 1}; /* the photo puts the game back: both are still down, and are nothing until let go */
    padStateIo(&back);
    for (int i = 0; i < 10; i++) {
        keys[SDL_SCANCODE_BACKSPACE] = i != 5;
        padVBlank();
        CHECK(photoRequests == 3 && first[2] == 0xff && first[3] == 0xff);
    }
    keys[SDL_SCANCODE_BACKSPACE] = keys[padKey(5, 0)] = false;
    padVBlank();
    keys[SDL_SCANCODE_BACKSPACE] = keys[padKey(5, 0)] = true;
    padVBlank();
    CHECK(photoRequests == 4 && first[2] == 0xff && first[3] == 0xff);
    fixtureKeys = NULL;
    for (int i = 0; i < 10; i++) {
        padVBlank();
        CHECK(first[2] == 0xff && first[3] == 0xff); /* no late Select */
    }
    padSetKeyboardPort(1);
    keys[SDL_SCANCODE_BACKSPACE] = true;
    fixtureKeys = keys;
    padVBlank();
    CHECK(photoRequests == 4 && first[2] == 0xff && first[3] == 0xff); /* the other player's buttons */
    padSetKeyboardPort(0);
    photoModeSet(0);
    padVBlank();
    CHECK(photoRequests == 4 && first[2] == 0xff && first[3] == 0xff); /* still held across the move */
    fixtureKeys = NULL;
    padVBlank();
    fixtureKeys = keys;
    padVBlank();
    CHECK(photoRequests == 4 && first[2] == 0xfe && first[3] == (uint8_t)~pcPadRegionalButtons(BTN_CIRCLE));
    fixtureKeys = NULL;
    padVBlank();
    SDL_Quit();
    return 0;
}

static int touchSampling(const char* dir) {
    CHECK(testSetEnv("XG_TOUCH_PAD", "") == 0);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("touch sampling", 1280, 720, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    SDL_FlushEvent(SDL_EVENT_WINDOW_FOCUS_GAINED); /* Keep the focus guard out of the click test. */
    touchSetMode(1);
    CHECK(touchShown());
    settingsSet("mouse_game", "1");

    SDL_FPoint cross;
    CHECK(touchCentre(window, TOUCH_CROSS, &cross));
    char path[1200];
    snprintf(path, sizeof(path), "%s/input.touch", dir);
    FILE* f = fopen(path, "w");
    CHECK(f != NULL);
    const char* steps[] = {"1 down", "1 up", "3 down", "5 up"};
    for (size_t i = 0; i < SDL_arraysize(steps); i++)
        CHECK(fprintf(f, "%s 0 %f %f\n", steps[i], cross.x, cross.y) > 0);
    CHECK(fclose(f) == 0);
    CHECK(testSetEnv("XG_TOUCH_SCRIPT", path) == 0);

    uint8_t first[4];
    InitPAD(first, sizeof(first), NULL, 0);
    StartPAD();
    testSelectChord = true;
    CHECK(touchSample(first, 0, 0)); /* vblank 0 reads the script */
    CHECK(touchSamples(first, 2, 0, 0)); /* tap at 1, still neutral at 2 */
    CHECK(touchSamples(first, 2, BTN_CROSS, BTN_CROSS)); /* held at 3 and 4 */
    CHECK(touchSamples(first, 2, 0, 0)); /* released at 5 */

    /* An ordinary click here must confirm for four vblanks. Drain its gap too. */
    const unsigned confirm = strcmp(padConfirmButton(), "cross") == 0 ? BTN_CROSS : BTN_CIRCLE;
    CHECK(pushLeftButton(window, cross, 1, true));
    CHECK(pushLeftButton(window, cross, 1, false));
    CHECK(touchSamples(first, 4, 0, confirm));
    CHECK(touchSamples(first, 5, 0, 0));

    /* Try both gestures alone and with SDL's touch mouse. Lift before a
     * leaked confirm would end, even when confirm and Cross share a bit. */
    for (int mouse = 0; mouse < 2; mouse++) {
        for (int held = 0; held < 2; held++) {
            if (mouse) CHECK(pushLeftButton(window, cross, SDL_TOUCH_MOUSEID, true));
            CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_CROSS));
            if (held) CHECK(touchSamples(first, 2, BTN_CROSS, BTN_CROSS));
            if (mouse) CHECK(pushLeftButton(window, cross, SDL_TOUCH_MOUSEID, false));
            CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_CROSS));
            CHECK(touchSamples(first, 9, 0, 0));
        }
    }

    /* An actual tap, even when the keyboard's P belongs to Cross. */
    photoModeSet(1);
    padSetKey(4, 0, SDL_SCANCODE_P);
    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_HOTKEYS));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_HOTKEYS));
    CHECK(touchSamples(first, 1, 0, 0));
    TouchControl cs[32];
    int n = touchControls(cs, SDL_arraysize(cs), 1280, 720);
    for (int i = 0; i < n; i++) {
        if (cs[i].kind != TOUCH_HOTKEY || strcmp(touchHotkeyLabel(cs[i].hotkey), "Photo")) continue;
        SDL_Event tap = {.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .windowID = SDL_GetWindowID(window),
            .touchID = 1, .fingerID = 1, .x = cs[i].x / 1280, .y = cs[i].y / 720}};
        CHECK(SDL_PushEvent(&tap));
        tap.type = SDL_EVENT_FINGER_UP;
        CHECK(SDL_PushEvent(&tap));
    }
    CHECK(touchSamples(first, 2, 0, 0) && photoRequests == 1);

    testSelectChord = false;
    StopPAD();
    SDL_DestroyWindow(window);
    SDL_Quit();
    printf("pad touch sampling: %d checks passed\n", checks);
    return 0;
}

/* Sample the camera and the field's shortcut input on the same vblank. */
static bool cameraSample(float turn, float tilt, float zoom, int recenter) {
    float x, y, z;
    int back;
    SDL_UpdateJoysticks();
    padVBlank();
    PcPartyChangeInput input = pcPadTakePartyChangeInput();
    padCameraInput(&x, &y, &z, &back);
    if (x == turn && y == tilt && z == zoom && back == recenter &&
        input.sampled && input.cameraInUse == (turn || tilt || zoom || recenter)) return true;
    fprintf(stderr, "camera %g %g %g recentre %d in use %d, expected %g %g %g recentre %d\n",
            x, y, z, back, input.cameraInUse, turn, tilt, zoom, recenter);
    return false;
}

static bool cameraQuietAfterMenu(void) {
    testMenuClosed = 1;
    for (int i = 0; i < 4; i++) {
        if (!cameraSample(0, 0, 0, 0)) {
            fprintf(stderr, "camera input on vblank %d (menu closes on 0)\n", i);
            return false;
        }
    }
    return true;
}

static int touchCameraAfterMenu(void) {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_InitSubSystem(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("touch camera", 1280, 720, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);
    settingsPin("touch_pad", "on");
    settingsPin("touch_pad_layout", "sticks");
    battleCamera = 1;

    int w, h;
    CHECK(SDL_GetWindowSizeInPixels(window, &w, &h) && w > 0 && h > 0);
    TouchControl cs[32];
    int n = touchControls(cs, SDL_arraysize(cs), w, h);
    const TouchControl* stick = NULL;
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_STICK_RIGHT) stick = &cs[i];
    }
    CHECK(stick != NULL);
    float reach = touchStickTravel(stick);
    for (int vertical = 0; vertical <= 1; vertical++) {
        SDL_Event move = {.tfinger = {.type = SDL_EVENT_FINGER_MOTION, .windowID = SDL_GetWindowID(window),
            .touchID = 1, .fingerID = 1, .x = stick->x / w, .y = stick->y / h}};
        float* axis = vertical ? &move.tfinger.y : &move.tfinger.x;
        float centre = *axis, travel = vertical ? -reach / h : reach / w;
        CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_STICK_RIGHT));
        *axis = centre + 0.15f * travel; /* outside touch's 12%, inside the controller's 20% */
        CHECK(SDL_PushEvent(&move));
        CHECK(cameraQuietAfterMenu());
        *axis = centre + 0.10f * travel;
        CHECK(SDL_PushEvent(&move));
        CHECK(cameraSample(0, 0, 0, 0));
        *axis = centre + 2 * travel;
        CHECK(SDL_PushEvent(&move));
        CHECK(cameraSample(!vertical, vertical, 0, 0));
        CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_STICK_RIGHT));
        CHECK(cameraSample(0, 0, 0, 0));
    }

    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_RECENTRE));
    CHECK(cameraQuietAfterMenu());
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_RECENTRE));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_DOWN, TOUCH_RECENTRE));
    CHECK(cameraSample(0, 0, 0, 1));
    CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, TOUCH_RECENTRE));
    CHECK(cameraSample(0, 0, 0, 0));

    battleCamera = 0;
    settingsUnpinAll();
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    CHECK(SDL_ResetHint(SDL_HINT_VIDEO_DRIVER));
    return 0;
}

static int shortcutPair(SDL_Joystick* a, SDL_Joystick* b) {
    neutral(a);
    neutral(b);
    padPumpEvents();
    menuToggles = 0;
    CHECK(padMenuShortcut() == PAD_MENU_EITHER);
    CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
    CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    padPumpEvents();
    CHECK(menuToggles == 1);
    neutral(a);
    padPumpEvents();
    CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    padPumpEvents();
    CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
    padPumpEvents();
    CHECK(menuToggles == 2);
    neutral(a);
    CHECK(cameraSample(0, 0, 0, 0));
    menuToggles = 1;
    settingsSetInt("menu_shortcut", PAD_MENU_PAIR);
    padSetMenuPair(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_INPUT_RIGHT_TRIGGER);
    padSetMenuPair(SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_START);
    int pair[2];
    padMenuPair(pair);
    CHECK(pair[0] == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER && pair[1] == PAD_INPUT_RIGHT_TRIGGER);
    CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true));
    CHECK(SDL_SetJoystickVirtualAxis(b, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));
    padPumpEvents();
    CHECK(menuToggles == 1);
    CHECK(SDL_SetJoystickVirtualAxis(a, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));
    padPumpEvents();
    CHECK(menuToggles == 2);
    CHECK(SDL_SetJoystickVirtualAxis(a, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 28000));
    padPumpEvents();
    CHECK(menuToggles == 2);
    CHECK(SDL_SetJoystickVirtualButton(b, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true));
    padPumpEvents();
    CHECK(menuToggles == 3);
    neutral(a);
    neutral(b);
    padPumpEvents();
    for (int mode = PAD_MENU_GUIDE; mode <= PAD_MENU_PAIR; ++mode) {
        settingsSetInt("menu_shortcut", mode);
        menuToggles = 0;
        /* A virtual Guide press normally has a delayed release in SDL. */
        SDL_Event guide = {0};
        guide.gbutton.which = SDL_GetJoystickID(a);
        guide.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        guide.gbutton.button = SDL_GAMEPAD_BUTTON_GUIDE;
        guide.gbutton.down = true;
        CHECK(SDL_PushEvent(&guide));
        guide.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
        guide.gbutton.down = false;
        CHECK(SDL_PushEvent(&guide));
        padPumpEvents();
        CHECK(menuToggles == (mode == PAD_MENU_GUIDE));
        menuToggles = 0;
        CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
        CHECK(SDL_SetJoystickVirtualButton(a, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
        padPumpEvents();
        CHECK(menuToggles == (mode == PAD_MENU_STICKS));
        SDL_Event f1 = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_F1, .down = true}};
        CHECK(SDL_PushEvent(&f1));
        f1.type = SDL_EVENT_KEY_UP;
        f1.key.down = false;
        CHECK(SDL_PushEvent(&f1));
        padPumpEvents();
        CHECK(menuToggles == 1 + (mode == PAD_MENU_STICKS));
        neutral(a);
        padPumpEvents();
        CHECK(cameraSample(0, 0, 0, mode != PAD_MENU_STICKS));
    }
    settingsUnset("menu_shortcut");
    settingsUnset("menu_button_1");
    settingsUnset("menu_button_2");
    return 0;
}

static int cameraAfterMenu(const char* dir, SDL_Joystick* pj, SDL_Joystick* xj, const uint8_t* first) {
    /* The first sample loads the script. Leave the clock at zero outside the script check. */
    char path[1200];
    snprintf(path, sizeof(path), "%s/input.camera", dir);
    FILE* f = fopen(path, "w");
    CHECK(f != NULL && fputs("1 0.5 0 0\n2 recenter\n", f) >= 0 && fclose(f) == 0);
    const char* script = getenv("XG_CAMERA_SCRIPT");
    char* saved = script ? SDL_strdup(script) : NULL;
    CHECK(!script || saved);
    CHECK(testSetEnv("XG_CAMERA_SCRIPT", path) == 0);
    CHECK(cameraSample(0, 0, 0, 0));
    if (saved) {
        CHECK(testSetEnv("XG_CAMERA_SCRIPT", saved) == 0);
        SDL_free(saved);
    } else {
        CHECK(SDL_unsetenv_unsafe("XG_CAMERA_SCRIPT") == 0);
        CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_CAMERA_SCRIPT"));
    }

    bool keys[SDL_SCANCODE_COUNT] = {0};
    fixtureKeys = keys;
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraQuietAfterMenu());
    neutral(pj);
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraSample(1, 0, 0, 0));
    neutral(pj);

    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, -32767));
    CHECK(cameraQuietAfterMenu());
    CHECK(padMenuInput(false).rightY < -0.9f);
    keys[SDL_SCANCODE_1] = true; /* L2 already reaches the game */
    CHECK(cameraSample(0, 0, 0, 0) && first[3] == 0xfe);
    keys[SDL_SCANCODE_1] = false;
    neutral(pj);
    CHECK(cameraSample(0, 0, 0, 0) && first[3] == 0xff);
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, -32767));
    CHECK(cameraSample(0, 1, 0, 0));
    neutral(pj);

    intro = 1;
    keys[SDL_SCANCODE_1] = true; /* holding L2 into the fight must not turn tilt into zoom */
    CHECK(cameraSample(0, 0, 0, 0));
    intro = 0;
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, -32767));
    CHECK(cameraSample(0, 1, 0, 0) && first[3] == 0xff);
    keys[SDL_SCANCODE_1] = false;
    neutral(pj);

    const struct {
        SDL_Scancode key;
        int turn, tilt, zoom, recenter;
    } moves[] = {
        {SDL_SCANCODE_J, -1, 0, 0, 0}, {SDL_SCANCODE_L, 1, 0, 0, 0},
        {SDL_SCANCODE_I, 0, 1, 0, 0}, {SDL_SCANCODE_K, 0, -1, 0, 0},
        {SDL_SCANCODE_U, 0, 0, -1, 0}, {SDL_SCANCODE_O, 0, 0, 1, 0},
        {SDL_SCANCODE_HOME, 0, 0, 0, 1},
    };
    for (size_t i = 0; i < SDL_arraysize(moves); i++) {
        keys[moves[i].key] = true;
        CHECK(cameraQuietAfterMenu());
        keys[moves[i].key] = false;
        CHECK(cameraSample(0, 0, 0, 0));
        keys[moves[i].key] = true;
        CHECK(cameraSample(moves[i].turn, moves[i].tilt, moves[i].zoom, moves[i].recenter));
        keys[moves[i].key] = false;
        CHECK(cameraSample(0, 0, 0, 0));
    }

    /* A camera frame has yet to take this Home. It survives the close
     * without counting as new input on the closing sample. */
    keys[SDL_SCANCODE_HOME] = true;
    padVBlank();
    CHECK(pcPadTakePartyChangeInput().cameraInUse);
    testMenuClosed = 1;
    padVBlank();
    PcPartyChangeInput input = pcPadTakePartyChangeInput();
    CHECK(input.sampled && !input.cameraInUse);
    float turn, tilt, zoom;
    int recenter;
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(!turn && !tilt && !zoom && recenter);
    SDL_Event down = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_HOME, .down = true}};
    SDL_Event up = {.key = {.type = SDL_EVENT_KEY_UP, .scancode = SDL_SCANCODE_HOME}};
    CHECK(SDL_PushEvent(&down) && cameraSample(0, 0, 0, 0));
    down.key.repeat = true;
    CHECK(SDL_PushEvent(&down) && cameraSample(0, 0, 0, 0));
    down.key.repeat = false;
    keys[SDL_SCANCODE_HOME] = false;
    CHECK(SDL_PushEvent(&down) && SDL_PushEvent(&up)); /* still queued at release */
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(SDL_PushEvent(&down) && SDL_PushEvent(&up)); /* a new tap between samples */
    CHECK(cameraSample(0, 0, 0, 1));
    CHECK(cameraSample(0, 0, 0, 0));

    /* Opposite keys cancel without releasing the camera. Only the script plays. */
    keys[SDL_SCANCODE_J] = keys[SDL_SCANCODE_L] = true;
    CHECK(cameraQuietAfterMenu());
    keys[SDL_SCANCODE_L] = false;
    CHECK(cameraSample(0, 0, 0, 0));
    testVSyncCount = 1;
    CHECK(cameraSample(0.5f, 0, 0, 0));
    testVSyncCount = 2;
    CHECK(cameraSample(0, 0, 0, 1));
    testVSyncCount = 3;
    CHECK(cameraSample(0, 0, 0, 0));
    testVSyncCount = 0;
    keys[SDL_SCANCODE_J] = false;
    CHECK(cameraSample(0, 0, 0, 0));
    fixtureKeys = NULL;

    settingsPin("camera_stick_deadzone", "60");
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraQuietAfterMenu());
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 16384));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraSample(1, 0, 0, 0));
    for (int percent = 0; percent <= 1; percent++) {
        settingsPin("camera_stick_deadzone", percent ? "1" : "0");
        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 1024));
        CHECK(cameraQuietAfterMenu());
        /* Resting between 1% and 2% releases the wait. The very next
         * sample uses the configured dead zone even at the same offset. */
        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 512));
        CHECK(cameraSample(0, 0, 0, 0));
        float dead = percent / 100.0f;
        CHECK(cameraSample((512 / 32767.0f - dead) / (1 - dead), 0, 0, 0));
    }
    settingsUnpinAll();
    neutral(pj);
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(!touchCameraAfterMenu());

    /* The other pad takes port 1 with its stick centred. The old stick
     * stays deflected on port 2, including during the new pad's turn. */
    SDL_JoystickID ps = SDL_GetJoystickID(pj), xbox = SDL_GetJoystickID(xj);
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, 32767));
    CHECK(cameraQuietAfterMenu());
    CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_SOUTH, true));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == ps);
    CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_SOUTH, false));
    CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraSample(1, 0, 0, 0));
    neutral(xj);
    neutral(pj);
    CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_SOUTH, true));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
    neutral(pj);

    /* Removing the held pad also gives a neutral sample. Reconnect
     * with the click unbound so the digital wait cannot cover it. */
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraQuietAfterMenu());
    notify(SDL_EVENT_GAMEPAD_REMOVED, ps);
    CHECK(padProfileDevice(0) == 0 && cameraSample(0, 0, 0, 0));
    CHECK(SDL_PushEvent(&down) && SDL_PushEvent(&up));
    CHECK(cameraSample(0, 0, 0, 1));
    neutral(pj);
    char guid[33], key[64];
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(ps), guid, sizeof(guid));
    snprintf(key, sizeof(key), "pad_%s_r3", guid);
    settingsPin(key, "none");
    notify(SDL_EVENT_GAMEPAD_ADDED, ps);
    CHECK(padProfileDevice(0) == ps && padGamepadInput(15) == PAD_INPUT_NONE);
    CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    CHECK(cameraQuietAfterMenu());
    neutral(pj);
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    CHECK(cameraSample(0, 0, 0, 1) && first[2] == 0xff);
    neutral(pj);
    settingsUnpinAll();
    notify(SDL_EVENT_GAMEPAD_REMOVED, ps);
    notify(SDL_EVENT_GAMEPAD_ADDED, ps);
    CHECK(padGamepadInput(15) == SDL_GAMEPAD_BUTTON_RIGHT_STICK);
    CHECK(cameraSample(0, 0, 0, 0));
    return 0;
}

static int menuShortcutPackets(void) {
#if VERSION_JP
    const uint8_t buttons[] = {0x10}; /* no in-game remap */
#else
    const uint8_t buttons[] = {0x10, 0x80};
#endif
    uint8_t first[4], second[4];
    InitPAD(first, sizeof(first), second, sizeof(second));
    StartPAD();
    for (int swap = 0; swap <= 1; swap++) {
        padSetRegionalControls(0, swap);
        padSetRegionalControls(1, swap);
        padVBlank(); /* release the latch after changing conventions */
        CHECK(first[2] == 0xff && first[3] == 0xff);
        for (size_t i = 0; i < SDL_arraysize(buttons); i++) {
            uint8_t button = buttons[i];
#if !VERSION_JP
            menuOnSquare = button == 0x80;
#endif
            /* fillBuffer applies the convention once. The game's remap
             * sees the chosen button in the packet under either one. */
            menuShortcutAsk(4);
            for (int blank = 0; blank < 8; blank++) {
                padVBlank();
                CHECK(first[0] == 0 && first[1] == 0x41 && first[2] == 0xff);
                CHECK(first[3] == (blank < 6 ? (uint8_t)~button : 0xff));
                CHECK(second[2] == 0xff && second[3] == 0xff);
            }
            u8 entry;
            CHECK(pcMenuShortcutTake(&entry) && entry == 4);
        }
    }
    StopPAD();
    InitPAD(NULL, 0, NULL, 0);
    return 0;
}

static int partyInputSamples(const uint8_t* first) {
    bool keys[SDL_SCANCODE_COUNT] = {0};
    fixtureKeys = keys;
    testSelectChord = true;
    padVBlank();
    pcPadTakePartyChangeInput();

    /* L2 first. A one-vblank Select is invisible in the game's packet. */
    keys[SDL_SCANCODE_1] = true;
    padVBlank();
    keys[SDL_SCANCODE_BACKSPACE] = true;
    padVBlank();
    CHECK(first[2] == 0xff && first[3] == 0xfe);
    keys[SDL_SCANCODE_BACKSPACE] = false;
    padVBlank();
    PcPartyChangeInput input = pcPadTakePartyChangeInput();
    CHECK(input.sampled && input.first == 1 && input.last == 1 && !input.elapsed);
    CHECK(input.buttons == 0x101 && input.released == 0x100 && !input.cameraInUse);
    CHECK(input.chorded == 0x101);
    CHECK(!pcPadTakePartyChangeInput().sampled);

    /* The language swap takes Select and Triangle before the game sees
     * them. That must not turn a three-button hold into L2 alone. */
    testSelectChord = false;
    swapControl = 0x110;
    keys[SDL_SCANCODE_BACKSPACE] = keys[SDL_SCANCODE_S] = true;
    for (int n = 0; n <= 30; n++) {
        padVBlank();
        input = pcPadTakePartyChangeInput();
        CHECK(swapTaken == swapControl && speedButtons == 1);
        CHECK(input.last == 0x111 && input.chorded == 0x111);
    }
    keys[SDL_SCANCODE_BACKSPACE] = keys[SDL_SCANCODE_S] = keys[SDL_SCANCODE_1] = false;
    padVBlank();
    pcPadTakePartyChangeInput();

    /* A swap bound to L2 alone takes it too. */
    swapControl = 1;
    keys[SDL_SCANCODE_1] = true;
    padVBlank();
    input = pcPadTakePartyChangeInput();
    CHECK(swapTaken == 1 && !speedButtons && (input.chorded & 1));
    swapControl = 0;
    testSelectChord = true;

    /* The final button follows a release or briefly overlaps it. All the
     * other fields agree, even after a long run of identical samples. */
    for (int overlap = 0; overlap <= 1; overlap++) {
        padPartyChangeSample(0x8002, 0);
        padPartyChangeSample(0x8000, 0);
        padPartyChangeSample(overlap ? 0x8020 : 0, 0);
        for (int n = 0; n <= 65536; n++) padPartyChangeSample(0x20, 0);
        input = pcPadTakePartyChangeInput();
        CHECK(input.sampled && input.first == 0x8002 && input.last == 0x20);
        CHECK(input.buttons == 0x8022 && input.released == 0x8002 && !input.cameraInUse);
        CHECK(input.elapsed == 65536 && input.chorded == (overlap ? 0x8022 : 0x8002));
    }

    padVBlank();
    keys[SDL_SCANCODE_1] = false;
    keys[SDL_SCANCODE_O] = true;
    padVBlank();
    keys[SDL_SCANCODE_O] = false;
    keys[SDL_SCANCODE_1] = true;
    padVBlank();
    input = pcPadTakePartyChangeInput();
    CHECK(input.first == 1 && input.last == 1 && input.buttons == 1 && input.released == 1 && input.cameraInUse);
    CHECK(!input.chorded); /* the camera moved only while L2 was up */

    testMenuClosed = 1;
    padVBlank();
    padVBlank();
    keys[SDL_SCANCODE_1] = false;
    padVBlank();
    input = pcPadTakePartyChangeInput();
    CHECK(input.sampled && !input.buttons && !input.released && !input.cameraInUse);
    keys[SDL_SCANCODE_1] = true;
    padVBlank();
    padVBlank();
    input = pcPadTakePartyChangeInput();
    CHECK(input.buttons == 1 && input.elapsed == 1);
    keys[SDL_SCANCODE_HOME] = keys[SDL_SCANCODE_I] = true;
    padVBlank();
    CHECK(pcPadTakePartyChangeInput().cameraInUse);
    float turn, tilt, zoom;
    int recenter;
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(!turn && tilt == 1 && !zoom && recenter);
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    CHECK(!recenter);
    fixtureKeys = NULL;
    testSelectChord = false;
    padVBlank();
    return 0;
}

static unsigned padWord(const uint8_t* pad) {
    if (pad[0] || pad[1] != 0x41) return 0x10000;
    return ((unsigned)(uint8_t)~pad[2] << 8) | (uint8_t)~pad[3];
}

/* A real virtual controller and the field's pad buffer. Observe every
 * sample, including either release order and the menu's forced release. */
static int treasureShortcut(SDL_Joystick* j, const uint8_t* first) {
    enum { SELECT = 0x100, CROSS = 0x40, BOTH = SELECT | CROSS };
    int cross = SDL_GAMEPAD_BUTTON_SOUTH;
    int back = SDL_GAMEPAD_BUTTON_BACK;
    testWideMode = PC_WIDE_FIELD;
    testSelectChord = false;
    swapControl = peekChord = speedChord = 0;
    padSelectProfile(0);
    padResetGamepad();
    neutral(j);
    padVBlank();
#define TREASURE(s, x, expected) do {                                         \
    CHECK(SDL_SetJoystickVirtualButton(j, back, s));                           \
    CHECK(SDL_SetJoystickVirtualButton(j, cross, x));                          \
    SDL_UpdateJoysticks();                                                    \
    padVBlank();                                                              \
    CHECK(padWord(first) == pcPadRegionalButtons(expected));                   \
} while (0)
    TREASURE(1, 1, BOTH); /* disabled */
    TREASURE(0, 0, 0);
    settingsSetInt("treasure_shortcut", 1);
    for (int disabled = 0; disabled < 6; ++disabled) {
        online = disabled == 0;
        waitingOnline = disabled == 1;
        menuOpen = disabled == 2;
        g_menuDisabled = disabled == 3;
        playerCanRun = disabled != 4;
        testWideMode = disabled == 5 ? PC_WIDE_BATTLE : PC_WIDE_FIELD;
        TREASURE(1, 1, BOTH);
        TREASURE(0, 0, 0);
    }
    testWideMode = PC_WIDE_FIELD;
    bool keys[SDL_SCANCODE_COUNT] = {[SDL_SCANCODE_BACKSPACE] = true};
    fixtureKeys = keys;
    TREASURE(0, 1, BOTH); /* keyboard Select cannot complete the pair */
    fixtureKeys = NULL;
    TREASURE(0, 0, 0);
    TREASURE(0, 1, CROSS);
    TREASURE(1, 1, CROSS); /* Cross was already the game's */
    TREASURE(0, 0, SELECT);
    for (int i = 1; i < 6; i++) TREASURE(0, 0, SELECT);
    TREASURE(0, 0, 0);
    CHECK(!treasureRequests);
    for (int order = 0; order < 2; ++order) {
        TREASURE(1, 0, 0);
        TREASURE(1, 1, 0);
        TREASURE(1, 1, 0);
        TREASURE(order, !order, 0);
        for (int i = 0; i < 8; ++i) TREASURE(0, 0, 0);
        CHECK(treasureRequests == order + 1);
    }
    TREASURE(1, 1, 0);
    testMenuClosed = 1;
    TREASURE(1, 1, 0);
    TREASURE(0, 1, 0);
    TREASURE(1, 1, 0);
    TREASURE(0, 0, 0);
    CHECK(treasureRequests == 3);
    swapControl = SELECT;
    TREASURE(1, 1, CROSS); /* a rebound swap owns Select */
    TREASURE(0, 0, 0);
    swapControl = 0;
    CHECK(treasureRequests == 3);
    cross = SDL_GAMEPAD_BUTTON_EAST; /* the active profile calls East Cross */
    padSetGamepadInput(4, cross);
    settingsSetInt("menu_shortcut", PAD_MENU_PAIR);
    padSetMenuPair(cross, back);
    int toggles = menuToggles;
    TREASURE(1, 1, BOTH);
    TREASURE(0, 0, 0);
    CHECK(treasureRequests == 3 && menuToggles == toggles + 1);
    settingsUnset("menu_shortcut");
    TREASURE(1, 1, 0);
    TREASURE(0, 0, 0);
    CHECK(treasureRequests == 4);
#undef TREASURE
    return 0;
}

/* Both pads are connected. The party borrows the keyboard for a battle and
 * returns it. Each time, only the physical key held across the move waits. */
static int partyKeyboardRoute(const uint8_t* first, const uint8_t* second) {
    bool keys[SDL_SCANCODE_COUNT] = {[SDL_SCANCODE_BACKSPACE] = true};
    fixtureKeys = keys;
    padVBlank();
    CHECK(padWord(first) == 0x0100 && !padWord(second));
    for (int port = 1; port >= 0; port--) {
        const uint8_t* target = port ? second : first;
        const uint8_t* other = port ? first : second;
        testPartyKeyboard = port;
        partyKeyboardQueries = 0;
        padVBlank();
        CHECK(partyKeyboardQueries == 1 && padKeyboardPort() == port);
        CHECK(!padWord(first) && !padWord(second));
        padVBlank();
        CHECK(!padWord(first) && !padWord(second));
        keys[SDL_SCANCODE_RSHIFT] = true; /* the other Select key */
        padVBlank();
        CHECK(padWord(target) == 0x0100 && !padWord(other));
        keys[SDL_SCANCODE_RSHIFT] = false;
        padVBlank();
        CHECK(!padWord(first) && !padWord(second));
        keys[SDL_SCANCODE_BACKSPACE] = false;
        padVBlank();
        keys[SDL_SCANCODE_BACKSPACE] = true;
        padVBlank();
        CHECK(padWord(target) == 0x0100 && !padWord(other));
    }
    fixtureKeys = NULL;
    padVBlank();

    /* With Select deferred for shortcuts, a move is no tap on pad 1. */
    testSelectChord = true;
    fixtureKeys = keys;
    padVBlank();
    CHECK(!padWord(first) && !padWord(second));
    testPartyKeyboard = 1;
    padVBlank();
    CHECK(padKeyboardPort() == 1 && !padWord(first) && !padWord(second));
    fixtureKeys = NULL;
    padVBlank();
    CHECK(!padWord(first) && !padWord(second));
    testSelectChord = false;

    /* The arena can take over an already routed keyboard on a load. */
    padSetKeyboardPort(1);
    testPartyKeyboard = 0;
    padStateIo(&(XgState){.loading = 1});
    padVBlank();
    CHECK(padKeyboardPort() == 1);
    padSetKeyboardPort(0);
    padVBlank();
    CHECK(padKeyboardPort() == 0);
    return 0;
}

/* The intro can start or end in the middle of a hold. A button down
 * behind the shatter cannot modify a fresh command in the fight. */
static int fightShortcuts(const uint8_t* first) {
    bool keys[SDL_SCANCODE_COUNT] = {0};
    fixtureKeys = keys;
    static const struct { SDL_Scancode key; unsigned bit; } partners[] = {
        {SDL_SCANCODE_C, 0x20}, {SDL_SCANCODE_S, 0x10}, {SDL_SCANCODE_Z, 0x80},
        {SDL_SCANCODE_X, 0x40}, {SDL_SCANCODE_3, 2}, {SDL_SCANCODE_1, 1},
        {SDL_SCANCODE_Q, 4}, {SDL_SCANCODE_E, 8}, {SDL_SCANCODE_UP, 0x1000},
    };
    int failures = 0;
    for (unsigned options = 0; options < 32; options++) {
        testRewind = options & 1;
        testBattleSpeed = options & 2;
        photoModeSet(!!(options & 4));
        swapControl = options & 8 ? 0x110 : 0;
        testSelectChord = options & 16;
        for (size_t i = 0; i < SDL_arraysize(partners); i++) {
            SDL_Scancode key = partners[i].key;
            unsigned button = partners[i].bit;
            int photos = photoRequests;
            for (int before = 0; before <= 1; before++) {
                keys[SDL_SCANCODE_BACKSPACE] = true;
                if (before) padVBlank();
                intro = 1;
                if (before) keys[key] = true; /* both down behind the shatter */
                padVBlank();
                CHECK(!padWord(first) && !swapTaken && photos == photoRequests);
                if (before) {
                    keys[key] = false;
                    padVBlank();
                }
                intro = 0;
                keys[key] = true;
                padVBlank();
                EXPECTF(padWord(first) == pcPadRegionalButtons(button) && photos == photoRequests &&
                        !swapTaken && (!testBattleSpeed || button != 2 || speedButtons == 2) &&
                        (!testSelectChord || !(button & 12) || shortcutButtons == button),
                        "options %02x, first command %04x, got %04x, photos %d, swap %04x, speed %04x, state %04x",
                        options, button, padWord(first), photoRequests - photos, swapTaken, speedButtons, shortcutButtons);
                keys[before ? SDL_SCANCODE_BACKSPACE : key] = false;
                padVBlank();
                CHECK(padWord(first) == (before ? pcPadRegionalButtons(button) : 0));
                keys[SDL_SCANCODE_BACKSPACE] = keys[key] = false;
                for (int n = 0; n < 8; n++) {
                    padVBlank();
                    CHECK(!padWord(first));
                }
            }
        }
    }
    /* After release, the same shortcut must work again. */
    int photos = photoRequests;
    keys[SDL_SCANCODE_BACKSPACE] = keys[SDL_SCANCODE_C] = true;
    padVBlank();
    CHECK(!padWord(first) && photoRequests == photos + 1);
    keys[SDL_SCANCODE_BACKSPACE] = keys[SDL_SCANCODE_C] = false;
    padVBlank();
    testRewind = testBattleSpeed = testSelectChord = false;
    swapControl = 0;
    photoModeSet(0);
    fixtureKeys = NULL;
    return failures;
}

static bool stickAt(int port, unsigned directions, float x, float y) {
    float sx, sy;
    return pcPadStick(port, directions, &sx, &sy) && sx >= -1 && sx <= 1 && sy >= -1 && sy <= 1 &&
           SDL_fabsf(sx - x) < 0.0001f && SDL_fabsf(sy - y) < 0.0001f;
}

static int scriptStick(const char* dir) {
    char path[1200];
    const struct { const char* name; const char* rows; } scripts[] = {
        {"XG_PAD_SCRIPT", "1 stick .75 -.25# right\n2 stick 0\n2 stick -1 0 junk\n2 stick -2 0\n"
                          "2 stick nan 0\n2 stick 0 inf\n2 stick 0-1\n2 stick0 -1\n"
                          "4 stick 0 -1\n6 stick 0 0\n8 stick .4 .4\n"},
        {"XG_PAD_SCRIPT2", "0 0040\n1 stick -.8 .3 # left\n3 0080\n4 1080\n4 stick 0 -1\n"
                           "6 0000\n8 stick -.4 .4\n"},
        {"XG_SLOWDOWN_PAD", "0 0008\n1 stick 1 0\n"}
    };
    for (size_t i = 0; i < SDL_arraysize(scripts); i++) {
        snprintf(path, sizeof(path), "%s/%s.pad", dir, scripts[i].name);
        FILE* f = fopen(path, "w");
        CHECK(f && fputs(scripts[i].rows, f) >= 0 && fclose(f) == 0);
        CHECK(testSetEnv(scripts[i].name, path) == 0);
    }
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    padInit();
    uint8_t first[4], second[4];
    InitPAD(first, sizeof(first), second, sizeof(second));
    StartPAD();
    const bool keys[SDL_SCANCODE_COUNT] = {[SDL_SCANCODE_DOWN] = true};
    fixtureKeys = keys; /* even before the first stick line, no live input */
    float x, y;
    padVBlank();
    CHECK(padWord(first) == 0 && padWord(second) == pcPadRegionalButtons(0x0040));
    for (testVSyncCount = 1; testVSyncCount <= 3; testVSyncCount++) {
        padVBlank();
        CHECK(padWord(first) == 0x2000 && stickAt(0, 0x2000, .75f, -.25f));
        CHECK(padWord(second) == pcPadRegionalButtons(testVSyncCount == 3 ? 0x8080 : 0x8040));
        CHECK(stickAt(1, 0x8000, -.8f, .3f));
    }
    padVBlank();
    CHECK(padWord(first) == 0x1000 && stickAt(0, 0x1000, 0, -1));
    CHECK(padWord(second) == pcPadRegionalButtons(0x1080) && !pcPadStick(1, 0x1000, &x, &y));
    testVSyncCount = 8;
    padVBlank();
    CHECK(!padWord(first) && !padWord(second));
    stickWalk = 1;
    padVBlank();
    CHECK(padWord(first) == 0x6000 && stickAt(0, 0x6000, .4f, .4f));
    CHECK(padWord(second) == 0xc000 && stickAt(1, 0xc000, -.4f, .4f));

    testVSyncCount = 2;
    padStateIo(&(XgState){.loading = 1});
    CHECK(!pcPadStick(0, 0x6000, &x, &y) && !pcPadStick(1, 0xc000, &x, &y));
    padVBlank(); /* scripts resume on the restored clock */
    CHECK(padWord(first) == 0x2000 && stickAt(0, 0x2000, .75f, -.25f));
    CHECK(padWord(second) == pcPadRegionalButtons(0x8040) && stickAt(1, 0x8000, -.8f, .3f));
    testVSyncCount = 0; /* before both sticks, even without a load */
    padVBlank();
    CHECK(!padWord(first) && padWord(second) == pcPadRegionalButtons(0x0040));
    fixtureReplay = 1;
    CHECK(!pcPadStick(0, 0x2000, &x, &y) && !pcPadStick(1, 0x8000, &x, &y));
    testVSyncCount = 8;
    padVBlank();
    CHECK(padWord(first) == 8 && !padWord(second));
    CHECK(!pcPadStick(0, 0x2000, &x, &y) && !pcPadStick(1, 0x8000, &x, &y));
    /* Until a fight appears, both pads are neutral. A hold across the first
     * picture isn't a fresh press, even if the game was restored mid-intro. */
    fixtureReplay = 0;
    intro = 1;
    testVSyncCount = 2;
    padVBlank();
    CHECK(!padWord(first) && !padWord(second));
    CHECK(!pcPadStick(0, 0x2000, &x, &y) && !pcPadStick(1, 0x8000, &x, &y));
    uint8_t saved[128];
    XgState state = {.bytes = saved, .capacity = sizeof(saved)};
    padStateIo(&state);
    state.capacity = state.cursor;
    intro = 0;
    testVSyncCount = 6;
    padVBlank();
    testVSyncCount = 2;
    padVBlank();
    CHECK(padWord(first) == 0x2000 && padWord(second) == pcPadRegionalButtons(0x8040));
    CHECK(restorePad(&state));
    padVBlank();
    CHECK(!padWord(first) && !padWord(second));
    CHECK(!pcPadStick(0, 0x2000, &x, &y) && !pcPadStick(1, 0x8000, &x, &y));

    online = intro = 1;
    netRemote = 0x0080;
    padVBlank();
    CHECK(netLocal == pcPadRegionalButtons(0xa040)); /* exchange BEFORE blanking */
    CHECK(!padWord(first) && !padWord(second));
    intro = 0;
    netRemote = 0x00c0;
    padVBlank();
    CHECK(!padWord(first) && padWord(second) == 0x0040); /* a new button still works */
    testVSyncCount = 6;
    netRemote = 0;
    padVBlank();
    testVSyncCount = 2;
    netRemote = 0x0080;
    padVBlank();
    CHECK(padWord(first) == pcPadRegionalButtons(0xa040) && padWord(second) == 0x0080);
    fixtureKeys = NULL;
    SDL_Quit();
    printf("pad script stick: %d checks passed\n", checks);
    return 0;
}

static bool pushStick(SDL_Joystick* j, int x, int y) {
    if (!SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, x) ||
        !SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTY, y)) return false;
    SDL_UpdateJoysticks();
    return true;
}

static int stickSources(SDL_Joystick* j, const uint8_t* first) {
    /* Press the same direction twice. The merged word cannot tell. */
    float x, y;
    CHECK(pushStick(j, 0, 26000));
    CHECK(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true));
    SDL_UpdateJoysticks();
    padVBlank();
    CHECK(padWord(first) == 0x4000 && !pcPadStick(0, 0x4000, &x, &y));
    CHECK(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false));
    SDL_UpdateJoysticks();
    const bool keys[SDL_SCANCODE_COUNT] = {[SDL_SCANCODE_DOWN] = true};
    fixtureKeys = keys;
    padVBlank();
    CHECK(padWord(first) == 0x4000 && !pcPadStick(0, 0x4000, &x, &y));
    fixtureKeys = NULL;
    SDL_Event wheel = {.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .y = -1}};
    CHECK(SDL_PushEvent(&wheel));
    padVBlank();
    CHECK(padWord(first) == 0x4000 && !pcPadStick(0, 0x4000, &x, &y));
    neutral(j);
    for (int i = 0; i < 8; i++) padVBlank();

    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_InitSubSystem(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("left stick", 1280, 720, SDL_WINDOW_HIDDEN);
    CHECK(window);
    settingsPin("touch_pad", "on");
    settingsPin("touch_pad_layout", "sticks");
    CHECK(pushStick(j, 0, 26000));
    for (int i = 0; i < 2; i++) {
        int kind = i ? TOUCH_STICK_LEFT : TOUCH_DPAD;
        SDL_FPoint p;
        CHECK(touchCentre(window, kind, &p) && pushFinger(window, SDL_EVENT_FINGER_DOWN, kind));
        SDL_Event move = {.tfinger = {.type = SDL_EVENT_FINGER_MOTION, .windowID = SDL_GetWindowID(window),
            .touchID = 1, .fingerID = 1, .x = p.x, .y = p.y + .15f}};
        CHECK(SDL_PushEvent(&move));
        padVBlank();
        CHECK(padWord(first) == 0x4000 && !pcPadStick(0, 0x4000, &x, &y));
        if (i) {
            neutral(j);
            padVBlank();
            CHECK(padWord(first) == 0x4000 && stickAt(0, 0x4000, 0, 1));
        }
        CHECK(pushFinger(window, SDL_EVENT_FINGER_UP, kind));
    }
    padVBlank();
    CHECK(!padWord(first));
    settingsUnpinAll();
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

static int roundZone(SDL_Joystick* one, SDL_Joystick* two, const uint8_t* first, const uint8_t* second,
                     const char* path) {
    float x, y;
    SDL_JoystickID id = SDL_GetJoystickID(one);
    neutral(one);
    neutral(two);
    for (int i = 0; i < 8; i++) padVBlank();
    CHECK(pushStick(one, 13312, 13312));
    testVSyncCount = 42;
    padVBlank();
    CHECK(!padWord(first) && !pcPadStick(0, 0x6000, &x, &y));
    pcPadTakePartyChangeInput();
    stickWalk = 1;
    testVSyncCount++;
    padVBlank();
    CHECK(padWord(first) == 0x6000 && stickAt(0, 0x6000, .40625f, .40625f));
    CHECK(!pcPadTakePartyChangeInput().buttons && !padRewindComboHeld());
    CHECK(!padMenuInput(false).down[1] && !padMenuInput(false).down[3]);
    CHECK(!padGamepadHeld(id, 1) && !padGamepadHeld(id, 3));
    FILE* log = fopen(path, "r");
    CHECK(log);
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), log)) {
        CHECK(strncmp(line, "vb 42 ", 6) != 0);
        if (!strcmp(line, "vb 43 6000 kbd=0000 pad=6000 mouse=0000\n")) found++;
    }
    CHECK(!ferror(log) && fclose(log) == 0 && found == 1);

    online = 1;
    CHECK(!pcPadStick(0, 0x6000, &x, &y));
    padVBlank();
    CHECK(!padWord(first) && !pcPadStick(0, 0x6000, &x, &y));
    online = 0;
    versus = PC_VERSUS_IN;
    padVBlank();
    CHECK(!padWord(first));
    versus = PC_VERSUS_IDLE;
    arena = PC_ARENA_IN;
    padVBlank();
    CHECK(!padWord(first));
    arena = PC_ARENA_IDLE;
    match = 1;
    padVBlank();
    CHECK(!padWord(first));
    match = 0;
    stickWalk = 2;
    CHECK(pushStick(two, -16000, 4500)); /* nearest is Left alone */
    padVBlank();
    CHECK(padProfileDevice(0) == id && padWord(first) == 0x6000 && padWord(second) == 0x8000);
    CHECK(stickAt(1, 0x8000, -16000 / 32768.0f, 4500 / 32768.0f));
    neutral(two);
    padSelectProfile(0);
    padSetStickDeadzone(60);
    padVBlank();
    CHECK(!padWord(first));
    padSetStickDeadzone(50);
    CHECK(pushStick(one, 17000, 15000));
    padVBlank();
    CHECK(padWord(first) == 0x2000); /* the axis already pressed Right */

    /* Let go of the camera first. Its next push works while the left
     * stick still waits, even if the latter crosses the axis threshold. */
    pcPadTakePartyChangeInput();
    CHECK(pushStick(one, 13312, 13312));
    CHECK(SDL_SetJoystickVirtualAxis(one, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraQuietAfterMenu() && !padWord(first) && !pcPadStick(0, 0x6000, &x, &y));
    CHECK(SDL_SetJoystickVirtualAxis(one, SDL_GAMEPAD_AXIS_RIGHTX, 0));
    CHECK(cameraSample(0, 0, 0, 0) && !padWord(first));
    CHECK(SDL_SetJoystickVirtualAxis(one, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(cameraSample(1, 0, 0, 0) && !padWord(first));
    CHECK(pushStick(one, 20000, 0));
    CHECK(cameraSample(1, 0, 0, 0) && !padWord(first) && !pcPadStick(0, 0x2000, &x, &y));
    CHECK(pushStick(one, 0, 0) && cameraSample(1, 0, 0, 0));
    CHECK(pushStick(one, 13312, 13312) && cameraSample(1, 0, 0, 0) && padWord(first) == 0x6000);
    /* Now let go of the left stick first. */
    CHECK(cameraQuietAfterMenu() && !padWord(first));
    CHECK(pushStick(one, 0, 0) && cameraSample(0, 0, 0, 0));
    CHECK(pushStick(one, 13312, 13312) && cameraSample(0, 0, 0, 0));
    CHECK(padWord(first) == 0x6000 && stickAt(0, 0x6000, .40625f, .40625f));

    /* A waiting stick crosses an axis and takes port 1. Its wait moves
     * with it, and the previous controller's position cannot answer for it. */
    neutral(one);
    CHECK(pushStick(two, -13312, -13312));
    testMenuClosed = 1;
    padVBlank();
    CHECK(!padWord(second));
    CHECK(pushStick(one, 20000, 0));
    padVBlank();
    CHECK(stickAt(0, 0x2000, 20000 / 32768.0f, 0) && !padWord(second));
    CHECK(pushStick(two, -20000, 0));
    padVBlank();
    CHECK(padProfileDevice(1) == id && !padWord(first) && padWord(second) == 0x2000);
    CHECK(!pcPadStick(0, 0x2000, &x, &y) && !pcPadStick(0, 0x8000, &x, &y));
    CHECK(stickAt(1, 0x2000, 20000 / 32768.0f, 0));
    return 0;
}

static int stickTest(const char* dir, SDL_Joystick* pj, SDL_Joystick* xj) {
    enum { UP = 0x1000, RIGHT = 0x2000, DOWN = 0x4000, LEFT = 0x8000 };
    char path[1200];
    snprintf(path, sizeof(path), "%s/pad.log", dir);
    settingsSet("pad_log", path);
    settingsSet("mouse_game", "1");
    CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
    uint8_t first[4], second[4];
    InitPAD(first, sizeof(first), second, sizeof(second));
    StartPAD();
    padVBlank();
    float x, y;
    CHECK(!pcPadStick(-1, RIGHT, &x, &y) && !pcPadStick(2, RIGHT, &x, &y) && !pcPadStick(0, 0, &x, &y));
    const struct { int x, y; unsigned bits; } pushes[] = {
        {32767, 0, RIGHT}, {30273, 12539, RIGHT}, {23170, 23170, RIGHT | DOWN}, {12539, 30273, DOWN},
        {0, 32767, DOWN}, {-12539, 30273, DOWN}, {-23170, 23170, DOWN | LEFT}, {-30273, 12539, LEFT},
        {-32768, 0, LEFT}, {-30273, -12539, LEFT}, {-23170, -23170, LEFT | UP}, {-12539, -30273, UP},
        {0, -32768, UP}, {12539, -30273, UP}, {23170, -23170, UP | RIGHT}, {30273, -12539, RIGHT}
    };
    for (size_t i = 0; i < SDL_arraysize(pushes); i++) {
        CHECK(pushStick(pj, pushes[i].x, pushes[i].y));
        padVBlank();
        CHECK(padWord(first) == pushes[i].bits);
        CHECK(stickAt(0, pushes[i].bits, pushes[i].x / 32768.0f, pushes[i].y / 32768.0f));
    }
    CHECK(pushStick(pj, 22000, 0));
    padVBlank();
    neutral(pj);
    for (int i = 0; i < 7; i++) padVBlank();
    CHECK(stickAt(0, RIGHT, 22000 / 32768.0f, 0));
    padVBlank();
    CHECK(!pcPadStick(0, RIGHT, &x, &y));
    pcPadTakePartyChangeInput();
    CHECK(pushStick(pj, 30000, 0));
    padVBlank();
    CHECK(pushStick(pj, 0, -30000));
    padVBlank();
    unsigned both = pcPadTakePartyChangeInput().buttons;
    CHECK(both == (RIGHT | UP) && !pcPadStick(0, both, &x, &y));
    CHECK(stickAt(0, RIGHT, 30000 / 32768.0f, 0));
    CHECK(!stickSources(pj, first));

    testPad2Playing = 1;
    intro = 1;
    pcPadTakePartyChangeInput();
    CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_SOUTH, true));
    CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 32767));
    CHECK(pushStick(pj, -25000, 0) && pushStick(xj, 0, 22000));
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(!padWord(first) && !padWord(second));
    CHECK(!pcPadStick(0, LEFT, &x, &y) && !pcPadStick(1, DOWN, &x, &y));
    intro = 0;
    CHECK(cameraSample(0, 0, 0, 0));
    CHECK(!padWord(first) && !padWord(second));
    neutral(pj);
    neutral(xj);
    padVBlank();
    CHECK(pushStick(pj, -25000, 0) && pushStick(xj, 0, 22000));
    padVBlank();
    CHECK(padWord(first) == LEFT && padWord(second) == DOWN && stickAt(1, DOWN, 0, 22000 / 32768.0f));
    testPad2Playing = 0;
    CHECK(pushStick(xj, 0, -26000));
    padVBlank();
    CHECK(padProfileDevice(0) == SDL_GetJoystickID(xj));
    CHECK(padWord(first) == UP && stickAt(0, UP, 0, -26000 / 32768.0f));
    CHECK(padWord(second) == LEFT && stickAt(1, LEFT, -25000 / 32768.0f, 0));
    padSelectProfile(0);
    padSetStickDpad(0);
    CHECK(!pcPadStick(0, UP, &x, &y) && pcPadStick(1, LEFT, &x, &y));
    padVBlank();
    CHECK(!padWord(first) && !pcPadStick(0, UP, &x, &y));
    padSetStickDpad(1);
    padVBlank();
    CHECK(padWord(first) == UP && pcPadStick(0, UP, &x, &y));
    for (int load = 0; load <= 1; load++) {
        if (load) {
            padStateIo(&(XgState){.loading = 1});
            CHECK(!pcPadStick(0, UP, &x, &y) && !pcPadStick(1, LEFT, &x, &y));
        } else {
            testMenuClosed = 1;
        }
        for (int i = 0; i < 3; i++) {
            padVBlank();
            CHECK(!padWord(first) && !padWord(second));
            CHECK(!pcPadStick(0, UP, &x, &y) && !pcPadStick(1, LEFT, &x, &y));
        }
        neutral(pj);
        neutral(xj);
        padVBlank();
        CHECK(pushStick(xj, 0, -26000) && pushStick(pj, -25000, 0));
        padVBlank();
        CHECK(padWord(first) == UP && stickAt(0, UP, 0, -26000 / 32768.0f));
        CHECK(padWord(second) == LEFT && stickAt(1, LEFT, -25000 / 32768.0f, 0));
    }
    CHECK(!roundZone(xj, pj, first, second, path));
    SDL_Quit();
    printf("pad stick: %d checks passed\n", checks);
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/settings.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (argc == 4) {
        const bool write = strcmp(argv[2], "keyboard-persist-write") == 0;
        if (!write && strcmp(argv[2], "keyboard-persist-read") != 0) return 2;
        if (strcmp(argv[3], "transfer") == 0) return keyboardTransfer(write, path);
        if (strcmp(argv[3], "keypad-comma-lowercase") == 0) return keyboardTypedKeypadComma(write);
        const char* keypadPrefix = "keypad-comma-";
        const bool keypad = strncmp(argv[3], keypadPrefix, strlen(keypadPrefix)) == 0;
        const char* list = argv[3] + (keypad ? strlen(keypadPrefix) : 0);
        const bool pair = strcmp(list, "pair") == 0;
        if (!pair && strcmp(list, "single") != 0) return 2;
        return keyboardPersist(write, pair, keypad);
    }
    if (strcmp(argv[2], "touch-restore") == 0) return touchRestore();
    if (strcmp(argv[2], "touch-sampling") == 0) return touchSampling(argv[1]);
    if (strcmp(argv[2], "script-stick") == 0) return scriptStick(argv[1]);
    if (strcmp(argv[2], "field-camera") == 0) return fieldCamera();
    if (strcmp(argv[2], "mouse-wheel") == 0) return mouseWheel();
    if (strcmp(argv[2], "mouse-field-exit") == 0) return mouseFieldExit();
    if (strcmp(argv[2], "mouse-stale-wait") == 0) return mouseStaleWait();
    if (strcmp(argv[2], "mouse-drag-threshold") == 0) return mouseDragThreshold();
    if (strcmp(argv[2], "mouse-world-drag") == 0) return mouseWorldDrag();
    if (strcmp(argv[2], "mouse-battle-confirm") == 0) return mouseBattleConfirm();
    if (strcmp(argv[2], "mouse-confirm-timeout") == 0) return mouseConfirmTimeout();
    if (strcmp(argv[2], "mouse-state-load") == 0) return mouseStateLoad();
    if (strcmp(argv[2], "keyboard") == 0) {
        CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_PAD_BACKGROUND"));
        CHECK(settingsGet("pad_background") == NULL);
        CHECK(padBackgroundInput() == 0);

        padSetBackgroundInput(2);
        CHECK(padBackgroundInput() == 1);
        const char* backgroundHint = SDL_GetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
        CHECK(backgroundHint != NULL && strcmp(backgroundHint, "1") == 0);
        CHECK(savedBackgroundInput(path, "1"));

        padSetBackgroundInput(0);
        CHECK(padBackgroundInput() == 0);
        backgroundHint = SDL_GetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
        CHECK(backgroundHint != NULL && strcmp(backgroundHint, "0") == 0);
        CHECK(savedBackgroundInput(path, "0"));

        const struct {
            bool backspace;
            bool rightShift;
            Uint16 buttons;
        } samples[] = {
            {false, false, 0x0000},
            {true,  false, 0x0100},
            {true,  true,  0x0100},
            {false, true,  0x0100},
            {false, false, 0x0000},
            {false, true,  0x0100},
            {true,  true,  0x0100},
            {true,  false, 0x0100},
            {false, false, 0x0000},
        };
        bool keys[SDL_SCANCODE_COUNT] = {0};
        for (size_t i = 0; i < SDL_arraysize(samples); i++) {
            keys[SDL_SCANCODE_BACKSPACE] = samples[i].backspace;
            keys[SDL_SCANCODE_RSHIFT] = samples[i].rightShift;
            Uint16 buttons = padKeyboardButtons(keys);
            if (buttons != samples[i].buttons) {
                fprintf(stderr, "keyboard sample %zu: expected 0x%04x, got 0x%04x\n",
                        i + 1, (unsigned)samples[i].buttons, (unsigned)buttons);
            }
            CHECK(buttons == samples[i].buttons);
        }
        /* Assigning Select's first key to its own second slot keeps Backspace alone. */
        padSetKey(13, 1, SDL_SCANCODE_BACKSPACE);
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE && padKey(13, 1) == SDL_SCANCODE_UNKNOWN);

        const bool heldKeys[SDL_SCANCODE_COUNT] = { [SDL_SCANCODE_V] = true };
        padSetKey(4, 0, SDL_SCANCODE_V);
        CHECK(padKeyboardButtons(heldKeys) == 0x0040);
        padSetKey(5, 0, SDL_SCANCODE_V);
        CHECK(padKeyboardButtons(heldKeys) == 0x0020);

        /* The Battle arena's keyboard route. Up waits for release on each
         * change, then reaches only the port it is routed to. */
        CHECK(padKey(0, 0) == SDL_SCANCODE_UP);
        static bool liveKeys[SDL_SCANCODE_COUNT];
        liveKeys[SDL_SCANCODE_UP] = true;
        fixtureKeys = liveKeys;
        const struct {
            int route;
            uint8_t port1[4];
            int connected2;
            uint8_t port2[4];
        } routes[] = {
            {0, {0x00, 0x41, 0xef, 0xff}, 0, {0xff}},
            {1, {0x00, 0x41, 0xff, 0xff}, 1, {0x00, 0x41, 0xef, 0xff}},
            {0, {0x00, 0x41, 0xef, 0xff}, 0, {0xff}},
        };
        uint8_t first[8], second[8];
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        for (size_t i = 0; i < SDL_arraysize(routes); i++) {
            padSetKeyboardPort(routes[i].route);
            if (i != 0) {
                padVBlank();
                CHECK(!padWord(first) && (routes[i].connected2 ? !padWord(second) : second[0] == 0xff));
                liveKeys[SDL_SCANCODE_UP] = false;
                padVBlank();
                liveKeys[SDL_SCANCODE_UP] = true;
            }
            memset(first, 0x5a, sizeof(first)); /* each sample writes a fresh packet */
            memset(second, 0x5a, sizeof(second));
            padVBlank();
            printf("route %d sample %zu: port 1 %02x %02x %02x %02x, port 2 %02x %02x %02x %02x\n",
                   routes[i].route, i + 1, first[0], first[1], first[2], first[3], second[0], second[1],
                   second[2], second[3]);
            CHECK(padKeyboardPort() == routes[i].route);
            CHECK(memcmp(first, routes[i].port1, 4) == 0);
            /* a disconnected port has only its status byte */
            CHECK(memcmp(second, routes[i].port2, routes[i].connected2 ? 4 : 1) == 0);
        }
        padSetKeyboardPort(0);
        CHECK(!fullscreenInputs(first));
        CHECK(!photoInputs(first));
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        liveKeys[SDL_SCANCODE_UP] = false;
        fixtureKeys = NULL;

        /* button_symbols Keyboard: the face buttons' prompts are keycaps of their keys (here Circle has V, above),
         * the shoulders the game's own; a key's label is its one character, an arrow or two letters. */
        padSetButtonSymbols(PAD_SYMBOLS_KEYBOARD);
        CHECK(padButtonSymbols() == PAD_SYMBOLS_KEYBOARD && setting("button_symbols", "4"));
        CHECK(pcPadPromptGlyph(0) == PAD_GLYPH_KEY_CIRCLE && pcPadPromptGlyph(1) == PAD_GLYPH_KEY_CROSS);
        CHECK(pcPadPromptGlyph(4) == PAD_GLYPH_L1 && pcPadDialogSlot(0) < 0);
        CHECK(pcPadDialogText(0)[0] == 0xff && pcPadDialogText(0)[1] == 0x80 + PAD_GLYPH_KEY_CIRCLE);
        const unsigned char* base = pcPadDialogText(0) - PAD_GLYPH_KEY_CIRCLE * 3;
        for (int g = 0; g < PAD_GLYPH_COUNT; g++) {
            CHECK(base[g * 3] == 0xff && base[g * 3 + 1] == 0x80 + g && base[g * 3 + 2] == 0);
        }
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == 'V' && pcPadKeyLabel(PAD_GLYPH_KEY_TRIANGLE) == 'S');
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_SQUARE) == 'Z' && pcPadKeyLabel(PAD_GLYPH_A) == 0);
        padSetKey(5, 0, SDL_SCANCODE_KP_ENTER);
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == ('E' | 'N' << 7));
        padSetKey(5, 0, SDL_SCANCODE_SPACE);
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == ('S' | 'P' << 7));
        padSetKey(5, 0, SDL_SCANCODE_KP_5);
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == '5');
        padSetKey(5, 0, SDL_SCANCODE_PAGEDOWN);
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == ('P' | 'D' << 7));
        padSetKey(0, 0, SDL_SCANCODE_UNKNOWN);
        padSetKey(5, 0, SDL_SCANCODE_UP);
        CHECK(pcPadKeyLabel(PAD_GLYPH_KEY_CIRCLE) == '^');
        int positions[4];
        pcPadAttackPositions(positions);
        CHECK(positions[0] == 0 && positions[1] == 1 && positions[2] == 2 && positions[3] == 3);
        /* The keycap in the dialogue: the label cut out of the ink, as the disc's letters. */
        unsigned short pixels[13 * 5] = {0};
        pcPadPrintGlyph(pixels, 5, 0, PAD_GLYPH_KEY_CIRCLE);
        for (int y = 0; y < 12; ++y) for (int x = 0; x < 12; ++x)
            CHECK(((pixels[y * 5 + x / 4] >> ((x % 4) * 4)) & 3) == promptKeyIndex('^', x, y));
        CHECK(promptKeyIndex('^', 5, 3) == 2 && promptKeyIndex('^', 5, 6) == 1 && promptKeyIndex('^', 0, 0) == 0);
        CHECK(promptTexel(0x8000 | 'X', 5, 5) == (0x8000 | 0x1084) && promptTexel(0x8000 | 'X', 5, 1) == (0x8000 | 0x7bde));
        CHECK(promptTexel(0x8000 | 'X', 0, 0) == 0 && promptTexel(0x8000 | 'X', 5, 10) == (0x8000 | 0x3dce));
        padSetButtonSymbols(PAD_SYMBOLS_AUTO);
        printf("pad keyboard (%s): %d checks passed\n", argv[2], checks);
        return 0;
    }
    const bool script2 = strcmp(argv[2], "script2") == 0;
    const bool scriptPort2Only = strcmp(argv[2], "script-port2-only") == 0;
    const bool scriptDelayed = strcmp(argv[2], "script-delayed") == 0;
    const bool scriptReplay = strcmp(argv[2], "script-replay") == 0;
    const bool scriptHotkeys = strcmp(argv[2], "script-hotkeys") == 0;
    const bool scriptComment = strcmp(argv[2], "script-comment") == 0;
    const bool scriptMalformedMask = strcmp(argv[2], "script-malformed-mask") == 0;
    const bool scriptEmpty = strcmp(argv[2], "script-empty") == 0;
    const bool scriptEofComplete = strcmp(argv[2], "script-eof-complete") == 0;
    const bool scriptEofIncomplete = strcmp(argv[2], "script-eof-incomplete") == 0;
    const bool stateRestore = strcmp(argv[2], "state-restore") == 0;
    const bool logStateRestore = strcmp(argv[2], "log-state-restore") == 0;
    const bool logFirstPoll = strcmp(argv[2], "log-first-poll") == 0;
    if (scriptPort2Only || logFirstPoll) {
        CHECK(SDL_unsetenv_unsafe("XG_PAD_SCRIPT") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN_PAD") == 0);
        if (logFirstPoll) CHECK(SDL_unsetenv_unsafe("XG_PAD_SCRIPT2") == 0);
    } else if (strncmp(argv[2], "script", 6) == 0 || stateRestore || logStateRestore) {
        snprintf(path, sizeof(path), "%s/input.pad", argv[1]);
        FILE* f = fopen(path, "w");
        const char* rows = "0 0080\n2 0000\n3 0040\n4 1020\n8 2000\n";
        if (script2)
            rows = "0 0080\n3 0040\n7 0080\n8 0040\n10 0010\n11 0020\n12 0001\n15 0004\n16 0120\n";
        if (scriptDelayed || stateRestore)
            rows = "0 0080\n";
        if (logStateRestore)
            rows = "0 0080\n5 0040\n";
        if (scriptReplay)
            rows = "0 0080\n2 0100\n5 1020\n8 2000\n";
        if (scriptHotkeys)
            rows = "3 key F7\n5 key Shift+F8\n7 key F7#save\n9 key Shift+F8#undo\n10 key Ctrl+T\n";
        if (scriptMalformedMask)
            rows = "0 0080\n2 0040junk\n3 0020 # comment\n";
        if (scriptEmpty) {
            rows = "";
            CHECK(SDL_unsetenv_unsafe("XG_PAD_SCRIPT2") == 0);
            CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN_PAD") == 0);
        }
        if (scriptEofComplete)
            rows = "0 0080\n3 0040";
        if (scriptEofIncomplete)
            rows = "0 0080\n3";
        CHECK(f != NULL);
        if (scriptComment) {
            /* The apparent row starts just beyond the 255-byte row limit. */
            CHECK(fprintf(f, "0 0080\n2 0000\n#%254s 3 0040\n4 1020\n8 2000\n", "") > 0);
        } else {
            CHECK(fputs(rows, f) >= 0);
        }
        if (scriptMalformedMask) {
            const char extra[] = "4 0040\0junk\n5 0080\n6 0010\0junk";
            CHECK(fwrite(extra, 1, sizeof(extra) - 1, f) == sizeof(extra) - 1);
        }
        CHECK(fclose(f) == 0);
        CHECK(testSetEnv("XG_PAD_SCRIPT", path) == 0);
    }
    if (script2 || scriptPort2Only || scriptDelayed || scriptReplay || stateRestore) {
        /* port 2 from its own script (the Battle arena's player 2) */
        snprintf(path, sizeof(path), "%s/input2.pad", argv[1]);
        FILE* f = fopen(path, "w");
        const char* rows = scriptDelayed ? "5 1020\n"
                                       : "0 1020\n6 0800\n8 0000\n9 0100\n13 0008\n14 0002\n";
        if (scriptPort2Only)
            rows = "3 0020\n";
        if (scriptReplay)
            rows = "0 0800\n5 0200\n";
        if (stateRestore)
            rows = "0 1020\n";
        CHECK(f != NULL && fputs(rows, f) >= 0 && fclose(f) == 0);
        CHECK(testSetEnv("XG_PAD_SCRIPT2", path) == 0);
    }
    const bool replayMissed = strcmp(argv[2], "replay-missed") == 0;
    if (replayMissed || scriptReplay) {
        /* the reference run's pad (XG_SLOWDOWN_PAD), read on the log's vblanks */
        snprintf(path, sizeof(path), "%s/replay.pad", argv[1]);
        FILE* f = fopen(path, "w");
        const char* rows = scriptReplay ? "10 0040\n13 0010\n" : "0 0040\n4 0010\n";
        CHECK(f != NULL && fputs(rows, f) >= 0 && fclose(f) == 0);
        testSetEnv("XG_SLOWDOWN_PAD", path);
    }
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES, "", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,
                            "0xc0de/0x0001,0xc0de/0x0002", SDL_HINT_OVERRIDE);
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    if (logStateRestore || logFirstPoll) {
        snprintf(path, sizeof(path), "%s/pad.log", argv[1]);
        CHECK(testSetEnv("XG_PAD_LOG", path) == 0);
        padInit();
    }
    if (logFirstPoll) {
        uint8_t first[8];
        InitPAD(first, sizeof(first), NULL, 0);
        StartPAD();
        testVSyncCount = 7;
        /* A whole press and release between samples leaves the pad neutral. */
        SDL_Event event = { .key = { .type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_X, .down = true } };
        CHECK(SDL_PushEvent(&event));
        event.key.repeat = true;
        CHECK(SDL_PushEvent(&event));
        event.key.type = SDL_EVENT_KEY_UP;
        event.key.down = false;
        event.key.repeat = false;
        CHECK(SDL_PushEvent(&event));

        const char expected[] =
            "# xenogears pad log: key <vblank> <scancode> down|up[ repeat]; vb <vblank> <port1> kbd= pad= mouse=\n"
            "key 7 X down\n"
            "key 7 X down repeat\n"
            "key 7 X up\n"
            "vb 7 0000 kbd=0000 pad=0000 mouse=0000\n";
        for (; testVSyncCount <= 8; ++testVSyncCount) {
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0xff);
            /* The first poll flushes the whole log. The second adds nothing. */
            FILE* log = fopen(path, "r");
            CHECK(log != NULL);
            char actual[sizeof(expected)];
            CHECK(fread(actual, 1, sizeof(actual), log) == sizeof(expected) - 1);
            CHECK(feof(log) && !ferror(log));
            CHECK(memcmp(actual, expected, sizeof(expected) - 1) == 0);
            CHECK(fclose(log) == 0);
        }
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad log first poll: %d checks passed\n", checks);
        SDL_Quit(); return 0;
    }
    if (logStateRestore) {
        uint8_t first[8];
        InitPAD(first, sizeof(first), NULL, 0);
        StartPAD();
        testVSyncCount = 0;
        padVBlank();
        testVSyncCount = 5;
        padVBlank();

        /* Restore the clock before pad state. Only the first poll changes Cross back to Square. */
        testVSyncCount = 2;
        XgState state = {.loading = 1};
        padStateIo(&state);
        padVBlank();
        padVBlank();

        /* Read the flushed log in write order while the writer is still open. */
        FILE* log = fopen(path, "r");
        CHECK(log != NULL);
        const char* const prefixes[] = {"# xenogears pad log: ", "vb 0 0080 ", "vb 5 0040 ", "vb 2 0080 "};
        char line[256];
        for (size_t i = 0; i < SDL_arraysize(prefixes); i++) {
            CHECK(fgets(line, sizeof(line), log) != NULL);
            CHECK(strncmp(line, prefixes[i], strlen(prefixes[i])) == 0);
            CHECK(strchr(line, '\n') != NULL);
        }
        CHECK(fgetc(log) == EOF && !ferror(log));
        CHECK(fclose(log) == 0);
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad log state restore: %d checks passed\n", checks);
        SDL_Quit(); return 0;
    }
    if (scriptPort2Only) {
        /* Port 1 stays live before and during port 2's first scripted press. */
        CHECK(!SDL_HasGamepad());
        padInit();
        bool keys[SDL_SCANCODE_COUNT] = { [SDL_SCANCODE_UP] = true };
        fixtureKeys = keys;
        uint8_t first[8], second[8];
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        for (testVSyncCount = 2; testVSyncCount <= 3; ++testVSyncCount) {
            memset(first, 0x5a, sizeof(first));
            memset(second, 0x5a, sizeof(second));
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xef && first[3] == 0xff);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff);
            CHECK(second[3] == (testVSyncCount == 2 ? 0xff : 0xdf)); /* neutral, then Circle */
        }

        /* Load with Up held. Only live input waits for release, so Circle is still due at tick 3. */
        testVSyncCount = 2;
        XgState state = {.loading = 1};
        padStateIo(&state);
        for (; testVSyncCount <= 5; ++testVSyncCount) {
            keys[SDL_SCANCODE_UP] = testVSyncCount != 4;
            memset(first, 0x5a, sizeof(first));
            memset(second, 0x5a, sizeof(second));
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41);
            CHECK(first[2] == (testVSyncCount == 5 ? 0xef : 0xff) && first[3] == 0xff);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff);
            CHECK(second[3] == (testVSyncCount == 2 ? 0xff : 0xdf));
        }
        /* Even with a gamepad and a party request, the keyboard stays live
         * on port 1 beside the script on port 2. */
        SDL_JoystickID id = device("First gamepad", 0xc0de, 0x0001, "ps4");
        CHECK(id != 0);
        SDL_Joystick* j = SDL_OpenJoystick(id);
        CHECK(j != NULL);
        neutral(j);
        testPartyPlaying = testPartyKeyboard = 1;
        padVBlank();
        CHECK(padProfileDevice(0) == id && padKeyboardPort() == 0);
        CHECK(padWord(first) == 0x1000 && padWord(second) == 0x0020);
        SDL_CloseJoystick(j);
        CHECK(SDL_DetachVirtualJoystick(id));
        fixtureKeys = NULL;
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad port 2 script (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (scriptEmpty) {
        /* An open script with no rows leaves the keyboard in control. */
        CHECK(!SDL_HasGamepad());
        padInit();
        bool keys[SDL_SCANCODE_COUNT] = {0};
        fixtureKeys = keys;
        uint8_t first[8], second[8];
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        for (testVSyncCount = 0; testVSyncCount < 2; ++testVSyncCount) {
            bool up = testVSyncCount == 0;
            keys[SDL_SCANCODE_UP] = up;
            memset(first, 0x5a, sizeof(first));
            memset(second, 0x5a, sizeof(second));
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41);
            CHECK(first[2] == (up ? 0xef : 0xff) && first[3] == 0xff);
            CHECK(second[0] == 0xff);
        }
        fixtureKeys = NULL;
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad empty script (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (strcmp(argv[2], "replay-live") == 0) {
        snprintf(path, sizeof(path), "%s/replay.pad", argv[1]);
        FILE* f = fopen(path, "w");
        CHECK(f != NULL && fputs("10 0040\n", f) >= 0 && fclose(f) == 0);
        CHECK(testSetEnv("XG_SLOWDOWN_PAD", path) == 0);
        CHECK(!SDL_HasGamepad());
        padInit();

        const bool keys[SDL_SCANCODE_COUNT] = { [SDL_SCANCODE_UP] = true };
        const struct {
            int replay;
            uint8_t packet[4];
        } samples[] = {
            {0, {0x00, 0x41, 0xef, 0xff}},
            {1, {0x00, 0x41, 0xff, 0xbf}},
            {0, {0x00, 0x41, 0xef, 0xff}},
        };
        uint8_t first[8];
        fixtureKeys = keys;
        fixtureReplayOffset = 8; /* local tick 2 reads log row 10 */
        InitPAD(first, sizeof(first), NULL, 0);
        StartPAD();
        for (size_t i = 0; i < SDL_arraysize(samples); i++) {
            testVSyncCount = (uint32_t)i + 1;
            fixtureReplay = samples[i].replay;
            memset(first, 0x5a, sizeof(first));
            padVBlank();
            printf("replay %d sample %zu: port 1 %02x %02x %02x %02x\n",
                   fixtureReplay, i + 1, first[0], first[1], first[2], first[3]);
            CHECK(memcmp(first, samples[i].packet, sizeof(samples[i].packet)) == 0);
        }
        fixtureReplay = 0;
        fixtureReplayOffset = 0;
        fixtureKeys = NULL;
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad replay live (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    SDL_JoystickID ps = device("Polish PlayStation", 0xc0de, 0x0001, "ps4");
    SDL_JoystickID xbox = device("Polish Xbox", 0xc0de, 0x0002, "xboxone");
    CHECK(ps != 0 && xbox != 0);
    SDL_Joystick* pj = SDL_OpenJoystick(ps);
    SDL_Joystick* xj = SDL_OpenJoystick(xbox);
    CHECK(pj != NULL && xj != NULL);
    neutral(pj); neutral(xj);
    if (strcmp(argv[2], "ini") == 0) {
        /* Hand-written values for padInit's loaders: the PlayStation pad's
         * profile is keyed by its GUID (a virtual device has no serial). */
        char guid[33];
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ps), guid, sizeof(guid));
        snprintf(path, sizeof(path), "%s/settings.ini", argv[1]);
        FILE* f = fopen(path, "w");
        CHECK(f != NULL && fprintf(f, "key_cross=Space,none\nkey_select=none\n"
                                      "key_l3=F1,V\nkey_r3=Escape,F12\nkey_start=F13\n"
                                      "pad_l2=righttrigger\n"
                                      "pad_cross=none\npad_circle=bogus\npad_stick_deadzone=200\n"
                                      "pad_%s_stick_deadzone=-5\n", guid) > 0 && fclose(f) == 0);
    }
    padInit();
    if (strcmp(argv[2], "stick") == 0) return stickTest(argv[1], pj, xj);
    if (stateRestore) {
        enum { SAVED_TICK = 5, FIRST_SENTINEL = 0xa5, SECOND_SENTINEL = 0x5a };
        uint8_t first[8], second[8], replacement1[8], replacement2[8];
        uint8_t saved[64];
        XgState state = {.bytes = saved, .capacity = sizeof(saved)};

        StartPAD();
        InitPAD(first, sizeof(first), second, sizeof(second));
        testVSyncCount = SAVED_TICK;
        padStateIo(&state);

        ++testVSyncCount;
        StopPAD();
        /* A digital packet needs four bytes, so both saved lengths matter. */
        InitPAD(replacement1, 1, replacement2, 1);
        memset(first, 0xcc, sizeof(first));
        memset(second, 0xdd, sizeof(second));
        memset(replacement1, FIRST_SENTINEL, sizeof(replacement1));
        memset(replacement2, SECOND_SENTINEL, sizeof(replacement2));

        testVSyncCount = SAVED_TICK;
        state.loading = 1;
        state.capacity = state.cursor;
        state.cursor = 0;
        padStateIo(&state);
        CHECK(state.cursor == state.capacity);
        padVBlank();

        const uint8_t expected1[] = {0x00, 0x41, 0xff, 0x7f};
        const uint8_t expected2[] = {0x00, 0x41, 0xef, 0xdf};
        CHECK(memcmp(first, expected1, sizeof(expected1)) == 0);
        CHECK(memcmp(second, expected2, sizeof(expected2)) == 0);
        for (size_t i = 0; i < sizeof(replacement1); i++)
            CHECK(replacement1[i] == FIRST_SENTINEL);
        for (size_t i = 0; i < sizeof(replacement2); i++)
            CHECK(replacement2[i] == SECOND_SENTINEL);
        printf("pad state restore (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (scriptHotkeys) {
        for (testVSyncCount = 0; testVSyncCount < 3; ++testVSyncCount) {
            padVBlank();
            CHECK(saveRequests == 0 && loadRequests == 0);
        }
        for (int poll = 0; poll < 2; ++poll) {
            padVBlank();
            CHECK(saveRequests == 1 && lastSaveSlot == FIXTURE_STATE_SLOT);
            CHECK(loadRequests == 0);
        }
        testVSyncCount = 4;
        padVBlank();
        CHECK(saveRequests == 1 && loadRequests == 0);

        testVSyncCount = 5;
        for (int poll = 0; poll < 2; ++poll) {
            padVBlank();
            CHECK(saveRequests == 1);
            CHECK(loadRequests == 1 && lastLoadSlot == STATE_UNDO);
        }

        /* Restore the clock before pad state, as the save-state walk does. */
        testVSyncCount = 3;
        XgState state = {.loading = 1};
        padStateIo(&state);
        CHECK(saveRequests == 1 && loadRequests == 1);
        for (; testVSyncCount < 5; ++testVSyncCount) {
            padVBlank();
            CHECK(saveRequests == 1);
            CHECK(loadRequests == 1);
        }
        lastLoadSlot = -1;
        for (int poll = 0; poll < 2; ++poll) {
            padVBlank();
            CHECK(saveRequests == 1);
            CHECK(loadRequests == 2 && lastLoadSlot == STATE_UNDO);
        }

        /* A comment can start immediately after the key name. */
        lastSaveSlot = lastLoadSlot = -1;
        for (testVSyncCount = 6; testVSyncCount <= 9; ++testVSyncCount) {
            for (int poll = 0; poll < 2; ++poll) {
                padVBlank();
                CHECK(saveRequests == (testVSyncCount < 7 ? 1 : 2));
                CHECK(loadRequests == (testVSyncCount < 9 ? 2 : 3));
                if (testVSyncCount >= 7) CHECK(lastSaveSlot == FIXTURE_STATE_SLOT);
                if (testVSyncCount == 9) CHECK(lastLoadSlot == STATE_UNDO);
            }
        }
        padVBlank();
        padVBlank();
        CHECK(swapKeys == 1 && peekKeys == 0);
        printf("pad script hotkeys (%s): %d checks passed\n", argv[2], checks);
        return 0;
    }
    if (strcmp(argv[2], "ini") == 0) {
        padSelectProfile(-1);
        CHECK(padKey(4, 0) == SDL_SCANCODE_SPACE && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(13, 0) == SDL_SCANCODE_UNKNOWN && padKey(13, 1) == SDL_SCANCODE_UNKNOWN);
        /* Reserved hotkeys take no slots. F13 is still available for Start. */
        CHECK(padKey(14, 0) == SDL_SCANCODE_V && padKey(14, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(15, 0) == SDL_SCANCODE_UNKNOWN && padKey(15, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(12, 0) == SDL_SCANCODE_F13 && padKey(12, 1) == SDL_SCANCODE_UNKNOWN);
        const struct {
            SDL_Scancode key;
            Uint16 buttons;
        } samples[] = {
            {SDL_SCANCODE_F1, 0},
            {SDL_SCANCODE_F12, 0},
            {SDL_SCANCODE_ESCAPE, 0},
            {SDL_SCANCODE_V, 0x0200},   /* L3 */
            {SDL_SCANCODE_F13, 0x0800}, /* Start */
        };
        for (size_t i = 0; i < SDL_arraysize(samples); i++) {
            bool keys[SDL_SCANCODE_COUNT] = {0};
            keys[samples[i].key] = true;
            CHECK(padKeyboardButtons(keys) == samples[i].buttons);
        }

        CHECK(padGamepadInput(10) == PAD_INPUT_RIGHT_TRIGGER);
        CHECK(padGamepadInput(4) == PAD_INPUT_NONE);
        CHECK(padGamepadInput(5) == SDL_GAMEPAD_BUTTON_EAST); /* bogus keeps Circle's default */
        CHECK(padStickDeadzone() == 95);
        /* The device profile's own clamp; the other pad inherits the global 95. */
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
        padSelectProfile(0);
        CHECK(padStickDeadzone() == 0);
        padSelectProfile(1);
        CHECK(padStickDeadzone() == 95);

        padSelectProfile(0);
        padSetGamepadInput(4, PAD_INPUT_RIGHT_TRIGGER); /* Cross takes over the trigger on PlayStation. */
        uint8_t first[8] = {0}, second[8] = {0};
        CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        padVBlank(); /* clear the startup input latch with both pads released */

        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX));
        CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX));
        SDL_UpdateJoysticks();
        padVBlank();
        /* The low button byte is active-low: L2, R2 and Cross are bits 0, 1 and 6. */
        const uint8_t l2 = 0x01, r2 = 0x02, cross = 0x40;
        const uint8_t triggerActions = l2 | r2 | cross;
        CHECK((first[3] & triggerActions) == (l2 | r2));
        CHECK((second[3] & triggerActions) == cross);
        CHECK(pcPadTakePartyChangeInput().buttons == cross); /* the remapped trigger on port 1 */

        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN));
        CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN));
        SDL_UpdateJoysticks();
        padVBlank();
        CHECK((first[3] & triggerActions) == triggerActions);
        CHECK((second[3] & triggerActions) == triggerActions);
        printf("pad settings.ini (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (strcmp(argv[2], "camera") == 0) {
        /* The right-stick camera's settings (xenogears-pc #5): the stick at the defaults (a
         * 20% dead zone, the speeds 100%), then inverted, faster and slower, and with other
         * dead zones; L2's zoom keeps its direction; first-person mouse look follows. */
        uint8_t first[8] = {0}, second[8] = {0};
        float turn, tilt, zoom;
        int recenter;
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        CHECK(padProfileDevice(0) == ps);
        CHECK(!cameraAfterMenu(argv[1], pj, xj, first));
        CHECK(!shortcutPair(pj, xj));
        CHECK(!partyInputSamples(first));
        CHECK(!fightShortcuts(first));
#define NEAR(a, b) ((a) > (b) - 0.002f && (a) < (b) + 0.002f)
#define STICK(x, y)                                                     \
    (SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, x),        \
     SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, y), SDL_UpdateJoysticks(), padVBlank(), \
     padCameraInput(&turn, &tilt, &zoom, &recenter))
        CHECK(padCameraTurnSpeed() == 100 && padCameraTiltSpeed() == 100 && padCameraDeadzone() == 20);
        CHECK(!padCameraInvertX() && !padCameraInvertY());
        /* freecam.c is not linked into pad_profiletest: weak pcFreeCameraEnabled stays NULL. */
        CHECK(padCameraFeatures() == 0);
        battleCamera = 1;
        CHECK(padCameraFeatures() == 1);
        battleCamera = 0;
        CHECK(padCameraFeatures() == 0);
        /* A physical right stick click between vblanks, one held across
         * samples, and a press taken by a camera running at half rate. */
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
        SDL_UpdateJoysticks();
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, false));
        SDL_UpdateJoysticks();
        STICK(16384, 0);
        CHECK(recenter && turn > 0);
        STICK(0, 0);
        CHECK(!recenter);
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
        STICK(0, 0);
        CHECK(recenter);
        padVBlank();
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_RIGHT_STICK, false));
        STICK(0, 0);
        CHECK(recenter);
        STICK(0, 0);
        CHECK(!recenter);
        SDL_Event home = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_HOME, .down = true}};
        CHECK(SDL_PushEvent(&home));
        home.type = SDL_EVENT_KEY_UP;
        home.key.down = false;
        CHECK(SDL_PushEvent(&home));
        STICK(0, 0);
        CHECK(recenter);
        STICK(0, 0);
        CHECK(!recenter);
        STICK(16384, -16384); /* half right, half up: (0.5 - 0.2) / 0.8 */
        CHECK(NEAR(turn, 0.375f) && NEAR(tilt, 0.375f) && zoom == 0);
        STICK(6000, 6000); /* inside the dead zone */
        CHECK(turn == 0 && tilt == 0 && zoom == 0);
        STICK(32767, 32767);
        CHECK(NEAR(turn, 1) && NEAR(tilt, -1));
        padSetCameraInvertX(1);
        STICK(16384, -16384);
        CHECK(NEAR(turn, -0.375f) && NEAR(tilt, 0.375f) && setting("camera_invert_x", "1"));
        padSetCameraInvertY(1);
        STICK(16384, -16384);
        CHECK(NEAR(turn, -0.375f) && NEAR(tilt, -0.375f) && setting("camera_invert_y", "1"));
        SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX); /* L2: zoom */
        pcPadTakePartyChangeInput();
        STICK(0, 16384);
        CHECK(tilt == 0 && NEAR(zoom, 0.375f));
        PcPartyChangeInput zoomInput = pcPadTakePartyChangeInput();
        CHECK(zoomInput.cameraInUse && zoomInput.buttons == 1);
        CHECK(zoomInput.chorded == 1);
        STICK(16384, 16384);
        CHECK(NEAR(turn, -0.375f) && tilt == 0 && NEAR(zoom, 0.375f));
        bool keys[SDL_SCANCODE_COUNT] = {0};
        PadMenuInput photo = padPhotoInput(false);
        PadPhotoCamera move = padPhotoCamera(&photo, keys, photo.down[10]); /* L2 */
        CHECK(move.turn == turn && move.tilt == tilt && move.zoom == zoom);
        SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
        STICK(16384, 16384);
        CHECK(NEAR(turn, -0.375f) && NEAR(tilt, 0.375f) && zoom == 0);
        SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
        STICK(0, 16384);
        CHECK(NEAR(tilt, 0.375f) && !zoom); /* L2 alone modifies the stick */
        SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
        float dx = 10, dy = -4;
        padCameraMouse(&dx, &dy);
        CHECK(dx == -10 && dy == 4);
        padSetCameraInvertX(0);
        padSetCameraInvertY(0);
        padSetCameraTurnSpeed(200);
        padSetCameraTiltSpeed(50);
        STICK(16384, -16384);
        CHECK(NEAR(turn, 0.75f) && NEAR(tilt, 0.1875f) && setting("camera_turn_speed", "200"));
        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX));
        SDL_UpdateJoysticks();
        photo = padPhotoInput(false);
        move = padPhotoCamera(&photo, keys, false);
        CHECK(move.turn == turn && move.tilt == tilt && move.zoom == zoom);
        CHECK(move.right == 1 && !photo.down[3] && padMenuInput(false).down[3]);
        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 0));
        keys[SDL_SCANCODE_J] = keys[SDL_SCANCODE_K] = keys[SDL_SCANCODE_U] = keys[SDL_SCANCODE_S] = true;
        move = padPhotoCamera(&(PadMenuInput){0}, keys, false);
        CHECK(move.turn == -2 && move.tilt == -0.5f && move.zoom == -1 && move.up == -1);
        padCameraInput(&turn, &tilt, &zoom, &recenter);
        CHECK(NEAR(turn, 0.75f) && NEAR(tilt, 0.1875f) && zoom == 0 && !recenter);
        padSetCameraTurnSpeed(300);
        STICK(32767, 0); /* full stick at 300%: three times the turn */
        CHECK(NEAR(turn, 3) && zoom == 0);
        dx = 10, dy = -4;
        padCameraMouse(&dx, &dy);
        CHECK(dx == 30 && dy == -2);
        padSetCameraTurnSpeed(100);
        padSetCameraTiltSpeed(100);
        padSetCameraDeadzone(0);
        STICK(6000, 0);
        CHECK(NEAR(turn, 6000 / 32767.0f));
        padSetCameraDeadzone(60);
        STICK(16384, 0);
        CHECK(turn == 0 && setting("camera_stick_deadzone", "60"));
        /* out of range: clamped */
        padSetCameraTurnSpeed(1000);
        padSetCameraTiltSpeed(1);
        padSetCameraDeadzone(-4);
        CHECK(padCameraTurnSpeed() == 300 && padCameraTiltSpeed() == 25 && padCameraDeadzone() == 0);
        settingsSet("camera_stick_deadzone", "95");
        CHECK(padCameraDeadzone() == 60);
#undef STICK
#undef NEAR
        InitPAD(NULL, 0, NULL, 0);
        printf("pad camera (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (strcmp(argv[2], "follow") == 0) {
        /* Pad 1 is the controller played last (xg-zag0g, xenogears-pc #17): the PlayStation pad stands for a
         * receiver that shows up as a controller first, with its own pad off; the Xbox pad is the one played. */
        uint8_t first[8] = {0}, second[8] = {0};
#define LOW(b) ((uint8_t)~pcPadRegionalButtons(b)) /* the low button byte of b alone, as fillBuffer writes it */
#define SAMPLE(j, button, down) \
    (SDL_SetJoystickVirtualButton(j, button, down), SDL_UpdateJoysticks(), padVBlank())
        CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        padVBlank();
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
        /* A party place is player 2's. The receiver has never been played,
         * so the first press takes pad 1 and keeps it, even across a load. */
        testPartyPlaying = 1;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == ps);
        CHECK(first[3] == LOW(0x40) && !padWord(second));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == xbox && !padWord(first) && second[3] == LOW(0x20));
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);
        CHECK(!partyKeyboardRoute(first, second));
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == ps && second[3] == LOW(0x20));
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);

        /* A reconnect forgets the first press. Even a button already down
         * at reconnect leaves pad 1 open for the other controller. */
        testPartyKeyboard = 1;
        padVBlank();
        CHECK(padKeyboardPort() == 1);
        SDL_Event unplug = {.gdevice = {.type = SDL_EVENT_GAMEPAD_REMOVED, .which = xbox}};
        CHECK(SDL_PushEvent(&unplug));
        padVBlank();
        CHECK(padProfileDevice(0) == 0 && padKeyboardPort() == 0);
        CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_NORTH, true));
        SDL_UpdateJoysticks();
        notify(SDL_EVENT_GAMEPAD_ADDED, xbox);
        padVBlank();
        CHECK(padProfileDevice(0) == xbox && first[3] == LOW(0x10) && padKeyboardPort() == 1);
        testPartyKeyboard = 0;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_NORTH, false);
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox && first[3] == LOW(0x20));
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == ps && !padWord(first) && second[3] == LOW(0x40));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);

        /* A press on pad 1 itself also settles the choice. */
        notify(SDL_EVENT_GAMEPAD_REMOVED, ps);
        notify(SDL_EVENT_GAMEPAD_ADDED, ps);
        padVBlank();
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true);
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox && second[3] == LOW(0x40));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);
        testPartyPlaying = 0;

        padSelectProfile(1); /* the settings menu shows the Xbox pad's profile */
        /* Its first press: pad 1 from this vblank, the press the game's, the menu's profile still its. */
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == ps && padProfilePort() == 0);
        CHECK(first[0] == 0x00 && first[3] == LOW(0x40) && second[0] == 0x00 && second[3] == 0xff);
        padVBlank(); /* held: nothing moves */
        CHECK(padProfileDevice(0) == xbox && first[3] == LOW(0x40));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(padProfileDevice(0) == xbox && first[3] == 0xff);
        /* The other one pressed: back to it. */
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox && padProfilePort() == 1);
        CHECK(first[3] == LOW(0x20) && second[3] == 0xff);
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);
        /* Both in one vblank: pad 1 keeps its controller. */
        SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == ps && first[3] == LOW(0x40) && second[3] == LOW(0x20));
        neutral(pj); neutral(xj);
        padVBlank();
        /* Pad 2 has a player (Battling's PLAYER1 VS PLAYER2, a versus battle): each pad keeps its own. */
        testPad2Playing = 1;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == ps && first[3] == 0xff && second[3] == LOW(0x20));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_EAST, false);
        testPad2Playing = 0;
        /* The keyboard plays on pad 2 (the Battle arena): the same. */
        padSetKeyboardPort(1);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_EAST, true);
        CHECK(padProfileDevice(0) == ps && second[3] == LOW(0x20));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_EAST, false);
        padSetKeyboardPort(0);
        /* The menu just closed: what is pressed then, and held, is not the game's and moves nothing; the next
         * press does. */
        testMenuClosed = 1;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == ps && first[3] == 0xff && second[3] == 0xff);
        padVBlank();
        CHECK(padProfileDevice(0) == ps);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);
        CHECK(padProfileDevice(0) == ps);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == xbox && first[3] == LOW(0x40));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);
        /* After a menu close both ports wait for Return and Cross to be up together. */
        bool menuKeys[SDL_SCANCODE_COUNT] = {0};
        fixtureKeys = menuKeys;
        padSetKeyboardPort(1);
#define MENU_SAMPLE(enter, south, low1, high2)                                                      \
    do {                                                                                            \
        menuKeys[SDL_SCANCODE_RETURN] = (enter);                                                    \
        memset(first, 0x5a, 4);                                                                     \
        memset(second, 0x5a, 4);                                                                    \
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, (south));                                              \
        CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == (low1));      \
        CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == (high2) && second[3] == 0xff); \
    } while (0)
        for (int keyFirst = 0; keyFirst < 2; keyFirst++) {
            MENU_SAMPLE(false, false, 0xff, 0xff);
            CHECK(padKeyboardPort() == 1 && padProfileDevice(0) == xbox && padProfileDevice(1) == ps);
            testMenuClosed = 1;
            MENU_SAMPLE(true, true, 0xff, 0xff);
            MENU_SAMPLE(true, true, 0xff, 0xff);
            MENU_SAMPLE(!keyFirst, keyFirst, 0xff, 0xff);
            MENU_SAMPLE(!keyFirst, keyFirst, 0xff, 0xff);
            MENU_SAMPLE(true, true, 0xff, 0xff); /* press again while the other is still held */
            MENU_SAMPLE(!keyFirst, keyFirst, 0xff, 0xff);
            MENU_SAMPLE(false, false, 0xff, 0xff);
            MENU_SAMPLE(true, false, 0xff, 0xf7); /* Start on pad 2 */
            MENU_SAMPLE(false, false, 0xff, 0xff);
            MENU_SAMPLE(false, true, LOW(0x40), 0xff); /* Cross on pad 1 */
            MENU_SAMPLE(false, false, 0xff, 0xff);
        }
        fixtureKeys = NULL;
        padSetKeyboardPort(0);
        MENU_SAMPLE(false, false, 0xff, 0xff);
        CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == ps);
#undef MENU_SAMPLE
        /* A controller held as it connects: no press until let go. */
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, true); /* the PlayStation pad back on pad 1 */
        SAMPLE(pj, SDL_GAMEPAD_BUTTON_EAST, false);
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
        CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_NORTH, true));
        SDL_UpdateJoysticks();
        notify(SDL_EVENT_GAMEPAD_REMOVED, xbox);
        notify(SDL_EVENT_GAMEPAD_ADDED, xbox);
        CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
        padVBlank();
        CHECK(padProfileDevice(0) == ps && second[3] == LOW(0x10));
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_NORTH, false);
        /* Pad 1's controller gone: the one left moves to pad 1 at its next press. */
        SDL_CloseJoystick(pj);
        CHECK(SDL_DetachVirtualJoystick(ps));
        padVBlank(); /* takes the removal */
        CHECK(padProfileDevice(0) == 0 && padProfileDevice(1) == xbox && first[0] == 0x00 && second[0] == 0x00);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == 0);
        CHECK(first[0] == 0x00 && first[3] == LOW(0x40) && second[0] == 0xff);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_SOUTH, false);

        /* With one controller, loading into and out of a story battle
         * connects and disconnects port 2 at the next vblank. */
        testPartyPlaying = testPartyKeyboard = 1;
        padStateIo(&(XgState){.loading = 1});
        padVBlank();
        CHECK(padKeyboardPort() == 1 && !padWord(first) && !padWord(second));
        testPartyKeyboard = 0;
        padStateIo(&(XgState){.loading = 1});
        padVBlank();
        CHECK(padKeyboardPort() == 0 && !padWord(first) && second[0] == 0xff);
        testPartyPlaying = 0;

        /* Backspace starts the chord, then the controller adds R1. The game
         * sees a neutral packet even while R1 outlasts the Select hold. */
        enum { SELECT = 0x0100, R1 = 0x0008 };
        const struct {
            bool backspace, shoulder;
            unsigned buttons;
        } chord[] = {
            {true,  false, SELECT},
            {true,  true,  SELECT | R1},
            {false, true,  R1},
            {false, false, 0},
        };
        bool chordKeys[SDL_SCANCODE_COUNT] = {0};
        fixtureKeys = chordKeys;
        testSelectChord = true;
        for (size_t i = 0; i < SDL_arraysize(chord); i++) {
            chordKeys[SDL_SCANCODE_BACKSPACE] = chord[i].backspace;
            CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, chord[i].shoulder));
            SDL_UpdateJoysticks();
            shortcutButtons = ~0u;
            memset(first, 0, sizeof(first));
            padVBlank();
            CHECK(shortcutButtons == chord[i].buttons);
            CHECK(first[0] == 0x00 && first[2] == 0xff && first[3] == 0xff);
        }
        /* A lone Select tap would last six vblanks. Keep the owner active
         * beyond that window to catch a delayed pulse. */
        for (int i = 0; i < 8; i++) {
            first[2] = 0;
            padVBlank();
            CHECK(first[2] == 0xff);
        }
        /* F1 closes with Select still down. Only a fresh press and release
         * after the menu should give the game a six-vblank tap. */
        const struct {
            bool backspace, menuClosed;
            int frames;
            uint8_t high;
        } menuSelect[] = {
            {true,  false, 1, 0xff},
            {true,  true,  8, 0xff},
            {false, false, 1, 0xff},
            {true,  false, 1, 0xff},
            {false, false, 6, 0xfe},
            {false, false, 1, 0xff},
        };
        int failures = 0;
        for (size_t i = 0; i < SDL_arraysize(menuSelect); i++) {
            chordKeys[SDL_SCANCODE_BACKSPACE] = menuSelect[i].backspace;
            testMenuClosed = menuSelect[i].menuClosed;
            for (int frame = 0; frame < menuSelect[i].frames; frame++) {
                memset(first, 0x5a, 4);
                padVBlank();
                EXPECTF(first[0] == 0x00 && first[1] == 0x41 && first[2] == menuSelect[i].high && first[3] == 0xff,
                        "Select step %zu sample %d got %02x %02x %02x %02x", i, frame + 1,
                        first[0], first[1], first[2], first[3]);
            }
        }
        if (failures) return 1;
        /* Enemy info and Turn order answer a Select released on its own.
         * Even with no other owner to hold Select, the game must see
         * neither button, in either release order, nor a tap afterwards. */
        testSelectChord = false;
        swapControl = SELECT | 0x10;
        for (int selectFirst = 0; selectFirst < 2; selectFirst++) {
            for (int frame = 0; frame < 18; frame++) {
                bool select = frame < (selectFirst ? 6 : 9);
                bool triangle = frame >= 3 && frame < (selectFirst ? 9 : 6);
                CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_BACK, select));
                CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_NORTH, triangle));
                SDL_UpdateJoysticks();
                memset(first, 0, sizeof(first));
                padVBlank();
                CHECK(first[0] == 0x00 && first[2] == 0xff && first[3] == 0xff);
                if (frame == 3) CHECK(swapTaken == swapControl);
            }
        }
        /* With speed and state controls, Select stays taken after Triangle comes up. */
        testSelectChord = true;
        chordKeys[SDL_SCANCODE_BACKSPACE] = true;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_NORTH, true);
        CHECK(!shortcutButtons && !speedButtons && first[2] == 0xff && first[3] == 0xff);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_NORTH, false);
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
        CHECK(shortcutButtons == R1 && speedButtons == R1 && first[2] == 0xff && first[3] == 0xff);
        chordKeys[SDL_SCANCODE_BACKSPACE] = false;
        SAMPLE(xj, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, false);
        CHECK(first[2] == 0xff && first[3] == 0xff);
        swapControl = 0;
        testSelectChord = false;
        /* An eligible peek shares a speed chord. Holding it, then releasing
         * Select first, must not also show the other language. */
        speedChord = peekChord = SELECT | 2;
        chordKeys[SDL_SCANCODE_BACKSPACE] = chordKeys[SDL_SCANCODE_3] = true;
        padVBlank();
        padVBlank();
        chordKeys[SDL_SCANCODE_BACKSPACE] = false;
        padVBlank();
        chordKeys[SDL_SCANCODE_3] = false;
        padVBlank();
        CHECK(speedSteps == 1 && peeks == 0);
        speedChord = 0;
        chordKeys[SDL_SCANCODE_BACKSPACE] = chordKeys[SDL_SCANCODE_3] = true;
        padVBlank();
        CHECK(speedSteps == 1 && peeks == 1);
        peekChord = 0;
        chordKeys[SDL_SCANCODE_BACKSPACE] = chordKeys[SDL_SCANCODE_3] = false;
        padVBlank();
        /* Tab belongs to the game while assigned to Cross. */
        SDL_Event tab = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_TAB, .down = true}};
        padSetKey(4, 1, SDL_SCANCODE_TAB);
        chordKeys[SDL_SCANCODE_TAB] = true;
        CHECK(SDL_PushEvent(&tab));
        padVBlank();
        CHECK(speedKeys == 0 && padWord(first) == BTN_CROSS);
        chordKeys[SDL_SCANCODE_TAB] = false;
        padSetKey(4, 1, SDL_SCANCODE_UNKNOWN);
        padVBlank();
        CHECK(SDL_PushEvent(&tab));
        padVBlank();
        CHECK(speedKeys == 1);
        /* Release Ctrl while T is still down. Repeats cannot start a peek. */
        chordKeys[SDL_SCANCODE_LCTRL] = chordKeys[SDL_SCANCODE_T] = true;
        SDL_Event t = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_T, .down = true,
                               .mod = SDL_KMOD_LCTRL}};
        CHECK(SDL_PushEvent(&t));
        padVBlank();
        CHECK(swapKeys == 1 && peekKeys == 0);
        chordKeys[SDL_SCANCODE_LCTRL] = false;
        t.key.mod = SDL_KMOD_NONE;
        t.key.repeat = true;
        CHECK(SDL_PushEvent(&t));
        padVBlank();
        padVBlank();
        CHECK(swapKeys == 1 && peekKeys == 0);
        chordKeys[SDL_SCANCODE_T] = false;
        padVBlank();
        t.key.repeat = false;
        menuOpen = 1;
        CHECK(SDL_PushEvent(&t));
        padVBlank();
        CHECK(swapKeys == 1 && peekKeys == 0);
        menuOpen = 0;
        CHECK(SDL_PushEvent(&t));
        padVBlank();
        CHECK(swapKeys == 1 && peekKeys == 1);
        /* Square for the game's menu: not one pressed with Select, also after both are let go. */
        const struct {
            bool backspace, square, is;
        } menuSquare[] = {
            {true, false, true}, {true, true, false}, {false, true, false}, {false, false, false},
            /* Square first stays the game's. Only a fresh Square with
             * Select down goes to the backlog, even when pressed together. */
            {false, true, true}, {true, true, true}, {true, false, true},
            {true, true, false}, {false, false, false},
            {true, true, false}, {false, false, false},
            {false, true, true}, {false, false, true},
        };
        for (size_t i = 0; i < SDL_arraysize(menuSquare); i++) {
            chordKeys[SDL_SCANCODE_BACKSPACE] = menuSquare[i].backspace;
            CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_WEST, menuSquare[i].square));
            SDL_UpdateJoysticks();
            padVBlank();
            CHECK((pcPadMenuSquare() >= 0) == menuSquare[i].is);
        }
        fixtureKeys = NULL;
#if XG_TEST_HOOKS
        /* The same from the game's stack: the poll off it (pollGame), a controller's open and close
         * (deviceGame), and the poll and the wait other files call (eventGame). */
        pollPad = xj;
        pollFirst = first;
        pollSecond = second;
        pollFailed = 1;
        gameStackRun(pollEntry);
        CHECK(!pollFailed && !gameStackActive());
#endif
        /* With two players, press South after the spare takes port 2. With one, hold it
         * before the switch: opening the spare must not count as a press that takes port 1. */
        for (int players = 2; players >= 1; players--) {
            testPad2Playing = players == 2;
            SDL_JoystickID two = device("Second gamepad", 0xc0de, 0x0001, "ps4");
            CHECK(two != 0);
            padVBlank();
            CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == two);
            padSelectProfile(1);
            padSetGamepadInput(4, SDL_GAMEPAD_BUTTON_EAST); /* this pad alone uses East for Cross */
            SDL_JoystickID spare = device("Spare gamepad", 0xc0de, 0x0002, "xboxone");
            CHECK(spare != 0 && spare != xbox && spare != two);
            SDL_Joystick* sj = SDL_OpenJoystick(spare);
            CHECK(sj != NULL);
            neutral(sj);
            SAMPLE(sj, SDL_GAMEPAD_BUTTON_SOUTH, players == 1); /* consume the add with both ports full */
            CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == two);
            CHECK(SDL_DetachVirtualJoystick(two));
            padVBlank();
            if (players == 2) SAMPLE(sj, SDL_GAMEPAD_BUTTON_SOUTH, true);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff && second[3] == 0xbf);
            CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == spare && first[3] == 0xff);
            SAMPLE(sj, SDL_GAMEPAD_BUTTON_SOUTH, false);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff && second[3] == 0xff);
            SDL_CloseJoystick(sj);
            CHECK(SDL_DetachVirtualJoystick(spare));
            padVBlank();
            CHECK(padProfileDevice(0) == xbox && padProfileDevice(1) == 0 && second[0] == 0xff);
        }
#undef SAMPLE
#undef LOW
        CHECK(!treasureShortcut(xj, first));
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        printf("pad follows the controller played (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (!strcmp(argv[2], "write")) CHECK(menuShortcutPackets() == 0);
    /* Regional conventions compose with bindings; both face pairs change,
     * and directions/shoulders/Start are untouched. */
    padSetRegionalControls(0, 1);
    padSetRegionalControls(1, 1);
    CHECK(pcPadRegionalButtons(0x20) == 0x40);
    CHECK(pcPadRegionalButtons(0x40) == 0x20);
    CHECK(pcPadRegionalButtons(0x10) == 0x80);
    CHECK(pcPadRegionalButtons(0x80) == 0x10);
    CHECK(pcPadRegionalButtons(0xff0f) == 0xff0f);
    CHECK(pcPadRegionalButtons(0xffff) == 0xffff);
    CHECK(pcPadPromptSlot(0) == 1 && pcPadPromptSlot(2) == 3 && pcPadPromptSlot(4) == 4);
    if (!strcmp(argv[2],"write")) {
        int positions[4];
        pcPadAttackPositions(positions);
        CHECK(positions[0] == 1 && positions[1] == 0 && positions[2] == 3 && positions[3] == 2);
        CHECK(pcPadPromptGlyph(0)==PAD_GLYPH_CROSS && pcPadPromptGlyph(1)==PAD_GLYPH_CIRCLE);
        CHECK(pcPadPromptGlyph(2)==PAD_GLYPH_SQUARE && pcPadPromptGlyph(3)==PAD_GLYPH_TRIANGLE);
        CHECK(pcPadDialogSlot(0)==1 && pcPadDialogSlot(4)==4);
    }
#if VERSION_JP
    CHECK(!padJapaneseControls() && !strcmp(padConfirmButton(), "cross"));
    CHECK(pcPadMenuSquare() == 7);
#else
    CHECK(padJapaneseControls() && !strcmp(padConfirmButton(), "circle"));
    CHECK(pcPadMenuSquare() == 6);
#endif
    padSetRegionalControls(0, 0);
    padSetRegionalControls(1, 0);
    CHECK(pcPadRegionalButtons(0x10) == 0x10 && pcPadRegionalButtons(0x20) == 0x20);
    CHECK(pcPadPromptSlot(1) == 1);
#if !VERSION_JP
    CHECK(pcPadMenuSquare() == 7);
    /* A disc that comes with the Japanese buttons (PW's JPN controls): them by default, the player's own with
     * disc_controls 0; its font's pictures swapped either way. */
    testPwJpControls = 1;
    CHECK(padDiscJapaneseControls() && padDiscControlsFollowed() && padJapaneseControls());
    CHECK(pcPadMenuSquare() == 6);
    CHECK(pcPadRegionalButtons(0x20) == 0x40 && pcPadPromptSlot(0) == 1 && pcPadDiscButtonPictures());
    padSetDiscControlsFollowed(0);
    CHECK(!padJapaneseControls() && pcPadRegionalButtons(0x20) == 0x20 && pcPadPromptSlot(0) == 0);
    CHECK(pcPadMenuSquare() == 7);
    CHECK(pcPadDiscButtonPictures() && !strcmp(padConfirmButton(), "cross"));
    padSetDiscControlsFollowed(1);
    testPwJpControls = 0;
    CHECK(!padJapaneseControls() && !pcPadDiscButtonPictures());
#else
    CHECK(pcPadMenuSquare() == 6);
#endif
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
    if (strncmp(argv[2], "script", 6) == 0) {
        u8 entry = 0;
        CHECK(!menuShortcutAllowed());
        menuShortcutAsk(4);
        CHECK(!pcMenuShortcutTake(&entry) && entry == 0);
        SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
        SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 30000);
        SDL_UpdateJoysticks();
        uint8_t first[8] = {0}, second[8] = {0};
        InitPAD(first, sizeof(first), second, sizeof(second));
        if (scriptDelayed)
            testVSyncCount = 4;
        StartPAD(); padVBlank();
        unsigned buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
        unsigned buttons2 = ((unsigned)(uint8_t)~second[2] << 8) | (uint8_t)~second[3];
        if (scriptMalformedMask) {
            CHECK(buttons == 0x0080);
            for (testVSyncCount = 1; testVSyncCount <= 3; ++testVSyncCount) {
                padVBlank();
                buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                printf("pad script tick %u: mask %04x\n", (unsigned)testVSyncCount, buttons);
                CHECK(buttons == (testVSyncCount < 3 ? 0x0080 : 0x0020));
            }
            for (testVSyncCount = 4; testVSyncCount <= 6; ++testVSyncCount) {
                padVBlank();
                buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                printf("pad script tick %u: mask %04x\n", (unsigned)testVSyncCount, buttons);
                CHECK(buttons == (testVSyncCount == 4 ? 0x0020 : 0x0080));
            }
        } else if (scriptEofComplete || scriptEofIncomplete) {
            enum { SQUARE = 0x0080, CROSS = 0x0040 };
            CHECK(buttons == SQUARE); /* tick 0 */
            for (testVSyncCount = 1; testVSyncCount <= 3; ++testVSyncCount) {
                padVBlank();
                buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                CHECK(buttons == (testVSyncCount == 3 && scriptEofComplete ? CROSS : SQUARE));
            }
        } else if (scriptDelayed) {
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0x7f);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff && second[3] == 0xff);
            testVSyncCount = 5;
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0x7f);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xef && second[3] == 0xdf);
        } else if (scriptReplay) {
            /* Only port 1 follows the log clock while replay is active.
             * On handoff back, both overdue local rows are due and row 8 is still future. */
            const struct {
                uint8_t port1[4];
                uint8_t port2[4];
            } samples[] = {
                {{0x00, 0x41, 0xff, 0x7f}, {0x00, 0x41, 0xf7, 0xff}}, /* tick 0: local rows */
                {{0x00, 0x41, 0xff, 0xff}, {0x00, 0x41, 0xf7, 0xff}}, /* tick 1: log 8 */
                {{0x00, 0x41, 0xff, 0xff}, {0x00, 0x41, 0xf7, 0xff}}, /* tick 2: log 9 */
                {{0x00, 0x41, 0xff, 0xbf}, {0x00, 0x41, 0xf7, 0xff}}, /* tick 3: log row 10 */
                {{0x00, 0x41, 0xff, 0xbf}, {0x00, 0x41, 0xf7, 0xff}}, /* tick 4: log 11 */
                {{0x00, 0x41, 0xff, 0xbf}, {0x00, 0x41, 0xfd, 0xff}}, /* tick 5: port 2 row 5 */
                {{0x00, 0x41, 0xff, 0xef}, {0x00, 0x41, 0xfd, 0xff}}, /* tick 6: log row 13 */
                {{0x00, 0x41, 0xef, 0xdf}, {0x00, 0x41, 0xfd, 0xff}}, /* tick 7: local row 5 */
                {{0x00, 0x41, 0xdf, 0xff}, {0x00, 0x41, 0xfd, 0xff}}, /* tick 8: local row 8 */
            };
            fixtureReplayOffset = 7;
            for (uint32_t tick = 0; tick < SDL_arraysize(samples); tick++) {
                if (tick > 0) {
                    testVSyncCount = tick;
                    fixtureReplay = tick < 7;
                    memset(first, 0x5a, sizeof(first));
                    memset(second, 0x5a, sizeof(second));
                    padVBlank();
                }
                printf("tick %u (replay %d): port 1 %02x %02x %02x %02x, port 2 %02x %02x %02x %02x\n",
                       (unsigned)tick, fixtureReplay, first[0], first[1], first[2], first[3],
                       second[0], second[1], second[2], second[3]);
                CHECK(memcmp(first, samples[tick].port1, sizeof(samples[tick].port1)) == 0);
                CHECK(memcmp(second, samples[tick].port2, sizeof(samples[tick].port2)) == 0);
            }
            fixtureReplayOffset = 0;
        } else if (script2) {
            CHECK(buttons == 0x0080 && second[0] == 0x00 && buttons2 == 0x1020);
            padSetKeyboardPort(1); /* a script's port 2 is the script's alone */
            padVBlank();
            buttons2 = ((unsigned)(uint8_t)~second[2] << 8) | (uint8_t)~second[3];
            CHECK(second[0] == 0x00 && buttons2 == 0x1020);
            padSetKeyboardPort(0);
            const struct {
                uint32_t tick;
                unsigned port1;
                unsigned port2;
            } samples[] = {
                {2, 0x0080, 0x1020},
                {3, 0x0040, 0x1020},
                {5, 0x0040, 0x1020},
                {6, 0x0040, 0x0800},
            };
            for (size_t i = 0; i < SDL_arraysize(samples); i++) {
                testVSyncCount = samples[i].tick;
                padVBlank();
                CHECK(first[0] == 0x00 && second[0] == 0x00);
                buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                buttons2 = ((unsigned)(uint8_t)~second[2] << 8) | (uint8_t)~second[3];
                CHECK(buttons == samples[i].port1 && buttons2 == samples[i].port2);
            }
            testVSyncCount = 7;
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0x7f);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xf7 && second[3] == 0xff);

            testVSyncCount = 8;
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0xbf);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff && second[3] == 0xff);

            /* One skipped-span poll: port 1 crosses rows 10, 11 and 12 and port 2 rows 9
             * and 13, each landing on its own last due row (not 0x0010/0x0020 or 0x0100),
             * and neither takes its future row (15 and 14). */
            testVSyncCount = 13;
            pcPadTakePartyChangeInput();
            padVBlank();
            CHECK(pcPadTakePartyChangeInput().buttons == 1); /* only the first script */
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0xfe);
            CHECK(second[0] == 0x00 && second[1] == 0x41 && second[2] == 0xff && second[3] == 0xf7);

            testVSyncCount = 14;
            padVBlank();
            CHECK(first[2] == 0xff && first[3] == 0xfe);
            CHECK(second[2] == 0xff && second[3] == 0xfd);

            testVSyncCount = 15;
            padVBlank();
            CHECK(first[2] == 0xff && first[3] == 0xfb);
            CHECK(second[2] == 0xff && second[3] == 0xfd);

            /* A recording's Select and Circle go straight to the game. */
            settingsSetInt("photo_mode", 1);
            testVSyncCount = 16;
            padVBlank();
            CHECK(first[2] == 0xfe && first[3] == (uint8_t)~pcPadRegionalButtons(BTN_CIRCLE) && !photoRequests);

            /* Restore the clock before pad state, like the save-state walk.
             * The load masks held live controls, but both ports are scripted. */
            testVSyncCount = 2;
            XgState state = {.loading = 1};
            padStateIo(&state);
            CHECK(!pcPadTakePartyChangeInput().sampled);
            for (size_t i = 0; i < SDL_arraysize(samples); i++) {
                testVSyncCount = samples[i].tick;
                padVBlank();
                CHECK(first[0] == 0x00 && first[1] == 0x41);
                CHECK(second[0] == 0x00 && second[1] == 0x41);
                buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
                buttons2 = ((unsigned)(uint8_t)~second[2] << 8) | (uint8_t)~second[3];
                CHECK(buttons == samples[i].port1);
                CHECK(buttons2 == samples[i].port2);
            }
        } else {
            CHECK(buttons == 0x0080 && second[0] == 0xff);
            testVSyncCount = 1;
            padVBlank();
            buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
            CHECK(buttons == 0x0080);
            testVSyncCount = 2;
            padVBlank();
            buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
            CHECK(buttons == 0x0000);
            if (scriptComment) {
                testVSyncCount = 3;
                padVBlank();
                CHECK(first[2] == 0xff && first[3] == 0xff);
                testVSyncCount = 4;
                padVBlank();
                CHECK(first[2] == 0xef && first[3] == 0xdf);
            }
            /* All rows through vblank 6 are due, while row 8 is still in the future. */
            testVSyncCount = 6;
            padVBlank();
            buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
            CHECK(buttons == 0x1020);

            testVSyncCount = 8;
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xdf && first[3] == 0xff);

            /* Require a fresh packet from the final row after the script ends. */
            memset(first, 0xff, 4);
            testVSyncCount = 10;
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xdf && first[3] == 0xff);
        }
        printf("pad scripted isolation (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (replayMissed) {
        /* One continuous replay (initial offset 0), no reset or rewind between ticks: a log
         * vblank the PS1's BIOS pad handler skipped leaves both buffers unwritten,
         * and the next one writes the row now due. */
        uint8_t first[8] = {0}, second[8] = {0};
        InitPAD(first, sizeof(first), second, sizeof(second));
        fixtureReplay = 1;
        testVSyncCount = 1;
        StartPAD();
        padVBlank();
        CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0xbf);

        memset(first, 0x5a, sizeof(first));
        memset(second, 0x5a, sizeof(second));
        fixtureMissed = 1;
        testVSyncCount = 4; /* row 4 is due, but this vblank's handler skipped */
        padVBlank();
        CHECK(first[0] == 0x5a && first[1] == 0x5a && first[2] == 0x5a && first[3] == 0x5a);
        CHECK(second[0] == 0x5a && second[1] == 0x5a && second[2] == 0x5a && second[3] == 0x5a);

        fixtureMissed = 0;
        testVSyncCount = 5;
        padVBlank();
        CHECK(first[0] == 0x00 && first[1] == 0x41 && first[2] == 0xff && first[3] == 0xef);
        CHECK(second[0] == 0xff);

        /* A late offset correction takes the log back across row 4. Hold row 0
         * until row 4 is due again, then cross back before the first row. */
        const struct {
            uint32_t tick;
            int64_t offset;
            unsigned buttons;
        } samples[] = {
            {6, -4, 0x0040},  /* log 2 */
            {7, -4, 0x0040},  /* log 3 */
            {8, -4, 0x0010},  /* log 4 */
            {9, -10, 0x0000}, /* log -1 */
        };
        int failures = 0;
        for (size_t i = 0; i < SDL_arraysize(samples); i++) {
            testVSyncCount = samples[i].tick;
            fixtureReplayOffset = samples[i].offset;
            memset(first, 0x5a, sizeof(first));
            memset(second, 0x5a, sizeof(second));
            padVBlank();
            CHECK(first[0] == 0x00 && first[1] == 0x41);
            unsigned buttons = ((unsigned)(uint8_t)~first[2] << 8) | (uint8_t)~first[3];
            EXPECTF(buttons == samples[i].buttons, "tick %u: got %04x, expected %04x",
                    (unsigned)testVSyncCount, buttons, samples[i].buttons);
        }
        fixtureReplayOffset = 0;
        fixtureReplay = 0;
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        if (failures) return 1;
        printf("pad replay missed vblank (%s): %d checks passed\n", argv[2], checks);
        SDL_Quit(); return 0;
    }
    if (strcmp(argv[2], "write") == 0) {
        /* The match and its launcher can both see this physical confirm. */
        int menuPads = 0;
        padSessionWindow(1);
        SDL_free(padMenuGamepads(&menuPads));
        CHECK(menuPads == 0);
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_EAST, true));
        SDL_UpdateJoysticks();
        notify(SDL_EVENT_WINDOW_FOCUS_GAINED, 0);
        SDL_free(padMenuGamepads(&menuPads));
        CHECK(menuPads == 0); /* switching back with confirm held */
        PadMenuInput blocked = padMenuInput(true);
        CHECK(!blocked.held && !blocked.down[4] && !blocked.down[5]);
        neutral(pj);
        SDL_free(padMenuGamepads(&menuPads));
        CHECK(menuPads == 2);
        notify(SDL_EVENT_WINDOW_FOCUS_LOST, 0);
        SDL_free(padMenuGamepads(&menuPads));
        CHECK(menuPads == 0);
        padSessionWindow(0);
        SDL_free(padMenuGamepads(&menuPads));
        CHECK(menuPads == 2);
        /* Both live gamepads reach their own ports during a local match. */
        uint8_t first[8] = {0}, second[8] = {0};
        CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        padVBlank(); /* clear the startup input latch with both pads released */
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_SOUTH, true));
        CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_EAST, true));
        SDL_UpdateJoysticks();
        padVBlank();
        CHECK(first[0] == 0 && first[2] == 0xff && first[3] == 0xbf);
        CHECK(second[0] == 0 && second[2] == 0xff && second[3] == 0xdf);
        neutral(pj);
        padVBlank();
        CHECK(first[3] == 0xff && second[3] == 0xdf);
        neutral(xj);
        padVBlank();
        CHECK(first[3] == 0xff && second[3] == 0xff);
        InitPAD(NULL, 0, NULL, 0);
        SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);

        CHECK(padStickDeadzone() == 50);
        padSelectProfile(-1);
        padSetGamepadInput(6, SDL_GAMEPAD_BUTTON_NORTH); /* default Square */
        padSelectProfile(0);
        padSetGamepadInput(4, SDL_GAMEPAD_BUTTON_EAST);  /* PS Cross: Circle physical */
        padSetStickDeadzone(25);
        padSelectProfile(1);
        padSetStickDeadzone(75);
        /* Keyboard: the settings menu's hotkeys can't be bound. */
        padSetKey(4, 0, SDL_SCANCODE_F1);
        padSetKey(4, 1, SDL_SCANCODE_ESCAPE);
        CHECK(padKey(4, 0) == SDL_SCANCODE_X && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        /* A key drives one button: Circle takes X, Cross is left with none. */
        padSetKey(5, 0, SDL_SCANCODE_X);
        CHECK(padKey(5, 0) == SDL_SCANCODE_X && padKey(5, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(4, 0) == SDL_SCANCODE_UNKNOWN && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(setting("key_cross", "none") && setting("key_circle", "X"));
        /* A second key with no first becomes the first. */
        padSetKey(4, 1, SDL_SCANCODE_V);
        CHECK(padKey(4, 0) == SDL_SCANCODE_V && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        /* Select's second key, taken by Cross's second slot, leaves Select one key. */
        padSetKey(4, 1, SDL_SCANCODE_RSHIFT);
        CHECK(padKey(4, 0) == SDL_SCANCODE_V && padKey(4, 1) == SDL_SCANCODE_RSHIFT);
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE && padKey(13, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(setting("key_select", "Backspace"));
        /* The defaults back, for read and the scripts. */
        padResetKeys();
        CHECK(padKey(4, 0) == SDL_SCANCODE_X && padKey(4, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(5, 0) == SDL_SCANCODE_C && padKey(5, 1) == SDL_SCANCODE_UNKNOWN);
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE && padKey(13, 1) == SDL_SCANCODE_RSHIFT);
    }
    if (strcmp(argv[2], "read") == 0) {
        /* padResetKeys's defaults, reloaded from settings.ini */
        CHECK(setting("key_cross", "X") && setting("key_circle", "C"));
        CHECK(setting("key_select", "Backspace,Right Shift"));
        CHECK(padKey(13, 0) == SDL_SCANCODE_BACKSPACE && padKey(13, 1) == SDL_SCANCODE_RSHIFT);
        CHECK(padKey(5, 0) == SDL_SCANCODE_C);

        /* Sample the reloaded 25% and 75% stick thresholds on the live ports, each with its player (the Xbox
         * pad's stick passing its threshold alone would otherwise make it pad 1: the follow mode). */
        uint8_t first[8] = {0}, second[8] = {0};
        testPad2Playing = 1;
        CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        padVBlank(); /* clear the startup input latch with both pads released */
        const uint8_t right = 0x20; /* active-low bit in the high button byte */
        CHECK(first[0] == 0 && second[0] == 0);
        CHECK((first[2] & right) == right && (second[2] & right) == right);

        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 20000));
        CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_LEFTX, 20000));
        SDL_UpdateJoysticks();
        padVBlank();
        CHECK(first[0] == 0 && second[0] == 0);
        CHECK((first[2] & right) == 0 && (second[2] & right) == right);

        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 30000));
        CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_LEFTX, 30000));
        SDL_UpdateJoysticks();
        padVBlank();
        CHECK(first[0] == 0 && second[0] == 0);
        CHECK((first[2] & right) == 0 && (second[2] & right) == 0);

        neutral(pj);
        padVBlank();
        CHECK(first[0] == 0 && second[0] == 0);
        CHECK((first[2] & right) == right && (second[2] & right) == 0);
        neutral(xj);

        /* Right stays active until both sources on the PlayStation pad release it. */
        const struct {
            const char* stage;
            bool dpadRight;
            Sint16 leftX;
            uint8_t expectedHigh;
        } rightSamples[] = {
            {"neutral baseline",           false,     0, 0xff},
            {"D-pad first: both held",      true,  20000, 0xdf},
            {"D-pad first: stick only",     false, 20000, 0xdf},
            {"D-pad first: both released",  false,     0, 0xff},
            {"stick first: both held",      true,  20000, 0xdf},
            {"stick first: D-pad only",     true,      0, 0xdf},
            {"stick first: both released",  false,     0, 0xff},
        };
        const uint8_t neutralPacket[] = {0x00, 0x41, 0xff, 0xff};
        for (size_t i = 0; i < SDL_arraysize(rightSamples); i++) {
            CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, rightSamples[i].dpadRight));
            CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, rightSamples[i].leftX));
            SDL_UpdateJoysticks();
            padVBlank();

            const uint8_t expectedFirst[] = {0x00, 0x41, rightSamples[i].expectedHigh, 0xff};
            bool firstMatches = memcmp(first, expectedFirst, sizeof(expectedFirst)) == 0;
            bool secondMatches = memcmp(second, neutralPacket, sizeof(neutralPacket)) == 0;
            if (!firstMatches || !secondMatches) {
                fprintf(stderr, "%s: first %02x %02x %02x %02x (expected 00 41 %02x FF), "
                        "second %02x %02x %02x %02x (expected 00 41 FF FF)\n",
                        rightSamples[i].stage, first[0], first[1], first[2], first[3],
                        rightSamples[i].expectedHigh, second[0], second[1], second[2], second[3]);
            }
            CHECK(firstMatches && secondMatches);
        }
        testPad2Playing = 0;
        InitPAD(NULL, 0, NULL, 0);
        SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
    }
    padSelectProfile(0);
    CHECK(padGamepadInput(4) == SDL_GAMEPAD_BUTTON_EAST && padGamepadInput(5) == PAD_INPUT_NONE);
    CHECK(padGamepadInput(6) == SDL_GAMEPAD_BUTTON_NORTH && padStickDeadzone() == 25);
    CHECK(strcmp(padInputLabel(padGamepadInput(4)), "Circle") == 0);
    CHECK(strcmp(padActionLabel("cross"), "Circle") == 0);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_CIRCLE);
    int positions[4];
    pcPadAttackPositions(positions);
    CHECK(positions[1] == 0 && positions[2] == 3); /* Cross on east, Square on north */
    CHECK(positions[0] != positions[3]); /* two distinct slots for the displaced hints */
    CHECK(pcPadDialogSlot(1)==0); /* custom physical binding */
    CHECK(pcPadDialogSlot(0)<0); /* unbound: never display an actionable Circle */
    CHECK(padKey(4, 0) == SDL_SCANCODE_X); /* device profiles don't alter the keyboard */
    padSelectProfile(1);
    CHECK(padGamepadInput(4) == SDL_GAMEPAD_BUTTON_SOUTH && padStickDeadzone() == 75);
    CHECK(strcmp(padInputLabel(padGamepadInput(4)), "A") == 0);
    CHECK(strcmp(padInputLabel(PAD_INPUT_LEFT_TRIGGER), "LT") == 0);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_SOUTH)==PAD_GLYPH_A);
    CHECK(padInputGlyph(PAD_INPUT_LEFT_TRIGGER)==PAD_GLYPH_LT);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_BACK)==PAD_GLYPH_VIEW);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2)==PAD_GLYPH_P2);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)==PAD_GLYPH_P3);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_TOUCHPAD)==PAD_GLYPH_TOUCHPAD);
    /* Every bindable SDL button has a distinct, meaningful prompt. */
    for (int input=0;input<SDL_GAMEPAD_BUTTON_COUNT;++input)
        CHECK(padInputGlyph(input)!=PAD_GLYPH_OTHER);
    notify(SDL_EVENT_GAMEPAD_BUTTON_DOWN,xbox);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_A && !strcmp(padActionLabel("cross"),"A"));
    CHECK(pcPadDialogSlot(1)<0 && pcPadDialogText(1)[1]==0x80+PAD_GLYPH_A);
    /* An edit-profile selection does not change the active pad's prompts. */
    padSelectProfile(0);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_A && padInputGlyph(SDL_GAMEPAD_BUTTON_EAST)==PAD_GLYPH_CIRCLE);

    /* A late release from the previous pad leaves the Xbox supplying prompts. */
    SDL_Event button = {0};
    button.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    button.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    button.gbutton.down = true;
    button.gbutton.which = ps;
    padDeviceEvent(&button);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_CIRCLE && !strcmp(padActionLabel("cross"), "Circle"));
    button.gbutton.which = xbox;
    padDeviceEvent(&button);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));
    button.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    button.gbutton.down = false;
    button.gbutton.which = ps;
    padDeviceEvent(&button);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);

    SDL_Event axis={0}; axis.type=SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which=ps; axis.gaxis.axis=SDL_GAMEPAD_AXIS_LEFTX; axis.gaxis.value=8192;
    padDeviceEvent(&axis); CHECK(padActionGlyph("cross")==PAD_GLYPH_A);
    axis.gaxis.value=8193; padDeviceEvent(&axis); CHECK(padActionGlyph("cross")==PAD_GLYPH_CIRCLE);
    notify(SDL_EVENT_GAMEPAD_BUTTON_DOWN,xbox);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));

    /* Trigger pulls hand off prompts, and neutral events leave ownership alone. */
    SDL_Event trigger = {0};
    trigger.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    trigger.gaxis.which = ps;
    trigger.gaxis.axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    trigger.gaxis.value = 16000;
    padDeviceEvent(&trigger);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_CIRCLE);
    trigger.gaxis.value = 0;
    padDeviceEvent(&trigger);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_CIRCLE);
    trigger.gaxis.which = xbox;
    trigger.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    trigger.gaxis.value = 16000;
    padDeviceEvent(&trigger);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A);
    trigger.gaxis.which = ps;
    trigger.gaxis.axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    trigger.gaxis.value = 0;
    padDeviceEvent(&trigger);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A);

    SDL_JoystickID extra = device("Extra gamepad", 0xc0de, 0x0001, "ps4");
    CHECK(extra != 0 && extra != ps && extra != xbox);
    notify(SDL_EVENT_GAMEPAD_ADDED, extra);
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);

    button.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    button.gbutton.down = true;
    button.gbutton.which = extra;
    padDeviceEvent(&button);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);

    notify(SDL_EVENT_GAMEPAD_BUTTON_DOWN, xbox);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));
    axis.gaxis.which = extra;
    axis.gaxis.value = 30000;
    padDeviceEvent(&axis);
    CHECK(padActionGlyph("cross") == PAD_GLYPH_A && !strcmp(padActionLabel("cross"), "A"));
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
    notify(SDL_EVENT_GAMEPAD_REMOVED, extra);
    CHECK(SDL_DetachVirtualJoystick(extra));

    /* All glyphs preserve the other packed dialogue plane and row padding. */
    for (int glyph=4;glyph<PAD_GLYPH_COUNT;++glyph) for (int odd=0;odd<2;++odd) {
        unsigned short pixels[13*5]; for (int i=0;i<13*5;++i) pixels[i]=0xa55a;
        pcPadPrintGlyph(pixels,5,odd,glyph);
        for (int y=0;y<13;++y) for (int x=0;x<12;++x) {
            unsigned bit=(x%4)*4+odd*2, mask=3u<<bit;
            unsigned want = glyph >= PAD_GLYPH_KEY_CIRCLE ? promptKeyIndex(pcPadKeyLabel(glyph),x,y) : promptIndex(glyph,x,y);
            CHECK(((pixels[y*5+x/4]>>bit)&3)==want);
            CHECK((pixels[y*5+x/4]&~(odd?0xcccc:0x3333))==(0xa55a&~(odd?0xcccc:0x3333)));
        }
        for (int y=0;y<13;++y) CHECK(pixels[y*5+3]==0xa55a && pixels[y*5+4]==0xa55a);
    }
    /* The pictures: a letter in its family's colour on the round button, near white on the solid style's
     * disc, cut out of the dialogue's ink disc; every visible texel semi-transparent as the game's own. */
    CHECK(promptTexel(PAD_GLYPH_A,5,2)==(0x8000|promptFaceColour(PAD_GLYPH_A)));
    CHECK(promptTexel(PAD_GLYPH_NINTENDO_A,5,2)==(0x8000|promptFaceColour(PAD_GLYPH_NINTENDO_A)));
    CHECK(promptFaceColour(PAD_GLYPH_A)!=promptFaceColour(PAD_GLYPH_NINTENDO_A));
    CHECK(promptTexel(PAD_GLYPH_A|3<<8,5,2)==0xf7de && promptTexel(PAD_GLYPH_A|3<<8,5,5)!=promptTexel(PAD_GLYPH_A,5,5));
    CHECK(promptIndex(PAD_GLYPH_A,5,2)==2 && promptIndex(PAD_GLYPH_A,5,9)==1 && promptIndex(PAD_GLYPH_A,0,0)==0);
    for (int glyph=4;glyph<PAD_GLYPH_COUNT;++glyph) for (int style=0;style<4;++style)
        for (int y=0;y<12;++y) for (int x=0;x<12;++x) {
            unsigned c=promptTexel(glyph|style<<8,x,y);
            CHECK(c==0 || (c&0x8000));
            CHECK((c==0)==(promptRadius2(x,y)>(style==3?140u:150u)));
        }
    SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_EAST, true);
    SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_UpdateJoysticks();
    CHECK(padGamepadHeld(ps, 4) && !padGamepadHeld(ps, 5) && padGamepadHeld(xbox, 4));
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTX, 16000);
    SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_RIGHTX, -30000);
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_RIGHTY, 16001);
    SDL_UpdateJoysticks();
    PadMenuInput sampled = padMenuInput(true);
    CHECK(sampled.held && sampled.down[4] && !sampled.down[5]);
    CHECK(sampled.rightX == -30000 / 32767.0f && sampled.rightY == 16001 / 32767.0f);
    neutral(pj); neutral(xj);
    PadMenuInput released = padMenuInput(true);
    CHECK(sampled.down[4] && !released.down[4] && !released.held);
    CHECK(released.rightX == 0 && released.rightY == 0);
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 8192);
    SDL_UpdateJoysticks();
    CHECK(!padGamepadHeld(ps, 3));
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, 8193);
    SDL_UpdateJoysticks();
    CHECK(padGamepadHeld(ps, 3));
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, -8192);
    SDL_UpdateJoysticks();
    CHECK(!padGamepadHeld(ps, 2));
    SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, -8193);
    SDL_UpdateJoysticks();
    CHECK(padGamepadHeld(ps, 2));
    SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_LEFTX, 20000);
    SDL_UpdateJoysticks();
    CHECK(!padGamepadHeld(xbox, 3));
    /* Removing the active PlayStation leaves the Xbox supplying prompts. */
    CHECK(padProfileDevice(0) == ps && padProfileDevice(1) == xbox);
    notify(SDL_EVENT_GAMEPAD_BUTTON_DOWN, ps);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_CIRCLE && !strcmp(padActionLabel("cross"),"Circle"));
    bool readMode = strcmp(argv[2], "read") == 0;
    uint8_t detachFirst[8] = {0}, detachSecond[8] = {0};
    if (readMode) {
        CHECK(padKeyboardPort() == 0);
        neutral(pj);
        neutral(xj);
        CHECK(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
        InitPAD(detachFirst, sizeof(detachFirst), detachSecond, sizeof(detachSecond));
        StartPAD();
        padVBlank(); /* clear the startup input latch with both pads released */
        CHECK(SDL_SetJoystickVirtualButton(pj, SDL_GAMEPAD_BUTTON_EAST, true));
        CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_EAST, true));
        SDL_UpdateJoysticks();
        padVBlank();
        CHECK(detachFirst[0] == 0 && detachFirst[1] == 0x41 && detachFirst[2] == 0xff && detachFirst[3] == 0xbf);
        CHECK(detachSecond[0] == 0 && detachSecond[1] == 0x41 && detachSecond[2] == 0xff && detachSecond[3] == 0xdf);
    }
    SDL_CloseJoystick(pj);
    CHECK(SDL_DetachVirtualJoystick(ps));
    if (readMode) {
        padVBlank(); /* consume SDL's removal event on the first sample after detach */
        CHECK(padProfileDevice(0) == 0 && padProfileDevice(1) == xbox);
        CHECK(detachFirst[0] == 0 && detachFirst[1] == 0x41 && detachFirst[2] == 0xff && detachFirst[3] == 0xff);
        CHECK(detachSecond[0] == 0 && detachSecond[1] == 0x41 && detachSecond[2] == 0xff && detachSecond[3] == 0xdf);
        StopPAD();
        InitPAD(NULL, 0, NULL, 0);
        SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
        neutral(xj);
    }
    notify(SDL_EVENT_GAMEPAD_REMOVED, ps);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_A);
    CHECK(!strcmp(padActionLabel("cross"), "A"));
    CHECK(padProfileDevice(0) == 0 && padProfileDevice(1) == xbox);
    /* On reconnect, prompts follow the first occupied slot before any input. */
    SDL_JoystickID again = device("Polish PlayStation", 0xc0de, 0x0001, "ps4");
    CHECK(again != 0 && again != ps);
    notify(SDL_EVENT_GAMEPAD_ADDED, again);
    CHECK(padProfileDevice(0) == again && padProfileDevice(1) == xbox);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_CIRCLE && !strcmp(padActionLabel("cross"),"Circle"));
    /* The saved profile also follows the device across instance IDs. */
    padSelectProfile(0);
    CHECK(padGamepadInput(4) == SDL_GAMEPAD_BUTTON_EAST && padStickDeadzone() == 25);
    if (strcmp(argv[2], "read") == 0) {
        padResetGamepad();
        CHECK(padGamepadInput(4) == SDL_GAMEPAD_BUTTON_SOUTH && padStickDeadzone() == 50);
        CHECK(padGamepadInput(6) == SDL_GAMEPAD_BUTTON_NORTH); /* inherits customised default */
        padSetStickDeadzone(-10); CHECK(padStickDeadzone() == 0);
        padSetStickDeadzone(120); CHECK(padStickDeadzone() == 95);
        /* The default mapping's reset: buttons, stick D-pad and deadzone,
         * and the device profile just reset inherits the restored default.
         * The clamp checks above saved every key of profile 0 explicitly,
         * so reset it again to make it inherit. */
        padResetGamepad();
        CHECK(padGamepadInput(6) == SDL_GAMEPAD_BUTTON_NORTH && padStickDeadzone() == 50);
        CHECK(padProfileDevice(0) == again && padProfileDevice(1) == xbox);
        char xboxGuid[33], xboxStickKey[96];
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(xbox), xboxGuid, sizeof(xboxGuid));
        snprintf(xboxStickKey, sizeof(xboxStickKey), "pad_%s_stick_dpad", xboxGuid);
        padSelectProfile(1);
        padSetStickDpad(0);
        CHECK(!padStickDpad() && setting(xboxStickKey, "0"));
        padSelectProfile(-1);
        padSetStickDpad(0);
        CHECK(!padStickDpad() && setting("pad_stick_dpad", "0"));
        padSelectProfile(0);
        CHECK(!padStickDpad()); /* inherits the disabled default before reset */
        padSelectProfile(-1);
        padResetGamepad();
        CHECK(padGamepadInput(6) == SDL_GAMEPAD_BUTTON_WEST && padStickDpad() && padStickDeadzone() == 50);
        padSelectProfile(0);
        CHECK(padGamepadInput(6) == SDL_GAMEPAD_BUTTON_WEST);
        CHECK(padStickDpad());
        padSelectProfile(1);
        CHECK(!padStickDpad() && setting(xboxStickKey, "0"));

        pj = SDL_OpenJoystick(again);
        CHECK(pj != NULL);
        neutral(pj); neutral(xj);
        CHECK(SDL_SetJoystickVirtualAxis(pj, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX));
        CHECK(SDL_SetJoystickVirtualAxis(xj, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX));
        /* Cross confirms that the Xbox input is being read. */
        CHECK(SDL_SetJoystickVirtualButton(xj, SDL_GAMEPAD_BUTTON_SOUTH, true));
        SDL_UpdateJoysticks();
        CHECK(padGamepadHeld(again, 3));
        CHECK(!padGamepadHeld(xbox, 3) && padGamepadHeld(xbox, 4));
        neutral(pj); neutral(xj);
        SDL_CloseJoystick(pj);
    }
    notify(SDL_EVENT_GAMEPAD_REMOVED, again);
    notify(SDL_EVENT_GAMEPAD_REMOVED, xbox);
    CHECK(padActionLabel("cross") == NULL);
    CHECK(padActionGlyph("cross")==PAD_GLYPH_NONE && pcPadPromptGlyph(1)==PAD_GLYPH_CROSS);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_SOUTH), "South") == 0);
    /* Nintendo's A/B and X/Y labels follow its physical button positions. */
    SDL_JoystickID nintendo=device("Polish Nintendo",0xc0de,0x0001,"switchpro");
    CHECK(nintendo!=0); notify(SDL_EVENT_GAMEPAD_ADDED,nintendo); padSelectProfile(0);
    pcPadAttackPositions(positions);
    CHECK(positions[0] == 0 && positions[1] == 1);
    CHECK(positions[2] == (padGamepadInput(6) == SDL_GAMEPAD_BUTTON_NORTH ? 3 : 2));
    CHECK(positions[2] + positions[3] == 5);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_SOUTH)==PAD_GLYPH_NINTENDO_B);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_EAST)==PAD_GLYPH_NINTENDO_A);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_WEST)==PAD_GLYPH_NINTENDO_Y);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_NORTH)==PAD_GLYPH_NINTENDO_X);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_SOUTH), "B") == 0);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_EAST), "A") == 0);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_WEST), "Y") == 0);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_NORTH), "X") == 0);
    CHECK(padInputGlyph(PAD_INPUT_LEFT_TRIGGER)==PAD_GLYPH_ZL);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)==PAD_GLYPH_L);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_MISC1)==PAD_GLYPH_CAPTURE);
    /* button_symbols: another family's symbols, each face button's by its place; the pad's own family
     * keeps the pad's own symbols. */
    padSetButtonSymbols(PAD_SYMBOLS_PLAYSTATION);
    CHECK(padButtonSymbols()==PAD_SYMBOLS_PLAYSTATION && setting("button_symbols","1"));
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_SOUTH)==PAD_GLYPH_CROSS && padInputGlyph(SDL_GAMEPAD_BUTTON_EAST)==PAD_GLYPH_CIRCLE);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_WEST)==PAD_GLYPH_SQUARE && padInputGlyph(SDL_GAMEPAD_BUTTON_NORTH)==PAD_GLYPH_TRIANGLE);
    CHECK(padInputGlyph(PAD_INPUT_LEFT_TRIGGER)==PAD_GLYPH_L2 && padInputGlyph(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)==PAD_GLYPH_R1);
    CHECK(strcmp(padInputLabel(PAD_INPUT_RIGHT_TRIGGER), "R2") == 0);
    CHECK(strcmp(padInputLabel(SDL_GAMEPAD_BUTTON_BACK),"Select")==0 && strcmp(padActionLabel("cross"),"Cross")==0);
    CHECK(pcPadPromptGlyph(1)==PAD_GLYPH_CROSS && pcPadPromptGlyph(0)==PAD_GLYPH_CIRCLE && pcPadDialogSlot(1)==1);
    padSetButtonSymbols(PAD_SYMBOLS_XBOX);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_SOUTH)==PAD_GLYPH_A && padInputGlyph(SDL_GAMEPAD_BUTTON_EAST)==PAD_GLYPH_B);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_WEST)==PAD_GLYPH_X && padInputGlyph(SDL_GAMEPAD_BUTTON_NORTH)==PAD_GLYPH_Y);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)==PAD_GLYPH_LB && pcPadPromptGlyph(1)==PAD_GLYPH_A);
    CHECK(strcmp(padInputLabel(PAD_INPUT_RIGHT_TRIGGER), "RT") == 0);
    padSetButtonSymbols(PAD_SYMBOLS_NINTENDO);
    CHECK(padInputGlyph(SDL_GAMEPAD_BUTTON_SOUTH)==PAD_GLYPH_NINTENDO_B && padInputGlyph(SDL_GAMEPAD_BUTTON_MISC1)==PAD_GLYPH_CAPTURE);
    CHECK(strcmp(padInputLabel(PAD_INPUT_RIGHT_TRIGGER), "ZR") == 0);
    settingsSet("button_symbols", "7"); /* out of range: Automatic */
    CHECK(padButtonSymbols()==PAD_SYMBOLS_AUTO && padInputGlyph(SDL_GAMEPAD_BUTTON_EAST)==PAD_GLYPH_NINTENDO_A);
    notify(SDL_EVENT_GAMEPAD_REMOVED,nintendo); CHECK(SDL_DetachVirtualJoystick(nintendo));
    /* No controller: the menus show keys alone; the game's prompts take the family's symbol of the
     * default mapping's input, or (Automatic) the game's own. */
    padSetButtonSymbols(PAD_SYMBOLS_XBOX);
    CHECK(padActionLabel("cross")==NULL && padActionGlyph("cross")==PAD_GLYPH_NONE);
    CHECK(pcPadPromptGlyph(1)==PAD_GLYPH_A && pcPadPromptGlyph(0)==PAD_GLYPH_B);
    padSetButtonSymbols(PAD_SYMBOLS_NINTENDO);
    CHECK(pcPadPromptGlyph(1)==PAD_GLYPH_NINTENDO_B && pcPadPromptGlyph(0)==PAD_GLYPH_NINTENDO_A);
    padSetButtonSymbols(PAD_SYMBOLS_AUTO);
    CHECK(pcPadPromptGlyph(1)==PAD_GLYPH_CROSS && setting("button_symbols","0"));
    CHECK(strcmp(padInputLabel(PAD_INPUT_RIGHT_TRIGGER), "Right trigger") == 0);
    SDL_CloseJoystick(xj);
    {
        /* The Battle arena's player 2 on the keyboard: with no second
         * gamepad, port 2 is connected while the keyboard plays there, and
         * the keyboard (nothing held) no longer reaches port 1. */
        CHECK(SDL_DetachVirtualJoystick(xbox) && SDL_DetachVirtualJoystick(again));
        uint8_t first[8] = {0}, second[8] = {0};
        InitPAD(first, sizeof(first), second, sizeof(second));
        StartPAD();
        padVBlank(); /* takes the detachments' events */
        padVBlank();
        CHECK(padProfileDevice(0) == 0 && padProfileDevice(1) == 0 && padKeyboardPort() == 0);
        CHECK(first[0] == 0x00 && second[0] == 0xff);
        padSetKeyboardPort(1);
        padVBlank();
        CHECK(padKeyboardPort() == 1 && first[0] == 0x00 && second[0] == 0x00 && second[2] == 0xff &&
              second[3] == 0xff);
        padSetKeyboardPort(0);
        padVBlank();
        CHECK(padKeyboardPort() == 0 && second[0] == 0xff);
        InitPAD(NULL, 0, NULL, 0);
    }
    SDL_Quit();
    printf("pad profiles (%s): %d checks passed\n", argv[2], checks);
    return 0;
}
