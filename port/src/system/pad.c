/*
 * Pads (LIBAPI InitPAD/StartPAD, the BIOS pad reader) from SDL keyboard and
 * gamepads, and the window's event pump. Both run in the vblank interrupt,
 * before the game's vsync callback, as the BIOS reads the pads on the PS1.
 *
 * Each pad reports a digital pad: status 0, type 0x41, two bytes of buttons,
 * active low (bit order: Select L3 R3 Start Up Right Down Left, then L2 R2 L1
 * R1 Triangle Circle Cross Square). Port 1 is the keyboard and the first
 * gamepad; port 2 the second gamepad (no controller without one).
 *
 * Pad 1 is the controller played last (xg-zag0g): a new press on pad 2's
 * controller, or on the only one left when pad 1 has none, moves it to pad 1
 * and pad 1's to pad 2, unless pad 2 has a player of its own (arena.h
 * pcArenaPad2Playing: Battling's PLAYER1 VS PLAYER2 or a PRACTICE with USER
 * on Gear 2, a versus battle whose player 2 is not the COM, a minigame match
 * for two players; the keyboard or a script on pad 2). A receiver that shows
 * up as a controller with its own pad off takes pad 1 when it connects first;
 * the one played then takes it over. With a second player in the party,
 * the first controller played keeps pad 1 until it disconnects.
 *
 * Keyboard:  arrows      D-pad          X  Cross       C  Circle
 *            Z  Square   S  Triangle    Q  L1          E  R1
 *            1  L2       3  R2          Return  Start  Backspace or Right Shift  Select
 *            (the defaults: settings.ini key_<button>=<SDL key name>[,<second>],
 *            e.g. key_cross=X, key_select=Backspace,Right Shift; "none")
 *            F1  the settings menu (port/src/ui; the game pauses while it is open)
 *            F2  swap discs when the game asks for one (port/src/cd/swap.c)
 *            Tab in a battle, with Battle speed on: 1x, 2x, 4x (battlespeed.c,
 *                battle_speed_key; the pad's Select+R2 too, battle_speed_button);
 *                on the field and the world map, with Field speed on, the same
 *                for it (field_speed_key, field_speed_button; selectchord.h)
 *            H   with Dialogue backlog on: the text shown so far (backlog.c;
 *                the pad's Select+Square too)
 *            T   with Second language on: hold for one line (R2 too).
 *                Ctrl+T or Select+Triangle swaps the languages (secondtext.c)
 *            P   with Photo mode on: stop for a photo (the pad's Select+Circle too)
 * Display:   F3  aspect: 4:3, 1:1 (square pixels), 16:9, 16:10, 21:9, 32:9
 *            F4  scale: fit, integer, stretch
 *            Shift+F4  resolution: exact 1x, or back to the upscaled
 *                choice (auto at first; port/src/gpu/hires.c)
 *            F5  filter: nearest, linear, sharp, bicubic, xbr
 *            F6  wide fill, for a 4:3 picture in a wide frame (movies, screens
 *                that stay 4:3): bars, zoom (scaled to the frame's width,
 *                top and bottom cut), blur
 *            F11 or Alt+Enter  fullscreen (either Enter key is kept from the game)
 *            Each is kept in settings.ini and noted in the window's corner
 *            (port/src/gpu/present.c).
 * Gamepad:   by position (south Cross, east Circle, west Square, north
 *            Triangle), shoulders L1/R1, triggers L2/R2, stick clicks L3/R3,
 *            back Select; the left stick also drives the D-pad (the defaults:
 *            pad_<button>=<SDL gamepad button name, lefttrigger, righttrigger
 *            or none>, pad_stick_dpad=1). The buttons are <button>: up down
 *            left right cross circle square triangle l1 r1 l2 r2 start select
 *            l3 r3. The settings menu rebinds them (pad.h). Guide (Home,
 *            PS), or both stick clicks together by default (menu_shortcut).
 *            After the menu closes, the keyboard and gamepads read as
 *            released until every button is let go (scripts are not held).
 * Mouse:     left button confirm, right cancel, wheel the D-pad, side
 *            buttons L1/R1 (mouse.c; mouse_game=0 turns it off).
 *
 * XG_PAD_SCRIPT=file: scripted input for headless runs, replacing live input
 * on port 1 and disconnecting port 2. A line "<vsync> <buttons>" makes
 * port 1 hold those buttons from that vblank on (hex, the game's active-high bit order:
 * 0x0800 Start, 0x0040 Cross, 0x1000 Up...). A line
 * "<vsync> key <name>" presses a hotkey at that vblank (an SDL key name,
 * "Alt+", "Ctrl+" or "Shift+" allowed: "900 key F3", "1200 key Alt+Return").
 * '#' starts a comment even immediately after a button mask or key name.
 * On either port "<vsync> stick <x> <y>" holds a left stick alongside the
 * buttons until the next stick line (-1..1, right and down positive, default
 * dead zone). Stick lines alone make a script. A load or rewind selects the
 * line at the restored vblank. Broken lines and the replay pad's stick
 * lines are ignored.
 *
 * XG_PAD_SCRIPT2=file: the same for port 2 (the second player: Battling's
 * PLAYER1 VS PLAYER2, the Battle arena, port/src/system/arena.h); with it
 * port 2 is connected and reads only the script.
 *
 * XG_CAMERA_SCRIPT=file: scripted camera input for headless runs (the
 * channel's videos, tools/publish/reel.py), as XG_PAD_SCRIPT is the pad's:
 * each line is "<vsync> <turn> <tilt> <zoom>", and from that vblank on the
 * free camera, first-person view and battle camera get those values as from
 * the right stick (-1..1: turn right, tilt up and zoom out positive, as the
 * keys L, I and O give them); "<vsync> recenter" returns to the game's view.
 * '#' starts a comment. The line is found by the vblank count each time, so
 * a state load or a rewind replays it.
 *
 * padSetKeyboardPort(1): the keyboard plays on port 2 instead of port 1 (the
 * Battle arena's second player on the keyboard while the first has the
 * gamepad). Story battles can also give it to player 2 (pcPartyKeyboard2).
 * Port 2 is connected then. Keys held across a move wait for release.
 *
 * XG_SLOWDOWN_PAD=file: while the slowdown replay is lined up with its log
 * (port/src/system/slowdown.c), port 1 reads this script instead, on the
 * log's vblanks: the reference run's own pad script.
 *
 * SendPAD registers the actuator buffers the game updates each frame; its
 * motor and the port's own feedback become gamepad rumble (rumble.c,
 * settings.ini vibration=, vibration_strength=).
 *
 * pad_log=<file> (settings.ini, or XG_PAD_LOG): a diagnostic log of the
 * input as the port sees it: every keyboard event SDL delivers ("key
 * <vblank> <scancode name> down|up[ repeat]") and port 1's buttons at each
 * vblank they change ("vb <vblank> <buttons> kbd=<keyboard's> pad=<gamepad's>
 * mouse=<mouse's>", hex, the game's active-high bit order). For keys that
 * seem to go missing between a streaming client, the compositor and the
 * game.
 */

#include <SDL3/SDL.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd.h"
#include "common.h"
#include "game/menu/shortcut.h"
#include "gamestack.h"
#include "gpu/gpu.h"
#include "keyname.h"
#include "l10n.h" /* N_: the notices (gpu.h presentNotice) */
#include "mouse.h"
#include "pc_camera.h"
#include "pc_gameplay.h"
#include "pc_wide.h"
#include "rumble.h"
#include "pad.h"
#include "photo.h"
#include "savestate.h"
#include "settings.h"
#include "netplay.h"
#include "system.h"
#include "touch.h"
#include "uihooks.h" /* the settings menu: uiRequestToggle, uiEvent, uiVBlank, its sections' hotkeys */
#include "gpu/shaders/prompt.glsl"
#include "pc_perfectworks.h"
#include "pc_pad.h"
#include "env.h"
/* perfectworks.c (weak: the pad test links this file without it) */
extern int pcPerfectWorks(int feature) __attribute__((weak));
extern int perfectWorksJapaneseControlsData(void) __attribute__((weak));
/* arena.c (weak, as above): pad 2 has a player of its own now */
extern int pcArenaPad2Playing(void) __attribute__((weak));
extern int pcArenaPadsHeld(void) __attribute__((weak));
extern int pcArenaMatchOn(void) __attribute__((weak));
extern int pcArenaSession(void) __attribute__((weak));
extern int pcVersusSession(void) __attribute__((weak));
/* partylead.c (weak): a second player in the story party */
extern int pcPartyPad2Playing(void) __attribute__((weak));
extern int pcPartyKeyboard2(void) __attribute__((weak));
extern int pcGameplayStickWalk(void) __attribute__((weak));
/* freecam.c (weak, as above): the free camera works on the world map with either engine */
extern int pcFreeCameraEnabled(void) __attribute__((weak));
extern int pcBattleCameraShown(void) __attribute__((weak));
#ifndef __ANDROID__
extern int secondWindowEvent(SDL_Event* e) __attribute__((weak)); /* absent from the pad test */
extern void secondScreenAfterEvents(void) __attribute__((weak));
#endif

#define BTN_L2 0x0001
#define BTN_R2 0x0002
#define BTN_L1 0x0004
#define BTN_R1 0x0008
#define BTN_TRIANGLE 0x0010
#define BTN_CIRCLE 0x0020
#define BTN_CROSS 0x0040
#define BTN_SQUARE 0x0080
#define BTN_SELECT 0x0100
#define BTN_L3 0x0200
#define BTN_R3 0x0400
#define BTN_START 0x0800
#define BTN_UP 0x1000
#define BTN_RIGHT 0x2000
#define BTN_DOWN 0x4000
#define BTN_LEFT 0x8000
#define BTN_DIRECTIONS (BTN_UP | BTN_RIGHT | BTN_DOWN | BTN_LEFT)

#define TRIGGER_THRESHOLD 8192

static u8* padBuffer[2];
static s32 padLength[2];
static SDL_JoystickID promptPad;
static int padStarted;
static u16 heldForFight[2]; /* buttons down at the end of a fight's intro, until released */
static u16 heldForShortcuts; /* the local player's hold, before the online exchange */
static FILE* padLog;     /* pad_log / XG_PAD_LOG (none: NULL) */
static int padLogChecked;
static u16 padLogLast = 0xFFFF;

static void padLogOpen(void) {
    if (padLogChecked) return;
    padLogChecked = 1;
    const char* path = settingsGet("pad_log");
    if (path != NULL && path[0] != '\0' && strcmp(path, "0") != 0 && strcmp(path, "none") != 0) {
        padLog = fopen(path, "w");
        if (padLog != NULL) {
            fprintf(padLog, "# xenogears pad log: key <vblank> <scancode> down|up[ repeat]; vb <vblank> <port1> kbd= pad= mouse=\n");
            fflush(padLog);
        }
    }
}
static u8* actuator[2];
static SDL_Gamepad* gamepads[2];
static u16 gamepadHeld[2]; /* each pad's controller's buttons at the last vblank (0xFFFF: just connected) */
static bool gamepadPlayed[2]; /* a new press since this controller connected */
static int sessionWindowOpen;
static enum { PAD_HERE, PAD_IN_SESSION, PAD_WAIT_RELEASE } padOwner;
static int returnTaken; /* One bit per Enter key used for fullscreen, until that key comes up. */
static int heldAfterMenu; /* the settings menu closed: real input reads released until let go */

typedef struct {
    float x, y;
    u16 directions, other; /* separate even when a button presses the same direction */
} StickSample;

/* Written at vblank and read on the same game thread. A game frame can
 * see the union of several vblanks. Never combine their stick positions. */
static struct {
    StickSample samples[8];
    int wait;
} stickHistory[2];

static void holdAfterMenu(void) {
    heldAfterMenu = 1;
    memset(stickHistory, 0, sizeof(stickHistory));
}

typedef struct {
    int64_t vsync;
    u16 buttons;
    float x, y;
} ScriptStep;

typedef struct {
    ScriptStep* steps;
    int count;
    int pos;
} Script;

static Script script;       /* XG_PAD_SCRIPT, on this run's vblanks */
static Script replayScript; /* XG_SLOWDOWN_PAD, on the replayed log's vblanks */
static Script script2;      /* XG_PAD_SCRIPT2: port 2, on this run's vblanks */
static int keyboardPort;    /* the port the keyboard plays on now */
static bool arenaKeyboard;  /* the arena's own request, independent of the party */
static bool keysAtPortChange[SDL_SCANCODE_COUNT];

static int replayPadActive(int64_t* logNow) {
    return replayScript.count > 0 && slowdownLogVBlank(logNow);
}

int pcPadStick(int port, unsigned directions, float* x, float* y) {
    int64_t logNow;
    if (port < 0 || port > 1 || !directions || !x || !y || netplayActive() || replayPadActive(&logNow)) return 0;
    for (size_t i = 0; i < SDL_arraysize(stickHistory[port].samples); i++) {
        const StickSample* s = &stickHistory[port].samples[i];
        if (s->directions != directions || s->other) continue;
        *x = s->x;
        *y = s->y;
        return 1;
    }
    return 0;
}

/* XG_PAD_SCRIPT's hotkeys. */
static struct {
    int64_t vsync;
    SDL_Scancode key;
    SDL_Keymod mod;
} *scriptKeys;
static int scriptKeyCount;
static int scriptKeyPos;

