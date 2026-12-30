#ifndef PORT_PAD_H
#define PORT_PAD_H

/*
 * The pads' bindings (pad.c) for the settings menu (port/src/ui): each PS1
 * button has up to two keys and one gamepad input, kept in settings.ini as
 * key_<name> and pad_<name>. A change applies at once and is written at once.
 */

#include <SDL3/SDL.h>
#include "prompt.h"

#define PAD_BUTTONS 16 /* up down left right cross circle square triangle l1 r1 l2 r2 start select l3 r3 */
#define PAD_KEYS 2

/* Gamepad inputs: an SDL_GamepadButton, or one of these. */
#define PAD_INPUT_NONE (-1)
#define PAD_INPUT_LEFT_TRIGGER (-2)
#define PAD_INPUT_RIGHT_TRIGGER (-3)

void padPartyChangeSample(unsigned buttons, int cameraInUse); /* port 1 once a vblank, before Select filtering */
#define TURN_SPEED (2.2)    /* radians a second at full stick */
#define TILT_SPEED (1.1)
#define ZOOM_SPEED (0.9)    /* zoom factor change a second */
void padCameraInput(float* turn, float* tilt, float* zoom, int* recenter); /* the free field camera's stick and keys (-1..1 times the speed below; recenter once) */
void padCameraHold(int put); /* 0 keeps the sample, 1 puts it back, recenter included */
/* The right-stick camera's settings (pad.c, settings.ini; F1 > Camera > Camera stick):
 * the free camera in fields, the world map's and first-person look. */
int padCameraInvertX(void);                /* camera_invert_x: the right stick turns the other way */
void padSetCameraInvertX(int on);
int padCameraInvertY(void);                /* camera_invert_y: the right stick tilts the other way */
void padSetCameraInvertY(int on);
int padCameraTurnSpeed(void);              /* camera_turn_speed: percentage, 25..300; default 100 */
void padSetCameraTurnSpeed(int percent);
int padCameraTiltSpeed(void);              /* camera_tilt_speed: percentage, 25..300; default 100 */
void padSetCameraTiltSpeed(int percent);
int padCameraDeadzone(void);               /* camera_stick_deadzone: percentage, 0..60; default 20 */
void padSetCameraDeadzone(int percent);
/* First-person mouse look's motion (pixels; right and down positive) through the invert and
 * speed settings. */
void padCameraMouse(float* dx, float* dy);
const char* padButtonName(int button);  /* "cross": the settings keys' suffix */
const char* padButtonLabel(int button); /* "Cross" */

SDL_Scancode padKey(int button, int slot); /* SDL_SCANCODE_UNKNOWN: none */
SDL_Scancode padDefaultKey(int button, int slot); /* what padResetKeys binds */
/* Bind a key (SDL_SCANCODE_UNKNOWN clears): taken from any other button. */
void padSetKey(int button, int slot, SDL_Scancode key);
void padResetKey(int button, int slot); /* back to padDefaultKey, as padSetKey */
int padKeyReserved(SDL_Scancode key);      /* F1-F12, Escape: hotkeys, never bound */

int padGamepadInput(int button);           /* PAD_INPUT_* or an SDL_GamepadButton */
int padDefaultGamepadInput(int button);    /* what padResetGamepad binds */
void padSetGamepadInput(int button, int input); /* taken from any other button */
int padStickDpad(void);                    /* the left stick drives the D-pad too */
void padSetStickDpad(int on);
int padBackgroundInput(void);               /* the controller plays while the window is not focused */
void padSetBackgroundInput(int on);
int padStickDeadzone(void);                /* percentage, 0..95; default 50 */
void padSetStickDeadzone(int percent);
/* -1 edits the default mapping; 0/1 edits that connected controller's
 * profile. GUID plus serial when available; otherwise a model shares it. */