/* The PS1 buttons and their default keys and gamepad inputs (pad.h). */
static const struct {
    const char* name; /* settings: key_<name>, pad_<name> */
    const char* label;
    u16 bit;
    SDL_Scancode keys[2];
    int pad; /* SDL_GamepadButton or PAD_INPUT_* */
} buttonInfo[PAD_BUTTONS] = {
    {"up", "Up", BTN_UP, {SDL_SCANCODE_UP}, SDL_GAMEPAD_BUTTON_DPAD_UP},
    {"down", "Down", BTN_DOWN, {SDL_SCANCODE_DOWN}, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {"left", "Left", BTN_LEFT, {SDL_SCANCODE_LEFT}, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
    {"right", "Right", BTN_RIGHT, {SDL_SCANCODE_RIGHT}, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {"cross", "Cross", BTN_CROSS, {SDL_SCANCODE_X}, SDL_GAMEPAD_BUTTON_SOUTH},
    {"circle", "Circle", BTN_CIRCLE, {SDL_SCANCODE_C}, SDL_GAMEPAD_BUTTON_EAST},
    {"square", "Square", BTN_SQUARE, {SDL_SCANCODE_Z}, SDL_GAMEPAD_BUTTON_WEST},
    {"triangle", "Triangle", BTN_TRIANGLE, {SDL_SCANCODE_S}, SDL_GAMEPAD_BUTTON_NORTH},
    {"l1", "L1", BTN_L1, {SDL_SCANCODE_Q}, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {"r1", "R1", BTN_R1, {SDL_SCANCODE_E}, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {"l2", "L2", BTN_L2, {SDL_SCANCODE_1}, PAD_INPUT_LEFT_TRIGGER},
    {"r2", "R2", BTN_R2, {SDL_SCANCODE_3}, PAD_INPUT_RIGHT_TRIGGER},
    {"start", "Start", BTN_START, {SDL_SCANCODE_RETURN}, SDL_GAMEPAD_BUTTON_START},
    {"select", "Select", BTN_SELECT, {SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_RSHIFT}, SDL_GAMEPAD_BUTTON_BACK},
    {"l3", "L3", BTN_L3, {SDL_SCANCODE_UNKNOWN}, SDL_GAMEPAD_BUTTON_LEFT_STICK},
    {"r3", "R3", BTN_R3, {SDL_SCANCODE_UNKNOWN}, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
};

typedef struct {
    int pad[PAD_BUTTONS];
    int stickDpad;
    int deadzone; /* percent; 50 gives the original 16384 threshold */
    char prefix[64];
    uint64_t menuHeld; /* physical buttons, follows this controller across port swaps */
} GamepadBindings;

/* Keyboard and the fallback mapping; device profiles inherit this mapping
 * until a player customises them. The runtime instance ID is never saved. */
static struct {
    int loaded;
    SDL_Scancode keys[PAD_BUTTONS][PAD_KEYS];
    GamepadBindings gamepad;
} bind;
static GamepadBindings profiles[2];
static int selectedProfile;

/* A dead-zone percent kept to 0..95. */
static int clampDeadzone(int percent) {
    return SDL_clamp(percent, 0, 95);
}

/* The left-stick axis threshold of a profile: the D-pad and the prompts
 * share it, so a stick past it both presses and claims the prompts. */
static int stickThreshold(const GamepadBindings* profile) {
    return profile->deadzone * 32768 / 100;
}

/* ---- bindings ---- */

/* A key's name in a key_<button> list: SDL's, but a word for the two whose SDL name holds the list's separator. */
static const char* keyListName(SDL_Scancode key) {
    switch (key) {
    case SDL_SCANCODE_COMMA:
        return "Comma";
    case SDL_SCANCODE_KP_COMMA:
        return "KeypadComma";
    default:
        return SDL_GetScancodeName(key);
    }
}

static SDL_Scancode keyFromListName(const char* name) {
    if (SDL_strcasecmp(name, "Comma") == 0) {
        return SDL_SCANCODE_COMMA;
    }
    if (SDL_strcasecmp(name, "KeypadComma") == 0) {
        return SDL_SCANCODE_KP_COMMA;
    }
    return SDL_GetScancodeFromName(name);
}

static void loadBindings(void) {
    if (bind.loaded) {
        return;
    }
    bind.loaded = 1;
    settingsDescribe("key_up", "key_<button>, pad_<button>: the keys (SDL key names, two at most, separated by a "
                               "comma, or none; use Comma for the comma key and KeypadComma for the keypad's) "
                               "and the gamepad input "
                               "(an SDL gamepad button name, lefttrigger, "
                               "righttrigger or none) for each PS1 button");
    settingsDescribe("pad_stick_dpad", "pad_stick_dpad: 1 if the left stick also drives the D-pad");
    for (int i = 0; i < PAD_BUTTONS; i++) {
        char key[32];
        snprintf(key, sizeof(key), "key_%s", buttonInfo[i].name);
        const char* v = settingsGet(key);
        bind.keys[i][0] = buttonInfo[i].keys[0];
        bind.keys[i][1] = buttonInfo[i].keys[1];
        if (v != NULL) {
            bind.keys[i][0] = bind.keys[i][1] = SDL_SCANCODE_UNKNOWN;
            char text[96];
            snprintf(text, sizeof(text), "%s", v);
            char* save = NULL;
            int n = 0;
            for (char* t = SDL_strtok_r(text, ",", &save); t != NULL && n < PAD_KEYS; t = SDL_strtok_r(NULL, ",", &save)) {
                while (*t == ' ') {
                    t++;
                }
                if (SDL_strcasecmp(t, "none") == 0) {
                    continue;
                }
                SDL_Scancode code = keyFromListName(t);
                if (code == SDL_SCANCODE_UNKNOWN) {
                    fprintf(stderr, "pad: %s: unknown key '%s'\n", key, t);
                } else if (padKeyReserved(code)) {
                    fprintf(stderr, "pad: %s: reserved key '%s'\n", key, t);
                } else {
                    bind.keys[i][n++] = code;
                }
            }
        }
        snprintf(key, sizeof(key), "pad_%s", buttonInfo[i].name);
        v = settingsGet(key);
        bind.gamepad.pad[i] = buttonInfo[i].pad;
        if (v != NULL) {
            int input = padInputFromName(v);
            if (input == PAD_INPUT_NONE && SDL_strcasecmp(v, "none") != 0) {
                fprintf(stderr, "pad: %s: unknown gamepad input '%s'\n", key, v);
            } else {
                bind.gamepad.pad[i] = input;
            }
        }
    }
    bind.gamepad.stickDpad = settingsBool("pad_stick_dpad", 1);
    bind.gamepad.deadzone = clampDeadzone(settingsInt("pad_stick_deadzone", 50));
    settingsDescribe("pad_stick_deadzone", "pad_stick_deadzone: left-stick D-pad threshold in percent (0..95, default 50)");
}

static void profileKey(const GamepadBindings* profile, const char* name, char* out, size_t size) {
    snprintf(out, size, "pad_%s%s", profile->prefix, name);
}

static void loadProfile(int port) {
    char prefix[64], key[96];
    snprintf(prefix, sizeof(prefix), "%s", profiles[port].prefix);
    profiles[port] = bind.gamepad;
    snprintf(profiles[port].prefix, sizeof(profiles[port].prefix), "%s", prefix);
    GamepadBindings* profile = &profiles[port];
    for (int b = 0; b < PAD_BUTTONS; b++) {
        profileKey(profile, buttonInfo[b].name, key, sizeof(key));
        const char* value = settingsGet(key);
        if (value != NULL && value[0] != '\0') {
            int input = padInputFromName(value);
            if (input != PAD_INPUT_NONE || SDL_strcasecmp(value, "none") == 0) {
                profile->pad[b] = input;
            }
        }
    }
    profileKey(profile, "stick_dpad", key, sizeof(key));
    profile->stickDpad = settingsBool(key, bind.gamepad.stickDpad);
    if (!profile->stickDpad) memset(&stickHistory[port], 0, sizeof(stickHistory[port]));
    profileKey(profile, "stick_deadzone", key, sizeof(key));
    profile->deadzone = clampDeadzone(settingsInt(key, bind.gamepad.deadzone));
}

static GamepadBindings* selectedBindings(void) {
    loadBindings();
    return selectedProfile >= 0 && gamepads[selectedProfile] != NULL ? &profiles[selectedProfile] : &bind.gamepad;
}

static void saveProfile(GamepadBindings* profile) {
    char key[96];
    for (int b = 0; b < PAD_BUTTONS; b++) {
        profileKey(profile, buttonInfo[b].name, key, sizeof(key));
        settingsSet(key, padInputName(profile->pad[b]));
    }
    profileKey(profile, "stick_dpad", key, sizeof(key));
    settingsSetInt(key, profile->stickDpad);
    profileKey(profile, "stick_deadzone", key, sizeof(key));
    settingsSetInt(key, profile->deadzone);
    settingsSave();
    /* Identical models without serial numbers deliberately share a profile;
     * default edits also reach devices that have no saved overrides. */
    for (int i = 0; i < 2; i++) {
        if (gamepads[i] != NULL) {
            uint64_t held = profiles[i].menuHeld;
            loadProfile(i);
            profiles[i].menuHeld = held; /* a rebind does not release a physical button */
        }
    }
}

static void saveKeys(int button) {
    char key[32], value[96] = "";
    snprintf(key, sizeof(key), "key_%s", buttonInfo[button].name);
    for (int k = 0; k < PAD_KEYS; k++) {
        SDL_Scancode code = bind.keys[button][k];
        if (code != SDL_SCANCODE_UNKNOWN) {
            size_t n = strlen(value);
            snprintf(value + n, sizeof(value) - n, "%s%s", n > 0 ? "," : "", keyListName(code));
        }
    }
    settingsSet(key, value[0] != '\0' ? value : "none");
}

const char* padButtonName(int button) {
    return buttonInfo[button].name;
}

const char* padButtonLabel(int button) {
    return buttonInfo[button].label;
}

SDL_Scancode padKey(int button, int slot) {
    loadBindings();
    return bind.keys[button][slot];
}

SDL_Scancode padDefaultKey(int button, int slot) {
    return buttonInfo[button].keys[slot];
}

int padKeyReserved(SDL_Scancode key) {
    return (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12) || key == SDL_SCANCODE_ESCAPE;
}

void padSetKey(int button, int slot, SDL_Scancode key) {
    loadBindings();
    if (key != SDL_SCANCODE_UNKNOWN && padKeyReserved(key)) {
        return;
    }
    /* A key drives one button: taken from wherever else it was. */
    for (int i = 0; i < PAD_BUTTONS && key != SDL_SCANCODE_UNKNOWN; i++) {
        for (int k = 0; k < PAD_KEYS; k++) {
            if (bind.keys[i][k] == key && !(i == button && k == slot)) {
                bind.keys[i][k] = SDL_SCANCODE_UNKNOWN;
                /* Keep the other button's remaining key in the first slot, as on reload. */
                if (i != button && k == 0 && bind.keys[i][1] != SDL_SCANCODE_UNKNOWN && bind.keys[i][1] != key) {
                    bind.keys[i][0] = bind.keys[i][1];
                    bind.keys[i][1] = SDL_SCANCODE_UNKNOWN;
                }
                saveKeys(i);
            }
        }
    }
    bind.keys[button][slot] = key;
    if (slot == 1 && bind.keys[button][0] == SDL_SCANCODE_UNKNOWN) {
        bind.keys[button][0] = key; /* the first key first */
        bind.keys[button][1] = SDL_SCANCODE_UNKNOWN;
    }
    saveKeys(button);
    settingsSave();
}

void padResetKey(int button, int slot) {
    const SDL_Scancode* standard = buttonInfo[button].keys;
    loadBindings();
    /* A second key cannot stand without a first (padSetKey): where that is gone, or is the very key to put back
     * (Select's Right Shift), the first is put back too. */
    if (slot == 1 && standard[1] != SDL_SCANCODE_UNKNOWN &&
        (bind.keys[button][0] == SDL_SCANCODE_UNKNOWN || bind.keys[button][0] == standard[1])) {
        padSetKey(button, 0, standard[0]);
    }
    padSetKey(button, slot, standard[slot]);
}

int padGamepadInput(int button) {
    return selectedBindings()->pad[button];
}

int padDefaultGamepadInput(int button) {
    return selectedBindings() == &bind.gamepad ? buttonInfo[button].pad : bind.gamepad.pad[button];
}

void padSetGamepadInput(int button, int input) {
    GamepadBindings* profile = selectedBindings();
    for (int i = 0; i < PAD_BUTTONS && input != PAD_INPUT_NONE; i++) {
        if (i != button && profile->pad[i] == input) {
            profile->pad[i] = PAD_INPUT_NONE;
        }
    }
    profile->pad[button] = input;
    saveProfile(profile);
}

int padStickDpad(void) {
    return selectedBindings()->stickDpad;
}

void padSetStickDpad(int on) {
    GamepadBindings* profile = selectedBindings();
    profile->stickDpad = on != 0;
    saveProfile(profile);
}

/* The controller while the window is not focused (main.c sets the hint at start;
 * SDL takes a change at once). */
int padBackgroundInput(void) {
    return settingsBool("pad_background", 0);
}

void padSetBackgroundInput(int on) {
    settingsSetInt("pad_background", on != 0);
    settingsSave();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, on ? "1" : "0");
}

int padStickDeadzone(void) {
    return selectedBindings()->deadzone;
}

void padSetStickDeadzone(int percent) {
    GamepadBindings* profile = selectedBindings();
    profile->deadzone = clampDeadzone(percent);
    saveProfile(profile);
}

int padProfilePort(void) {
    return selectedProfile >= 0 && gamepads[selectedProfile] != NULL ? selectedProfile : -1;
}

void padSelectProfile(int port) {
    if (port >= -1 && port < 2) {
        selectedProfile = port;
    }
}

SDL_JoystickID padProfileDevice(int port) {
    return port >= 0 && port < 2 && gamepads[port] != NULL ? SDL_GetGamepadID(gamepads[port]) : 0;
}

const char* padProfileName(int port) {
    return port >= 0 && port < 2 && gamepads[port] != NULL ? SDL_GetGamepadName(gamepads[port]) : "Default mapping";
}

void padResetKeys(void) {
    loadBindings();
    for (int i = 0; i < PAD_BUTTONS; i++) {
        bind.keys[i][0] = buttonInfo[i].keys[0];
        bind.keys[i][1] = buttonInfo[i].keys[1];
        saveKeys(i);
    }
    settingsSave();
}

void padResetGamepad(void) {
    GamepadBindings* profile = selectedBindings();
    if (profile == &bind.gamepad) {
        for (int i = 0; i < PAD_BUTTONS; i++) {
            profile->pad[i] = buttonInfo[i].pad;
        }
        profile->stickDpad = 1;
        profile->deadzone = 50;
        saveProfile(profile);
    } else {
        char key[96];
        for (int i = 0; i < PAD_BUTTONS; i++) {
            profileKey(profile, buttonInfo[i].name, key, sizeof(key));
            settingsSet(key, ""); /* empty: inherit the default mapping */
        }
        profileKey(profile, "stick_dpad", key, sizeof(key));
        settingsSet(key, "");
        profileKey(profile, "stick_deadzone", key, sizeof(key));
        settingsSet(key, "");
        settingsSave();
        for (int i = 0; i < 2; i++) {
            if (gamepads[i] != NULL) {
                loadProfile(i);
            }
        }
    }
}

const char* padInputName(int input) {
    if (input == PAD_INPUT_LEFT_TRIGGER) {
        return SDL_GetGamepadStringForAxis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    }
    if (input == PAD_INPUT_RIGHT_TRIGGER) {
        return SDL_GetGamepadStringForAxis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    }
    const char* name = input >= 0 ? SDL_GetGamepadStringForButton((SDL_GamepadButton)input) : NULL;
    return name != NULL ? name : "none";
}

int padInputFromName(const char* name) {
    if (SDL_GetGamepadAxisFromString(name) == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        return PAD_INPUT_LEFT_TRIGGER;
    }
    if (SDL_GetGamepadAxisFromString(name) == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
        return PAD_INPUT_RIGHT_TRIGGER;
    }
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(name);
    return b != SDL_GAMEPAD_BUTTON_INVALID ? (int)b : PAD_INPUT_NONE;
}

static int psType(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}
static int nintendoType(SDL_GamepadType type) {
    return type >= SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO && type <= SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
}
static int xboxType(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE || type == SDL_GAMEPAD_TYPE_STANDARD;
}

/* button_symbols, kept until the settings change (the prompts ask for it with every button they draw). */
static struct { int valid; unsigned revision; int symbols; } symbolsSet;

int padButtonSymbols(void) {
    if (!symbolsSet.valid || symbolsSet.revision != settingsRevision()) {
        int v = settingsInt("button_symbols", PAD_SYMBOLS_AUTO);
        symbolsSet.symbols = v > PAD_SYMBOLS_AUTO && v < PAD_SYMBOLS_COUNT ? v : PAD_SYMBOLS_AUTO;
        symbolsSet.revision = settingsRevision();
        symbolsSet.valid = 1;
    }
    return symbolsSet.symbols;
}

void padSetButtonSymbols(int symbols) {
    settingsDescribe("button_symbols", "button_symbols: the symbols prompts give a controller's buttons: 0 the "
                                       "controller's own, 1 PlayStation, 2 Xbox, 3 Nintendo (by the button's place), "
                                       "4 the keys bound to them");
    settingsSetInt("button_symbols", symbols > PAD_SYMBOLS_AUTO && symbols < PAD_SYMBOLS_COUNT ? symbols : 0);
    settingsSave();
}

/* The kind of controller whose symbols the buttons show: the pad's own (*own), or button_symbols' family.
 * A pad of that family keeps its own kind (a DualSense's Create and Options); any other pad, or none, takes
 * the family's PS3, Xbox One or Switch Pro symbols, each face button's by its place (south, east...). */
static SDL_GamepadType symbolType(SDL_Gamepad* pad, int* own) {
    SDL_GamepadType type = pad != NULL ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN;
    SDL_GamepadType family = type;
    switch (padButtonSymbols()) {
    case PAD_SYMBOLS_PLAYSTATION: family = psType(type) ? type : SDL_GAMEPAD_TYPE_PS3; break;
    case PAD_SYMBOLS_XBOX: family = xboxType(type) ? type : SDL_GAMEPAD_TYPE_XBOXONE; break;
    case PAD_SYMBOLS_NINTENDO: family = nintendoType(type) ? type : SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO; break;
    }
    *own = pad != NULL && family == type;
    return family;
}

static const char* inputLabelFor(SDL_Gamepad* pad, int input) {
    int own;
    SDL_GamepadType type = symbolType(pad, &own);
    int ps = psType(type);
    int nintendo = nintendoType(type);
    int xbox = xboxType(type);
    if (input >= SDL_GAMEPAD_BUTTON_SOUTH && input <= SDL_GAMEPAD_BUTTON_NORTH) {
        static const char* const labels[] = {NULL, "A", "B", "X", "Y", "Cross", "Circle", "Square", "Triangle"};
        SDL_GamepadButtonLabel label =
            own ? SDL_GetGamepadButtonLabel(pad, (SDL_GamepadButton)input)
            : type != SDL_GAMEPAD_TYPE_UNKNOWN ? SDL_GetGamepadButtonLabelForType(type, (SDL_GamepadButton)input)
                                               : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
        if (label > SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN && label <= SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE) {
            return labels[label];
        }
        static const char* const positions[] = {"South", "East", "West", "North"};
        return positions[input];
    }
    switch (input) {
    case PAD_INPUT_NONE: return "-";
    case PAD_INPUT_LEFT_TRIGGER: return ps ? "L2" : nintendo ? "ZL" : xbox ? "LT" : "Left trigger";
    case PAD_INPUT_RIGHT_TRIGGER: return ps ? "R2" : nintendo ? "ZR" : xbox ? "RT" : "Right trigger";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return ps ? "L1" : nintendo ? "L" : xbox ? "LB" : "Left shoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return ps ? "R1" : nintendo ? "R" : xbox ? "RB" : "Right shoulder";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return ps ? "L3" : "Left stick click";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return ps ? "R3" : "Right stick click";
    case SDL_GAMEPAD_BUTTON_BACK: return type == SDL_GAMEPAD_TYPE_PS5 ? "Create" : type == SDL_GAMEPAD_TYPE_PS4 ? "Share"
                                      : ps ? "Select" : nintendo ? "Minus" : type == SDL_GAMEPAD_TYPE_XBOXONE ? "View" : "Back";
    case SDL_GAMEPAD_BUTTON_START: return type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5 ? "Options"
                                       : nintendo ? "Plus" : type == SDL_GAMEPAD_TYPE_XBOXONE ? "Menu" : "Start";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad right";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "Guide";
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return "Touchpad";
    case SDL_GAMEPAD_BUTTON_MISC1: return type == SDL_GAMEPAD_TYPE_PS5 ? "Microphone"
                                        : nintendo ? "Capture" : type == SDL_GAMEPAD_TYPE_XBOXONE ? "Share" : "Misc 1";
    default: return padInputName(input);
    }
}

const char* padInputLabel(int input) {
    int port = padProfilePort();
    return inputLabelFor(port >= 0 ? gamepads[port] : NULL, input);
}

static int gamepadPort(SDL_JoystickID id) {
    for (int i=0;i<2;++i)
        if (gamepads[i] && SDL_GetGamepadID(gamepads[i]) == id) return i;
    return -1;
}

static int promptPort(void) {
    int port = gamepadPort(promptPad);
    if (port >= 0) return port;
    return gamepads[0] != NULL ? 0 : gamepads[1] != NULL ? 1 : -1;
}

const char* padActionLabel(const char* button) {
    int port = promptPort();
    if (port < 0) {
        return NULL;
    }
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (strcmp(buttonInfo[b].name, button) == 0) {
            return inputLabelFor(gamepads[port], profiles[port].pad[b]);
        }
    }
    return NULL;
}

static int inputGlyphFor(SDL_Gamepad* pad, int input) {
    static const char* const labels[] = {
        "Circle", "Cross", "Triangle", "Square", "A", "B", "X", "Y",
        "L1", "R1", "L2", "R2", "LB", "RB", "LT", "RT", "L", "R", "ZL", "ZR",
        "L3", "R3", "Start", "Select", "Back", "Menu", "Options", "Share", "Create", "Plus", "Minus",
        "D-pad up", "D-pad down", "D-pad left", "D-pad right", "South", "East", "West", "North", "-"
    };
    const char* label = inputLabelFor(pad,input);
    for (int i=0;i<(int)(sizeof(labels)/sizeof(*labels));++i) {
        if (strcmp(label,labels[i]) != 0) continue;
        if (i >= PAD_GLYPH_A && i <= PAD_GLYPH_Y) {
            /* A Nintendo controller's letters (its own, or button_symbols'): Nintendo's colours. */
            int own;
            if (nintendoType(symbolType(pad, &own))) return PAD_GLYPH_NINTENDO_A + (i - PAD_GLYPH_A);
        }
        return i;
    }
    if (input == SDL_GAMEPAD_BUTTON_LEFT_STICK) return PAD_GLYPH_L3;
    if (input == SDL_GAMEPAD_BUTTON_RIGHT_STICK) return PAD_GLYPH_R3;
    if (input == PAD_INPUT_LEFT_TRIGGER) return PAD_GLYPH_LT;
    if (input == PAD_INPUT_RIGHT_TRIGGER) return PAD_GLYPH_RT;
    if (input == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) return PAD_GLYPH_LB;
    if (input == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) return PAD_GLYPH_RB;
    if (input == SDL_GAMEPAD_BUTTON_BACK) return PAD_GLYPH_VIEW;
    if (input == SDL_GAMEPAD_BUTTON_GUIDE) return PAD_GLYPH_GUIDE;
    if (input == SDL_GAMEPAD_BUTTON_TOUCHPAD) return PAD_GLYPH_TOUCHPAD;
    switch (input) {
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1: return PAD_GLYPH_P1;
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2: return PAD_GLYPH_P2;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1: return PAD_GLYPH_P3;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2: return PAD_GLYPH_P4;
    case SDL_GAMEPAD_BUTTON_MISC1:
        if (!strcmp(label,"Microphone")) return PAD_GLYPH_MICROPHONE;
        if (!strcmp(label,"Capture")) return PAD_GLYPH_CAPTURE;
        return PAD_GLYPH_M1;
    case SDL_GAMEPAD_BUTTON_MISC2: return PAD_GLYPH_M2;
    case SDL_GAMEPAD_BUTTON_MISC3: return PAD_GLYPH_M3;
    case SDL_GAMEPAD_BUTTON_MISC4: return PAD_GLYPH_M4;
    case SDL_GAMEPAD_BUTTON_MISC5: return PAD_GLYPH_M5;
    case SDL_GAMEPAD_BUTTON_MISC6: return PAD_GLYPH_M6;
    }
    return PAD_GLYPH_OTHER;
}

int padInputGlyph(int input) {
    int port = padProfilePort();
    return inputGlyphFor(port >= 0 ? gamepads[port] : NULL,input);
}

int padActionGlyph(const char* button) {
    int port = promptPort();
    if (port < 0) return PAD_GLYPH_NONE;
    for (int b=0;b<PAD_BUTTONS;++b)
        if (!strcmp(buttonInfo[b].name,button)) return inputGlyphFor(gamepads[port],profiles[port].pad[b]);
    return PAD_GLYPH_NONE;
}

_Static_assert(PAD_GLYPH_COUNT <= 64, "the dialogue's private glyphs are 0xFF 0x80-0xBF (0xC0 up: the text packs')");

/* A key's label on its keycap (prompt.glsl promptKeyMark): its name if one character (a keypad key's too),
 * the arrows ^ v < >, the others two letters; seven bits a character, the first low. */
static unsigned keyLabel(SDL_Scancode key) {
    static const struct { const char* name; const char* label; } named[] = {
        {"Return", "EN"}, {"Keypad Enter", "EN"}, {"Up", "^"}, {"Down", "v"}, {"Left", "<"}, {"Right", ">"},
        {"Space", "SP"}, {"Backspace", "BS"}, {"Tab", "TB"}, {"Escape", "ES"}, {"CapsLock", "CL"},
        {"Left Shift", "SH"}, {"Right Shift", "SH"}, {"Left Ctrl", "CT"}, {"Right Ctrl", "CT"},
        {"Left Alt", "AL"}, {"Right Alt", "AL"}, {"Home", "HM"}, {"End", "ED"}, {"PageUp", "PU"},
        {"PageDown", "PD"}, {"Insert", "IN"}, {"Delete", "DL"},
    };
    const char* name = padKeyDisplayName(key);
    const char* label = NULL;
    for (size_t i = 0; i < SDL_arraysize(named); i++)
        if (!strcmp(name, named[i].name)) label = named[i].label;
    if (label == NULL && !strncmp(name, "Keypad ", 7)) name += 7;
    if (label == NULL && name[0] != '\0' && name[1] == '\0') label = name;
    char two[3] = {0};
    if (label == NULL) { /* the name's first two letters */
        for (int i = 0, n = 0; name[i] != '\0' && n < 2; i++)
            if (SDL_isalpha((unsigned char)name[i])) two[n++] = (char)name[i];
        label = two[0] != '\0' ? two : "-";
    }
    unsigned first = (unsigned char)SDL_toupper((unsigned char)label[0]) & 127u;
    unsigned second = label[1] != '\0' ? (unsigned char)SDL_toupper((unsigned char)label[1]) & 127u : 0u;
    if (label[0] == 'v') first = 'v'; /* Down's arrow, not V */
    return first | second << 7;
}

unsigned pcPadKeyLabel(int glyph) {
    static const char* const buttons[] = {"circle", "cross", "triangle", "square"};
    if (glyph < PAD_GLYPH_KEY_CIRCLE || glyph > PAD_GLYPH_KEY_SQUARE) return 0;
    loadBindings();
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (strcmp(buttonInfo[b].name, buttons[glyph - PAD_GLYPH_KEY_CIRCLE]) != 0) continue;
        return keyLabel(bind.keys[b][0] != SDL_SCANCODE_UNKNOWN ? bind.keys[b][0] : bind.keys[b][1]);
    }
    return 0;
}

int pcPadPromptGlyph(int originalSlot) {
    static const char* const buttons[] = {"circle","cross","triangle","square","l1","l2","r1","r2"};
    static const int defaults[] = {PAD_GLYPH_CIRCLE,PAD_GLYPH_CROSS,PAD_GLYPH_TRIANGLE,PAD_GLYPH_SQUARE,
                                  PAD_GLYPH_L1,PAD_GLYPH_L2,PAD_GLYPH_R1,PAD_GLYPH_R2};
    int slot = pcPadPromptSlot(originalSlot);
    if (slot < 0 || slot >= 8) return PAD_GLYPH_OTHER;
    if (padButtonSymbols() == PAD_SYMBOLS_KEYBOARD)
        /* The keys bound to the face buttons; the shoulders (only a 0F 0F escape's, none on the discs) the game's. */
        return slot < 4 ? PAD_GLYPH_KEY_CIRCLE + slot : defaults[slot];
    int glyph = padActionGlyph(buttons[slot]);
    if (glyph == PAD_GLYPH_NONE && padButtonSymbols() != PAD_SYMBOLS_AUTO) {
        /* No controller: the chosen family's symbol for the default mapping's input. */
        loadBindings();
        for (int b = 0; b < PAD_BUTTONS; b++)
            if (!strcmp(buttonInfo[b].name, buttons[slot])) glyph = inputGlyphFor(NULL, bind.gamepad.pad[b]);
    }
    return glyph == PAD_GLYPH_NONE ? defaults[slot] : glyph;
}

int pcPadDialogSlot(int originalSlot) {
    int glyph = pcPadPromptGlyph(originalSlot);
    if (glyph >= 0 && glyph < 4) return glyph;
    if (glyph == PAD_GLYPH_L1) return 4;
    if (glyph == PAD_GLYPH_L2) return 5;
    if (glyph == PAD_GLYPH_R1) return 6;
    if (glyph == PAD_GLYPH_R2) return 7;
    return -1;
}

int pcPadDiscButtonPictures(void) {
    return perfectWorksJapaneseControlsData != NULL && perfectWorksJapaneseControlsData();
}

int pcPadUndoDiscButtons(void) {
#if VERSION_JP
    return 0;
#else
    return pcPadDiscButtonPictures() && !padJapaneseControls();
#endif
}

/* pcPadDialogText's texts: private PC-only two-byte characters, outside both retail font ranges. Each glyph owns its
 * string, so concurrent dialogue windows retain it. Filled from the start of the process, so a save state loaded before
 * the first prompt finds every glyph's text: stateconvert.c guardParts carries pointers into this table, which it looks
 * up by name. At file level for that: the schema of a Windows build has no function's own statics. Not const, so states
 * from older releases match it. */
#define PAD_STRINGS_8(b)                                                                                    \
    {0xff, 0x80 + (b), 0}, {0xff, 0x81 + (b), 0}, {0xff, 0x82 + (b), 0}, {0xff, 0x83 + (b), 0},            \
    {0xff, 0x84 + (b), 0}, {0xff, 0x85 + (b), 0}, {0xff, 0x86 + (b), 0}, {0xff, 0x87 + (b), 0}
static unsigned char strings[PAD_GLYPH_COUNT][3] = {
    PAD_STRINGS_8(0),  PAD_STRINGS_8(8),  PAD_STRINGS_8(16), PAD_STRINGS_8(24),
    PAD_STRINGS_8(32), PAD_STRINGS_8(40), PAD_STRINGS_8(48), PAD_STRINGS_8(56),
};
#undef PAD_STRINGS_8
_Static_assert(PAD_GLYPH_COUNT == 64, "strings has 64 glyphs");

unsigned char* pcPadDialogText(int originalSlot) {
    return strings[pcPadPromptGlyph(originalSlot)];
}

void pcPadPrintGlyph(unsigned short* out, int stride, int odd, int glyph) {
    unsigned shift = (odd & 1) * 2;
    int key = glyph >= PAD_GLYPH_KEY_CIRCLE && glyph <= PAD_GLYPH_KEY_SQUARE;
    unsigned label = key ? pcPadKeyLabel(glyph) : 0;
    for (int y=0;y<13;++y) for (int x=0;x<12;++x) {
        unsigned bit = (x & 3) * 4 + shift;
        unsigned short* word = out + y * stride + x / 4;
        unsigned index = key ? promptKeyIndex(label,x,y) : promptIndex(glyph,x,y);
        *word = (*word & ~(3u << bit)) | (index << bit);
    }
}

int pcPadIsGlyph(unsigned type, unsigned id) {
    return type == 0xff && id >= 0x80 && id < 0x80 + PAD_GLYPH_COUNT;
}

/* ---- SDL devices ---- */

/* SDL_OpenGamepad and SDL_CloseGamepad on the thread's own stack, as padPollEvent() below: a controller comes or
 * goes in the game's event pump, on the game's stack, and closing one can stop a rumble still running, on
 * Android a Java call, which CheckJNI refuses from a stack other than the thread's (xg-loou). Only the two
 * calls move: what surrounds them stays on the caller's stack, in the same order. The call's arguments are
 * the calling thread's. */
static _Thread_local struct {
    SDL_JoystickID id; /* to open */
    SDL_Gamepad* pad;  /* opened (NULL: SDL could not), or to close */
#if XG_TEST_HOOKS
    void (*probe)(int opening);
#endif
} deviceCall;

static void openNow(void) {
#if XG_TEST_HOOKS
    if (deviceCall.probe != NULL) deviceCall.probe(1); /* the pad test: where the open runs */
#endif
    deviceCall.pad = SDL_OpenGamepad(deviceCall.id);
}

static void closeNow(void) {
#if XG_TEST_HOOKS
    if (deviceCall.probe != NULL) deviceCall.probe(0); /* and the close */
#endif
    SDL_CloseGamepad(deviceCall.pad);
}

static SDL_Gamepad* openGamepad(SDL_JoystickID id) {
    deviceCall.id = id;
    gameStackOnHost(openNow);
    return deviceCall.pad;
}

static void closeGamepad(SDL_Gamepad* pad) {
    deviceCall.pad = pad;
    gameStackOnHost(closeNow);
}

#if XG_TEST_HOOKS
/* The pad test's: fn(1) runs just before each SDL_OpenGamepad, fn(0) before each SDL_CloseGamepad, on the
 * stack and thread that makes the call. */
void padTestDeviceProbe(void (*fn)(int opening)) {
    deviceCall.probe = fn;
}
#endif

/* The log's line on the controller at a port: its kind and its USB ids ("ps5 (054c:0ce6)"). Not the name it gives
 * itself: that can hold its owner's, and a player's log goes into public reports. */
static void logGamepad(int port, const char* more) {
    SDL_Gamepad* pad = gamepads[port];
    const char* kind = SDL_GetGamepadStringForType(SDL_GetGamepadType(pad));
    fprintf(stderr, "pad: port %d is %s (%04x:%04x)%s\n", port + 1, kind != NULL ? kind : "unknown",
            SDL_GetGamepadVendor(pad), SDL_GetGamepadProduct(pad), more);
}

/* Only controllers added while both ports were full can be waiting. A
 * removed controller can still appear in SDL's list when the event arrives. */
static SDL_JoystickID* sparePads;
static size_t spareCount;

static void removeSpare(size_t index) {
    spareCount--;
    memmove(sparePads + index, sparePads + index + 1, (spareCount - index) * sizeof(*sparePads));
    if (spareCount == 0) {
        free(sparePads);
        sparePads = NULL;
    }
}

static void addGamepad(SDL_JoystickID id) {
    if (gamepadPort(id) >= 0) return;
    for (size_t i = 0; i < spareCount; i++) {
        if (sparePads[i] == id) return; /* padInit and the add event can see the same device */
    }
    for (int i = 0; i < 2; i++) {
        if (gamepads[i] == NULL) {
            gamepads[i] = openGamepad(id);
            if (gamepads[i] != NULL) {
                loadBindings();
                char guid[33];
                SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), guid, sizeof(guid));
                const char* serial = SDL_GetGamepadSerial(gamepads[i]);
                if (serial != NULL && serial[0] != '\0') {
                    uint64_t hash = UINT64_C(14695981039346656037);
                    for (const unsigned char* p = (const unsigned char*)serial; *p; p++) {
                        hash = (hash ^ *p) * UINT64_C(1099511628211);
                    }
                    snprintf(profiles[i].prefix, sizeof(profiles[i].prefix), "%s_%016llx_", guid,
                             (unsigned long long)hash);
                } else {
                    snprintf(profiles[i].prefix, sizeof(profiles[i].prefix), "%s_", guid);
                }
                loadProfile(i);
                gamepadHeld[i] = 0xFFFF; /* what it holds as it connects is no press */
                logGamepad(i, "");
            }
            return;
        }
    }
    SDL_JoystickID* pads = realloc(sparePads, (spareCount + 1) * sizeof(*pads));
    if (pads != NULL) {
        sparePads = pads;
        sparePads[spareCount++] = id;
    }
}

static void removeGamepad(SDL_JoystickID id) {
    int port = gamepadPort(id);
    if (port < 0) {
        for (size_t i = 0; i < spareCount; i++) {
            if (sparePads[i] == id) {
                removeSpare(i);
                break;
            }
        }
        return;
    }
    rumbleForget(gamepads[port]);
    closeGamepad(gamepads[port]);
    gamepads[port] = NULL;
    gamepadHeld[port] = 0;
    gamepadPlayed[port] = false;
    while (spareCount && gamepads[port] == NULL) {
        SDL_JoystickID spare = sparePads[0];
        removeSpare(0);
        /* Its own removal may already be queued behind this one. */
        if (SDL_IsGamepad(spare)) addGamepad(spare);
    }
}

static u16 readGamepad(SDL_Gamepad* pad, const GamepadBindings* profile, StickSample* stick);

/* The controller played last takes pad 1 (the header): each pad's buttons now, in gamepadHeld; quiet: what is
 * pressed is not the game's (the menu just closed), so it moves nothing. */
static void followPlayedPad(int quiet, StickSample sticks[2]) {
    u16 pressed[2];
    for (int i = 0; i < 2; i++) {
        u16 now = gamepads[i] != NULL ? readGamepad(gamepads[i], &profiles[i], &sticks[i]) : 0;
        pressed[i] = now & ~gamepadHeld[i];
        gamepadHeld[i] = now;
        if (!quiet && pressed[i]) gamepadPlayed[i] = true;
    }
    if (quiet || gamepads[1] == NULL || pressed[1] == 0 || pressed[0] != 0 || keyboardPort || script2.count > 0 ||
        (pcArenaPad2Playing != NULL && pcArenaPad2Playing()) ||
        (gamepadPlayed[0] && pcPartyPad2Playing && pcPartyPad2Playing())) {
        return;
    }
    rumbleStopAll(); /* each motor stops on the controller it ran on */
    SDL_Gamepad* pad = gamepads[0];
    gamepads[0] = gamepads[1];
    gamepads[1] = pad;
    GamepadBindings profile = profiles[0];
    profiles[0] = profiles[1];
    profiles[1] = profile;
    u16 held = gamepadHeld[0];
    gamepadHeld[0] = gamepadHeld[1];
    gamepadHeld[1] = held;
    bool played = gamepadPlayed[0];
    gamepadPlayed[0] = gamepadPlayed[1];
    gamepadPlayed[1] = played;
    StickSample stick = sticks[0];
    sticks[0] = sticks[1];
    sticks[1] = stick;
    int wait = stickHistory[0].wait;
    stickHistory[0].wait = stickHistory[1].wait;
    stickHistory[1].wait = wait;
    if (selectedProfile >= 0) {
        selectedProfile ^= 1; /* the settings menu's profile stays its controller's */
    }
    logGamepad(0, ", played last");
}

/* The lobby and battle are separate SDL processes. Polling a gamepad can see
 * the same button in both even when SDL filters background input events. */
void padSessionWindow(int open) {
    if (sessionWindowOpen == open) return;
    sessionWindowOpen = open;
    padOwner = open ? PAD_IN_SESSION : PAD_WAIT_RELEASE;
}

SDL_JoystickID* padMenuGamepads(int* count) {
    if (padOwner == PAD_WAIT_RELEASE) {
        padOwner = PAD_HERE;
        for (int i = 0; i < 2; i++) {
            if (gamepads[i] && readGamepad(gamepads[i], &profiles[i], NULL)) padOwner = PAD_WAIT_RELEASE;
        }
    }
    if (padOwner == PAD_HERE) return SDL_GetGamepads(count);
    *count = 0;
    return NULL;
}

int padDeviceEvent(const SDL_Event* event) {
    if (sessionWindowOpen) {
        if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED) padOwner = PAD_WAIT_RELEASE;
        if (event->type == SDL_EVENT_WINDOW_FOCUS_LOST) padOwner = PAD_IN_SESSION;
    }
    if (padOwner == PAD_IN_SESSION && (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                                       event->type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                                       event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION)) return 1;
    if (event->type == SDL_EVENT_GAMEPAD_ADDED) {
        addGamepad(event->gdevice.which);
    } else if (event->type == SDL_EVENT_GAMEPAD_REMOVED) {
        removeGamepad(event->gdevice.which);
        if (promptPad == event->gdevice.which) promptPad=0;
    } else if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (gamepadPort(event->gbutton.which) >= 0) promptPad=event->gbutton.which;
    } else if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        int port = gamepadPort(event->gaxis.which);
        if (port < 0) return 0;
        int value=event->gaxis.value, axis=event->gaxis.axis;
        int threshold=TRIGGER_THRESHOLD;
        if (axis==SDL_GAMEPAD_AXIS_LEFTX || axis==SDL_GAMEPAD_AXIS_LEFTY)
            threshold=stickThreshold(&profiles[port]);
        if ((axis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER && value>TRIGGER_THRESHOLD) ||
            (axis < SDL_GAMEPAD_AXIS_LEFT_TRIGGER && (value>threshold || value<-threshold)))
            promptPad=event->gaxis.which;
    }
    return 0;
}