int padProfilePort(void);
void padSelectProfile(int port);
SDL_JoystickID padProfileDevice(int port);
const char* padProfileName(int port);
/* The same effective mapping and thresholds for gameplay and both host UIs. */
int padGamepadHeld(SDL_JoystickID device, int button);
const char* padInputLabel(int input);      /* selected controller's physical label */
const char* padActionLabel(const char* button); /* last deliberately used pad's mapped label, NULL without one */
/* button_symbols: the symbols the labels and prompts give a controller's buttons. Automatic: the
 * controller's own; else one family's on every controller, by the button's place on the pad. Keyboard: the
 * game's prompts show the keys bound to the buttons (prompt.h PAD_GLYPH_KEY_*); the labels the pad's own. */
enum { PAD_SYMBOLS_AUTO, PAD_SYMBOLS_PLAYSTATION, PAD_SYMBOLS_XBOX, PAD_SYMBOLS_NINTENDO, PAD_SYMBOLS_KEYBOARD,
       PAD_SYMBOLS_COUNT };
enum { PAD_MENU_EITHER, PAD_MENU_GUIDE, PAD_MENU_STICKS, PAD_MENU_PAIR, PAD_MENU_COUNT };
int padMenuShortcut(void);
void padMenuPair(int pair[2]); /* distinct physical inputs, independent of PS1 bindings */
void padSetMenuPair(int first, int second);
int padButtonSymbols(void);
void padSetButtonSymbols(int symbols);
/* A launched netplay window owns the pad until the user focuses the lobby again. */
void padSessionWindow(int open);
SDL_JoystickID* padMenuGamepads(int* count);
typedef struct {
    bool down[PAD_BUTTONS];
    float rightX, rightY, leftX, leftY;
    bool held; /* any physical button or trigger, only sampled when checking for release */
} PadMenuInput;
/* One navigation pass across the controllers allowed by the focus and session rules. */
PadMenuInput padMenuInput(bool checkRelease);
/* Photo mode keeps the left stick separate from the D-pad. Between vblanks
 * use the menu's keys (by scancode) and controller sample without consuming
 * the game's recentre or changing its camera, scripts or chord state. */
PadMenuInput padPhotoInput(bool checkRelease);
typedef struct {
    float turn, tilt, zoom, right, up;
} PadPhotoCamera;
PadPhotoCamera padPhotoCamera(const PadMenuInput* pad, const bool* keys, bool zoomHeld);
int padDeviceEvent(const SDL_Event* event); /* nonzero: this input belongs to the session window */
/* SDL's event pump for what may run on the game's stack (the vblank, the settings menu, the Extras opened from
 * it): the SDL call alone runs on the thread's own stack (pad.c). Nothing else in port/src calls SDL's poll or
 * wait itself (tools/test_event_poll_stack.py). */
bool padPollEvent(SDL_Event* event);       /* SDL_PollEvent */
bool padWaitEvent(Sint32 timeoutMs);       /* SDL_WaitEventTimeout with no event: what came stays queued */
const char* padInputName(int input);       /* SDL's name ("a", "leftshoulder", "lefttrigger") or "none" */
int padInputFromName(const char* name);

void padResetKeys(void);                   /* the defaults (pad.c's header) */
void padResetGamepad(void);

/* Resolve a SDL_SCANCODE_COUNT keyboard snapshot using the current bindings. */
Uint16 padKeyboardButtons(const bool* keys);

/* The arena requests port 1 (0, the default) or port 2 (1). The getter also
 * reflects story battles. On a change, held keys wait for release. Not saved. */
void padSetKeyboardPort(int port);
int padKeyboardPort(void);

/* Regional face-button conventions, independent of physical bindings. */
int padRegionalControls(int japaneseGame);
void padSetRegionalControls(int japaneseGame, int on);
int padJapaneseControls(void);
/* The disc in use comes with the Japanese buttons (a mod's own: pad.c regionalSwap), and whether they apply
 * (settings.ini disc_controls, 1 by default; 0: the player's own, jp_controls_us). */
int padDiscJapaneseControls(void);
int padDiscControlsFollowed(void);
void padSetDiscControlsFollowed(int on);
const char* padConfirmButton(void);
const char* padCancelButton(void);
unsigned pcPadRegionalButtons(unsigned buttons);
int pcPadPromptSlot(int slot);

#endif /* PORT_PAD_H */