/* battlespeed.c: the in-battle battle speed control, its key and its pad
 * button (weak: pad tests link this file without it). */
extern int battleSpeedKey(int scancode, int mod) __attribute__((weak));
extern int gameSpeedToggleKey(int scancode, int mod) __attribute__((weak));
extern unsigned battleSpeedPad(unsigned buttons) __attribute__((weak));
/* selectchord.c: a live Select chord of the port's is kept from the game
 * (weak, as battlespeed.c's). */
extern unsigned selectChordFilter(unsigned live) __attribute__((weak));
extern int selectChordTreasure(unsigned live, unsigned pad, int enabled) __attribute__((weak));
/* photo_mode.c: Photo mode's key (P) and pad chord (Select+Circle). */
extern int photoKey(int scancode, int mod) __attribute__((weak));
extern unsigned photoPad(unsigned buttons) __attribute__((weak));
extern void selectChordTaken(void) __attribute__((weak));
/* A request for one of the game's menu pages (game/menu/shortcut.c). */
extern unsigned menuShortcutPress(void) __attribute__((weak));
extern void menuShortcutClear(void) __attribute__((weak));
/* backlog.c: the dialogue backlog's key (H) and pad chord (Select+Square). */
extern int backlogKey(int scancode, int mod) __attribute__((weak));
extern void backlogPad(unsigned buttons) __attribute__((weak));
/* secondtext.c: hold T or R2 for one line, Ctrl+T or Select+Triangle to swap languages. */
extern int secondTextKey(int scancode, int mod) __attribute__((weak));
extern unsigned secondTextPad(unsigned buttons, unsigned stepped) __attribute__((weak));
extern unsigned secondTextSwapPad(unsigned buttons) __attribute__((weak));
extern void secondTextWatch(void) __attribute__((weak));
/* statepad.c: save states' chords (Select+R1 saves, Select+L1 loads). */
extern void statePad(unsigned buttons) __attribute__((weak));

static int keyBound(SDL_Scancode key);

static int enterBit(SDL_Scancode key) {
    return key == SDL_SCANCODE_RETURN ? 1 : key == SDL_SCANCODE_KP_ENTER ? 2 : 0;
}

static void displayKey(SDL_Scancode key, SDL_Keymod mod) {
    switch (key) {
    case SDL_SCANCODE_F3:
        presentCycleAspect();
        break;
    case SDL_SCANCODE_F4:
        if (mod & SDL_KMOD_SHIFT) {
            if (!photoActive()) hiresToggleUpscale(); /* the resolution: exact 1x or upscaled (not while held) */
        } else {
            presentCycleScale();
        }
        break;
    case SDL_SCANCODE_F5:
        presentCycleFilter();
        break;
    case SDL_SCANCODE_F6:
        presentCycleFill();
        break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        if (mod & SDL_KMOD_ALT) {
            returnTaken |= enterBit(key);
            presentToggleFullscreen();
        }
        break;
    default:
        break;
    }
}

static void keyDown(SDL_Scancode key, SDL_Keymod mod) {
#if XG_ENGINE_ENHANCED
    if (key == SDL_SCANCODE_V && !replayScript.count &&
        !(mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) && !keyBound(key) &&
        pcFirstPersonToggle()) {
        return;
    }
#endif
    /* the menu's sections' keys (uihooks.h: diagnostics.cpp's, shaders.cpp's), ahead of these */
    if (diagnosticsHotkey((int)key, (int)mod) || shaderPresetHotkey((int)key, (int)mod)) {
        return;
    }
    /* uiEvent takes binding capture before live keys get here. The open
     * check also covers keys passed through by the menu and scripted keys. */
    if (gameSpeedToggleKey != NULL && key != SDL_SCANCODE_F1 && key != SDL_SCANCODE_AC_BACK &&
        !uiIsOpen() && !keyBound(key) && gameSpeedToggleKey((int)key, (int)mod)) {
        return;
    }
    if (battleSpeedKey != NULL && !keyBound(key) && battleSpeedKey((int)key, (int)mod)) {
        return; /* the speed controls (battlespeed.c): in a battle, on the field and the world map */
    }
    if (backlogKey != NULL && !(mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) &&
        !keyBound(key) && backlogKey((int)key, (int)mod)) {
        return; /* the dialogue backlog (backlog.c), with it on */
    }
    if (secondTextKey != NULL && key != SDL_SCANCODE_F1 && key != SDL_SCANCODE_AC_BACK &&
        !uiIsOpen() && !keyBound(key) && secondTextKey((int)key, (int)mod)) {
        return; /* the second language: one line, or swap the two languages */
    }
    if (photoKey != NULL && !keyBound(key) && photoKey((int)key, (int)mod)) return;
    switch (key) {
    case SDL_SCANCODE_F1:
    case SDL_SCANCODE_AC_BACK: /* Android's Back (main.c traps it): the menu, as F1 */
        uiRequestToggle();
        break;
    case SDL_SCANCODE_F2: {
        /* The lid, but only while the game asks for a disc: a swap under the
         * running game breaks its next read (cd/swap.c). */
        int r = cdSwapRequest();
        if (r < 0) {
            presentNoticeWhy(N_("Only when the game asks for a disc"), N_("No disc change now"));
        } else if (r == 0) {
            presentNoticeWhy(N_("Choose it in F1 > System > Discs and BIOS"), N_("No image of the other disc"));
        } else {
            presentNotice(N_("Disc swapped"));
        }
        break;
    }
    case SDL_SCANCODE_F7:
        /* Save states (savestate.h): F7 save (Shift: undo the last save over a
         * slot), F8 load (Shift: undo the last load), F9 / Shift+F9 the next /
         * previous slot. */
        if ((mod & SDL_KMOD_SHIFT) && stateUndoSave != NULL) {
            stateUndoSave();
        } else if (!(mod & SDL_KMOD_SHIFT) && stateRequestSave != NULL) {
            stateRequestSave(stateSelectedSlot());
        }
        break;
    case SDL_SCANCODE_F8:
        if (stateRequestLoad != NULL) {
            stateRequestLoad((mod & SDL_KMOD_SHIFT) ? STATE_UNDO : stateSelectedSlot());
        }
        break;
    case SDL_SCANCODE_F9:
        if (stateSelectSlot != NULL) {
            stateSelectSlot(stateSelectedSlot() + ((mod & SDL_KMOD_SHIFT) ? -1 : 1));
            stateNoteSlot();
        }
        break;
    case SDL_SCANCODE_F11:
        presentToggleFullscreen();
        break;
    default:
        displayKey(key, mod);
        break;
    }
}

/* The hotkeys' functions for the touch pad's row (touch.c): as the key. */
void padHotkey(int scancode, int mod) {
    /* Photo is its own button even if the player bound P to the game. */
    if (photoKey != NULL && photoKey(scancode, mod)) return;
    keyDown((SDL_Scancode)scancode, (SDL_Keymod)mod);
}

int padMenuShortcut(void) {
    int mode = settingsInt("menu_shortcut", PAD_MENU_EITHER);
    return (unsigned)mode < PAD_MENU_COUNT ? mode : PAD_MENU_EITHER;
}

void padMenuPair(int pair[2]) {
    const char* first = settingsGet("menu_button_1");
    const char* second = settingsGet("menu_button_2");
    pair[0] = first ? padInputFromName(first) : SDL_GAMEPAD_BUTTON_BACK;
    pair[1] = second ? padInputFromName(second) : SDL_GAMEPAD_BUTTON_START;
    if (pair[0] == PAD_INPUT_NONE || pair[1] == PAD_INPUT_NONE || pair[0] == pair[1]) {
        pair[0] = SDL_GAMEPAD_BUTTON_BACK;
        pair[1] = SDL_GAMEPAD_BUTTON_START;
    }
}

void padSetMenuPair(int first, int second) {
    if (first == second || first == PAD_INPUT_NONE || second == PAD_INPUT_NONE) return;
    settingsDescribe("menu_button_1", "menu_button_1 and menu_button_2: two different SDL controller inputs");
    settingsSet("menu_button_1", padInputName(first));
    settingsSet("menu_button_2", padInputName(second));
    settingsSave();
}

/* Use the event stream, not SDL's state at the end of the pump: two downs in
 * one poll are a single press. Trigger motion above the threshold is a hold. */
static uint64_t menuBit(int input) {
    _Static_assert(SDL_GAMEPAD_BUTTON_COUNT - PAD_INPUT_RIGHT_TRIGGER <= 64, "menu button bits");
    return UINT64_C(1) << (input - PAD_INPUT_RIGHT_TRIGGER);
}

static int menuPress(const SDL_Event* event) {
    int input, port, down;
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        input = event->gbutton.button;
        if (input >= SDL_GAMEPAD_BUTTON_COUNT) return 0;
        port = gamepadPort(event->gbutton.which);
        down = event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    } else if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        if (event->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) input = PAD_INPUT_LEFT_TRIGGER;
        else if (event->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) input = PAD_INPUT_RIGHT_TRIGGER;
        else return 0;
        port = gamepadPort(event->gaxis.which);
        down = event->gaxis.value > TRIGGER_THRESHOLD;
    } else return 0;
    if (port < 0) return 0;
    uint64_t* held = &profiles[port].menuHeld;
    uint64_t bit = menuBit(input);
    if (!down) {
        *held &= ~bit;
        return 0;
    }
    if (*held & bit) return 0;
    *held |= bit;
    int mode = padMenuShortcut();
    if (input == SDL_GAMEPAD_BUTTON_GUIDE && (mode == PAD_MENU_EITHER || mode == PAD_MENU_GUIDE)) return 1;
    if (mode == PAD_MENU_GUIDE) return 0;
    int pair[2] = {SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    if (mode == PAD_MENU_PAIR) padMenuPair(pair);
    uint64_t both = menuBit(pair[0]) | menuBit(pair[1]);
    return (both & bit) && (*held & both) == both;
}

/* SDL_PollEvent on the thread's own stack (gamestack.h gameStackOnHost): the game runs on SDL's main thread
 * (main.c), so the poll is on the thread SDL asks for, but on the game's stack; SDL's pump runs Java on
 * Android (its input-device poll every few seconds: a binder call on the calling thread once a controller
 * came or went), which CheckJNI refuses from a stack other than the thread's (xg-loou). Only the poll moves:
 * each event is still handled on the caller's stack, in the same order, at the same point of its loop (the
 * vblank's below; the Extras', extras/shell.cpp).
 * The call's arguments are the calling thread's (as rumble.c's): only the game thread polls. */
static _Thread_local struct {
    SDL_Event* event;
    bool got;
#if XG_TEST_HOOKS
    void (*probe)(void);
#endif
} pollCall;

static void pollNow(void) {
#if XG_TEST_HOOKS
    if (pollCall.probe != NULL) pollCall.probe(); /* the pad test: where the poll runs */
#endif
    pollCall.got = SDL_PollEvent(pollCall.event);
}

bool padPollEvent(SDL_Event* e) {
    pollCall.event = e;
    gameStackOnHost(pollNow);
    return pollCall.got;
}

/* SDL_WaitEventTimeout the same way: it pumps too (the menu's wait while the app is in the background,
 * ui/menu.cpp). It passes SDL no event, so it takes none: the next poll has what came. */
static _Thread_local struct {
    Sint32 timeoutMs;
    bool got;
#if XG_TEST_HOOKS
    void (*probe)(void);
#endif
} waitCall;

static void waitNow(void) {
#if XG_TEST_HOOKS
    if (waitCall.probe != NULL) waitCall.probe(); /* the pad test: where the wait runs */
#endif
    waitCall.got = SDL_WaitEventTimeout(NULL, waitCall.timeoutMs);
}

bool padWaitEvent(Sint32 timeoutMs) {
    waitCall.timeoutMs = timeoutMs;
    gameStackOnHost(waitNow);
    return waitCall.got;
}

#if XG_TEST_HOOKS
/* The pad test's: fn() runs just before each SDL_PollEvent, on the stack and thread that polls. */
void padTestPollProbe(void (*fn)(void)) {
    pollCall.probe = fn;
}

/* And before each SDL_WaitEventTimeout. */
void padTestWaitProbe(void (*fn)(void)) {
    waitCall.probe = fn;
}
#endif

/* A click may begin and end between samples. Keep it until sampleCamera
 * checks whether the game owns input, then until a camera frame takes it. */
static struct { float turn, tilt, zoom; int pressed, recenter; } camIn, heldCamIn;

/* The window's events; the settings menu takes its input first while open. */
void padPumpEvents(void) {
    SDL_Event e;

    photoTick();
    int held = photoActive();
    if (held) touchCancelAll(); /* releases during the hold will not go to the game's pad */
    netplayIdle(); /* a netplay session: kept alive through the menu and pauses (netplay.c) */
    while (padPollEvent(&e)) {
#ifndef __ANDROID__
        if (secondWindowEvent && secondWindowEvent(&e)) continue;
#endif
        if (padLog != NULL && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP)) {
            fprintf(padLog, "key %u %s %s%s\n", hwVSyncCount(), SDL_GetScancodeName(e.key.scancode),
                    e.key.down ? "down" : "up", e.key.repeat ? " repeat" : "");
            fflush(padLog);
        }
        rumbleEvent(&e); /* the window's focus (rumble.c) */
        /* A photo or menu can take the event before the game's mouse sees
         * it. Deliver interruptions once, even while they own input. */
        bool mouseInterrupted = e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_MINIMIZED ||
                                e.type == SDL_EVENT_WILL_ENTER_BACKGROUND;
        if (mouseInterrupted) mouseEvent(&e);
        if (padDeviceEvent(&e)) continue;
        touchInputSeen(&e); /* a key or a controller hides an automatic touch pad */
        if (e.type == SDL_EVENT_KEY_UP) {
            returnTaken &= ~enterBit(e.key.scancode); /* The menu takes the release if Alt came up first. */
            if ((unsigned)e.key.scancode < SDL_SCANCODE_COUNT) keysAtPortChange[e.key.scancode] = false;
        }
        if (mouseInterrupted) profiles[0].menuHeld = profiles[1].menuHeld = 0;
        int toggleMenu = menuPress(&e);
        if (held) {
            /* Only the photo takes input. Leave shutdown to the host
             * after it has restored the game, even with a second window. */
            if (e.type == SDL_EVENT_QUIT ||
                (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && presentWindow() &&
                 e.window.windowID == SDL_GetWindowID(presentWindow()))) {
                quitRequest();
                return;
            }
            if (uiIsOpen() && !uiEvent(&e) && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                /* Only display controls in a held moment. Never queue a
                 * save or load, toggle play speed, or fire a bound hotkey. */
                displayKey(e.key.scancode, e.key.mod);
            }
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) presentWindowEvent(&e);
            continue;
        }
        if (toggleMenu) {
            camIn.pressed = 0; /* R3 may have been the first half of the chord in this poll. */
            uiRequestToggle();
        }
        if (uiEvent(&e)) {
            continue;
        }
        if (touchEvent(&e)) {
            continue; /* the touch pad's fingers (touch.c), and their mouse */
        }
        if (!mouseInterrupted) mouseEvent(&e); /* the mouse as the game's pad (mouse.c) */
        switch (e.type) {
        case SDL_EVENT_QUIT:
            /* The window closed: the game never polls for it. */
            quitNow();
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (!toggleMenu && e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK && gamepadPort(e.gbutton.which) == 0)
                camIn.pressed = 1;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!e.key.repeat) {
                if (e.key.scancode == SDL_SCANCODE_HOME && !keyBound(e.key.scancode)) camIn.pressed = 1;
                keyDown(e.key.scancode, e.key.mod);
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            break;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) {
                presentWindowEvent(&e);
            }
            break;
        }
    }
#ifndef __ANDROID__
    if (secondScreenAfterEvents) secondScreenAfterEvents();
#endif
}

/* "<vsync> key [Alt+|Ctrl+|Shift+]<name>" */
static int scriptKey(const char* line) {
    unsigned long vsync;
    char name[40];
    if (sscanf(line, "%lu key %39s", &vsync, name) != 2) {
        return 0;
    }
    char* hash = strchr(name, '#');
    if (hash != NULL) *hash = '\0';
    SDL_Keymod mod = SDL_KMOD_NONE;
    const char* n = name;
    if (SDL_strncasecmp(n, "Alt+", 4) == 0) {
        mod = SDL_KMOD_LALT;
        n += 4;
    } else if (SDL_strncasecmp(n, "Ctrl+", 5) == 0) {
        mod = SDL_KMOD_LCTRL;
        n += 5;
    } else if (SDL_strncasecmp(n, "Shift+", 6) == 0) {
        mod = SDL_KMOD_LSHIFT;
        n += 6;
    }
    SDL_Scancode key = SDL_GetScancodeFromName(n);
    if (key == SDL_SCANCODE_UNKNOWN) {
        fprintf(stderr, "pad: unknown key '%s' in script\n", n);
        return 1;
    }
    scriptKeys = realloc(scriptKeys, (size_t)(scriptKeyCount + 1) * sizeof(*scriptKeys));
    scriptKeys[scriptKeyCount].vsync = (int64_t)vsync;
    scriptKeys[scriptKeyCount].key = key;
    scriptKeys[scriptKeyCount].mod = mod;
    scriptKeyCount++;
    return 1;
}

static void loadScript(Script* sc, const char* path, int keys) {
    FILE* f = fopen(path, "r");
    char line[256];
    int cap = 0;

    if (f == NULL) {
        fprintf(stderr, "pad: cannot open %s\n", path);
        return;
    }
    for (;;) {
        unsigned long vsync;
        int maskOffset;
        size_t len = 0;
        int c;
        /* Count the newline toward the limit and consume the whole row even after a NUL or overflow. */
        while ((c = fgetc(f)) != EOF) {
            if (len < sizeof(line)) {
                line[len++] = (char)c;
            }
            if (c == '\n') {
                break;
            }
        }
        if (len == 0 || ferror(f)) {
            break;
        }
        if (len == sizeof(line) || memchr(line, '\0', len) != NULL) {
            continue;
        }
        line[len] = '\0';
        if (line[0] == '#' || (keys && scriptKey(line)) || sscanf(line, "%lu %n", &vsync, &maskOffset) != 1) {
            continue;
        }
        const char* mask = line + maskOffset;
        char* end;
        /* Each row carries both controls forward. readScript can then
         * find both on the restored clock, including two rows at one tick. */
        ScriptStep step = sc->count ? sc->steps[sc->count - 1] : (ScriptStep){0};
        if (strncmp(mask, "stick", 5) == 0) {
            if (sc == &replayScript || !isspace((unsigned char)mask[-1]) ||
                !isspace((unsigned char)mask[5]) || vsync > UINT32_MAX) continue;
            const char* x = mask + 5;
            step.x = strtof(x, &end);
            if (end == x || !isspace((unsigned char)*end)) continue;
            const char* y = end;
            step.y = strtof(y, &end);
            if (end == y || !(step.x >= -1 && step.x <= 1 && step.y >= -1 && step.y <= 1)) continue;
        } else {
            unsigned long buttons = strtoul(mask, &end, 16);
            if (end == mask) continue;
            step.buttons = (u16)buttons;
        }
        while (isspace((unsigned char)*end)) {
            end++;
        }
        if (*end != '\0' && *end != '#') {
            continue;
        }
        if (sc->count == cap) {
            cap = cap ? cap * 2 : 64;
            sc->steps = realloc(sc->steps, (size_t)cap * sizeof(*sc->steps));
        }
        step.vsync = (int64_t)vsync;
        sc->steps[sc->count++] = step;
    }
    fclose(f);
    fprintf(stderr, "pad: %d scripted steps from %s\n", sc->count, path);
}

void padInit(void) {
    const char* path = envText("XG_PAD_SCRIPT");
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);

    for (int i = 0; ids != NULL && i < count; i++) {
        addGamepad(ids[i]);
    }
    SDL_free(ids);
    if (path != NULL) {
        loadScript(&script, path, 1);
    }
    path = envText("XG_SLOWDOWN_PAD");
    if (path != NULL) {
        loadScript(&replayScript, path, 0);
    }
    path = envText("XG_PAD_SCRIPT2");
    if (path != NULL) {
        loadScript(&script2, path, 0);
    }
}

/* Remember physical keys, so a second binding for the same button still works. */
static void routeKeyboard(int port) {
    if (port == keyboardPort) return;
    keyboardPort = port;
    const bool* keys = SDL_GetKeyboardState(NULL);
    if (keys == NULL) return;
    memcpy(keysAtPortChange, keys, sizeof(keysAtPortChange));
    /* Losing the keyboard must not turn a deferred Select into a tap on pad 1. */
    if (port && selectChordTaken && (padKeyboardButtons(keys) & BTN_SELECT)) selectChordTaken();
}

void padSetKeyboardPort(int port) {
    arenaKeyboard = port == 1;
    routeKeyboard(arenaKeyboard);
}

int padKeyboardPort(void) {
    return keyboardPort;
}

/* ---- reading ---- */

int padRegionalControls(int japaneseGame) {
    return settingsBool(japaneseGame ? "us_controls_jp" : "jp_controls_us", 0);
}

void padSetRegionalControls(int japaneseGame, int on) {
    settingsSetInt(japaneseGame ? "us_controls_jp" : "jp_controls_us", !!on);
    settingsSave();
    holdAfterMenu();
}

/* Whether this build's buttons are swapped to the other region's layout. A Perfect Works Build disc patched
 * with its JPN controls (pc_perfectworks.h PW_JP_CONTROLS) plays with the Japanese buttons as PW ships them:
 * the same two swaps, Circle/Cross and Triangle/Square, so Circle also skips the movies; PW's own prompt
 * pictures (its font and icons) show the swapped buttons as the prompts below do. The player can keep their
 * own instead (disc_controls 0); PW's pictures in its text then still show its layout. */
int padDiscJapaneseControls(void) {
#if VERSION_JP
    return 0;
#else
    return pcPerfectWorks != NULL && pcPerfectWorks(PW_JP_CONTROLS);
#endif
}

int padDiscControlsFollowed(void) {
    return settingsBool("disc_controls", 1);
}

void padSetDiscControlsFollowed(int on) {
    settingsDescribe("disc_controls", "disc_controls: a disc that comes with the Japanese buttons (a mod's) plays "
                                      "with them (1, default) or with yours, jp_controls_us (0)");
    settingsSetInt("disc_controls", !!on);
    settingsSave();
    holdAfterMenu();
}

static int regionalSwap(void) {
#if VERSION_JP
    return padRegionalControls(1);
#else
    return padRegionalControls(0) || (padDiscJapaneseControls() && padDiscControlsFollowed());
#endif
}

int padJapaneseControls(void) {
#if VERSION_JP
    return !regionalSwap();
#else
    return regionalSwap();
#endif
}

const char* padConfirmButton(void) { return padJapaneseControls() ? "circle" : "cross"; }
const char* padCancelButton(void) { return padJapaneseControls() ? "cross" : "circle"; }
/* Port 1's last press of Square came with Select held. The game's menu reads that press only after the backlog
 * has closed, with both let go: so it stands until the next press. */
static struct {
    unsigned last;
    int withSelect;
} menuSquare;
int pcPadMenuSquare(void) {
    return menuSquare.withSelect ? -1 : padJapaneseControls() ? 6 : 7;
}
static void watchSquare(unsigned buttons) {
    if (buttons & ~menuSquare.last & BTN_SQUARE) menuSquare.withSelect = (buttons & BTN_SELECT) != 0;
    menuSquare.last = buttons;
}

unsigned pcPadRegionalButtons(unsigned buttons) {
    /* Retail US swaps both pairs: Circle/Cross and Triangle/Square. */
    if (regionalSwap()) buttons = (buttons & ~0xf0u) | ((buttons & 0x20u) << 1) | ((buttons & 0x40u) >> 1) |
                        ((buttons & 0x10u) << 3) | ((buttons & 0x80u) >> 3);
    return buttons;
}

int pcPadPromptSlot(int slot) {
    return regionalSwap() && slot >= 0 && slot < 4 ? slot ^ 1 : slot;
}

/* The battle help diamond orders its icons clockwise from the right. Use
 * physical SDL positions, so lettered controllers follow their own layout.
 * Actions on shoulders or unbound inputs get the remaining hint positions. */
void pcPadAttackPositions(int positions[4]) {
    static const int faces[] = { SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH,
                                 SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH };
    int swap = regionalSwap();
    /* Keys have no place on a pad: with Keyboard symbols the help keeps the game's own positions. */
    int port = padButtonSymbols() == PAD_SYMBOLS_KEYBOARD ? -1 : promptPort();
    unsigned used = 0;
    for (int i = 0; i < 4; i++) {
        int regional = i ^ swap;
        int input = faces[regional];
        if (port >= 0) {
            for (int b = 0; b < PAD_BUTTONS; b++) {
                if (buttonInfo[b].pad == input) {
                    input = profiles[port].pad[b];
                    break;
                }
            }
        }
        positions[i] = -1;
        for (int j = 0; j < 4; j++) {
            if (input == faces[j] && !(used & (1u << j))) {
                positions[i] = j;
                used |= 1u << j;
                break;
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        if (positions[i] >= 0) continue;
        int j = i ^ swap;
        while (used & (1u << j)) j = (j + 1) % 4;
        positions[i] = j;
        used |= 1u << j;
    }
}

static u16 keyboardButtons(const bool* keys, bool* waitForRelease) {
    u16 buttons = 0;

    if (keys == NULL) {
        return 0;
    }
    loadBindings();
    for (int i = 0; i < PAD_BUTTONS; i++) {
        for (int k = 0; k < PAD_KEYS; k++) {
            SDL_Scancode key = bind.keys[i][k];
            if (key == SDL_SCANCODE_UNKNOWN) continue;
            if (waitForRelease && waitForRelease[key]) {
                waitForRelease[key] = keys[key];
            } else if (keys[key] && !(returnTaken & enterBit(key))) {
                buttons |= buttonInfo[i].bit;
            }
        }
    }
    return buttons;
}

Uint16 padKeyboardButtons(const bool* keys) {
    return keyboardButtons(keys, NULL);
}

static u16 readKeyboard(void) {
    return keyboardButtons(SDL_GetKeyboardState(NULL), keysAtPortChange);
}

/* The free field camera's input (port/src/system/freecam.c): the right stick (a gamepad's,
 * the touch pad's) and the camera keys (J/L turn, I/K tilt, U/O zoom, Home recentre; a key
 * bound to a game button stays the game's), sampled each vblank; R3, Home or the touch pad's
 * button recentres. L2 with the right stick up/down zooms. L2 still reaches
 * the game in fields (L2 + R2 together boards the Gear, as before). */

void padCameraHold(int put) {
    if (put) camIn = heldCamIn;
    else heldCamIn = camIn;
}

/* The camera's settings (xenogears-pc #5; pad.h), each read again when a setting changes:
 *   camera_invert_x=0, camera_invert_y=0  1: the right stick (a gamepad's, the touch pad's) and
 *       first-person mouse look turn (x) or tilt (y) the other way. The J/L and I/K keys keep
 *       their directions and L2's zoom keeps its.
 *   camera_turn_speed=100, camera_tilt_speed=100  percent of the turn and tilt speeds (25..300),
 *       for the stick, the keys and first-person mouse look.
 *   camera_stick_deadzone=20  percent of a gamepad's right stick that does nothing (0..60; the
 *       touch pad's stick keeps its own 12).
 * XG_CAMERA_SCRIPT's input takes none of them, so a recorded camera plays as recorded. */
static struct { int valid; unsigned revision; int invertX, invertY, turn, tilt, deadzone; } camSet;
static int clampPercent(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void loadCameraSettings(void) {
    if (camSet.valid && camSet.revision == settingsRevision()) return;
    camSet.invertX = settingsBool("camera_invert_x", 0);
    camSet.invertY = settingsBool("camera_invert_y", 0);
    camSet.turn = clampPercent(settingsInt("camera_turn_speed", 100), 25, 300);
    camSet.tilt = clampPercent(settingsInt("camera_tilt_speed", 100), 25, 300);
    camSet.deadzone = clampPercent(settingsInt("camera_stick_deadzone", 20), 0, 60);
    camSet.revision = settingsRevision();
    camSet.valid = 1;
}
/* For this run and the file's next write: the menu saves (a slider once let go). */
static void setCameraSetting(const char* key, int value, const char* about) {
    settingsDescribe(key, about);
    settingsSetInt(key, value);
}
int padCameraInvertX(void) { loadCameraSettings(); return camSet.invertX; }
int padCameraInvertY(void) { loadCameraSettings(); return camSet.invertY; }
int padCameraTurnSpeed(void) { loadCameraSettings(); return camSet.turn; }
int padCameraTiltSpeed(void) { loadCameraSettings(); return camSet.tilt; }
int padCameraDeadzone(void) { loadCameraSettings(); return camSet.deadzone; }
void padSetCameraInvertX(int on) {
    setCameraSetting("camera_invert_x", on != 0, "camera_invert_x: 1: the right stick and first-person mouse look turn the camera the other way");
}
void padSetCameraInvertY(int on) {
    setCameraSetting("camera_invert_y", on != 0, "camera_invert_y: 1: the right stick and first-person mouse look tilt the camera the other way");
}
void padSetCameraTurnSpeed(int percent) {
    setCameraSetting("camera_turn_speed", clampPercent(percent, 25, 300), "camera_turn_speed: the camera's turning speed in percent (25..300, default 100)");
}
void padSetCameraTiltSpeed(int percent) {
    setCameraSetting("camera_tilt_speed", clampPercent(percent, 25, 300), "camera_tilt_speed: the camera's tilting speed in percent (25..300, default 100)");
}
void padSetCameraDeadzone(int percent) {
    setCameraSetting("camera_stick_deadzone", clampPercent(percent, 0, 60), "camera_stick_deadzone: the right stick's dead zone for the camera in percent (0..60, default 20)");
}
void padCameraMouse(float* dx, float* dy) {
    loadCameraSettings();
    *dx *= (camSet.invertX ? -1 : 1) * camSet.turn / 100.0f;
    *dy *= (camSet.invertY ? -1 : 1) * camSet.tilt / 100.0f;
}
static float cameraAxis(float v, float dead) {
    return v > dead || v < -dead ? (v - (v > 0 ? dead : -dead)) / (1 - dead) : 0;
}

/* A right stick (x right, y down, -1..1) past its dead zone, added to the camera's input;
 * camera_invert_x and camera_invert_y flip its turn and tilt (not L2's zoom). */
static void cameraStick(float x, float y, float dead, int zoomHeld, float* turn, float* tilt, float* zoom) {
    x = cameraAxis(x, dead);
    y = cameraAxis(y, dead);
    if (x) *turn += camSet.invertX ? -x : x;
    if (y) {
        if (zoomHeld) *zoom += y; else *tilt -= camSet.invertY ? -y : y;
    }
}
static float clampUnit(float v) { return v < -1 ? -1 : v > 1 ? 1 : v; }
static int keyBound(SDL_Scancode key) {
    loadBindings();
    for (int i = 0; i < PAD_BUTTONS; i++)
        for (int k = 0; k < PAD_KEYS; k++)
            if (bind.keys[i][k] == key) return 1;
    return 0;
}
/* XG_CAMERA_SCRIPT (above). */
static struct CameraLine { int64_t vsync; float turn, tilt, zoom; int recenter; } *cameraScript;
static int cameraScriptCount = -1;
static void loadCameraScript(void) {
    if (cameraScriptCount >= 0) return;
    cameraScriptCount = 0;
    const char* path = envText("XG_CAMERA_SCRIPT");
    if (path == NULL) return;
    FILE* f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "pad: cannot read XG_CAMERA_SCRIPT %s\n", path);
        return;
    }
    char line[256];
    int cap = 0;
    while (fgets(line, sizeof(line), f) != NULL) {
        char* hash = strchr(line, '#');
        if (hash != NULL) *hash = '\0';
        struct CameraLine c = {0};
        long long v;
        char word[16];
        if (sscanf(line, "%lld %15s", &v, word) == 2 && strcmp(word, "recenter") == 0) {
            c.recenter = 1;
        } else if (sscanf(line, "%lld %f %f %f", &v, &c.turn, &c.tilt, &c.zoom) != 4) {
            continue;
        }
        c.vsync = v;
        if (cameraScriptCount == cap) {
            cap = cap ? cap * 2 : 64;
            cameraScript = realloc(cameraScript, (size_t)cap * sizeof(*cameraScript));
        }
        cameraScript[cameraScriptCount++] = c;
    }
    fclose(f);
}
/* The camera script's line in force at a vblank (the last at or before it), or NULL. */
static const struct CameraLine* cameraScriptAt(int64_t vsync) {
    const struct CameraLine* at = NULL;
    for (int i = 0; i < cameraScriptCount && cameraScript[i].vsync <= vsync; i++) at = &cameraScript[i];
    return at;
}
static int battleCameraShown(void) { return pcBattleCameraShown != NULL && pcBattleCameraShown(); }
/* The camera keys have their own meaning in the photo screen. In the
 * game a key bound to a button stays the button's. */
static void cameraKeys(const bool* keys, int photo, float* turn, float* tilt, float* zoom) {
#define CAMKEY(sc) (keys[sc] && (photo || !keyBound(sc)))
    *turn += CAMKEY(SDL_SCANCODE_L) - CAMKEY(SDL_SCANCODE_J);
    *tilt += CAMKEY(SDL_SCANCODE_I) - CAMKEY(SDL_SCANCODE_K);
    *zoom += CAMKEY(SDL_SCANCODE_O) - CAMKEY(SDL_SCANCODE_U);
#undef CAMKEY
}

PadPhotoCamera padPhotoCamera(const PadMenuInput* pad, const bool* keys, bool zoomHeld) {
    loadCameraSettings();
    PadPhotoCamera move = {0};
    float dead = camSet.deadzone / 100.0f;
    cameraKeys(keys, 1, &move.turn, &move.tilt, &move.zoom);
    cameraStick(pad->rightX, pad->rightY, dead, zoomHeld, &move.turn, &move.tilt, &move.zoom);
    move.turn = clampUnit(move.turn) * (camSet.turn / 100.0f);
    move.tilt = clampUnit(move.tilt) * (camSet.tilt / 100.0f);
    move.zoom = clampUnit(move.zoom);
    move.right = clampUnit(cameraAxis(pad->leftX, dead) + keys[SDL_SCANCODE_D] - keys[SDL_SCANCODE_A]);
    move.up = clampUnit(-cameraAxis(pad->leftY, dead) + keys[SDL_SCANCODE_W] - keys[SDL_SCANCODE_S]);
    return move;
}

static int sampleCamera(int live, u16 held, int intro) {
    /* The camera can still be held after both ports' buttons are up. */
    static int waitForCamera;
    if (heldAfterMenu || intro) waitForCamera = 1;
    if (intro) {
        memset(&camIn, 0, sizeof camIn);
        return 0;
    }
    float turn = 0, tilt = 0, zoom = 0;
    int rc = live && !waitForCamera && camIn.pressed;
    camIn.pressed = 0;
    float scriptTurn = 0, scriptTilt = 0, scriptZoom = 0;
    loadCameraScript();
    loadCameraSettings();
    if (cameraScriptCount > 0) {
        const struct CameraLine* c = cameraScriptAt((int64_t)hwVSyncCount());
        if (c != NULL) {
            scriptTurn = c->turn;
            scriptTilt = c->tilt;
            scriptZoom = c->zoom;
            rc |= c->recenter && c->vsync == (int64_t)hwVSyncCount();
        }
    }
    int zoomHeld = held & BTN_L2;
#if XG_ENGINE_ENHANCED
    if (pcFirstPersonActive() && !battleCameraShown()) zoomHeld = 0;
#endif
    if (live || waitForCamera) {
        const bool* k = SDL_GetKeyboardState(NULL);
        int recenter = k != NULL && k[SDL_SCANCODE_HOME] && !keyBound(SDL_SCANCODE_HOME);
        float x = 0, y = 0, tx, ty;
        float dead = camSet.deadzone / 100.0f, touchDead = 0.12f;
        if (gamepads[0] != NULL) {
            x = SDL_GetGamepadAxis(gamepads[0], SDL_GAMEPAD_AXIS_RIGHTX) / 32767.0f;
            y = SDL_GetGamepadAxis(gamepads[0], SDL_GAMEPAD_AXIS_RIGHTY) / 32767.0f;
            recenter |= SDL_GetGamepadButton(gamepads[0], SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        }
        int back;
        int touch = touchCamera(&tx, &ty, &back);
        if (touch) recenter |= back;
        if (waitForCamera) {
            /* Allow a little stick drift on release only. Opposite keys
             * must both come up, even when their movements cancel. */
            float release = SDL_max(dead, 0.02f);
            waitForCamera = recenter || cameraAxis(x, release) || cameraAxis(y, release) ||
                            (touch && (cameraAxis(tx, touchDead) || cameraAxis(ty, touchDead)));
            static const SDL_Scancode keys[] = {
                SDL_SCANCODE_J, SDL_SCANCODE_L, SDL_SCANCODE_I, SDL_SCANCODE_K, SDL_SCANCODE_U, SDL_SCANCODE_O
            };
            for (size_t i = 0; k != NULL && i < SDL_arraysize(keys); i++) {
                if (k[keys[i]] && !keyBound(keys[i])) waitForCamera = 1;
            }
        } else {
            if (k != NULL) cameraKeys(k, 0, &turn, &tilt, &zoom);
            if (gamepads[0] != NULL) cameraStick(x, y, dead, zoomHeld, &turn, &tilt, &zoom);
            if (touch) cameraStick(tx, ty, touchDead, zoomHeld, &turn, &tilt, &zoom);
            rc |= recenter;
        }
    }
    /* the player's input at the chosen speeds, the script's as it was recorded */
    camIn.turn = clampUnit(turn) * (camSet.turn / 100.0f) + clampUnit(scriptTurn);
    camIn.tilt = clampUnit(tilt) * (camSet.tilt / 100.0f) + clampUnit(scriptTilt);
    camIn.zoom = clampUnit(zoom + scriptZoom);
#if XG_ENGINE_ENHANCED
    static int chordHeld;
    int chord = (held & (BTN_L2 | BTN_L3)) == (BTN_L2 | BTN_L3);
    if (live && !replayScript.count && chord && !chordHeld && !battleCameraShown()) pcFirstPersonToggle();
    chordHeld = chord;
#endif
    if (rc) camIn.recenter = 1;
    /* Only this vblank's recentre. The camera owns the latched one. */
    return camIn.turn || camIn.tilt || camIn.zoom || rc;
}
void padCameraInput(float* turn, float* tilt, float* zoom, int* recenter) {
    *turn = camIn.turn; *tilt = camIn.tilt; *zoom = camIn.zoom;
    *recenter = camIn.recenter; camIn.recenter = 0;
}
/* For the touch pad (touch.c): 1 the free or battle camera, 2 first-person
 * view allowed, 4 that view showing. Both engines can use the right stick. */
int padCameraFeatures(void) {
    int features = battleCameraShown() || (pcFreeCameraEnabled != NULL && pcFreeCameraEnabled());
#if XG_ENGINE_ENHANCED
    features |= (pcFirstPersonEnabled() ? 2 : 0) | (pcFirstPersonActive() ? 4 : 0);
#endif
    return features;
}
void padFirstPerson(void) {
#if XG_ENGINE_ENHANCED
    if (!replayScript.count) pcFirstPersonToggle();
#endif
}

static u16 stickButtons(float x, float y, float threshold) {
    u16 buttons = 0;
    if (x < -threshold) buttons |= BTN_LEFT;
    else if (x > threshold) buttons |= BTN_RIGHT;
    if (y < -threshold) buttons |= BTN_UP;
    else if (y > threshold) buttons |= BTN_DOWN;
    return buttons;
}

static u16 readScript(Script* sc, int64_t now, StickSample* stick) {
    /* A replay offset correction can move the log clock behind the current row. */
    while (sc->pos > 0 && sc->steps[sc->pos].vsync > now) {
        sc->pos--;
    }
    while (sc->pos + 1 < sc->count && sc->steps[sc->pos + 1].vsync <= now) {
        sc->pos++;
    }
    if (sc->count == 0 || sc->steps[sc->pos].vsync > now) {
        *stick = (StickSample){0};
        return 0;
    }
    const ScriptStep* step = &sc->steps[sc->pos];
    *stick = (StickSample){step->x, step->y, stickButtons(step->x, step->y, 0.5f), step->buttons & BTN_DIRECTIONS};
    return step->buttons | stick->directions;
}

static u16 readGamepad(SDL_Gamepad* pad, const GamepadBindings* profile, StickSample* stick) {
    u16 buttons = 0;

    loadBindings();
    for (int i = 0; i < PAD_BUTTONS; i++) {
        int input = profile->pad[i];
        int down = input == PAD_INPUT_LEFT_TRIGGER    ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_THRESHOLD
                   : input == PAD_INPUT_RIGHT_TRIGGER ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_THRESHOLD
                   : input >= 0                       ? SDL_GetGamepadButton(pad, (SDL_GamepadButton)input)
                                                      : 0;
        if (down) {
            buttons |= buttonInfo[i].bit;
        }
    }
    StickSample s = {.other = buttons & BTN_DIRECTIONS};
    if (profile->stickDpad) {
        /* The same power of two on both sides keeps the exact axis comparisons. */
        s.x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32768.0f;
        s.y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32768.0f;
        s.directions = stickButtons(s.x, s.y, stickThreshold(profile) / 32768.0f);
    }
    if (stick) *stick = s;
    return buttons | s.directions;
}

int padGamepadHeld(SDL_JoystickID device, int button) {
    if (button < 0 || button >= PAD_BUTTONS) return 0;
    int port = gamepadPort(device);
    return port >= 0 && (readGamepad(gamepads[port], &profiles[port], NULL) & buttonInfo[button].bit) != 0;
}

static PadMenuInput menuInput(bool checkRelease, bool photo) {
    PadMenuInput input = {0};
    int count = 0;
    SDL_JoystickID* ids = padMenuGamepads(&count);
    u16 buttons = 0;
    int rightX = 0, rightY = 0, leftX = 0, leftY = 0;
    for (int index = 0; index < count; ++index) {
        SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[index]);
        if (!pad) continue;
        int port = gamepadPort(ids[index]);
        if (port >= 0) {
            GamepadBindings profile = profiles[port];
            if (photo) profile.stickDpad = 0;
            buttons |= readGamepad(pad, &profile, NULL);
        }
        if (photo) {
            int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
            int y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
            if (SDL_abs(x) > SDL_abs(leftX)) leftX = x;
            if (SDL_abs(y) > SDL_abs(leftY)) leftY = y;
        }
        int axisX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
        int axisY = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        if (SDL_abs(axisX) > SDL_abs(rightX)) rightX = axisX;
        if (SDL_abs(axisY) > SDL_abs(rightY)) rightY = axisY;
        if (checkRelease && !input.held) {
            for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT && !input.held; ++button)
                input.held = SDL_GetGamepadButton(pad, (SDL_GamepadButton)button);
            input.held |= SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000 ||
                          SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000;
        }
    }
    SDL_free(ids);
    for (int button = 0; button < PAD_BUTTONS; ++button)
        input.down[button] = (buttons & buttonInfo[button].bit) != 0;
    /* SDL ignores background events but polling can still see a held stick.
     * Keep tracking buttons so a held one is no new press on return. */
    if ((rightX || rightY || leftX || leftY) && SDL_GetKeyboardFocus() == NULL &&
        !SDL_GetHintBoolean(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, false) && SDL_WasInit(SDL_INIT_VIDEO)) {
        int windows = 0;
        SDL_free(SDL_GetWindows(&windows));
        if (windows > 0) return input;
    }
    input.leftX = leftX / 32767.0f;
    input.leftY = leftY / 32767.0f;
    input.rightX = rightX / 32767.0f;
    input.rightY = rightY / 32767.0f;
    return input;
}

PadMenuInput padMenuInput(bool checkRelease) { return menuInput(checkRelease, false); }
PadMenuInput padPhotoInput(bool checkRelease) { return menuInput(checkRelease, true); }

static void fillBuffer(int port, int connected, u16 buttons, int intro) {
    u8* p = padBuffer[port];
    /* Online, mask the exchanged words, never one machine's local input. */
    heldForFight[port] = intro ? buttons : heldForFight[port] & buttons;
    if (intro || (heldForFight[port] & BTN_DIRECTIONS)) memset(&stickHistory[port], 0, sizeof(stickHistory[port]));
    buttons &= ~heldForFight[port];

    if (p == NULL || padLength[port] < 4) {
        return;
    }
    if (!connected) {
        p[0] = 0xFF;
        return;
    }
    p[0] = 0x00;
    p[1] = 0x41;
    if (!netplayActive()) {
        /* In a session each player's own convention is applied before the input is sent
         * (padVBlank): the other player's may differ from this side's (xg-htn.35.139). */
        buttons = (u16)pcPadRegionalButtons(buttons);
    }
    p[2] = (u8)~(buttons >> 8);
    p[3] = (u8)~buttons;
}

/* Vibration (rumble.c): the game's motors and the port's, once a vblank. */
static void updateRumble(int port) {
    if (port == 0) {
        const unsigned char* act[2] = {actuator[0], actuator[1]};
        rumbleVBlank(gamepads, act, script.count > 0 || replayScript.count > 0);
    }
}

/* The vblank callback and the field loop both run on the game thread.
 * Keep even a one-vblank chord or release between two field frames. */
static PcPartyChangeInput partyInput;

void padPartyChangeSample(unsigned buttons, int cameraInUse) {
    if (!partyInput.sampled) partyInput.first = buttons;
    /* Leave room for the next field tick in the unsigned time difference. */
    if (!partyInput.sampled || partyInput.last != buttons) partyInput.elapsed = 0;
    else if (partyInput.elapsed < INT_MAX) partyInput.elapsed++;
    partyInput.sampled = 1;
    partyInput.released |= partyInput.last & ~buttons;
    partyInput.last = buttons;
    partyInput.buttons |= buttons;
    /* Only the field knows which raw button maps to L2. Mark every
     * participant when at least two buttons are down, or the camera moves. */
    if (cameraInUse || (buttons & (buttons - 1))) partyInput.chorded |= buttons;
    partyInput.cameraInUse |= cameraInUse;
}

PcPartyChangeInput pcPadTakePartyChangeInput(void) {
    PcPartyChangeInput input = partyInput;
    partyInput = (PcPartyChangeInput){0};
    return input;
}

int menuShortcutScripted(void) {
    return script.count > 0 || script2.count > 0 || replayScript.count > 0 || scriptKeyCount > 0 || cameraScriptCount > 0;
}

/* As with the menu shortcuts, only while the player can use the field
 * menu. The controller's PS1 bindings apply before the disc's button swap.
 * A physical pair chosen for F1 has priority over the default chord. */
static int treasureShortcutAllowed(void) {
    if (!gamepads[0] || !settingsBool("treasure_shortcut", 0) || pcWideGetMode() != PC_WIDE_FIELD ||
        netplayBusy() || uiTextSwapBlocked() || !menuShortcutAllowed()) return 0;
    int cross = PAD_INPUT_NONE, select = PAD_INPUT_NONE;
    for (int i = 0; i < PAD_BUTTONS; ++i) {
        if (buttonInfo[i].bit == BTN_CROSS) cross = profiles[0].pad[i];
        if (buttonInfo[i].bit == BTN_SELECT) select = profiles[0].pad[i];
    }
    if (cross == PAD_INPUT_NONE || select == PAD_INPUT_NONE || cross == select) return 0;
    int mode = padMenuShortcut();
    if (mode == PAD_MENU_EITHER || mode == PAD_MENU_GUIDE) {
        if (cross == SDL_GAMEPAD_BUTTON_GUIDE || select == SDL_GAMEPAD_BUTTON_GUIDE) return 0;
        if (mode == PAD_MENU_GUIDE) return 1;
    }
    int pair[2] = {SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    if (mode == PAD_MENU_PAIR) padMenuPair(pair);
    return !((pair[0] == cross && pair[1] == select) || (pair[1] == cross && pair[0] == select));
}

/* Only fill the gaps between the axes, after choosing the played pad.
 * Keep these extra bits out of the menu, shortcuts and gamepadHeld. */
static u16 roundStick(StickSample* s, double threshold) {
    double x = s->x, y = s->y;
    if (s->directions || x * x + y * y <= threshold * threshold) return 0;
    s->directions = touchDirectionBits(s->x, s->y);
    return s->directions;
}

static u16 stickWord(int port, StickSample stick, u16 buttons, u16 extra) {
    StickSample* samples = stickHistory[port].samples;
    if (stickHistory[port].wait) {
        /* A round-only push can outlast the ordinary buttons. Keep waiting
         * even if it moves across an axis, without holding the camera. */
        stickHistory[port].wait = stick.directions != 0;
        memset(samples, 0, sizeof(stickHistory[port].samples)); /* a waiting controller can change ports */
        return buttons & ~(stick.directions & ~stick.other);
    }
    memmove(samples + 1, samples, sizeof(stickHistory[port].samples) - sizeof(*samples));
    samples[0] = stick;
    return buttons | extra;
}

void padVBlank(void) {
    padLogOpen();
    padPumpEvents();
    while (scriptKeyPos < scriptKeyCount && scriptKeys[scriptKeyPos].vsync <= hwVSyncCount()) {
        keyDown(scriptKeys[scriptKeyPos].key, scriptKeys[scriptKeyPos].mod);
        scriptKeyPos++;
    }
    /* A netplay session: real time, its end; or, waiting for one started from
     * the menu, this game's wait (netplay.c), where F1 (a scripted one too,
     * taken just above) opens the menu. */
    netplayPace();
    if (padStarted && secondTextWatch != NULL) secondTextWatch(); /* the windows as they are now, before uiVBlank asks */
    if (uiVBlank()) {
        holdAfterMenu(); /* the menu was open: this vblank waited for it to close */
        /* Consume Select before the forced zero below looks like a release. */
        if (selectChordTaken != NULL) selectChordTaken();
    }
    if (!padStarted) {
        return;
    }
    int64_t logNow;
    u16 port1, port2 = 0, live1 = 0, live2 = 0;
    u16 logMouse = 0, logKbd = 0, logPad = 0;
    StickSample sticks[2] = {0};
    int replaying = replayPadActive(&logNow);
    /* Recheck after device events and any load or rewind. A script on either
     * port keeps its usual routing, including a live pad 1 beside script 2. */
    int partyKeyboard = pcPartyKeyboard2 && pcPartyKeyboard2();
    routeKeyboard(arenaKeyboard || (partyKeyboard && !replaying && !script.count && !script2.count));
    int scripted = 1;
    if (replaying) {
        port1 = readScript(&replayScript, logNow, &sticks[0]); /* the reference run's pad, on its clock */
    } else if (script.count > 0) {
        port1 = readScript(&script, hwVSyncCount(), &sticks[0]);
    } else {
        scripted = 0;
        port1 = 0;
        logMouse = mouseVBlank();
        u16 touch = touchVBlank();
        logKbd = readKeyboard();
        live1 = logMouse | (keyboardPort ? 0 : logKbd);
        live2 = keyboardPort ? logKbd : 0;
        followPlayedPad(heldAfterMenu, sticks); /* reads both pads' controllers (gamepadHeld) */
        sticks[0].other |= live1 & BTN_DIRECTIONS;
        sticks[1].other |= live2 & BTN_DIRECTIONS;
        logMouse |= touch;
        logPad = gamepadHeld[0];
        live1 |= touch | logPad;
        live2 |= gamepadHeld[1];
    }
    int connected2 = !scripted && (gamepads[1] != NULL || keyboardPort);
    if (script2.count > 0) {
        port2 = readScript(&script2, hwVSyncCount(), &sticks[1]);
        connected2 = 1;
        live2 = 0;
    }
    u16 extra1 = 0, extra2 = 0;
    int blocked = replaying || netplayActive();
    if (!blocked && pcGameplayStickWalk && pcGameplayStickWalk() &&
        !(pcVersusSession && pcVersusSession()) && !(pcArenaSession && pcArenaSession()) &&
        !(pcArenaMatchOn && pcArenaMatchOn())) {
        extra1 = roundStick(&sticks[0], scripted ? 0.5f : stickThreshold(&profiles[0]) / 32768.0f);
        extra2 = roundStick(&sticks[1], script2.count ? 0.5f : stickThreshold(&profiles[1]) / 32768.0f);
        if (!scripted) logPad |= extra1;
    }
    if (!scripted) {
        TouchStick t = touchStick();
        sticks[0].other |= t.dpad;
        if (t.directions && sticks[0].directions) {
            sticks[0].other |= t.directions; /* two sticks, no single angle */
        } else if (t.directions) {
            sticks[0] = (StickSample){t.x, t.y, t.directions, sticks[0].other};
        }
    }
    if (padLog != NULL && (u16)(port1 | live1 | extra1) != padLogLast) {
        padLogLast = (u16)(port1 | live1 | extra1);
        fprintf(padLog, "vb %u %04x kbd=%04x pad=%04x mouse=%04x\n", hwVSyncCount(), padLogLast, logKbd, logPad,
                (unsigned)(logMouse & ~logKbd));
        fflush(padLog);
    }
    int intro = pcArenaPadsHeld && pcArenaPadsHeld();
    int cameraInUse = sampleCamera(!scripted && !heldAfterMenu, live1 & ~heldForShortcuts, intro);
    if (heldAfterMenu) {
        /* What closed the menu (Return, Start, a stick click...) is not the game's. */
        stickHistory[0].wait = !scripted;
        stickHistory[1].wait = !script2.count;
        heldAfterMenu = (live1 | live2) != 0;
        live1 = live2 = 0;
    }
    /* An old Select must not turn the first Circle of the fight into a
     * photo. Cancel a pending tap before the forced release as well. */
    heldForShortcuts = intro ? live1 : heldForShortcuts & live1;
    live1 &= ~heldForShortcuts;
    if (intro && selectChordTaken != NULL) selectChordTaken();
    /* What a control of the port's takes of the pad, until it is let go: neither the other controls' nor the
     * game's. First a photo's Select+Circle (photo_mode.c); a script's buttons only go to the game. */
    unsigned taken = !scripted && photoPad != NULL ? photoPad(live1) : 0;
    if (!scripted && secondTextSwapPad != NULL) taken |= secondTextSwapPad(live1 & ~taken);
    unsigned controls = (unsigned)(port1 | live1) & ~taken;
    /* Swapping languages must not turn Select+Triangle+L2 into L2 alone.
     * Even a swap rebound to a single button owns that button. */
    padPartyChangeSample(intro ? 0 : port1 | live1, cameraInUse);
    partyInput.chorded |= taken;
    unsigned stepped = battleSpeedPad != NULL ? battleSpeedPad(controls) : 0;
    if (backlogPad != NULL) {
        backlogPad(controls); /* the dialogue backlog's (backlog.c) */
    }
    watchSquare((unsigned)(port1 | live1));
    if (secondTextPad != NULL) {
        /* the second language's (secondtext.c): a press it takes stops the game, and is not the game's */
        taken |= secondTextPad(controls, stepped);
    }
    if (statePad != NULL) {
        statePad((unsigned)(port1 | live1) & ~taken); /* save states' (statepad.c) */
    }
    if (!scripted && selectChordFilter != NULL) {
        if (selectChordTreasure && selectChordTreasure(live1, logPad & ~(taken | stepped), !intro && treasureShortcutAllowed())) {
            uiRequestExtras("treasure-quick");
        }
        live1 = (u16)selectChordFilter(live1); /* ... and Select in one is not the game's (selectchord.h) */
        if ((taken & BTN_SELECT) && selectChordTaken != NULL) selectChordTaken();
    }
    if (!scripted && menuShortcutPress != NULL) live1 |= (u16)menuShortcutPress();
    live1 &= (u16)~taken;
    live1 |= heldForShortcuts; /* fillBuffer masks the game's own words after exchange */
    if (blocked) {
        memset(stickHistory, 0, sizeof(stickHistory));
    } else {
        live1 = stickWord(0, sticks[0], live1, extra1);
        live2 = stickWord(1, sticks[1], live2, extra2);
    }
    if (netplayActive()) {
        /* netplay: this side's input out, both players' in (netplay.c), each in the game's
         * layout already: this player's button convention (jp_controls_us) applied here */
        unsigned a, b;
        netplayFrame(pcPadRegionalButtons(port1 | live1 | port2 | live2), &a, &b);
        fillBuffer(0, 1, (u16)a, intro);
        fillBuffer(1, 1, (u16)b, intro);
    } else if (!slowdownBiosMissed()) { /* a replay: the PS1's BIOS pad handler skipped this vblank */
        fillBuffer(0, 1, port1 | live1, intro);
        fillBuffer(1, connected2, port2 | live2, intro);
    }
    updateRumble(0);
    updateRumble(1);
}

/* ---- LIBAPI ---- */

void InitPAD(void* buf1, s32 len1, void* buf2, s32 len2) {
    hwSafePoint();
    padBuffer[0] = buf1;
    padBuffer[1] = buf2;
    padLength[0] = len1;
    padLength[1] = len2;
    for (int i = 0; i < 2; i++) {
        if (padBuffer[i] != NULL && padLength[i] > 0) {
            padBuffer[i][0] = 0xFF; /* nothing read yet */
        }
    }
}

void StartPAD(void) {
    hwSafePoint();
    padStarted = 1;
}

void StopPAD(void) {
    hwSafePoint();
    padStarted = 0;
    rumbleStopAll();
}

/* BIOS B(5Bh): whether the pad handler acknowledges the vblank interrupt. */
void ChangeClearPAD(s32 val) {
    hwSafePoint();
}

void SendPAD(void* buf1, s32 len1, void* buf2, s32 len2) {
    hwSafePoint();
    actuator[0] = len1 >= 3 ? buf1 : NULL;
    actuator[1] = len2 >= 3 ? buf2 : NULL;
}

/* ---- save states (savestate.h) ---- */

/* Rewind's gamepad input (rewind.c): Select and L2 held together on a
 * connected gamepad, as its mapping has them (the game sees them too until
 * the rewind starts; a scripted run reads none). */
int padRewindComboHeld(void) {
    for (int i = 0; i < 2; i++) {
        if (gamepads[i] != NULL && (readGamepad(gamepads[i], &profiles[i], NULL) & (BTN_SELECT | BTN_L2)) ==
                                       (BTN_SELECT | BTN_L2)) {
            return 1;
        }
    }
    return 0;
}

/* The game's pad and actuator buffers (in main's BSS) and whether the pads
 * are started. After a load the scripts go on from the restored vblank, and
 * what is held now (the key that loaded) reaches the game only once let go. */
void padStateIo(XgState* s) {
    XG_STATE_VAR(s, padBuffer);
    XG_STATE_VAR(s, padLength);
    XG_STATE_VAR(s, actuator);
    XG_STATE_VAR(s, padStarted);
    XG_STATE_VAR(s, heldForFight);
    if (xgStateLoading(s)) {
        pcPadTakePartyChangeInput(); /* live input from before the load */
        memset(&menuSquare, 0, sizeof(menuSquare)); /* the restored queue carries its own Select presses */
        if (menuShortcutClear != NULL) menuShortcutClear();
        for (int i = 0; i < 2; i++) { /* (4 bytes are a pad's answer, 3 what the motors are set by: rumble.c) */
            if (padBuffer[i] != NULL && !xgStatePoints(s, padBuffer[i], 4)) {
                xgStateStrange("padBuffer");
                padBuffer[i] = NULL;
            }
            if (actuator[i] != NULL && !xgStatePoints(s, actuator[i], 3)) {
                xgStateStrange("actuator");
                actuator[i] = NULL;
            }
        }
#if XG_ENGINE_ENHANCED
        pcFirstPersonEnd();
#endif
        script.pos = 0; /* readScript catches up from the start */
        script2.pos = 0;
        replayScript.pos = 0;
        scriptKeyPos = 0;
        while (scriptKeyPos < scriptKeyCount && scriptKeys[scriptKeyPos].vsync <= hwVSyncCount()) {
            scriptKeyPos++;
        }
        holdAfterMenu();
    }
}
