// The settings menu (ui.h): Dear ImGui over the presented picture while the
// game is paused. This file runs it: the loop that stands in for the vblank
// while the menu is open, input, the Vulkan side (vk.c records it into the
// present pass) and XG_UI_SCRIPT. The sections are in sections.cpp.

#include <SDL3/SDL.h>
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_internal.h" // GetKeyData: the right stick's analog value
#include "imgui_impl_vulkan.h"
#include "dim.h"
#include "l10n.h"
#include "legend_input.h"
#include "hotkey.h"
#include "menu.h"
#include "menu_sounds.h"
#include "minigame_mark.h"
#include "motion.h"
#include "options.h"
#include "photo_control.h"
#include "photo_frame.h"
#include "photo_panel.h"
#include "pointer.h"
#include "sfx.h"
#include "skin.h"
#include "settings_paging.h"
#include "texture_list.h"
#include "textwrap.h"
#include "titlecard.h"
#include "wrapped.h"

extern "C" {
#include "gpu/gpu.h"
#include "cd/cd.h"
#include "cd/regional.h"
#include "cd/setup.h"
#include "spu/output.h"
#include "system/achievements.h"
#include "system/engine.h"
#include "system/env.h"
#include "system/gauntlet.h"
#include "system/gauntlet_clock.h"
#include "system/heromenu.h"
#include "system/keyname.h"
#include "system/matchwait.h"
#include "system/minigame.h"
#include "system/mouse.h"
#include "system/netplay.h"
#include "system/pad.h"
#include "system/rewind.h"
#include "system/rumble.h"
#include "system/savestate.h"
#include "system/secondtext.h"
#include "system/settings.h"
#include "system/sysinfo.h"
#include "system/touch.h"
#include "system/system.h"
#include "ui/ui.h"
int extrasOpenFromMenu(void) __attribute__((weak));
int extrasOpenFromMenuAt(const char* target) __attribute__((weak));
void extrasJukeboxTick(void) __attribute__((weak));
void extrasJukeboxEnd(void) __attribute__((weak));
void portRequestSoftReset(void); /* options.c: the game's checkSoftReboot does the soft reset at its safe point */
}

#define IMAGE_COUNT 8 // ImGui's vertex buffers in flight: two passes a frame (dump, window), two frames

namespace menu {

const char* const sectionNames[SECTION_COUNT] = {
    N_("Display"),       N_("Effects"),      N_("Audio"),   N_("Controls"), N_("Camera"),
    N_("Hotkeys"),       N_("Gameplay"),     N_("Battles"), N_("Language & text"), N_("Packs"),
    N_("Memory cards"),  N_("Save states"),  N_("System"),  N_("Extras"),   N_("Search"),
    N_("Presets")};
// What each is for, below the preview beside the list (drawPreview): true in Simple settings too.
const char* const listLines[SECTION_COUNT] = {
    N_("The picture: shape, sharpness, screen shaders, TV colours, HDR, redrawn art and movies."),
    N_("Depth of field, light, shadows, fog and colour for the scene. Enhanced engine only."),
    N_("Volume, headphone sound and the Japanese voices."),
    N_("Controller, button and key bindings, vibration, mouse, and a touch pad on touchscreens."),
    N_("Free camera, battle camera, first-person view and the camera stick."),
    N_("The keys and buttons that work in this menu and in the game."),
    N_("Speed, 60 Hz and motion smoothing, and fixes to the original game."),
    N_("Difficulty, encounters, EXP and gold, help in battle, and cheats."),
    N_("Menu and game language, translations, text speed and subtitles."),
    N_("Folders of replacement art: textures, HUD, portraits, sprites, letters and movies."),
    N_("The game's own saves: two cards, their backups, saves to import or export, and the save folder."),
    N_("Save or load the game anywhere: 30 slots with pictures, and an undo."),
#ifdef XG_UPDATER
    N_("Engine, updates, this menu's size, discs and BIOS, version information."),
#else
    N_("Engine, this menu's size, discs and BIOS, version information."),
#endif
    N_("Galleries, music, battle modes, minigames and tools."),
    N_("Find a setting by its name or what it does, or list the ones you changed."),
    N_("Ready-made setups that change many settings at once, with an undo and a reset of everything.")};

namespace {

struct Step {
    unsigned long at; // menu frame, or vblank with onVBlank
    bool onVBlank;
    char cmd[16];
    char arg[256];
    bool done;
};

// A press made by the script, let go two frames (or vblanks) later.
struct Release {
    unsigned long at;
    bool onVBlank;
    int kind; // 0 key (SDL scancode), 1 ImGui gamepad key, 2 virtual gamepad button, 3 its axis, 4 left mouse button, 5 right, 6 real left mouse button
    int code;
};

struct State {
    bool want;       // asked to open (F1, Guide, L3+R3)
    bool wantBacklog; // asked to open as the dialogue backlog (H, Select+Square: system/backlog.h)
    bool backlog;    // open as the dialogue backlog (backlog.cpp), not the settings
    bool wantSecond; // asked to open as the line on the screen in the second language (T, R2: system/secondtext.h)
    bool second;     // open as it (secondtext.cpp): the game's picture as it is, one line of it covered
    bool ask;        // open as a question: the update check's (updates.cpp; ui.h uiAskUpdates),
    bool askDisc;    // the missing disc's (sections.cpp drawDiscQuestion; cd.h cdSwapTakeMissing),
    bool askState;   // a foreign/other-engine save state's (states.cpp drawStatePrompt; savestate.h), or
    bool askCrash;   // the crash's of the run before (report.cpp drawCrashQuestion; ui.h uiAskCrash)
    bool open;
    bool closing;    // asked to close: the loop ends after this frame
    bool ready;      // ImGui context and the SDL backend
    bool imeOwned;   // menu::begin() owns Platform_SetImeDataFn (text input kind + properties)
    bool haveDevice; // vk.c gave us its device
    bool vkReady;    // the Vulkan backend
    bool rendered;   // this frame's draw data is ready for uiRecord
    bool setup, scriptLoaded;
    UiVulkan dev;
    VkFormat pipelineFormat;
    float unit;          // window pixels per game pixel (ImGui works in window pixels; skin.h menuUnitFor)
    int fontScale;       // menu_font_scale applied in updateScale
    int setupSection;    // the setup screen's page to open at
    char lookImage[4096]; // gameLookFrom's image (the last one asked for)
    bool lookWanted;      // its look is to be read before the next frame
    int initialEntry = -1; // initial arc entry to focus (-1: st.section)
    bool preGameSettings; // true while browsing full Settings from the pre-game / setup screen
    bool extrasFailed;    // the Extras hub could not initialize this time
    bool wantExtras;      // Cancel in the kernel menu: open the hub at the next vblank
    std::string extrasTarget; // viewer target when opened from Search ("jukebox", "gallery", ...)
    std::string extrasNext;   // the same, for the next opening of the menu (openExtrasNext)
    bool temporaryExtras;     // uiRequestExtras, from request to close: keep F1's place
    bool startupMenu;    // opened via UI_SETUP_STARTUP (menu_on_startup / --menu)
    bool wizard;         // first-launch step-by-step setup wizard (when !startupMenu)
    bool helpWanted, backWanted; // the legend's help and back, clicked
    bool resetScroll;    // reset content pane scroll on submenu transition
    bool paneHadPopup;   // a popup was open before this frame's pane ran (avoid clicking header on popup close)
    bool restoreContent;         // a click on nothing took the cursor out of the section: back to it
    bool pointing;               // the full page of the help opened with the cursor hidden, the mouse in use: so it is again after it
    bool suspendWanted;  // the system put the program in the background (or minimised it: pause_minimized)
    const char* suspendWhy;
    uint64_t resumeAt;   // XG_UI_SCRIPT "background <ms>": when the scripted foreground comes (ns)
    uint64_t lastVBlankNs;   // the real time of the last vblank (a gap: the system slept)
    int resumeLog;           // vblanks after a resume still to log (XG_UI_SUSPEND_LOG)
    float pixelsPerUnit; // window pixels per SDL window coordinate (the desktop's scale)
    int section;
    bool focusSections; // put the nav cursor on the section list
    bool enterContent;  // put it on the section's first control
    bool inContent;     // last frame the cursor was in the section (Esc and B leave it first)
    bool opened;        // a section is open: its pane across the panel, the commands' arc gone (user; Back brings it back)
    bool jumpFocus;     // a search result (or Ctrl+F) opened the section: the cursor goes where the row asks (options.h)
    bool entered;       // this frame the cursor was put on the section's first control (enteredSection)
    struct {
        bool valid;     // the menu was open in this run
        int section;
        bool opened;    // a section's pane was open (else the commands' arc)
        int arcTop;
    } left;             // where the menu was when it last closed (menu_reopen: it opens there again)
    ImGuiID contentId;  // the section pane, as an item of the menu window
    bool escapeFree;    // last frame nothing in the menu would take Esc or B
    PadMenuInput padInput;
    bool padQuiet;      // opened with gamepad buttons held: no gamepad navigation until all are let go
    bool bindClosed;    // Bind consumed a press, or bindings were put back, since the last button sample
    bool photo;         // the game held for a picture (system/photo.c owns the loop)
    bool photoCursor, photoRefresh;
    PhotoStep photoStep;
    bool look;          // the picture alone (lookAtPicture): shaders.cpp's bar, no panel, no dim
    bool naming;        // a name's own spelling (showNameEntry): name_entry.cpp's screen, no panel
    bool reading;       // the full page of the help (readingFrame) in the panel's place
    ImGuiID listWindow; // the window holding the section list (its cursor is the red arrow)
    ImGuiID lastNav;    // the item the cursor was on last frame (a move sounds)
    int arrowEntry;     // the list entry the red arrow is on (-1: none)
    int previewEntry;   // the one the cursor is on (the preview beside the list shows it): that, kept while a mouse
                        // click hides the arrow
    int arcTop;         // the first entry shown on the commands' arc when the window holds fewer than all
    float arcWheel;     // fractional rows left to scroll on this page (positive moves down)
    int shownSection;   // the section the pane showed last frame
    bool currentBlockTall; // the cursor's block in the pane is taller than the pane (an open licence)
    bool groupAtTop;       // the cursor went to a group (L2/R2): its block goes to the pane's top
    unsigned long openedAt; // st.frames when the menu last opened
    ImGuiID lastContentNav;  // the pane's cursor item last frame (scrollToBlock)
    double motionFrame = menuMotion::OPENING_FRAMES; // same pose for drawing, pointer and text input
    bool leaving;
    bool resetWanted, quitWanted; // Restart game or Quit chosen on the arc and confirmed: act on it once the menu closes
    bool resetAsk, quitAsk;       // their confirmation is open (##reset-ask, ##quit-ask)
    bool mouseAsk, mouseAskOpen;  // first real click/wheel while menu_mouse is unset opens ##mouse-ask
    bool saveWarned;              // warned once on F1 close when settings.ini could not be written
    bool engineAsk;               // the engine's restart is to be asked about (##engine-ask, askEngineRestart):
    int engineAskFor;             // the engine it would start, and what asked
    EngineAsk engineAskBy;
    ImVec2 centre;           // the opening's projection centre
    int modalStyles;         // nextModal's pushed style variables
    unsigned playsSeen;      // sfx::plays() after the last frame's sounds
    unsigned long quietUntil; // no cursor sound for a move before this frame (something else sounded)
    ImVec2 mouse = ImVec2(-FLT_MAX, -FLT_MAX);
    bool emulatedMouse; // the last accepted pointer input came from touch or a script
    struct {
        SDL_WindowID window;
        SDL_FingerID finger;
        bool awaitingFinger; // SDL sends the touch mouse press before its finger down
        bool scrollbar = false;
    } touch;
    ImRect pane;
    ImDrawList* paneDrawList;
    unsigned long frames;
    const char* shot;
    Step* steps;
    int stepCount;
    Release releases[16];
    int releaseCount;
    SDL_Joystick* vpad;
};

State st;

// What the screen is open as (the log; report.cpp crashQuestionWanted looks for the crash question's lines).
const char* openedAs() {
    return st.backlog  ? "dialogue backlog"
           : st.second ? "second language's line"
           : !st.ask   ? "settings menu"
           : st.askState ? "save state question"
           : st.askDisc  ? "disc question"
           : st.askCrash ? "crash question"
                         : "update question";
}

bool canOpenExtras() {
    return (!st.setup || st.preGameSettings) && !discSetupNoDisc() && !netplayActive() &&
           !st.extrasFailed && extrasOpenFromMenu != nullptr;
}

// Transform copies for the renderer. ImGui retains private write pointers
// and table channels in its original lists between frames.
std::vector<ImDrawList*> projectedLists;
// The touch pad over the open menu (frame()), outside the menu's motion.
ImDrawList* touchPadList;
// A saved picture's frame and caption (uiRecordPicture).
ImDrawList* pictureList;

// ---- XG_UI_SCRIPT ------------------------------------------------------------------

// A virtual axis at rest: a trigger's is the bottom of the joystick range
// (SDL maps all of it to 0..32767), a stick's the middle.
Sint16 restingAxis(int axis) {
    return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? SDL_JOYSTICK_AXIS_MIN : 0;
}

void loadScript() {
    const char* path = getenv("XG_UI_SCRIPT");
    if (path == NULL || path[0] == '\0') {
        return;
    }
    FILE* f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "ui: cannot open XG_UI_SCRIPT %s\n", path);
        return;
    }
    char line[512];
    int cap = 0;
    bool wantPad = false;
    char padType[32] = "";
    while (fgets(line, sizeof(line), f) != NULL) {
        Step s = {};
        char when[24];
        int n = sscanf(line, "%23s %15s %255[^\r\n]", when, s.cmd, s.arg);
        if (n < 2 || when[0] == '#') {
            continue;
        }
        s.onVBlank = when[0] == 'v';
        s.at = strtoul(when + (s.onVBlank ? 1 : 0), NULL, 10);
        wantPad |= strcmp(s.cmd, "vpad") == 0;
        if (!strcmp(s.cmd,"vpad-type")) {
            snprintf(padType,sizeof(padType),"%.31s",s.arg);
            wantPad=true;
        }
        if (st.stepCount == cap) {
            cap = cap ? cap * 2 : 32;
            st.steps = (Step*)realloc(st.steps, (size_t)cap * sizeof(Step));
        }
        st.steps[st.stepCount++] = s;
    }
    fclose(f);
    fprintf(stderr, "ui: %d scripted steps from %s\n", st.stepCount, path);
    if (wantPad && !SDL_WasInit(SDL_INIT_GAMEPAD)) {
        // A headless run has no gamepads (main.c): here only this one, never a
        // controller of whoever plays on the machine (no HIDAPI, every other
        // device ignored as a gamepad).
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xc0de/0x0007,0x0000/0x0000");
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
            fprintf(stderr, "ui: no gamepads for the virtual one: %s\n", SDL_GetError());
        }
    }
    if (wantPad) {
        // A virtual gamepad, so a script drives the same path a real one does;
        // it has motors, and logs what they are told ("ui: vpad rumble").
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Xenogears script pad";
        desc.Rumble = [](void*, Uint16 large, Uint16 small) {
            fprintf(stderr, "ui: vpad rumble v%u large %.2f small %.2f\n", hwVSyncCount(), large / 65535.0, small / 65535.0);
            return true;
        };
        if (padType[0]) { desc.vendor_id=0xc0de; desc.product_id=0x0007; }
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        if (id && padType[0]) {
            char guid[33],mapping[768];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(id),guid,sizeof(guid));
            snprintf(mapping,sizeof(mapping),"%s,Xenogears script pad,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,"
                "leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,"
                "leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,type:%s,",guid,padType);
            SDL_SetGamepadMapping(id,mapping);
        }
        st.vpad = id != 0 ? SDL_OpenJoystick(id) : NULL;
        if (st.vpad == NULL) {
            fprintf(stderr, "ui: no virtual gamepad: %s\n", SDL_GetError());
        }
        for (int a = 0; st.vpad != NULL && a < SDL_GAMEPAD_AXIS_COUNT; a++) {
            SDL_SetJoystickVirtualAxis(st.vpad, a, restingAxis(a));
        }
    }
}

void pushKey(SDL_Scancode code, bool down) {
    SDL_Event e = {};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
    e.key.scancode = code;
    e.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
    e.key.down = down;
    SDL_PushEvent(&e);
}

ImGuiKey padKey(const char* name) {
    static const struct {
        const char* name;
        ImGuiKey key;
    } keys[] = {{"up", ImGuiKey_GamepadDpadUp},       {"down", ImGuiKey_GamepadDpadDown},
                {"left", ImGuiKey_GamepadDpadLeft},   {"right", ImGuiKey_GamepadDpadRight},
                {"a", ImGuiKey_GamepadFaceDown},      {"b", ImGuiKey_GamepadFaceRight},
                {"x", ImGuiKey_GamepadFaceLeft},      {"y", ImGuiKey_GamepadFaceUp},
                {"triangle", ImGuiKey_GamepadFaceUp}, {"l1", ImGuiKey_GamepadL1}, {"r1", ImGuiKey_GamepadR1},
                {"l2", ImGuiKey_GamepadL2},           {"r2", ImGuiKey_GamepadR2},
                {"start", ImGuiKey_GamepadStart},     {"back", ImGuiKey_GamepadBack},
                {"select", ImGuiKey_GamepadBack}};
    for (const auto& k : keys) {
        if (SDL_strcasecmp(name, k.name) == 0) {
            return k.key;
        }
    }
    return ImGuiKey_None;
}

void release(const Step& s, int kind, int code, unsigned long after = 2) {
    if (st.releaseCount < (int)IM_COUNTOF(st.releases)) {
        st.releases[st.releaseCount++] = {s.at + after, s.onVBlank, kind, code};
    }
}

void runStep(Step& s) {
    s.done = true;
    if (!strcmp(s.cmd,"vpad-type")) {
        // The virtual device's label family is selected before it is opened.
    } else if (st.setup && strncmp(s.cmd, "setup-", 6) == 0) {
        ImGui::ClearActiveID(); // an externally selected path replaces the editor's pending text
        if (discSetupCommand(s.cmd, s.arg)) st.closing = true;
    } else if (strcmp(s.cmd, "key") == 0 || strcmp(s.cmd, "hold") == 0) {
        // "hold <key> <frames>": held that long (the repeat), else let go two later.
        char name[64] = "";
        unsigned long frames = 2;
        if (s.cmd[0] == 'h') {
            sscanf(s.arg, "%63s %lu", name, &frames);
        } else {
            snprintf(name, sizeof(name), "%s", s.arg);
        }
        SDL_Scancode code = SDL_GetScancodeFromName(name);
        if (code == SDL_SCANCODE_UNKNOWN) {
            fprintf(stderr, "ui: script: unknown key '%s'\n", name);
            return;
        }
        pushKey(code, true);
        release(s, 0, code, frames);
    } else if (strcmp(s.cmd, "pad") == 0) {
        ImGuiKey key = padKey(s.arg);
        if (key == ImGuiKey_None || !st.open) {
            fprintf(stderr, "ui: script: pad '%s' (up down left right a b x y l1 r1 l2 r2 start select, menu open)\n", s.arg);
            return;
        }
        ImGui::GetIO().AddKeyEvent(key, true);
        release(s, 1, key);
    } else if (strcmp(s.cmd, "vpad") == 0 && SDL_GetGamepadAxisFromString(s.arg) != SDL_GAMEPAD_AXIS_INVALID) {
        SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(s.arg); // a trigger pulled, a stick pushed
        if (st.vpad != NULL) {
            SDL_SetJoystickVirtualAxis(st.vpad, a, SDL_JOYSTICK_AXIS_MAX);
            release(s, 3, a);
        }
    } else if (strcmp(s.cmd, "vpad") == 0) {
        SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s.arg);
        if (st.vpad == NULL || b == SDL_GAMEPAD_BUTTON_INVALID) {
            fprintf(stderr, "ui: script: vpad '%s' (an SDL gamepad button name: a b x y dpup start guide leftstick...)\n",
                    s.arg);
            return;
        }
        SDL_SetJoystickVirtualButton(st.vpad, b, true);
        release(s, 2, b);
    } else if (strcmp(s.cmd, "mouse") == 0 || strcmp(s.cmd, "click") == 0 || strcmp(s.cmd, "realclick") == 0) {
        // The mouse, in window coordinates (as SDL gives them): moved there,
        // or a left click there. realclick uses a physical mouse id so scripts can test the mouse-off prompt.
        const bool real = s.cmd[0] == 'r';
        const SDL_MouseID id = real ? (SDL_MouseID)1 : uiPointer::scriptId;
        float x = 0, y = 0;
        sscanf(s.arg, "%f %f", &x, &y);
        SDL_Event e = {};
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.timestamp = SDL_GetTicksNS();
        e.motion.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
        e.motion.which = id;
        e.motion.x = x;
        e.motion.y = y;
        SDL_PushEvent(&e);
        if (s.cmd[0] == 'c' || real) {
            SDL_Event b = {};
            b.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            b.button.timestamp = SDL_GetTicksNS();
            b.button.windowID = e.motion.windowID;
            b.button.which = id;
            b.button.button = SDL_BUTTON_LEFT;
            b.button.down = true;
            b.button.clicks = 1;
            b.button.x = x;
            b.button.y = y;
            SDL_PushEvent(&b);
            release(s, real ? 6 : 4, 0);
        }
    } else if (strcmp(s.cmd, "text") == 0) {
        // Typed text, into the field being edited (s.arg lives as long as the script).
        SDL_Event e = {};
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.timestamp = SDL_GetTicksNS();
        e.text.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
        e.text.text = s.arg;
        SDL_PushEvent(&e);
    } else if (strcmp(s.cmd, "section") == 0) {
        if (st.setup && !st.preGameSettings) {
            // The setup's pages, or the first-launch wizard's steps by name.
            const int count = st.wizard ? (int)WIZARD_PAGES : (int)SETUP_SECTIONS;
            for (int i = 0; i < count; i++) {
                if (SDL_strncasecmp(s.arg, st.wizard ? wizardStepNames[i] : setupSectionNames[i], strlen(s.arg)) == 0) {
                    st.section = i;
                    st.enterContent = true;
                    st.opened = true;
                    break;
                }
            }
            return;
        }
        // A section by (the start of) its English name; earlier names too:
        // saves, cards (Memory cards), states (Save states), text (Language & text), about (System).
        for (int i = 0; i < SECTION_COUNT; i++) {
            if (SDL_strncasecmp(s.arg, sectionNames[i], strlen(s.arg)) == 0 ||
                (i == CARDS && (SDL_strcasecmp(s.arg, "cards") == 0 || SDL_strcasecmp(s.arg, "saves") == 0 ||
                                SDL_strcasecmp(s.arg, "memory cards") == 0)) ||
                (i == STATES && (SDL_strcasecmp(s.arg, "states") == 0 || SDL_strcasecmp(s.arg, "save states") == 0)) ||
                (i == LANGUAGE && SDL_strcasecmp(s.arg, "text") == 0) ||
                (i == SYSTEM && SDL_strcasecmp(s.arg, "about") == 0)) {
                opt::clearSubmenu(st.section);
                st.section = i;
                st.enterContent = true; /* opened, the cursor on its first control */
                st.opened = true;
                break;
            }
        }
    } else if (strcmp(s.cmd, "shot") == 0) {
        static char name[256];
        snprintf(name, sizeof(name), "%s", s.arg);
        st.shot = name;
    } else if (strcmp(s.cmd, "close") == 0) {
        st.closing = true;
    } else if (strcmp(s.cmd, "preset") == 0) {
        if (strcmp(s.arg, "save") == 0) opt::saveMySetup();
        else if (strcmp(s.arg, "reset") == 0) opt::resetAllToDefaults();
        else if (strcmp(s.arg, "undo") == 0) opt::undoLast();
        else opt::applyPresetNamed(s.arg);
    } else if (strcmp(s.cmd, "wheel") == 0) {
        // The mouse wheel, notches (positive: up), over the window.
        SDL_Event e = {};
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.timestamp = SDL_GetTicksNS();
        e.wheel.which = uiPointer::scriptId;
        e.wheel.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
        e.wheel.y = (float)atof(s.arg);
        e.wheel.integer_y = (int)e.wheel.y;
        e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
        SDL_PushEvent(&e);
    } else if (strcmp(s.cmd, "rclick") == 0 || strcmp(s.cmd, "rdown") == 0) {
        // A right click there (window coordinates); rdown: pressed only (a
        // drag: "mouse" moves, then "rup").
        float x = 0, y = 0;
        sscanf(s.arg, "%f %f", &x, &y);
        SDL_Event b = {};
        b.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        b.button.timestamp = SDL_GetTicksNS();
        b.button.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
        b.button.which = uiPointer::scriptId;
        b.button.button = SDL_BUTTON_RIGHT;
        b.button.down = true;
        b.button.clicks = 1;
        b.button.x = x;
        b.button.y = y;
        SDL_PushEvent(&b);
        if (s.cmd[1] == 'c') {
            release(s, 5, 0);
        }
    } else if (strcmp(s.cmd, "rup") == 0) {
        SDL_Event b = {};
        b.type = SDL_EVENT_MOUSE_BUTTON_UP;
        b.button.timestamp = SDL_GetTicksNS();
        b.button.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
        b.button.which = uiPointer::scriptId;
        b.button.button = SDL_BUTTON_RIGHT;
        SDL_PushEvent(&b);
    } else if (strcmp(s.cmd, "background") == 0) {
        // The system's "going to the background" (a handheld's suspend, a
        // phone's app switch), and its "back" <ms> later, as SDL sends them.
        SDL_Event e = {};
        e.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
        SDL_PushEvent(&e);
        e.type = SDL_EVENT_DID_ENTER_BACKGROUND;
        SDL_PushEvent(&e);
        st.resumeAt = SDL_GetTicksNS() + (uint64_t)strtoul(s.arg, NULL, 10) * 1000000ull;
    } else {
        fprintf(stderr, "ui: script: unknown command '%s'\n", s.cmd);
    }
}

// The script's steps due now: on menu frames while open, on vblanks (lines
// "v<vblank> ...") while the game runs. all: every pending release of that
// kind now (the menu closes: nothing it pressed stays held).
void runScript(bool onVBlank, unsigned long now, bool all = false, bool padOnly = false) {
    for (int i = 0; i < st.releaseCount;) {
        Release r = st.releases[i];
        if ((padOnly && r.kind != 2 && r.kind != 3) || r.onVBlank != onVBlank || (r.at > now && !all)) {
            i++;
            continue;
        }
        if (r.kind == 0) {
            pushKey((SDL_Scancode)r.code, false);
        } else if (r.kind == 1) {
            if (st.ready) {
                ImGui::GetIO().AddKeyEvent((ImGuiKey)r.code, false);
            }
        } else if (r.kind == 2 && st.vpad != NULL) {
            SDL_SetJoystickVirtualButton(st.vpad, r.code, false);
        } else if (r.kind == 3 && st.vpad != NULL) {
            SDL_SetJoystickVirtualAxis(st.vpad, r.code, restingAxis(r.code));
        } else if (r.kind == 4 || r.kind == 5 || r.kind == 6) {
            SDL_Event b = {};
            b.type = SDL_EVENT_MOUSE_BUTTON_UP;
            b.button.timestamp = SDL_GetTicksNS();
            b.button.windowID = presentWindow() != NULL ? SDL_GetWindowID(presentWindow()) : 0;
            b.button.which = r.kind == 6 ? (SDL_MouseID)1 : uiPointer::scriptId;
            b.button.button = r.kind == 5 ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            SDL_PushEvent(&b);
        }
        st.releases[i] = st.releases[--st.releaseCount];
    }
    for (int i = 0; i < st.stepCount && !all; i++) {
        Step& s = st.steps[i];
        if (!s.done && s.onVBlank == onVBlank && s.at <= now && (!padOnly || !strcmp(s.cmd, "vpad"))) {
            runStep(s);
        }
    }
}

// ---- the game's buttons ------------------------------------------------------------------

// The menu follows the PS1 buttons as the game does, through their keys and
// gamepad inputs (pad.h, settings key_<button> and pad_<button>): the D-pad
// moves, the game's confirm button chooses and its cancel button goes back
// (US Cross and Circle, JP Circle and Cross), L1 and R1 change the section,
// Start puts a setting back to its default (on the section list it leaves),
// Select shows the whole description. ImGui sees them as its gamepad keys; the
// SDL backend's own gamepad reading is off (it would take the pad's buttons by
// place, not by binding). Enter, Esc, the arrows, Space and Tab keep their
// keyboard meanings too.
struct NavButton {
    const char* button; // pad.h's name
    ImGuiKey key;
    SDL_Scancode except = SDL_SCANCODE_UNKNOWN; // a key of the button that is no press of it in the menu
};
// The game's convention as it is now: no preset changes it (options.cpp: the player's own), so the setup's Choose
// and Back follow its Control scheme row at once, as the menu follows F1 > Controls.
const char* menuConfirmButton() {
    return padConfirmButton();
}

const char* menuCancelButton() {
    return padCancelButton();
}

const NavButton navButtons[] = {
    {"up", ImGuiKey_GamepadDpadUp},     {"down", ImGuiKey_GamepadDpadDown},   {"left", ImGuiKey_GamepadDpadLeft},
    {"right", ImGuiKey_GamepadDpadRight}, {"confirm", ImGuiKey_GamepadFaceDown}, {"cancel", ImGuiKey_GamepadFaceRight},
    {"l1", ImGuiKey_GamepadL1},         {"r1", ImGuiKey_GamepadR1},           {"l2", ImGuiKey_GamepadL2},
    {"r2", ImGuiKey_GamepadR2},         {"start", ImGuiKey_GamepadStart},
    {"select", ImGuiKey_GamepadBack, SDL_SCANCODE_RSHIFT}, // (its own key in the game; a modifier here)
    // photo mode only
    {"r3", ImGuiKey_GamepadR3}, {"triangle", ImGuiKey_GamepadFaceUp}, {"square", ImGuiKey_GamepadFaceLeft},
};
#define NAV_BUTTONS (int)IM_COUNTOF(navButtons)

Hotkey compareKey; // the chord that started the hold, even if the binding changes
bool keyHeld[SDL_SCANCODE_COUNT]; // keys held for game buttons, from the events (open or not)
bool consumedKeyHeld[SDL_SCANCODE_COUNT]; // Bind or the closing menu took the keydown, including its repeats.
static std::string netplayNotice;
static Uint64 netplayNoticeUntil;
static bool netplayNoticeModal;
// Notices (gpu.h presentNotice) are this overlay's to draw while it can draw
// the game's window (uiRecord); the open menu's frame draws them on a list of
// their own, over everything.
static bool noticeOwned;
static ImDrawList* noticeList;

// A notice (gpu.h presentNotice): the game's message window in the window's
// top-left corner. It opens as the game's message boxes do (skin.h
// frameWindow: from its middle, 32 game pixels wider and taller a frame, what
// it holds two frames after it is whole) and closes the other way, its text
// gone first; a frame is 1/60 s. Its reason, when it has one, is a second
// line: smaller, but not in a small window (a unit of two window pixels),
// where that is half the size and hard to read; the notice may be wider there,
// so that most reasons still take one line. While the touch pad shows it ends
// at the window's middle: the pad's menu button, which one of them names, is
// right of that. It begins right of `left`. Sizes in game pixels at the menu's
// whole-pixel unit. Return the bottom of the whole frame, including its glow,
// so a title below it stays still while the notice opens and closes.
int drawNotice(ImDrawList* dl, int w, int h, const PresentNotice& n, float left = 0) {
    ImFont* font = skin::dialogueFont();
    if (font == nullptr || n.text[0] == '\0') return n.below;
    const double frameNs = 1e9 / 60;
    // skin::box draws at the unit (setUnit, which also remakes the style): both as they were after.
    float oldUnit = skin::unit();
    ImGuiStyle oldStyle = ImGui::GetStyle();
    float u = float(skin::unitFor(w, h));
    skin::setUnit(u);
    const bool compact = u < 3;
    float size = 14 * u, whySize = compact ? size : 14 * floorf(u * 3 / 4);
    const bool pad = touchShown() && !st.photo && !st.askState;
    float wrap = std::max(32 * u, std::min((compact ? 336 : 264) * u,
                                           (pad ? w / 2 : w - 16 * u) - left - 40 * u));
    ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, wrap, n.text);
    ImVec2 why = n.why[0] ? font->CalcTextSizeA(whySize, FLT_MAX, wrap, n.why) : ImVec2(0, 0);
    float gap = n.why[0] ? 2 * u : 0;
    // On the game's pixel grid, as the netplay notice (drawNetplayNotice).
    float boxW = ceilf((std::max(text.x, why.x) + 24 * u) / u) * u;
    float boxH = ceilf((text.y + gap + why.y + 14 * u) / u) * u;
    // Below the performance overlay's panel when it shows (present.c draws it in that corner).
    ImVec2 min(ceilf((left + 16 * u) / u) * u, std::max(16 * u, ceilf((n.below + 16 * u) / u) * u));
    if (pad) {
        // Leave the shoulders and shortcuts uncovered. Use the fitted positions
        // after cutout adjustments, even if a shoulder has been reassigned.
        TouchControl controls[32];
        int count = touchControls(controls, IM_COUNTOF(controls), float(w), float(h));
        float below = min.y;
        for (int i = 0; i < count; ++i) {
            const TouchControl& c = controls[i];
            if (c.kind != TOUCH_L1 && c.kind != TOUCH_L2 && c.kind != TOUCH_HOTKEY && c.kind != TOUCH_HOTKEYS) continue;
            if (c.x - c.w / 2 >= min.x + boxW + 8 * u || c.x + c.w / 2 <= min.x - 8 * u) continue;
            below = std::max(below, ceilf((c.y + c.h / 2) / u) * u + 10 * u);
        }
        if (below + boxH + 8 * u <= h) min.y = below;
    }
    float whole = std::max(boxW, boxH), k;
    bool contents = false;
    int64_t closing = int64_t(n.nowNs - n.endNs);
    if (closing >= 0) {
        k = whole - floorf(float(closing / frameNs) + 1) * 32 * u;
    } else {
        float frames = floorf(float((n.nowNs - n.openedNs) / frameNs));
        k = (frames + 1) * 32 * u;
        contents = frames >= ceilf(whole / (32 * u)) + 1;
    }
    if (k > 0) {
        ImVec2 c(min.x + boxW * 0.5f, min.y + boxH * 0.5f);
        ImVec2 half(floorf(std::min(boxW, k) * 0.5f / u) * u, floorf(std::min(boxH, k) * 0.5f / u) * u);
        ImVec2 a(floorf(c.x / u) * u - half.x, floorf(c.y / u) * u - half.y), b(a.x + 2 * half.x, a.y + 2 * half.y);
        if (k >= boxW && k >= boxH) a = min, b = ImVec2(min.x + boxW, min.y + boxH);
        // Texel for texel, as drawNetplayNotice says why.
        const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
        if (pio.DrawCallback_SetSamplerNearest != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
        skin::box(dl, a, b);
        if (contents) {
            ImVec2 at(min.x + 12 * u, min.y + 7 * u);
            dl->AddText(font, size, at, IM_COL32_WHITE, n.text, nullptr, wrap);
            if (n.why[0]) dl->AddText(font, whySize, ImVec2(at.x, at.y + text.y + gap), IM_COL32_WHITE, n.why, nullptr, wrap);
        }
        if (pio.DrawCallback_SetSamplerLinear != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
    }
    skin::setUnit(oldUnit);
    ImGui::GetStyle() = oldStyle;
    return int(min.y + boxH + 8 * u);
}
bool navDown[NAV_BUTTONS];        // what ImGui was last told

int padButton(const char* name) {
    if (!strcmp(name, "confirm")) name = menuConfirmButton();
    if (!strcmp(name, "cancel")) name = menuCancelButton();
    for (int i = 0; i < PAD_BUTTONS; i++) {
        if (strcmp(padButtonName(i), name) == 0) {
            return i;
        }
    }
    return -1;
}

void feedMenuKey(const SDL_Event* e) {
    if (e->key.scancode == SDL_SCANCODE_AC_BACK) {
        // Android's Back goes back, as Esc (and the right button).
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, e->type == SDL_EVENT_KEY_DOWN);
    } else {
        ImGui_ImplSDL3_ProcessEvent(e);
    }
}

// Keys ImGui reads as keyboard keys itself: never also a game button here.
bool keyboardOwn(SDL_Scancode k) {
    switch (k) {
    case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: case SDL_SCANCODE_LEFT: case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_SPACE: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_DELETE: case SDL_SCANCODE_HOME:
    case SDL_SCANCODE_END: case SDL_SCANCODE_PAGEUP: case SDL_SCANCODE_PAGEDOWN:
        return true;
    default:
        return false;
    }
}

// Is the PS1 button held: one of its keys (not while text is typed, nor
// `except`; menu navigation leaves out keys ImGui owns itself), its gamepad
// input on any gamepad, or for the D-pad the left stick when it drives the
// D-pad, or the touch pad's control for it (touch.c).
bool buttonHeld(int b, bool typing, SDL_Scancode except = SDL_SCANCODE_UNKNOWN, bool menuNav = true) {
    if (b < 0) {
        return false;
    }
    if (!st.photo && touchButtonHeld(padButtonName(b))) {
        return true;
    }
    for (int slot = 0; slot < PAD_KEYS && !typing; slot++) {
        SDL_Scancode k = ::padKey(b, slot);
        // Photo mode reserves the letters for its own controls even if
        // they were bound in the game (in particular S, normally Triangle).
        if (st.photo && (k == SDL_SCANCODE_W || k == SDL_SCANCODE_A || k == SDL_SCANCODE_S || k == SDL_SCANCODE_D ||
                         k == SDL_SCANCODE_J || k == SDL_SCANCODE_L || k == SDL_SCANCODE_I || k == SDL_SCANCODE_K ||
                         k == SDL_SCANCODE_U || k == SDL_SCANCODE_O || k == SDL_SCANCODE_P || k == SDL_SCANCODE_H ||
                         k == SDL_SCANCODE_C)) continue;
        if (k != except && k != SDL_SCANCODE_UNKNOWN && (!menuNav || !keyboardOwn(k)) && keyHeld[k]) {
            return true;
        }
    }
    return st.padInput.down[b];
}

// Each frame: the buttons' changes to ImGui, and the right stick (it scrolls).
// quiet: take what is held as already known (the menu just opened: a button
// held then is no press).
void feedButtons(bool quiet) {
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // EndFrame has already requested text for a newly active field. NewFrame
    // copies that request to io.WantTextInput after we queue the buttons.
    const bool typing = io.WantTextInput || GImGui->WantTextInputNextFrame == 1;
    // Release the keyboard's buttons until a fresh keydown. Otherwise a key
    // still held when typing ends would press its button on the new row.
    if (typing) std::fill_n(keyHeld, SDL_SCANCODE_COUNT, false);
    st.padInput = st.photo ? padPhotoInput(st.padQuiet) : padMenuInput(st.padQuiet);
    // Bind owns presses through the sample that sees the new mapping. Record
    // held buttons in navDown, but only send releases, so a held direction
    // cannot start repeating when the popup closes.
    const bool binding = capturing() || st.bindClosed;
    st.bindClosed = false;
    // Confirm and cancel swapped since the last frame (the Control scheme row, F1 > Controls): the button that
    // chose the swap is still held and now means the other one, which is no press (Cross held after choosing
    // the Japanese layout would go Back). A release still reaches ImGui.
    static const char* lastConfirm = nullptr;
    const char* confirm = menuConfirmButton();
    const bool swapped = lastConfirm != nullptr && strcmp(confirm, lastConfirm) != 0;
    lastConfirm = confirm;
    for (int i = 0; i < NAV_BUTTONS; i++) {
        if (!st.photo && (navButtons[i].key == ImGuiKey_GamepadR3 || navButtons[i].key == ImGuiKey_GamepadFaceUp ||
                          navButtons[i].key == ImGuiKey_GamepadFaceLeft)) continue;
        bool down = buttonHeld(padButton(navButtons[i].button), typing, navButtons[i].except);
        menu::feedNavButton(io, navButtons[i].key, down, navDown[i], quiet, swapped || binding);
    }
    float stick = st.padInput.rightY;
    stick = fabsf(stick) < 0.25f ? 0.0f : stick;
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickUp, stick < 0, stick < 0 ? -stick : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, stick > 0, stick > 0 ? stick : 0.0f);
}

// Keep the cursor visible as the menu turns away. Disabling navigation would
// hide it and still let direct key reads (e.g. Delete) change a setting.
void discardClosingPresses() {
    auto& queue = GImGui->InputEventsQueue;
    for (int i = queue.Size - 1; i >= 0; --i) {
        ImGuiInputEvent& e = queue[i];
        if (e.Type == ImGuiInputEventType_Text || (e.Type == ImGuiInputEventType_Key && e.Key.Down))
            queue.erase(&e);
    }
}

// A cancelled touch can lose its mouse up. Release it in the SDL backend too.
void cancelMenuTouch() {
    if (!st.touch.window) return;
    SDL_Event up{};
    up.type = SDL_EVENT_MOUSE_BUTTON_UP;
    up.button.windowID = st.touch.window;
    up.button.which = SDL_TOUCH_MOUSEID;
    up.button.button = SDL_BUTTON_LEFT;
    ImGui_ImplSDL3_ProcessEvent(&up);
    st.touch = {};

    // A quick cancellation can arrive before ImGui has applied the press.
    ImGuiContext& g = *GImGui;
    for (int i = g.InputEventsQueue.Size - 1; i >= 0; --i) {
        ImGuiInputEvent& e = g.InputEventsQueue[i];
        if (e.Type == ImGuiInputEventType_MouseButton && e.MouseButton.MouseSource == ImGuiMouseSource_TouchScreen &&
            e.MouseButton.Button == ImGuiMouseButton_Left && e.MouseButton.Down) {
            g.InputEventsQueue.erase(&e);
            skin::clearTouchSlider();
            return;
        }
    }
    if (g.ActiveIdSource == ImGuiInputSource_Mouse && g.IO.MouseDown[ImGuiMouseButton_Left]) {
        if (skin::isTouchSlider(g.ActiveId)) skin::cancelTouchSlider(g.ActiveId);
        ImGui::ClearActiveID();
    }
}

// Extras took the window's events, including releases that F1 never saw.
void restoreInputAfterExtras() {
    cancelMenuTouch();
    ImGuiIO& io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
    SDL_CaptureMouse(false);
    touchCancelAll();
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    std::fill_n(keyHeld, SDL_SCANCODE_COUNT, false);
    std::copy_n(keys, std::min(count, (int)SDL_SCANCODE_COUNT), keyHeld);
    feedButtons(true);
    st.padQuiet = true;
}

// Nothing of the buttons left held in ImGui (the menu closes).
void releaseButtons() {
    for (int i = 0; i < NAV_BUTTONS; i++) {
        if (navDown[i]) {
            ImGui::GetIO().AddKeyEvent(navButtons[i].key, false);
            navDown[i] = false;
        }
    }
}

// The key a PS1 button has for the legend ("X"), or NULL: SDL's name in the
// sense "key" (sections.cpp keyLabels).
const char* buttonKeyName(const char* button) {
    int b = padButton(button);
    for (int slot = 0; b >= 0 && slot < PAD_KEYS; slot++) {
        SDL_Scancode k = ::padKey(b, slot);
        if (k != SDL_SCANCODE_UNKNOWN && !keyboardOwn(k)) {
            const char* name = padKeyDisplayName(k);
            return name != NULL && name[0] != '\0' ? trc("key", name) : NULL;
        }
    }
    return NULL;
}

// ---- look -----------------------------------------------------------------------------

// The game's pixels as blocks of window pixels, as large as the text size
// and the menu's percentage ask (skin.h menuUnitFor: whole pixels at 100%,
// so the letters and frames stay sharp at every window size); read each
// frame, so a change applies at once.
void updateScale(SDL_Window* window) {
    int pw = 0, ph = 0, lw = 0, lh = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    SDL_GetWindowSize(window, &lw, &lh);
    st.pixelsPerUnit = lw > 0 ? (float)pw / (float)lw : 1.0f;
    float s = skin::menuUnitFor(pw, ph);
    int fs = skin::fontScalePercent();
    if (s == st.unit && skin::unit() == s && fs == st.fontScale) {
        return;
    }
    st.unit = s;
    st.fontScale = fs;
    skin::setUnit(s);
}

// ---- setting up --------------------------------------------------------------------------

void checkVk(VkResult r) {
    if (r != VK_SUCCESS) {
        fprintf(stderr, "ui: vulkan error %d\n", (int)r);
    }
}

void VKAPI_PTR missingVk(void) {
    fprintf(stderr, "ui: a Vulkan function the menu never uses was called\n");
}

PFN_vkVoidFunction loadVk(const char* name, void* user) {
    const UiVulkan* d = (const UiVulkan*)user;
    PFN_vkVoidFunction f = ((PFN_vkGetInstanceProcAddr)d->getInstanceProcAddr)((VkInstance)d->instance, name);
    // The backend loads its window helpers' surface and swapchain functions
    // too; without a window (headless) some drivers have none, and the menu
    // never calls them.
    if (f == NULL && strstr(name, "KHR") != NULL) {
        f = (PFN_vkVoidFunction)missingVk;
    }
    return f;
}

// Text input / soft-keyboard state (SDL3 + Android). Replaces ImGui_ImplSDL3's
// plain SDL_StartTextInput() so credential inputs pass SDL3 text-input
// properties (username / hidden password, no autocorrect or capitalization, and
// Android NO_SUGGESTIONS) and each field gets its own composition.
struct {
    SDL_Window* window = nullptr;
    ImGuiID activeField = 0;
    ImGuiPlatformImeData data = {};
    bool dirty = false;
    TextInputKind frameKind = TextInputKind::Default;
    TextInputKind wantedKind = TextInputKind::Default;
    TextInputKind activeKind = TextInputKind::Default;
    bool restartPending = false;
    int restartWaitFrames = 0;
} ime;

thread_local struct {
    SDL_Window* window;
    SDL_PropertiesID props;
} imeCall;

void imeStartPlainNow(void) { SDL_StartTextInput(imeCall.window); }
void imeStartPropsNow(void) { SDL_StartTextInputWithProperties(imeCall.window, imeCall.props); }
void imeStopNow(void) { SDL_StopTextInput(imeCall.window); }

void imeStart(SDL_Window* win, TextInputKind kind) {
    if (win == nullptr) return;
    imeCall.window = win;
    if (kind == TextInputKind::Default) {
        imeCall.props = 0;
        gameStackForJava(imeStartPlainNow);
        return;
    }
    SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) {
        gameStackForJava(imeStartPlainNow);
        return;
    }
    fillTextInputProperties(props, kind);
    imeCall.props = props;
    gameStackForJava(imeStartPropsNow);
    SDL_DestroyProperties(props);
    imeCall.props = 0;
}

void imeStop(SDL_Window* win) {
    if (win == nullptr) return;
    imeCall.window = win;
    gameStackForJava(imeStopNow);
}

void imeUpdate() {
    SDL_Window* win = SDL_GetKeyboardFocus();
    const ImGuiPlatformImeData& data = ime.data;
    const bool want = data.WantVisible || data.WantTextInput;
    const auto* edit = want && GImGui ? ImGui::GetInputTextState(GImGui->ActiveId) : nullptr;
    TextInputKind kind = ime.frameKind;
    if (kind == TextInputKind::Default && edit && (edit->Flags & ImGuiInputTextFlags_Password))
        kind = TextInputKind::Password;
    ime.wantedKind = want ? kind : TextInputKind::Default;

    if ((!want || ime.window != win) && ime.window != nullptr) {
        imeStop(ime.window);
        ime.window = nullptr;
        ime.activeField = 0;
        ime.activeKind = TextInputKind::Default;
        ime.restartPending = false;
        ime.restartWaitFrames = 0;
    }
    if (!want || win == nullptr) return;

    if (ime.dirty || ime.window != win) {
        ime.dirty = false;
        if (data.WantVisible) {
            SDL_Rect r = {(int)data.InputPos.x, (int)data.InputPos.y, 1, (int)data.InputLineHeight};
            SDL_SetTextInputArea(win, &r, 0);
        }
        ime.window = win;
    }

    // A dead key can be pending without a text editing event. Restart once on a
    // field switch to clear it, or on a kind change to refresh Android's InputType.
    const bool switched = edit && ime.activeField && edit->ID != ime.activeField;
    if (SDL_TextInputActive(win) && (switched || ime.activeKind != ime.wantedKind)) {
        imeStop(win);
        ime.activeField = 0;
        ime.activeKind = TextInputKind::Default;
        ime.restartPending = true;
        ime.restartWaitFrames = 0;
    }

    // On Android, SDL_StopTextInput hides the soft keyboard asynchronously on
    // the UI thread. Wait for SDL_ScreenKeyboardShown to clear before calling
    // SDL_StartTextInputWithProperties so Android_ShowScreenKeyboard actually
    // runs with the new InputType (0 frames on desktop or hardware keyboards).
    if (ime.restartPending) {
        if (SDL_ScreenKeyboardShown(win) && ime.restartWaitFrames < 15) {
            ime.restartWaitFrames++;
            return;
        }
        ime.restartPending = false;
        ime.restartWaitFrames = 0;
    }

    if (!SDL_TextInputActive(win)) {
        imeStart(win, ime.wantedKind);
        ime.activeKind = ime.wantedKind;
    }
    if (edit) ime.activeField = edit->ID;
}

// The clipboard through SDL (ImGui's text fields), on the thread's own stack where Java runs it
// (system/gamestack.h gameStackForJava): Android's ClipboardManager calls are binder calls on the calling
// thread, which CheckJNI refused on the game's stack on Android 13 (xg-ifkx4, as the menu's cursor, xg-yqfnu).
const char* (*sdlGetClipboard)(ImGuiContext*);
void (*sdlSetClipboard)(ImGuiContext*, const char*);
thread_local struct {
    ImGuiContext* ctx;
    const char* text;
} clipboardCall;

void clipboardGetNow(void) { clipboardCall.text = sdlGetClipboard(clipboardCall.ctx); }
void clipboardSetNow(void) { sdlSetClipboard(clipboardCall.ctx, clipboardCall.text); }

const char* getClipboard(ImGuiContext* ctx) {
    clipboardCall.ctx = ctx;
    gameStackForJava(clipboardGetNow);
    return clipboardCall.text;
}

void setClipboard(ImGuiContext* ctx, const char* text) {
    clipboardCall.ctx = ctx;
    clipboardCall.text = text;
    gameStackForJava(clipboardSetNow);
}

void setImeData(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data) {
    ImGuiPlatformImeData d = *data;
    if (st.open && !st.leaving && st.motionFrame < menuMotion::OPENING_FRAMES) {
        auto view = menuMotion::opening(st.centre, skin::unit(), st.motionFrame);
        ImVec2 bottom = view.project(ImVec2(d.InputPos.x, d.InputPos.y + d.InputLineHeight));
        d.InputPos = view.project(d.InputPos);
        d.InputLineHeight = fabsf(bottom.y - d.InputPos.y);
    }
    float k = st.pixelsPerUnit > 0 ? 1.0f / st.pixelsPerUnit : 1.0f;
    d.InputPos = ImVec2(d.InputPos.x * k, d.InputPos.y * k);
    d.InputLineHeight *= k;
    ime.data = d;
    ime.dirty = true;
    imeUpdate();
}

bool begin() {
    if (st.ready) {
        return true;
    }
    if (presentWindow() == NULL || !st.haveDevice) {
        fprintf(stderr, "ui: no window or no Vulkan device: no settings menu\n");
        return false;
    }
    IMGUI_CHECKVERSION();
    // --extras can start the game before F1 has ever opened. On Cancel
    // from the debug menu, reuse the atlas that already holds the skin.
    ImFont* font = skin::dialogueFont();
    ImGui::CreateContext(font ? font->OwnerAtlas : nullptr);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = NULL; // a fixed layout: nothing to keep
    io.LogFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    skin::init(); // the game's look from the disc (or ImGui's own font if it has none)
    if (getenv("XG_UI_DEBUG") != NULL) {
        // ImGui's own log of navigation, focus and input events, on stdout.
        ImGui::GetCurrentContext()->DebugLogFlags |=
            ImGuiDebugLogFlags_EventNav | ImGuiDebugLogFlags_EventFocus | ImGuiDebugLogFlags_EventIO |
            ImGuiDebugLogFlags_OutputToTTY;
    }
    ImGui_ImplSDL3_InitForVulkan(presentWindow());
    // The gamepads are read here, by the game's bindings (feedButtons).
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, NULL, 0);
    // The text cursor's place and soft-keyboard properties for input methods.
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    pio.Platform_SetImeDataFn = setImeData;
    st.imeOwned = true;
    sdlGetClipboard = pio.Platform_GetClipboardTextFn;
    pio.Platform_GetClipboardTextFn = getClipboard;
    sdlSetClipboard = pio.Platform_SetClipboardTextFn;
    pio.Platform_SetClipboardTextFn = setClipboard;

    ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, loadVk, &st.dev);
    ImGui_ImplVulkan_InitInfo info = {};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = (VkInstance)st.dev.instance;
    info.PhysicalDevice = (VkPhysicalDevice)st.dev.physical;
    info.Device = (VkDevice)st.dev.device;
    info.QueueFamily = st.dev.queueFamily;
    info.Queue = (VkQueue)st.dev.queue;
    // Covers font atlas, save-state thumbnails, dialogue backlog, and up to
    // kAchievementsMaxBadgeTextures badges with headroom.
    info.DescriptorPoolSize = kUiVulkanDescriptorPoolSize;
    info.MinImageCount = 2;
    info.ImageCount = IMAGE_COUNT;
    info.UseDynamicRendering = true; // the pipeline comes with the first target's format (uiRecord)
    info.CheckVkResultFn = checkVk;
    ImGui_ImplVulkan_Init(&info);
    dim::init((VkDevice)st.dev.device, loadVk, &st.dev);
    st.vkReady = true;
    st.ready = true;
    return true;
}

// ---- a frame -------------------------------------------------------------------------------

bool popupOpen() {
    return ImGui::IsPopupOpen((const char*)NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

// Blocks: an option and its description lines (sections.cpp marks where each
// begins, menu.h markBlock). When the keyboard or gamepad cursor comes to an
// option, the pane scrolls so its whole block shows; the first block reaches
// up to the section's top, the last down to its end, so the first option
// shows the section from its top and the last scrolls to the very bottom. A
// block taller than the pane: its option at the top, as much as fits below.
OptionHelp settingsHelp;
OptionHelp* activeHelp = nullptr;
std::string helpText;
ImVector<float> blocks; // screen y of each block's top, this frame
ImVector<float> groupTops; // screen y of each group heading's block (markGroupBlock), this frame
SettingsPaging settingsPaging;

bool settingsPageKeys() {
    return st.section != EXTRAS && st.section != PRESETS && st.section != STATES && st.section != SEARCH;
}

bool settingsPagingAllowed() {
    return !capturing() && !popupOpen() && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive();
}

// Smooth scrolling of the settings pane: whatever asks it to scroll (the
// cursor's block, a search result, the mouse wheel) sets where it goes; the
// pane glides there, a little each frame. A new section, the scroll bar's
// thumb and the right stick move it at once (snap).
struct {
    ImGuiWindow* w;
    float shown, target, last;
    bool snap;
} smooth;

void smoothScrollBegin() {
    ImGuiWindow* w = smooth.w;
    if (w == nullptr) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (w->ScrollTarget.y < FLT_MAX) {
        float view = w->SizeFull.y - w->ScrollbarSizes.y;
        float want = w->ScrollTarget.y - w->ScrollTargetCenterRatio.y * view;
        // The wheel: a step on from where it is going, not from where it is.
        if (io.MouseWheel != 0.0f && GImGui->WheelingWindow == w) want = smooth.target + (want - w->Scroll.y);
        smooth.target = fmaxf(0.0f, fminf(want, w->ScrollMax.y));
        w->ScrollTarget.y = FLT_MAX;
        w->ScrollTargetCenterRatio.y = 0.0f;
    } else if (fabsf(w->Scroll.y - smooth.last) > 0.5f) {
        smooth.shown = smooth.target = w->Scroll.y; // moved (or clamped) by ImGui itself
    }
    if (smooth.snap) {
        smooth.shown = smooth.target;
        smooth.snap = false;
    }
    float k = 1.0f - expf(-fmaxf(io.DeltaTime, 0.0f) * 18.0f);
    smooth.shown += (smooth.target - smooth.shown) * k;
    if (fabsf(smooth.target - smooth.shown) < 0.5f) smooth.shown = smooth.target;
    ImGui::SetNextWindowScroll(ImVec2(-1.0f, smooth.shown));
}

void smoothScrollEnd(ImGuiWindow* w) {
    if (smooth.w != w) {
        smooth.w = w;
        smooth.shown = smooth.target = w->Scroll.y;
    }
    smooth.last = w->Scroll.y;
    smooth.target = std::clamp(smooth.target, 0.0f, w->ScrollMax.y); // this frame's range after BeginChild
    if (fabsf(smooth.shown - w->Scroll.y) > 0.5f) smooth.shown = w->Scroll.y; // clamped
}

void scrollToBlock(ImGuiWindow* w, float endY) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool groupAtTop = st.groupAtTop; // (this frame's only)
    st.groupAtTop = false;
    if (g.NavWindow != w || g.NavId == 0 || g.NavId == st.lastContentNav || !g.NavCursorVisible ||
        ImGui::IsAnyItemActive()) {
        if (g.NavWindow == w) {
            st.lastContentNav = g.NavId;
        }
        return;
    }
    st.lastContentNav = g.NavId;
    if (blocks.Size == 0) {
        return;
    }
    // Content coordinates: 0 the section's top, independent of the scroll.
    float origin = w->DC.CursorStartPos.y;
    ImRect item = ImGui::WindowRectRelToAbs(w, w->NavRectRel[g.NavLayer]);
    float iy0 = item.Min.y - origin, iy1 = item.Max.y - origin;
    float y0 = 0.0f, y1 = endY - origin;
    float mid = (iy0 + iy1) * 0.5f; // the item's frame may start a pixel above its row
    for (int i = 0; i < blocks.Size; i++) {
        float b = blocks[i] - origin;
        if (b <= mid) {
            y0 = i == 0 ? 0.0f : b;
        } else {
            y1 = b;
            break;
        }
    }
    bool last = y1 == endY - origin;
    float view = w->Size.y - w->WindowPadding.y * 2;
    st.currentBlockTall = y1 - y0 > view;
    // Judge against smooth.target, not the transient w->Scroll.y while the page still glides.
    float scroll = smooth.w == w ? smooth.target : w->Scroll.y, want = scroll;
    if (groupAtTop) {
        // A group reached by L2/R2: its heading at the top (above the cursor's row when the group's
        // first rows cannot take the cursor), its rows below.
        float top = y0;
        for (float g : groupTops)
            if (g - origin <= mid) top = g - origin;
        if (iy1 - top <= view) y0 = top;
    }
    if (y1 - y0 <= view) {
        if (y0 < scroll || groupAtTop) {
            want = y0;
        } else if (y1 > scroll + view) {
            want = y1 - view;
        }
    } else if (iy0 < scroll) {
        want = iy0;
    } else if (iy1 > scroll + view || (last && y1 > scroll + view)) {
        want = last ? fminf(iy0, y1 - view) : iy1 - view;
    }
    want = fmaxf(0.0f, fminf(want, w->ScrollMax.y));
    if (want != scroll) {
        ImGui::SetScrollY(w, want);
    }
}

void scrollPastControls(ImGuiWindow* w) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavWindow != w || w->ScrollMax.y <= 0.0f || smooth.snap || st.resetScroll ||
        (g.NavMoveDir != ImGuiDir_Up && g.NavMoveDir != ImGuiDir_Down) ||
        g.NavMoveFlags != ImGuiNavMoveFlags_None || !ImGui::NavMoveRequestButNoResultYet() ||
        ImGui::IsAnyItemActive() || popupOpen() || capturing()) {
        return;
    }
    // No control to move to. Reveal any disabled rows or text beyond the cursor,
    // keeping a row of overlap when there is more than a page to read.
    bool down = g.NavMoveDir == ImGuiDir_Down;
    if (g.NavInitRequestFromMove && g.NavInitResult.ID != 0) {
        // Gamepad navigation can lose its cursor when it scrolls out of view.
        // Keep a fallback focus on an offscreen control from jumping us back.
        ImRect item = ImGui::WindowRectRelToAbs(w, g.NavInitResult.RectRel);
        if (down ? item.Max.y <= w->InnerRect.Min.y : item.Min.y >= w->InnerRect.Max.y) {
            g.NavInitResult.Clear();
        }
    }
    float view = w->InnerRect.GetHeight() - 2.0f * w->WindowPadding.y;
    float row = skin::rowHeight();
    float step = std::max(row, view - row);
    float target = smooth.target + (down ? step : -step);
    target = std::clamp(target, 0.0f, w->ScrollMax.y);
    if (target != smooth.target) ImGui::SetScrollY(w, target);
}

// ---- the game's screen ----------------------------------------------------------------

// The section list is the game's main menu: a ball for each command (red for
// the chosen one), its name beside it, and the red arrow on the cursor.
// The game's seven commands lie on one circle (cursorPosXTable and
// cursorPosYTable, menu overlay 0x801E9A00 and 0x801E9A2C: 0x17,0x61 ...
// 0x49,0xC9), centre (-54.6, 198.1), radius 127.5, one every 8.96 degrees.
// Here that exact circular sweep (first command's angle to seventh's, kx == ky
// so the circle keeps its true curvature) is scaled to the column's height,
// holding as many entries at once as keep at least 14 game pixels between
// neighbours (all of them in a full compact panel; a sliding window along the
// same curve with the game's scroll bar when the screen is lower, as in game
// size).
ImVec2 arcPoint(int slot, int slots, float colH) {
    const float cx = -54.6f, cy = 198.1f, r = 127.5f;
    const float a0 = atan2f(97 - cy, 23 - cx), a1 = atan2f(201 - cy, 73 - cx);
    const float spanY = r * (sinf(a1) - sinf(a0));
    const float avail = fmaxf(spanY, colH - 16.0f); // a ball spans y - 5 .. y + 11 (16 game pixels)
    const float ky = avail / spanY;
    const float kx = ky; // true circular curvature (only the tree is visible at root)
    const float x0 = 9.0f; // room on the left for the ball and red arrow
    float t = slots > 1 ? (float)slot / (float)(slots - 1) : 0.0f;
    float a = a0 + (a1 - a0) * t;
    float x = x0 + kx * r * (cosf(a) - cosf(a0));
    float y = 5.0f + ky * r * (sinf(a) - sinf(a0));
    return ImVec2(roundf(x), roundf(y));
}

int arcVisibleSlots(int total, float colH) {
    const float minPitch = std::max(14.0f, ceilf(13.0f * skin::fontScale()) + 1.0f);
    for (int vis = total; vis > 4; vis--) {
        float y0 = arcPoint(0, vis, colH).y;
        float y1 = arcPoint(1, vis, colH).y;
        if (y1 - y0 >= minPitch) return vis;
    }
    return std::min(total, 4);
}
// From a command's point (the menu file's sprite table, placed at 0xA0,0x96
// as setupMainMenuWithConfig does): its ball (sprites 0x109 + k, red 0x116 + k)
// 16 x 16 with its top left at (-7, -5); its name (sprites 0x131 - k, nine rows
// of the menu's letters) from (+2, -2): the dialogue font's capitals are rows
// 2 to 10 of its 13, so its line starts at -4; the red arrow (0x108) has its
// tip on the point.
const ImVec2 kBall(-7, -5), kLabel(2, -4);
const char* const kSetupNames[SETUP_SECTIONS] = {N_("Discs"), "BIOS", N_("Presets")};

// The message box's height and padding, in game pixels (processLoadSaveMenuSub5).
const int kMessageHeight = 64;
const int kMessageText = 10; // its lines' left and top inside it
// Inside a list box (setupItemMenuPage, updateMenuPointerGlyph): the names 28
// right of the box, the first row 4 down, the pointer 12 right (menu.h's
// pointer: skin::endFrame); the scroll bar on the box's inner left edge
// (initMenuTiles6), 8 wide.
const int kListText = 28, kListTop = 4;

// Where the menu's things go this frame, in window pixels.
struct Layout {
    float u;        // window pixels per game pixel
    ImVec2 origin;  // the commands' frame
    float colH = 216.0f; // the commands' column height, in game pixels
    int visibleCommands = SECTION_COUNT + 1;
    ImRect sheet, help, foot;
    ImVec2 command(int slot) const {
        ImVec2 p = arcPoint(slot, visibleCommands, colH);
        return ImVec2(origin.x + p.x * u, origin.y + p.y * u);
    }
};

// The touch pad drawn over the menu (frame()) has its Select and Start in the
// middle of the window's bottom edge, where the legend goes: their top (window
// pixels), the lowest the panel may reach. With no pad shown, the window's bottom.
float touchPadFloorImpl() {
    ImGuiIO& io = ImGui::GetIO();
    float bottom = io.DisplaySize.y;
    if (!touchShown()) return bottom;
    TouchControl cs[32];
    int n = touchControls(cs, 32, io.DisplaySize.x, io.DisplaySize.y);
    for (int i = 0; i < n; i++) {
        if (cs[i].kind == TOUCH_SELECT || cs[i].kind == TOUCH_START) bottom = std::min(bottom, cs[i].y - cs[i].h / 2);
    }
    return std::max(bottom, 0.0f);
}

Layout layout(int totalEntries) {
    ImGuiIO& io = ImGui::GetIO();
    Layout L;
    L.u = skin::unit();
    float u = L.u;
    // The touch pad drawn over the menu (frame()) has its Select and Start in the
    // middle of the window's bottom edge, where the legend goes: their top (window
    // pixels) is the lowest the panel may reach. Other controls beside the help box
    // (D-pad, sticks, face buttons) narrow L.help between the two halves.
    TouchControl touchCs[32];
    int touchN = 0;
    float floorY = io.DisplaySize.y;
    if (touchShown()) {
        touchN = touchControls(touchCs, 32, io.DisplaySize.x, io.DisplaySize.y);
        for (int i = 0; i < touchN; i++) {
            if (touchCs[i].kind == TOUCH_SELECT || touchCs[i].kind == TOUCH_START)
                floorY = std::min(floorY, touchCs[i].y - touchCs[i].h / 2);
        }
        floorY = std::max(floorY, 0.0f);
    }
    // Up to 580 x 340 game pixels. Root shows the commands' arc and, beside it, what is in the
    // section under the cursor (drawPreview; user the arc alone until then);
    // entering any section or submenu switches to a full-width screen.
    const float fs = skin::fontScale();
    const int footH = std::max(17, (int)ceilf(13.0f * fs) + 4), edge = 8, gap = 8;
    const int arcReserve = std::max(24, (int)ceilf(13.0f * fs) + 11);
    int cw = (int)(io.DisplaySize.x / u), ch = (int)(floorY / u);
    int pw = cw - 2 * edge < 580 ? cw - 2 * edge : 580, ph = ch - 2 * edge < 340 ? ch - 2 * edge : 340;
    const int helpH = ph < 280 ? kMessageHeight - 16 : kMessageHeight;
    ImVec2 o(floorf((cw - pw) / 2.0f) * u, floorf((ch - ph) / 2.0f) * u);
    auto at = [&](int x, int y) { return ImVec2(o.x + x * u, o.y + y * u); };
    L.sheet = ImRect(at(edge, edge), at(pw - edge, ph - edge - footH - gap - helpH - gap));
    L.help = ImRect(at(edge, ph - edge - footH - gap - helpH), at(pw - edge, ph - edge - footH - gap));
    L.foot = ImRect(at(edge, ph - edge - footH), at(pw - edge, ph - edge));
    if (touchN > 0) {
        float padLeftMax = 0.0f;
        float padRightMin = io.DisplaySize.x;
        const float glow = 8.0f * u;
        for (int i = 0; i < touchN; i++) {
            const TouchControl& c = touchCs[i];
            if (c.kind == TOUCH_SELECT || c.kind == TOUCH_START) continue;
            if (c.y + c.h * 0.5f <= L.help.Min.y - glow || c.y - c.h * 0.5f >= L.help.Max.y + glow) continue;
            if (c.x < io.DisplaySize.x * 0.5f) padLeftMax = std::max(padLeftMax, c.x + c.w * 0.5f);
            else padRightMin = std::min(padRightMin, c.x - c.w * 0.5f);
        }
        const float margin = 8.0f * u;
        const float clearL = padLeftMax > 0.0f ? std::max(L.help.Min.x, ceilf((padLeftMax + margin) / u) * u)
                                               : L.help.Min.x;
        const float clearR = padRightMin < io.DisplaySize.x
                                 ? std::min(L.help.Max.x, floorf((padRightMin - margin) / u) * u)
                                 : L.help.Max.x;
        if (clearR - clearL >= 100.0f * u) {
            L.help.Min.x = clearL;
            L.help.Max.x = clearR;
        }
    }
    L.colH = (float)std::max(120, ph - 2 * edge - footH - gap - arcReserve);
    L.origin = ImVec2(o.x + edge * u, o.y + (edge + 12) * u);
    L.visibleCommands = arcVisibleSlots(totalEntries, L.colH);
    return L;
}

bool listEntry(int index, const char* name, bool chosen, ImVec2 point, bool dimmed, bool* focused) {
    float u = skin::unit();
    ImVec2 at(point.x + kBall.x * u, point.y + kBall.y * u);
    ImVec2 label(point.x + kLabel.x * u, point.y + kLabel.y * u);
    float width = label.x - at.x + ImGui::CalcTextSize(name).x;
    ImGui::SetCursorScreenPos(at);
    ImGui::PushID(index);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    bool pressed = ImGui::Selectable("##entry", false, 0,
                                     ImVec2(width, std::max(16.0f * u, ImGui::GetTextLineHeight())));
    ImGui::PopStyleColor(3);
    ImGui::PopID();
    *focused = ImGui::IsItemFocused();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // While a sub-menu is up the game dims its commands (drawMainMenu, m1192:
    // modulated by 0x20 and added: skin::textDimmed).
    ImU32 tint = dimmed ? ImGui::GetColorU32(skin::textDimmed) : IM_COL32_WHITE;
    if (skin::spriteSize(skin::SPRITE_BALL).x > 0) {
        skin::spriteAt(dl, chosen ? skin::SPRITE_BALL_RED : skin::SPRITE_BALL, at, tint);
    }
    dl->AddText(label, dimmed ? tint : ImGui::GetColorU32(ImGuiCol_Text), name);
    return pressed;
}

// A direction pressed this frame, or held long enough to step again: the
// game's auto-repeat (src/main/pad.c: newPadButtonForField has a held button
// again 32 vblanks after the press, then every 4th; the menu reads it in
// updateMenuInput), which frame() gives ImGui's navigation repeat.
bool stepped(ImGuiKey key) {
    return ImGui::IsKeyPressed(key, (ImGuiInputFlags)ImGuiInputFlags_Repeat | (ImGuiInputFlags)ImGuiInputFlags_RepeatRateNavMove,
                               ImGuiKeyOwner_Any);
}

// ---- the input in use -----------------------------------------------------------------

// The legend shows one way of playing: the keyboard and mouse, or a controller,
// whichever was last used deliberately (xg-htn.35.19). Deliberate: a key pressed (not a repeat, not a modifier
// alone), a mouse button or wheel, the mouse moved some way (12 window
// coordinates within a quarter of a second, over two events at least: not
// the one motion a window gets when it appears under the cursor); a
// controller's button, a trigger pulled past a quarter, a stick pushed past
// its dead zone (Controls, at least 30%); a touch with the touch pad on (its
// buttons are the ones a touch screen has: a touch on the menu shows an
// automatic pad too, touch.c), and never the mouse SDL makes of a touch.
// Events of every kind count, while the game runs too (uiEvent sees them
// all). A controller connecting changes nothing; the controller in use going,
// with none left, means the keyboard.
// Before any of that: a controller if one is connected when the menu opens.
LegendInput inputUse;

bool modifierKey(SDL_Scancode k) {
    return (k >= SDL_SCANCODE_LCTRL && k <= SDL_SCANCODE_RGUI) || k == SDL_SCANCODE_CAPSLOCK ||
           k == SDL_SCANCODE_NUMLOCKCLEAR || k == SDL_SCANCODE_SCROLLLOCK || k == SDL_SCANCODE_MODE ||
           k == SDL_SCANCODE_APPLICATION;
}

void noteInputImpl(const SDL_Event* e, bool mouseEnabled) {
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        if (!e->key.repeat && !modifierKey(e->key.scancode)) inputUse.note(LegendInputEvent::KeyboardMouse);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.which != SDL_TOUCH_MOUSEID && mouseEnabled)
            inputUse.note(LegendInputEvent::KeyboardMouse);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (e->wheel.which != SDL_TOUCH_MOUSEID && mouseEnabled)
            inputUse.note(LegendInputEvent::KeyboardMouse);
        break;
    case SDL_EVENT_FINGER_DOWN:
        if (touchMode() != 0) inputUse.note(LegendInputEvent::Controller);
        break;
    case SDL_EVENT_MOUSE_MOTION: {
        bool touchMouse = e->motion.which == SDL_TOUCH_MOUSEID;
        inputUse.note(LegendInputEvent::MouseMotion, !touchMouse && mouseEnabled, touchMouse,
                      e->motion.timestamp, e->motion.xrel, e->motion.yrel);
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        inputUse.note(LegendInputEvent::Controller);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        bool trigger = e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        if (legendAxisDeliberate(e->gaxis.value, trigger, padStickDeadzone()))
            inputUse.note(LegendInputEvent::Controller);
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        int count = 0, left = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; i < count; i++) left += ids[i] != e->gdevice.which;
        SDL_free(ids);
        inputUse.noteControllerRemoved(left);
        break;
    }
    default:
        break;
    }
}

// The way of playing the legend shows now.
bool usingPad() {
    if (inputUse.family() == LegendFamily::Unset) {
        int count = 0;
        SDL_free(SDL_GetGamepads(&count));
        inputUse.setInitialFamily(count > 0 ? LegendFamily::Controller : LegendFamily::KeyboardMouse);
    }
    return inputUse.family() == LegendFamily::Controller;
}

// A piece's bytes: SettingsLegendPart's text less ": " and the longest action.
constexpr size_t LEGEND_KEYS = 104;

// The legend's pieces for the way in use: a controller's buttons as the game
// shows them (its bindings, the controller's own symbols), or the keys bound
// now with Enter, Esc and the arrows (pad.h; a rebinding shows at once).
struct Legend {
    char choose[LEGEND_KEYS], back[LEGEND_KEYS], move[LEGEND_KEYS], section[LEGEND_KEYS], category[LEGEND_KEYS],
        help[LEGEND_KEYS];
};

// A button's glyph, or without the game's font pad.c's label in the menu's language.
const char* footerPadLabel(const char* button, const char* fallback = nullptr) {
    const bool native = skin::native();
    const char* label = native ? skin::actionGlyph(button) : padActionLabel(button);
    if (label == nullptr || label[0] == '\0') label = fallback;
    return label != nullptr && !native ? trc("pad", label) : label;
}

// fullPage: on the full page of the help, which Up and Down scroll.
Legend legend(bool fullPage = false) {
    Legend l;
    auto join = [](char* out, const char* a, const char* b) {
        std::string t = std::string(a != nullptr ? a : "") + (a != nullptr && b != nullptr ? "/" : "") + (b != nullptr ? b : "");
        size_t n = t.size() < LEGEND_KEYS ? t.size() : LEGEND_KEYS - 1;
        while (n > 0 && (t[n] & 0xC0) == 0x80) n--; // (a key name is short; a long one is cut between characters)
        snprintf(out, LEGEND_KEYS, "%s", t.substr(0, n).c_str());
    };
    if (usingPad()) {
        join(l.choose, footerPadLabel(menuConfirmButton()), nullptr);
        join(l.back, footerPadLabel(menuCancelButton()), nullptr);
        std::string directions;
        for (const char* d : {"up", "down", "left", "right"}) {
            if (fullPage && (d[0] == 'l' || d[0] == 'r')) continue;
            if (const char* label = footerPadLabel(d)) directions += label;
        }
        join(l.move, directions.c_str(), nullptr);
        join(l.section, footerPadLabel("l1"), footerPadLabel("r1"));
        join(l.category, footerPadLabel("l2"), footerPadLabel("r2"));
        join(l.help, footerPadLabel("select"), nullptr);
    } else {
        // Enter and Esc: the keys' labels in the catalog (msgctxt "key", as Delete).
        join(l.choose, buttonKeyName(menuConfirmButton()), tr(NC_("key", "Enter")));
        join(l.back, buttonKeyName(menuCancelButton()), tr(NC_("key", "Esc")));
        // The arrows (the game's font has them; ImGui's own, without a disc, not).
        const char* arrows = fullPage ? "\xe2\x86\x91\xe2\x86\x93" : "\xe2\x86\x91\xe2\x86\x93\xe2\x86\x90\xe2\x86\x92";
        snprintf(l.move, sizeof(l.move), "%s", skin::native() ? arrows : tr("Arrows"));
        join(l.section, buttonKeyName("l1"), buttonKeyName("r1"));
        join(l.category, buttonKeyName("l2"), buttonKeyName("r2"));
        if (l.category[0] == '\0')
            snprintf(l.category, sizeof(l.category), "Ctrl+%s", skin::native() ? "\xe2\x86\x91/\xe2\x86\x93" : "Up/Down");
        snprintf(l.help, sizeof(l.help), "H");
    }
    return l;
}

// What resets a row (menu.h resetKeysText): Start's glyph on a controller,
// else its key where the menu takes it (Enter, its own, chooses) and Delete
// (the key's label in the catalog, msgctxt "key", not the verb "Delete").
const char* resetText() {
    static char text[96];
    if (usingPad()) {
        snprintf(text, sizeof text, "%s", footerPadLabel("start", "Start"));
    } else {
        const char* k = buttonKeyName("start");
        snprintf(text, sizeof text, "%s%s%s", k != nullptr ? k : "", k != nullptr ? tr(" or ") : "",
                 tr(NC_("key", "Delete")));
    }
    return text;
}

// A click in the menu's own window that hits nothing it can choose (the
// space between its boxes, the legend's text): ImGui would take the cursor
// out of the section to that window; it stays where it was (restored the
// next frame, settingsClickRestore). Not for a command (the cursor goes to it).
void noteSettingsClick() {
    ImGuiContext& g = *GImGui;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && st.inContent && !popupOpen() &&
        g.HoveredWindow == ImGui::GetCurrentWindow() && g.HoveredId == 0 && !st.backWanted) {
        st.restoreContent = true;
    }
}

void settingsClickRestore(ImGuiWindow* content) {
    if (st.restoreContent && content != nullptr) {
        ImGui::FocusWindow(content); // its last item again (ImGui keeps it per window)
        ImGui::SetNavCursorVisible(!st.pointing);
    }
    st.restoreContent = st.pointing = false;
}

// ---- the screens -------------------------------------------------------------------------
//
// The window shows one of three screens a frame (drawFrame): the setup screen before a game
// (ui.h uiDiscSetup, opened as the pre-game menu: its pages, then Settings, Start and Quit on
// the commands' arc), the first-launch wizard (uiDiscSetup otherwise: its steps one at a time),
// or the settings: F1 over a running game (every section, then Back, Restart game and Quit) or the
// setup screen's Settings before a game (every section, then Back to start). Each screen is a
// function below over the same pieces: the commands' arc, or a page's pane across the panel
// with its header bar and scroll bar, the help box under it, the message boxes and the legend.

// The commands' arc in a running game: the two sections used while playing first (Save states,
// Memory cards), then the others as the enum has them. Before a game (the setup screen's
// Settings) the enum's own order: there is nothing to save or load yet.
void arcOrder(bool game, int* order) {
    int n = 0;
    if (game) {
        order[n++] = STATES;
        order[n++] = CARDS;
    }
    for (int i = 0; i < SECTION_COUNT; i++) {
        if (!game || (i != STATES && i != CARDS)) order[n++] = i;
    }
}

// A screen's commands' arc: its pages first (sections, setup pages or wizard steps), then its
// commands.
struct Arc {
    int sections, entries;
    int order[SECTION_COUNT]; // the pages in the arc's order (setup pages and steps: their own)
    int place[SECTION_COUNT]; // where each page is on it
};

Arc screenArc(int sections, int commands) {
    Arc arc;
    arc.sections = sections;
    arc.entries = sections + commands;
    st.section = std::clamp(st.section, 0, sections - 1);
    arcOrder(!st.setup, arc.order);
    for (int i = 0; i < SECTION_COUNT; i++) arc.place[arc.order[i]] = i;
    return arc;
}

// Leaving a screen at its top: the settings before a game go back to the screen they were opened
// from (the setup screen's Settings, or the wizard's step); anything else closes the menu.
void leaveOrReturn() {
    if (st.preGameSettings) {
        st.preGameSettings = false;
        st.section = st.setupSection;
        st.opened = st.wizard;
        st.focusSections = !st.wizard;
        if (st.wizard) st.enterContent = true;
        else st.initialEntry = SETUP_SECTIONS; // focus back on Settings
        sfx::play(sfx::BACK);
    } else {
        st.closing = true;
    }
}

// The pane closed: the cursor back on the commands' arc.
void backToArc() {
    st.focusSections = true;
    st.opened = false;
    sfx::play(sfx::BACK);
}

// Out of the section's submenu, when it is in one (the settings' sections).
bool popSubmenu() {
    if (!opt::popSubmenu(st.section)) return false;
    st.resetScroll = true;
    st.jumpFocus = true; // focus returns to the submenu row
    sfx::play(sfx::BACK);
    return true;
}

// The wizard's Back: the step before, or out of the wizard from its first.
void wizardBack() {
    if (st.section > 0) {
        backToWizardStep(st.section);
    } else {
        st.closing = true;
    }
}

// Gamepad navigation is on (a capture or the buttons that opened the menu turn it off: frame()).
bool navPad() {
    ImGuiIO& io = ImGui::GetIO();
    return (io.BackendFlags & ImGuiBackendFlags_HasGamepad) && (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad);
}

// ImGui moves the focus to the pane's own item in the menu window when Esc or B leaves the pane.
bool paneLeft() {
    return st.inContent && st.contentId != 0 && ImGui::GetFocusID() == st.contentId;
}

// The legend's or the header's Back, clicked.
bool backClicked() {
    if (!st.backWanted) return false;
    st.backWanted = false;
    st.restoreContent = false;
    return true;
}

// Esc or B, when nothing in the menu takes them (a list open, a field being edited, a capture:
// st.escapeFree) and the cursor is not in the pane, unless the screen's pane takes them too.
bool backPressed(bool pad, bool inPane) {
    return st.escapeFree && (inPane || !st.inContent) && !capturing() &&
           (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)));
}

// Start (not while a capture or a list has it): it leaves the settings' list, starts the game from the setup
// screen's, and on a page puts the option under the cursor back to its default (resetPressed).
bool startPressed(bool pad) {
    return pad && !capturing() && !popupOpen() && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false);
}

// Start or Delete on an option (not while a control or a text field has the keys).
// NewFrame may already have closed a drop-down on Escape or Back.
bool resetPressed(bool pad) {
    return st.escapeFree && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
           (startPressed(pad) || (!capturing() && !popupOpen() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)));
}

// Select or H: the full page of the help opens, and closes.
bool helpPressed(bool pad) {
    return ImGui::IsKeyPressed(ImGuiKey_H, false) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false));
}

// L1/R1: the page before (-1) or after (1); 0 none, or while a capture, a list or a control has them.
int pageStep(bool pad) {
    if (!pad || capturing() || popupOpen() || ImGui::IsAnyItemActive()) return 0;
    return ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? -1 : ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) ? 1 : 0;
}

// The page `step` before or after on the arc (L1/R1, the header's < and >): with a pane open
// the cursor goes to its first control, else onto the arc. An open pane passes the Extras by: opened,
// they start at once, which only choosing them on the arc should do.
void changePage(const Arc& arc, int step) {
    const bool pane = st.opened || st.inContent;
    int at = arc.place[st.section];
    do {
        at = (at + step + arc.sections) % arc.sections;
    } while (pane && arc.order[at] == EXTRAS); // (the setup's own pages are fewer: never there)
    st.section = arc.order[at];
    if (pane) {
        st.enterContent = true;
    } else {
        st.focusSections = true;
    }
}

// The settings' Search (options.h): a result chosen opens its section (and submenu) at its row;
// Ctrl+F opens the Search page, its box taking the keys.
void searchKeys() {
    ImGuiIO& io = ImGui::GetIO();
    int jumpTo = 0;
    std::string extrasTarget;
    if (opt::takeJump(&jumpTo, &extrasTarget)) {
        st.section = jumpTo;
        st.opened = true;
        st.jumpFocus = true;
        st.extrasTarget = std::move(extrasTarget);
    }
    if (!capturing() && !popupOpen() && !io.WantTextInput && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) {
        opt::clearSubmenu(st.section);
        st.section = SEARCH;
        st.opened = true;
        st.jumpFocus = true;
        opt::focusSearch();
        sfx::play(sfx::CHOOSE);
    }
}

// Where the cursor goes on the commands' arc this frame (-1: where ImGui has it): back on the
// arc, onto the open page's entry (or the one asked for: st.initialEntry). Commands follow the
// game's arc, but Up/Down still follow their order (with the game's held-direction repeat:
// stepped()). Spatial scoring can otherwise jump into the sheet beside them. A page stepped
// onto is the one shown (leavePage first: the settings close the old one's submenu).
template <typename LeavePage> int arcCursor(const Arc& arc, bool pad, LeavePage leavePage) {
    int commandFocus = -1;
    if (st.focusSections) {
        commandFocus = st.initialEntry >= 0 ? st.initialEntry : arc.place[st.section];
        st.initialEntry = -1;
    }
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavWindow && g.NavWindow->ID == st.listWindow && st.arrowEntry >= 0 && !popupOpen() && !capturing()) {
        int step = (stepped(ImGuiKey_DownArrow) || (pad && stepped(ImGuiKey_GamepadDpadDown))) ? 1 :
                   (stepped(ImGuiKey_UpArrow) || (pad && stepped(ImGuiKey_GamepadDpadUp))) ? -1 : 0;
        if (step) {
            ImGui::NavMoveRequestCancel();
            commandFocus = (st.arrowEntry + step + arc.entries) % arc.entries;
            if (commandFocus < arc.sections && arc.order[commandFocus] != st.section) {
                leavePage();
                st.section = arc.order[commandFocus];
            }
            st.focusSections = true;
        } else if (g.NavMoveDir == ImGuiDir_Left || g.NavMoveDir == ImGuiDir_Right) {
            ImGui::NavMoveRequestCancel();
        }
    }
    return commandFocus;
}

// The menu's window over the whole display. It holds the commands' arc (st.listWindow: its
// cursor is the red arrow); its draw list is returned. The full page of the help has one of its own, so
// the menu's keeps its cursor meanwhile.
ImDrawList* beginScreenWindow(const char* name = "Settings") {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(name, NULL,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    st.listWindow = ImGui::GetCurrentWindow()->ID;
    return ImGui::GetWindowDrawList();
}

int arcStickWait; // frames until the right stick scrolls the arc again

// The commands' arc, when no pane is open: no scroll bar; the entries from st.arcTop that fit,
// the animated Xenogears dialog arrow above or below whenever entries are off-screen (clickable
// for mouse users), the mouse wheel and the right stick scrolling it, and the red arrow where the
// cursor was when this frame began (a move shows next frame, as the game's:
// updateCursorPolysLocation after the input). name(i) is entry i's name; command(i) runs a
// command chosen (i >= arc.sections). A page chosen opens, and the section follows the cursor
// (leavePage first).
template <typename Name, typename Command, typename LeavePage>
void drawArc(const Arc& arc, const Layout& L, ImDrawList* dl, int commandFocus, Name name, Command command,
             LeavePage leavePage) {
    ImGuiIO& io = ImGui::GetIO();
    const float u = L.u;
    const int vis = std::min(arc.entries, L.visibleCommands);
    const int maxTop = std::max(0, arc.entries - vis);
    st.arcTop = std::clamp(st.arcTop, 0, maxTop);
    if (maxTop > 0 && !popupOpen() && !capturing()) {
        if (io.MouseWheel != 0.0f) {
            float rows;
            st.arcWheel = modff(st.arcWheel - io.MouseWheel, &rows);
            st.arcTop = (int)std::clamp(st.arcTop + rows, 0.0f, (float)maxTop);
            io.MouseWheel = 0.0f; // (the help box beside it stays)
        }
        float rstick = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue -
                       ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
        if (!st.inContent && fabsf(rstick) > 0.35f) {
            if (arcStickWait <= 0) {
                st.arcTop = std::clamp(st.arcTop + (rstick > 0 ? 1 : -1), 0, maxTop);
                arcStickWait = 6;
            } else {
                --arcStickWait;
            }
        } else {
            arcStickWait = 0;
        }
    } else {
        st.arcWheel = 0;
    }
    if (commandFocus >= 0) {
        if (commandFocus < st.arcTop) st.arcTop = commandFocus;
        if (commandFocus >= st.arcTop + vis) st.arcTop = commandFocus - vis + 1;
    }
    if (maxTop > 0) {
        if (st.arcTop > 0) {
            ImVec2 topPt = L.command(0);
            float cx = topPt.x + 18 * u, cy = topPt.y - 10 * u;
            dl->PushClipRectFullScreen();
            skin::scrollArrow(dl, ImVec2(cx, cy), true);
            dl->PopClipRect();
            ImGui::SetCursorScreenPos(ImVec2(cx - 10 * u, cy - 6 * u));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::InvisibleButton("##arc_up", ImVec2(20 * u, 12 * u))) {
                st.arcTop = std::max(0, st.arcTop - 1);
                sfx::play(sfx::MOVE);
            }
            ImGui::PopItemFlag();
        }
        if (st.arcTop + vis < arc.entries) {
            ImVec2 botPt = L.command(vis - 1);
            float cx = botPt.x + 18 * u;
            float cy = std::min(L.foot.Min.y - 5.0f * u,
                                botPt.y + std::max(15.0f * u, ImGui::GetTextLineHeight() + 1.0f * u));
            dl->PushClipRectFullScreen();
            skin::scrollArrow(dl, ImVec2(cx, cy), false);
            dl->PopClipRect();
            ImGui::SetCursorScreenPos(ImVec2(cx - 10 * u, cy - 6 * u));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::InvisibleButton("##arc_down", ImVec2(20 * u, 12 * u))) {
                st.arcTop = std::min(maxTop, st.arcTop + 1);
                sfx::play(sfx::MOVE);
            }
            ImGui::PopItemFlag();
        }
    }
    // Drop motion past an end even when the stick, focus or an arrow took us there.
    if ((st.arcTop == 0 && st.arcWheel < 0) || (st.arcTop == maxTop && st.arcWheel > 0)) st.arcWheel = 0;
    int arrowWas = st.arrowEntry;
    st.arrowEntry = -1;
    for (int slot = 0; slot < vis; slot++) {
        int i = st.arcTop + slot;
        bool focused;
        const char* entry = name(i);
        if (i >= arc.sections) {
            if (listEntry(i, entry, false, L.command(slot), st.inContent, &focused)) command(i);
        } else if (listEntry(i, entry, st.section == arc.order[i], L.command(slot), st.inContent, &focused)) {
            if (st.section != arc.order[i]) leavePage();
            st.section = arc.order[i];
            st.extrasTarget.clear();
            st.enterContent = true;
            st.opened = true;
            st.arcWheel = 0;
            sfx::play(sfx::CHOOSE);
        }
        if (focused && ImGui::GetCurrentContext()->NavCursorVisible) {
            st.arrowEntry = i;
        }
        if (i == commandFocus) {
            ImGui::FocusItem(); // the cursor, without choosing
        }
        if (i >= arc.sections) {
            continue;
        }
        if (focused && !st.focusSections && !st.enterContent && !st.jumpFocus) {
            if (st.section != arc.order[i]) leavePage();
            st.section = arc.order[i]; // the section follows the cursor
        }
    }
    if (commandFocus >= 0) st.previewEntry = commandFocus;
    else if (st.arrowEntry >= 0) st.previewEntry = st.arrowEntry;
    int arrowSlot = arrowWas - st.arcTop;
    if (arrowWas >= 0 && arrowSlot >= 0 && arrowSlot < vis && !st.inContent) {
        skin::sprite(dl, skin::SPRITE_ARROW, L.command(arrowSlot));
    }
}

// No pane open (the commands' arc): nothing of a page's. The help text is the caller's.
void noPane() {
    st.inContent = false;
    st.contentId = 0;
    st.shownSection = -1;
    settingsHelp.reset();
    st.currentBlockTall = false;
}

// The left edge of the preview's boxes: clear of every name wherever the list's scrolling can put it, so
// that it moves neither with the cursor nor with the list (the balls and the arrows reach less far).
template <typename Name> float previewLeft(const Arc& arc, const Layout& L, Name name) {
    const int vis = std::min(arc.entries, L.visibleCommands), maxTop = arc.entries - vis;
    float right = 0.0f;
    for (int i = 0; i < arc.entries; i++) {
        const float width = ImGui::CalcTextSize(name(i)).x;
        for (int slot = std::max(0, i - maxTop); slot <= std::min(i, vis - 1); slot++) {
            right = std::max(right, L.command(slot).x + kLabel.x * L.u + width);
        }
    }
    return right + 18 * L.u;
}

std::string cutText(const char* text, float room); // below, as the next two
void previewBox(ImDrawList* dl, const ImRect& box, float u, const char* name, const SectionPreview& shown);
bool readingFrame();

// Beside the commands' arc, only to look at: the cursor never goes to it. For the section under the
// cursor, a box where its page's will be with what is in it (previewBox), and what it is for in the
// help box below; for a command the help box alone, with what it does. Sets helpText; returns the help
// box's place, an empty one with Preview pane off (menuPreview) or no room beside the arc: nothing is
// drawn, no page is read for it, and Select still opens the full page of the help.
template <typename Name>
ImRect drawPreview(const Arc& arc, const Layout& L, ImDrawList* dl, Name name) {
    const float u = L.u;
    if (st.previewEntry < arc.sections || st.previewEntry >= arc.entries) st.previewEntry = arc.place[st.section];
    const int at = st.previewEntry;
    if (at < arc.sections) {
        const char* line = listLines[arc.order[at]];
        if (arc.order[at] == EXTRAS && canOpenExtras())
            line = N_("Galleries, music, battle modes, minigames and tools. Opens at once.");
        helpText = tr(line);
    } else if (st.preGameSettings) {
        helpText = tr("Back to the startup menu.");
    } else if (at == arc.sections) {
        helpText = tr("Back to the game.");
    } else {
        helpText = tr(at == arc.entries - 2 ? N_("Start the game again from the beginning. Asks first.")
                                            : N_("Leave the game. Asks first."));
    }
    const float left = previewLeft(arc, L, name);
    if (!menuPreview() || L.sheet.Max.x - left < 120 * u) return ImRect();
    if (at < arc.sections)
        previewBox(dl, ImRect(left, L.sheet.Min.y, L.sheet.Max.x, L.sheet.Max.y), u, name(at), sectionPreview(arc.order[at]));
    const float helpL = std::max(left, L.help.Min.x);
    const float helpR = L.help.Max.x;
    if (helpR - helpL >= 100.0f * u) return ImRect(helpL, L.help.Min.y, helpR, L.help.Max.y);
    return ImRect(left, L.help.Min.y, L.sheet.Max.x, L.help.Max.y);
}

// What a pane's header bar says: its back control, its title, and on the right the section
// steppers (at a section's or a setup page's top), the category steppers ("< 3/8 >"), or the wizard's step count.
struct PaneTitle {
    const char* back;     // "< Back", "< Quit"
    const char* title;    // the page's name
    const char* subTitle; // its submenu's (nullptr: at its top)
    const char* steps;    // the wizard's "step/steps" (nullptr: the steppers, at the top)
    int changed = 0;      // steps is "3 changed", in purple (the full page of a section's help)
    int stepAt = 0;       // open category's 1-based index (0: none)
    int stepCount = 0;    // shown categories in this section
};

#ifdef XG_UI_SEARCH_TEST
struct HeaderInfo {
    std::string title, count;
    ImRect prev, next;
    bool prevDim = false, nextDim = false;
    float titleRight = 0, countLeft = 0;
};
HeaderInfo searchTestLastHeader;
#endif

// The header bar at the top of the pane: the clickable back (< Back: st.backWanted), the
// breadcrumb title, and on the right either the clickable < 3/8 > category steppers (in an
// open category), the clickable < and > section steppers (at a page's top), or the wizard's
// step count. A stepper click returns -1 or 1.
int paneHeader(const ImRect& pane, float u, float headH, const PaneTitle& t, bool hadPopup = false) {
    ImGuiIO& io = ImGui::GetIO();
    int step = 0;
    float hy = pane.Min.y + kListTop * u;
    float hx = pane.Min.x + kListText * u;
    ImVec2 bsz = ImGui::CalcTextSize(t.back);
    ImRect br(ImVec2(hx - 2 * u, hy - u), ImVec2(hx + bsz.x + 4 * u, hy + bsz.y + u));
    const bool canHover = !st.leaving && !hadPopup && !popupOpen() && ImGui::IsMousePosValid();
    bool bHov = canHover && br.Contains(io.MousePos);
    st.paneDrawList->AddText(ImVec2(hx, hy), ImGui::GetColorU32(bHov ? skin::textWarning : skin::textHint), t.back);
    if (bHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) st.backWanted = true;
    hx += bsz.x + 10 * u;
    float titleMaxX = pane.Max.x - (t.changed > 0 ? 12 : 10) * u; // (that number above the values of its page)
#ifdef XG_UI_SEARCH_TEST
    HeaderInfo info;
#endif
    if (t.stepAt > 0 && t.stepCount > 0) {
        const char* prevTxt = "<";
        const char* nextTxt = ">";
        char countTxt[24];
        snprintf(countTxt, sizeof countTxt, "%d/%d", t.stepAt, t.stepCount);
        ImVec2 psz = ImGui::CalcTextSize(prevTxt), csz = ImGui::CalcTextSize(countTxt), nsz = ImGui::CalcTextSize(nextTxt);
        const bool canPrev = t.stepAt > 1, canNext = t.stepAt < t.stepCount;
        float rx = pane.Max.x - 10 * u;
        ImRect nr(ImVec2(rx - nsz.x - 5 * u, hy - 2 * u), ImVec2(rx + 4 * u, hy + nsz.y + 2 * u));
        bool nHov = canHover && nr.Contains(io.MousePos);
        st.paneDrawList->AddText(
            ImVec2(rx - nsz.x, hy),
            ImGui::GetColorU32(!canNext ? skin::textDimmed : nHov ? skin::textWarning : skin::textHint), nextTxt);
        if (nHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) step = 1;
        rx -= nsz.x + 6 * u;
        st.paneDrawList->AddText(ImVec2(rx - csz.x, hy), ImGui::GetColorU32(skin::textHint), countTxt);
        rx -= csz.x + 6 * u;
        ImRect pr(ImVec2(rx - psz.x - 5 * u, hy - 2 * u), ImVec2(rx + 4 * u, hy + psz.y + 2 * u));
        bool pHov = canHover && pr.Contains(io.MousePos);
        st.paneDrawList->AddText(
            ImVec2(rx - psz.x, hy),
            ImGui::GetColorU32(!canPrev ? skin::textDimmed : pHov ? skin::textWarning : skin::textHint), prevTxt);
        if (pHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) step = -1;
        titleMaxX = rx - psz.x - 8 * u;
#ifdef XG_UI_SEARCH_TEST
        info = {"", countTxt, pr, nr, !canPrev, !canNext, 0, rx - psz.x};
#endif
    } else if (t.subTitle == nullptr && t.steps == nullptr) {
        const char* prevTxt = "<";
        const char* nextTxt = ">";
        ImVec2 psz = ImGui::CalcTextSize(prevTxt), nsz = ImGui::CalcTextSize(nextTxt);
        float rx = pane.Max.x - 10 * u;
        ImRect nr(ImVec2(rx - nsz.x - 4 * u, hy - u), ImVec2(rx + 2 * u, hy + nsz.y + u));
        bool nHov = canHover && nr.Contains(io.MousePos);
        st.paneDrawList->AddText(ImVec2(rx - nsz.x, hy),
                                 ImGui::GetColorU32(nHov ? skin::textWarning : skin::textHint), nextTxt);
        if (nHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) step = 1;
        rx -= nsz.x + 12 * u;
        ImRect pr(ImVec2(rx - psz.x - 4 * u, hy - u), ImVec2(rx + 2 * u, hy + psz.y + u));
        bool pHov = canHover && pr.Contains(io.MousePos);
        st.paneDrawList->AddText(ImVec2(rx - psz.x, hy),
                                 ImGui::GetColorU32(pHov ? skin::textWarning : skin::textHint), prevTxt);
        if (pHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) step = -1;
        titleMaxX = rx - psz.x - 8 * u;
    }
    if (t.steps != nullptr) {
        std::string steps = t.steps;
        auto wide = [&] {
            return t.changed > 0 &&
                   hx + ImGui::CalcTextSize(t.title).x + 8 * u + ImGui::CalcTextSize(steps.c_str()).x > titleMaxX;
        };
        if (wide()) steps = std::to_string(t.changed); // the title first: the number alone beside it, or nothing
        if (wide()) steps.clear();
        float stepX = titleMaxX - ImGui::CalcTextSize(steps.c_str()).x;
        skin::pushOptionText(t.changed > 0);
        st.paneDrawList->AddText(ImVec2(stepX, hy), ImGui::GetColorU32(t.changed > 0 ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : skin::textHint),
                                 steps.c_str());
        skin::popOptionText();
        titleMaxX = stepX - 8 * u;
    }
    std::string text = t.title;
    if (t.subTitle != nullptr) {
        text += std::string(" > ") + t.subTitle;
        if (hx + ImGui::CalcTextSize(text.c_str()).x > titleMaxX) text = t.subTitle;
    }
    std::string drawnTitle = cutText(text.c_str(), titleMaxX - hx);
    st.paneDrawList->AddText(ImVec2(hx, hy), IM_COL32_WHITE, drawnTitle.c_str());
#ifdef XG_UI_SEARCH_TEST
    info.title = drawnTitle;
    info.titleRight = hx + ImGui::CalcTextSize(drawnTitle.c_str()).x;
    if (info.countLeft == 0) info.countLeft = titleMaxX;
    searchTestLastHeader = info;
#endif
    return step;
}

// A page's pane across the panel (a section, a setup page or a wizard step): its box and its
// child window, scrolled to the top when the page changes, by the right stick when its
// description fits (or a long licence block is open), its cursor put where the row asks or on
// the first control. The page is drawn into the returned window, then finishRows and endPane
// (which draws the header bar once the page's active category and count are known).
ImGuiWindow* beginPane(const ImRect& pane, float u, float rightStick) {
    st.arcWheel = 0;
    float headH = std::max(16.0f * u, skin::rowHeight());
    ImGui::SetCursorScreenPos(ImVec2(pane.Min.x + 12 * u, pane.Min.y + headH + 2 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2((kListText - 12) * u, (kListTop - 2) * u));
    smoothScrollBegin();
    ImGui::BeginChild("content", ImVec2(pane.GetWidth() - 4 * u, pane.GetHeight() - headH - 4 * u),
                      ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImGuiWindow* content = ImGui::GetCurrentWindow();
    smoothScrollEnd(content);
    settingsClickRestore(content);
    st.paneHadPopup = popupOpen();
    // The box behind the scrolled contents in this draw list; endPane draws the header bar after the page.
    st.paneDrawList = content->DrawList;
    st.paneDrawList->PushClipRectFullScreen();
    skin::box(st.paneDrawList, pane.Min, pane.Max);
    st.paneDrawList->PopClipRect();
    skin::focusWindow(); // the JP game's cursor band (none in the US game)
    if (st.shownSection != st.section || st.resetScroll) {
        settingsHelp.reset();
        st.currentBlockTall = false;
        ImGui::SetScrollY(0.0f); // each section/submenu from its top (one child shows them all)
        smooth.target = 0.0f;
        smooth.snap = true;
        st.shownSection = st.section;
        st.resetScroll = false;
    }
    if (st.inContent && (settingsHelp.overflow() <= 0.0f || st.currentBlockTall) && fabsf(rightStick) > 0.2f) {
        ImGui::SetScrollY(ImGui::GetScrollY() + rightStick * 6.0f * u);
        smooth.snap = true; // already smooth: the stick's own motion
    }
    if (st.jumpFocus) {
        // The cursor where the row asks (options.h: a search result's control,
        // the search box, or the submenu row on back), not on the first control.
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        st.jumpFocus = false;
        st.enterContent = false;
    }
    st.entered = st.enterContent;
    if (st.enterContent) {
        // The cursor on the section's first control (not choosing it).
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
        ImGui::NavInitWindow(ImGui::GetCurrentWindow(), true);
        ImGui::SetNavCursorVisible(true);
        st.enterContent = false;
    }
    blocks.resize(0);
    groupTops.resize(0);
    settingsHelp.begin();
    return content;
}

// After the page is drawn: the row under the cursor (or the mouse), and Start (or Delete) on a
// changed row putting it back to its defaults (options.h) where the screen's pages have defaults.
void finishRows(ImGuiWindow* content, bool resets) {
    ImGuiContext& g = *GImGui;
    ImGuiIO& io = ImGui::GetIO();
    float y = -FLT_MAX;
    if (g.NavWindow == content && g.NavId && g.NavCursorVisible) {
        y = ImGui::WindowRectRelToAbs(content, content->NavRectRel[g.NavLayer]).GetCenter().y;
    } else if (ImGui::IsWindowHovered() && ImGui::IsMousePosValid()) {
        y = io.MousePos.y;
    }
    opt::finishPage(y, resets && resetPressed(navPad()));
}

// The pane's end: scrolled to the cursor's block, its header bar drawn, and whether the cursor is in it.
void endPane(ImGuiWindow* content, const ImRect& pane, float u, const PaneTitle& title, int* headerStep) {
    ImGui::Dummy(ImVec2(0, 2 * u));
    scrollToBlock(content, ImGui::GetCursorScreenPos().y);
    scrollPastControls(content);
    float headH = std::max(16.0f * u, skin::rowHeight());
    st.paneDrawList->PushClipRectFullScreen();
    *headerStep = paneHeader(pane, u, headH, title, st.paneHadPopup);
    st.paneDrawList->PopClipRect();
    st.inContent = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    ImGui::EndChild();
    st.contentId = ImGui::GetItemID();
}

ImGuiID lastDescScrollId = 0;

void captureScrollbarTouch() {
    if (!ImGui::IsItemActivated() || ImGui::GetIO().MouseSource != ImGuiMouseSource_TouchScreen) return;

    // ImGui applies the press before its wheel events. Drop those already queued
    // up to the release, after which st.touch may belong to another finger.
    auto& queue = GImGui->InputEventsQueue;
    for (int i = 0; i < queue.Size;) {
        ImGuiInputEvent& e = queue[i];
        if (e.Type == ImGuiInputEventType_MouseButton && e.MouseButton.Button == ImGuiMouseButton_Left) return;
        if (e.Type == ImGuiInputEventType_MouseWheel && e.MouseWheel.MouseSource == ImGuiMouseSource_TouchScreen)
            queue.erase(&e);
        else
            ++i;
    }
    st.touch.scrollbar = true;
}

// The pane's scroll bar: the thumb as long as the part shown, where it is; the mouse may drag it
// or click the track.
void paneScrollBar(const ImRect& pane, ImGuiWindow* content, float u) {
    ImGuiIO& io = ImGui::GetIO();
    float trackH = pane.GetHeight(), inner = trackH - 16 * u;
    float total = content->ContentSize.y + content->WindowPadding.y * 2, view = content->Size.y;
    float shown = total > view ? view / total : 1.0f;
    float thumbH = floorf(fmaxf(8 * u, inner * shown) / u) * u;
    float maxScroll = content->ScrollMax.y;
    float thumbY = maxScroll > 0 ? floorf((inner - thumbH) * (content->Scroll.y / maxScroll) / u) * u : 0.0f;
    if (maxScroll > 0) {
        st.paneDrawList->PushClipRectFullScreen();
        skin::scrollBar(st.paneDrawList, pane.Min, trackH, thumbY, thumbH);
        st.paneDrawList->PopClipRect();
        ImGui::SetCursorScreenPos(pane.Min);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##scroll", ImVec2(8 * u, trackH));
        ImGui::PopItemFlag();
        if (ImGui::IsItemActive()) {
            captureScrollbarTouch();
            // The thumb's middle follows the mouse.
            float at = (io.MousePos.y - pane.Min.y - 8 * u - thumbH / 2) / fmaxf(1.0f, inner - thumbH);
            ImGui::SetScrollY(content, fminf(1.0f, fmaxf(0.0f, at)) * maxScroll);
            smooth.snap = true;
        }
    }
}

// A message box over the menu (nextModal: in the middle, framed as the game's), when open: its
// contents follow, then ImGui::EndPopup.
bool beginMessage(const char* id) {
    nextModal();
    bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                                        ImGuiWindowFlags_NoSavedSettings);
    modalStyleEnd();
    if (open) skin::frameWindow(true);
    return open;
}

// Esc or B in a message box: its Back or Cancel.
bool messageCancelled(bool pad) {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
}

// What the full page of the help is of (readingFrame).
struct {
    std::string title, text;      // the page's it was opened on, and the help box's: all there is to say of a button
    HelpRow row;                  // an option or a category
    int section = SECTION_COUNT;  // or a section of the list
    HelpPage page;                // as it shows now
} reading;

// The page the cursor's option is on, for the full page's title: the category open, or the section; a
// Search result's own.
const char* helpTitle() {
    const HelpRow& row = settingsHelp.row();
    if (!row.label.empty() && opt::categoryPage(row.section)) return tr(row.group.c_str());
    if (const char* open = opt::submenuTitle(st.section)) return open;
    return tr(sectionNames[row.label.empty() ? st.section : row.section]);
}

#ifdef XG_UI_SEARCH_TEST
std::string searchTestLastHelp;
std::string searchTestLastLegend;
#endif

// The help box under the pane (or the preview, drawPreview): the description at the cursor (helpText)
// alone. Select, H, a click on the box or on the legend's help open the full page (readingFrame),
// headed `title`; on the settings' list for the section under the cursor.
void helpBox(bool shown, const ImRect& help, float u, float rightStick, bool pad, const char* title,
             int section = SECTION_COUNT) {
    if (helpText.empty()) helpText = tr("Choose an option for its description.");
#ifdef XG_UI_SEARCH_TEST
    searchTestLastHelp = helpText;
#endif
    const bool clicked = shown && settingsHelp.draw(helpText, help.Min, help.Max, u, st.currentBlockTall ? 0.0f : rightStick);
    const bool wanted = clicked || st.helpWanted || (helpPressed(pad) && !ImGui::IsAnyItemActive());
    st.helpWanted = false;
    if (!wanted || st.closing || capturing() || popupOpen() || ImGui::GetIO().WantTextInput) return;
    reading = {title, helpText, settingsHelp.row(), section, {}};
    st.reading = true;
    st.pointing = !GImGui->NavCursorVisible;
    st.arcWheel = 0;
    sfx::play(sfx::CHOOSE);
}

} // namespace

// A question as the game's message box asks it (*ask: open it now), with `choice` and Cancel:
// true when the choice is taken.
bool askBox(const char* id, bool* ask, const char* question, const char* choice, bool pad) {
    if (*ask) {
        ImGui::OpenPopup(id);
        *ask = false;
    }
    if (!beginMessage(id)) return false;
    textLines(question);
    const int pick = dialogButtons({{choice}, {tr("Cancel")}});
    bool chosen = pick == 0;
    if (chosen) {
        sfx::play(sfx::CHOOSE);
        ImGui::CloseCurrentPopup();
    } else if (pick == 1 || messageCancelled(pad)) {
        sfx::play(sfx::BACK);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return chosen;
}

namespace {

// The question before the engine restarts (menu.h askEngineRestart). It waits for another box to close: a
// preset's, whose Apply asked for it.
void engineBox(bool pad) {
    if (st.engineAsk && !popupOpen()) {
        ImGui::OpenPopup("##engine-ask");
        st.engineAsk = false;
    }
    if (!beginMessage("##engine-ask")) return;
    char question[200];
    snprintf(question, sizeof question, tr("Restart into the %s engine now?"), tr(engineTitle(st.engineAskFor)));
    textLines(question);
    textLines("The game starts again from the beginning. Progress since your last memory card save is lost. Save states "
              "work only in the engine that made them.");
    const bool cancel = st.engineAskBy == EngineAsk::SWITCH, cancelled = messageCancelled(pad);
    const bool laterFocus = st.engineAskBy == EngineAsk::PRESET;
    const int pick = cancel ? dialogButtons({{tr("Restart now")}, {tr("Later"), false, laterFocus}, {tr("Cancel")}})
                            : dialogButtons({{tr("Restart now")}, {tr("Later"), false, laterFocus}});
    if (pick == 0) {
        sfx::play(sfx::CHOOSE);
        engineRestart(st.engineAskFor); // the choice saved too; the game quits at its next safe point (quit.c)
        ImGui::CloseCurrentPopup();
    } else if (pick == 1 || (cancelled && !cancel)) {
        sfx::play(sfx::BACK);
        engineSetSetting(st.engineAskFor);
        settingsSave();
        ImGui::CloseCurrentPopup();
    } else if (cancel && (pick == 2 || cancelled)) {
        sfx::play(sfx::BACK);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// First real mouse click or wheel step while menu_mouse has never been set: ask once whether to turn it on.
// While open, the pointer shows and works inside this box; Esc or Back leaves menu_mouse unset so it can ask again.
void mouseBox(bool pad) {
    drawMouseAskPopup(st.mouseAsk, st.mouseAskOpen, pad, true);
}

bool canAskMouse() {
    return !st.photo && !st.backlog && !st.second && !st.ask && !st.look && !st.naming && !st.reading && !st.leaving && !st.closing &&
           !st.mouseAsk && !st.mouseAskOpen && !st.resetAsk && !st.quitAsk && !st.engineAsk && !popupOpen() &&
           !skin::menuMouse() && settingsGet("menu_mouse") == nullptr;
}

struct LegendOptions {
    bool close = false;    // back closes the menu instead of going back a level
    bool move = false;     // show move (or scroll on fullPage)
    bool section = false;  // L1/R1 change section here
    bool category = false; // L2/R2 (1/3) change category here
    bool changed = false;  // row under cursor differs from default (show reset)
    bool paging = false;   // PageUp/PageDown work and page is longer than screen
    bool fullPage = false; // full page of the help: no choose, no help, move says "scroll"
};

// The controls of the menu itself for the way of playing in use (legend()); shorter where the
// window is narrow, naming only what works where the cursor is.
void drawLegend(const ImRect& foot, float u, const LegendOptions& opt) {
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* fl = ImGui::GetWindowDrawList();
    const bool pad = usingPad();
    Legend keys = legend(opt.fullPage);
    if (opt.fullPage) keys.choose[0] = keys.help[0] = '\0';
    const char* const actions[SettingsLegend::PARTS] = {
        tr("choose"),
        tr(opt.close ? N_("close") : N_("back")),
        tr(opt.fullPage ? N_("scroll") : N_("move")),
        tr("section"),
        tr("category"),
        tr("reset"),
        tr("page up/down"),
    };
    SettingsLegend layout(keys.choose, keys.back, opt.move ? keys.move : "", opt.section ? keys.section : "",
                          opt.category ? keys.category : "", opt.changed ? resetText() : "", opt.paging, pad, actions);
    char helpLabel[128];
    snprintf(helpLabel, sizeof(helpLabel), "%s%s", keys.help, keys.help[0] != '\0' ? tr(": help") : "");
    float helpWidth = ImGui::CalcTextSize(helpLabel).x;
    float room = foot.GetWidth() - helpWidth - 16 * u;
    const auto& parts = layout.variants[layout.fit(room)];
    float x = foot.Min.x + 4 * u, y = foot.Min.y + 2 * u;
    // Its back and help parts can be clicked (the others say what a key does
    // where the cursor is): hit by hand, not ImGui items (they are no cursor
    // stops, and the click keeps the cursor where it is: settingsClick).
    auto clicked = [&](ImVec2 at, const char* text) {
        ImVec2 size = ImGui::CalcTextSize(text);
        return !st.leaving && size.x > 0 && !popupOpen() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
               ImRect(at, ImVec2(at.x + size.x, at.y + size.y + 2 * u)).Contains(io.MousePos);
    };
    // Even the narrowest may not fit (a large interface scale, a long
    // translation): it is cut short of the help part, never drawn over it
    // (and at no letter's foot: a large font is higher than the foot's box).
    fl->PushClipRect(foot.Min, ImVec2(foot.Max.x - helpWidth - 12 * u, io.DisplaySize.y), true);
#ifdef XG_UI_SEARCH_TEST
    searchTestLastLegend.clear();
#endif
    for (int i = 0; i < IM_COUNTOF(parts); i++) {
        const SettingsLegendPart& p = parts[i];
        ImVec2 at(x + p.offset, y);
        fl->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), p.text);
#ifdef XG_UI_SEARCH_TEST
        if (p.text[0]) searchTestLastLegend += (searchTestLastLegend.empty() ? "" : "  ") + std::string(p.text);
#endif
        if (i == 1 && clicked(at, p.text)) st.backWanted = true;
    }
    fl->PopClipRect();
    fl->AddText(ImVec2(foot.Max.x - helpWidth - 4*u, y), ImGui::GetColorU32(ImGuiCol_Text), helpLabel);
#ifdef XG_UI_SEARCH_TEST
    if (helpLabel[0]) searchTestLastLegend += (searchTestLastLegend.empty() ? "" : "  ") + std::string(helpLabel);
#endif
    if (clicked(ImVec2(foot.Max.x - helpWidth - 4 * u, y), helpLabel)) st.helpWanted = true;
}

float rightStickY() {
    return ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue -
           ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
}

// What the setup screen's help box says where the page says nothing at the cursor.
std::string setupIdleHelp() {
    char text[256];
    snprintf(text, sizeof(text), "%s", tr("Choose Presets, Settings, Discs or BIOS, then Start. Quit leaves "
                                          "without starting the game."));
    return text;
}

// The setup screen before a game (ui.h uiDiscSetup, opened as the pre-game menu): its pages
// (Discs, BIOS, Presets: sections.cpp drawSetupSection) on the commands' arc, then Settings (every
// section before the game: drawSettingsScreen), Start and Quit. No submenus, search or resets.
void drawSetupScreen() {
    const float u = skin::unit();
    const Arc arc = screenArc(SETUP_SECTIONS, 3);
    auto samePage = [] {}; // its pages have no submenus to close
    if (paneLeft()) backToArc();
    const bool pad = navPad();
    if (backClicked()) {
        if (st.inContent || st.opened) {
            backToArc();
        } else if (!popupOpen()) {
            leaveOrReturn();
        }
    } else if (backPressed(pad, false)) {
        if (st.opened) backToArc();
        else leaveOrReturn();
    }
    if (!st.opened && startPressed(pad) && setupStart()) { // the list's own Start
        sfx::play(sfx::CHOOSE);
        st.closing = true;
    }
    if (int step = pageStep(pad)) changePage(arc, step);
    int commandFocus = arcCursor(arc, pad, samePage);

    const bool showPane = st.opened;
    Layout L = layout(arc.entries);
    st.pane = L.sheet;
    ImDrawList* dl = beginScreenWindow();
    if (showPane) {
        st.arrowEntry = -1;
    } else {
        auto name = [&](int i) -> const char* {
            if (i < arc.sections) return tr(kSetupNames[i]);
            if (i == arc.sections) return tr("Settings");
            if (i == arc.sections + 1) return tr("Start");
            return tr("Quit");
        };
        auto command = [&](int i) {
            if (i == arc.sections) { // Settings: every section, before the game
                st.preGameSettings = true;
                st.section = 0;
                st.opened = false;
                st.focusSections = true;
                st.arcTop = 0;
                sfx::play(sfx::CHOOSE);
            } else if (i == arc.sections + 1) {
                if (setupStart()) st.closing = true;
            } else {
                st.closing = true; // Quit
            }
        };
        drawArc(arc, L, dl, commandFocus, name, command, samePage);
    }
    st.focusSections = false;
    const float rightStick = rightStickY();
    if (!showPane) {
        noPane();
        helpText = setupIdleHelp();
    } else {
        int headerStep = 0;
        ImGuiWindow* content = beginPane(L.sheet, u, rightStick);
        drawSetupSection(st.section, false);
        helpText = settingsHelp.finish();
        finishRows(content, false);
        if (helpText.empty()) helpText = setupIdleHelp();
        endPane(content, L.sheet, u, {tr("< Back"), tr(setupSectionNames[st.section]), nullptr, nullptr}, &headerStep);
        if (headerStep != 0) {
            changePage(arc, headerStep);
            sfx::play(sfx::MOVE);
        }
        paneScrollBar(L.sheet, content, u);
    }
    helpBox(showPane, L.help, u, rightStick, pad, showPane ? tr(setupSectionNames[st.section]) : "");
    drawSetupModals();
    mouseBox(pad);
    noteSettingsClick();
    drawLegend(L.foot, u, {!showPane, true, showPane});
    ImGui::End();
}

// The first-launch wizard (ui.h uiDiscSetup, not opened as the pre-game menu): its steps one at a
// time in the pane (sections.cpp drawSetupSection), the step count in its header; Back is the step
// before, and from the first leaves. No arc and no section keys.
void drawWizardScreen() {
    const float u = skin::unit();
    st.section = std::clamp(st.section, 0, WIZARD_PAGES - 1);
    const bool pad = navPad();
    if (backClicked() || backPressed(pad, true)) wizardBack();

    Layout L = layout(WIZARD_STEPS + 3);
    st.pane = L.sheet;
    beginScreenWindow();
    st.arrowEntry = -1;
    st.focusSections = false;
    const float rightStick = rightStickY();
    char steps[24];
    const int page = st.section;
    const int step = page < WIZARD_STEPS ? page : wizardParent(page);
    snprintf(steps, sizeof steps, "%d/%d", step + 1, (int)WIZARD_STEPS);
    const bool choosingMode = st.section == 0 && setupWizardChoosingMode();
    const char* title = tr(choosingMode ? N_("Settings mode") : wizardStepNames[st.section]);
    int headerStep = 0; // (no steppers)
    ImGuiWindow* content = beginPane(L.sheet, u, rightStick);
    drawSetupSection(page, true);
    helpText = settingsHelp.finish();
    finishRows(content, false);
    endPane(content, L.sheet, u,
            {page == 0 ? tr("< Quit") : tr("< Back"), title, nullptr, choosingMode ? "" : steps}, &headerStep);
    paneScrollBar(L.sheet, content, u);
    helpBox(true, L.help, u, rightStick, pad, title);
    drawSetupModals();
    mouseBox(pad);
    noteSettingsClick();
    drawLegend(L.foot, u, {page == 0, true});
    ImGui::End();
}

// The settings: F1 over a running game (its sections, the two used while playing first; then
// Back, Restart game and Quit, the last two asked once), or the setup screen's Settings before a game (the
// sections in their own order, then Back to start). Sections have submenus, Search (and Ctrl+F)
// and resettable rows; the Extras section opens the extras where they can open.
void drawSettingsScreen() {
    const float u = skin::unit();
    Arc arc = screenArc(SECTION_COUNT, st.preGameSettings ? 1 : netplayBusy() ? 2 : 3);
    auto leavePage = [] {
        opt::clearSubmenu(st.section);
        st.arcWheel = 0;
    };
    auto stepBack = [] {
        if (!popSubmenu()) backToArc();
    };
    if (paneLeft()) stepBack();
    const bool pad = navPad();
    if (backClicked()) {
        if (popSubmenu()) {
        } else if (st.inContent || st.opened) {
            backToArc();
        } else if (!popupOpen()) {
            leaveOrReturn();
        }
    } else if (backPressed(pad, false)) {
        if (st.opened || opt::inSubmenu(st.section)) stepBack();
        else leaveOrReturn();
    }
    if (!st.opened && !opt::inSubmenu(st.section) && startPressed(pad)) leaveOrReturn();
    // L1/R1 change section from inside a category too (only a real submenu holds them back).
    if (!opt::inSubmenu(st.section) || opt::inCategory(st.section)) {
        if (int step = pageStep(pad)) {
            leavePage();
            changePage(arc, step);
            opt::clearSubmenu(st.section);
        }
    }
    searchKeys();
    int commandFocus = arcCursor(arc, pad, leavePage);

    // The commands' arc shows when the menu opens, with what is in the section under its cursor
    // beside it (drawPreview); a section or one of its submenus is a full-width screen instead.
    const bool showPane = st.opened || opt::inSubmenu(st.section);
    Layout L = layout(arc.entries);
    st.pane = L.sheet;
    ImDrawList* dl = beginScreenWindow();
    ImRect help = L.help;
    const char* title = "";      // of the full page of the help (helpBox)
    int section = SECTION_COUNT; // the one under the cursor, on the list
    bool pageScrolls = false;
    int catAt = 0, catCount = 0;
    if (showPane) {
        st.arrowEntry = -1;
    } else {
        // Before a game, Back to start alone (st.preGameSettings as it is now).
        auto name = [&](int i) -> const char* {
            if (i < arc.sections) return tr(sectionNames[arc.order[i]]);
            if (st.preGameSettings) return tr("Back to start"); // i == sections
            if (i == arc.sections) return tr("Back");
            if (i == arc.entries - 2) return tr("Restart game");
            return tr("Quit");
        };
        auto command = [&](int i) {
            if (st.preGameSettings || i == arc.sections) {
                leaveOrReturn(); // Back to start, Back
            } else if (i == arc.entries - 2) {
                st.resetAsk = true; // Restart game: confirm first
            } else {
                st.quitAsk = true; // Quit: confirm first
            }
        };
        drawArc(arc, L, dl, commandFocus, name, command, leavePage);
        help = drawPreview(arc, L, dl, name);
        title = name(st.previewEntry);
        if (st.previewEntry < arc.sections) section = arc.order[st.previewEntry];
    }
    st.focusSections = false;
    const float rightStick = rightStickY();
    if (!showPane) {
        noPane();
    } else {
        int headerStep = 0;
        ImGuiWindow* content = beginPane(L.sheet, u, rightStick);
        if (settingsPageKeys() && settingsPagingAllowed()) settingsPaging.begin(content);
        if (opt::inCategory(st.section)) {
            // Inside a category: L2/R2 and Ctrl+Up/Down open the category before or after it.
            if (int step = settingsPaging.groupStep()) {
                settingsPaging.cancel();
                if (opt::stepCategory(st.section, step)) sfx::play(sfx::MOVE);
                else sfx::play(sfx::BUZZ);
            }
        }
        if (st.section != EXTRAS || !canOpenExtras()) drawSection(st.section);
        if (settingsPaging.finish(settingsPagingAllowed())) {
            smooth.snap = true;
            st.groupAtTop = settingsPaging.movedByGroup();
        }
        helpText = settingsHelp.finish();
        title = helpTitle();
        if (opt::takeSubmenuEnter()) {
            st.resetScroll = true;
            st.enterContent = true;
            st.opened = true;
        }
        finishRows(content, true);
        if (helpText.empty()) {
            helpText = tr("Up and Down select a setting. Left and Right adjust sliders.");
        }
        opt::categoryPosition(st.section, &catAt, &catCount);
        endPane(content, L.sheet, u,
                {tr("< Back"), tr(sectionNames[st.section]), opt::submenuTitle(st.section), nullptr, 0, catAt, catCount},
                &headerStep);
        pageScrolls = content->ContentSize.y + content->WindowPadding.y * 2.0f > content->InnerRect.GetHeight() + 0.5f;
        if (headerStep != 0) {
            if (opt::inCategory(st.section)) {
                if (opt::stepCategory(st.section, headerStep)) {
                    opt::takeSubmenuEnter();
                    st.resetScroll = true;
                    st.enterContent = true;
                    sfx::play(sfx::MOVE);
                } else {
                    sfx::play(sfx::BUZZ);
                }
            } else {
                leavePage();
                changePage(arc, headerStep);
                opt::clearSubmenu(st.section);
                sfx::play(sfx::MOVE);
            }
        }
        paneScrollBar(L.sheet, content, u);
    }
    helpBox(help.GetWidth() > 0, help, u, showPane ? rightStick : 0.0f, pad, title, section); // (on the arc the stick scrolls that)
    // Restart game and Quit, chosen on the commands' arc: each asks once, as the game's message box does
    // (while the heroes' equipment menu is active, Restart game drops pending changes and resumes the paused game).
    const bool heroMenu = pcHeroMenuActive() != 0;
    if (askBox("##reset-ask", &st.resetAsk,
               heroMenu
                   ? tr("Leave the heroes' equipment menu now? Pending equipment changes are discarded, and your paused "
                        "game resumes.")
                   : tr("Restart the game now? It starts over from the beginning, and progress since your last save "
                        "is lost."),
               heroMenu ? tr("Discard changes") : tr("Restart game"), pad)) {
        st.resetWanted = true;
        st.closing = true;
    }
    if (askBox("##quit-ask", &st.quitAsk, tr("Quit the game now? Progress since your last save is lost."), tr("Quit"),
               pad)) {
        st.quitWanted = true;
        st.closing = true;
    }
    engineBox(pad);
    mouseBox(pad);
    noteSettingsClick();
    const bool categoryList = showPane && opt::categoryPage(st.section) && !opt::inSubmenu(st.section);
    const bool inCat = showPane && opt::inCategory(st.section);
    const bool inRealSub = showPane && opt::inSubmenu(st.section) && !inCat;
    drawLegend(L.foot, u,
               {!showPane && !st.preGameSettings,
                !showPane || categoryList,
                showPane && !inRealSub,
                inCat && catCount > 1,
                showPane && st.inContent && opt::cursorRowChanged(),
                showPane && settingsPageKeys() && pageScrolls});
    ImGui::End();
}

void drawFrame() {
    // F1 uses field-choice text for enabled values. Keep this local to
    // Settings; extras viewers can still use their own list selections.
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    if (st.setup && !st.preGameSettings) {
        if (st.wizard) drawWizardScreen();
        else drawSetupScreen();
    } else {
        drawSettingsScreen();
    }
    ImGui::PopStyleColor();
}

// The game's menu sounds for what the cursor did this frame: a move, a
// choice (a button, a box ticked, a slider or a field taken); leaving
// sounds where it happens (drawFrame, uiEvent).
void sounds() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiIO& io = ImGui::GetIO();
    // The game's cursor sound comes with each direction it reads, a press or
    // a held one's repeat, whether the cursor can move or not, and with L1
    // and R1 (updateMenuInput: effect 1); not while text is typed or a key
    // is being bound.
    static const ImGuiKey directions[] = {ImGuiKey_UpArrow,         ImGuiKey_DownArrow,        ImGuiKey_LeftArrow,
                                          ImGuiKey_RightArrow,      ImGuiKey_GamepadDpadUp,    ImGuiKey_GamepadDpadDown,
                                          ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight};
    auto readDirections = [] {
        SoundDirections input{};
        for (ImGuiKey k : directions) {
            input.step |= stepped(k);
            input.held |= ImGui::IsKeyDown(k);
        }
        input.step |= ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false);
        return input;
    };
    requestMenuSounds(st.frames, g.NavId, g.NavCursorVisible, g.ActiveIdIsJustActivated || g.NavActivateId != 0,
                      !io.WantTextInput && !capturing() && !st.padQuiet && !st.reading, readDirections,
                      st.lastNav, st.playsSeen, st.quietUntil);
}

// ImGui can process the touch press, motion and wheel on different frames.
// Drop a button's or slider's press as the wheel scrolls, leaving both scrollbar drags alone.
void cancelScrollClick() {
    ImGuiContext& g = *GImGui;
    const bool isSlider = g.ActiveId != 0 && skin::isTouchSlider(g.ActiveId) &&
                          g.IO.MouseDown[ImGuiMouseButton_Left];
    if (g.IO.MouseSource != ImGuiMouseSource_TouchScreen || g.IO.MouseWheel == 0 ||
        (g.ActiveIdMouseButton != ImGuiMouseButton_Left && !isSlider) || !g.ActiveIdWindow) return;
    const ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    if (fabsf(drag.y) >= g.IO.MouseDragThreshold && fabsf(drag.y) > fabsf(drag.x) &&
        g.ActiveId != g.ActiveIdWindow->GetID("##scroll") && g.ActiveId != g.ActiveIdWindow->GetID("##desc_scroll")) {
        if (isSlider) skin::cancelTouchSlider(g.ActiveId);
        ImGui::ClearActiveID();
    }
}

ImGuiID topPopupId() {
    const auto& stack = GImGui->OpenPopupStack;
    return stack.empty() ? 0 : stack.back().PopupId;
}

// NewFrame routes wheel events before we draw. Release both the window
// and its wheel keys so the very next notch can follow the pointer.
void releaseWheel() {
    ImGuiContext& g = *GImGui;
    if (ImGuiWindow* owner = g.WheelingWindow) {
        // A modal closed while drawing is still in the next frame's hit test.
        if (owner->Active && (owner->Flags & ImGuiWindowFlags_Popup) &&
            !ImGui::IsPopupOpen(owner->PopupId, ImGuiPopupFlags_AnyPopupLevel))
            owner->Flags |= ImGuiWindowFlags_NoMouseInputs;
        for (ImGuiKey key : {ImGuiKey_MouseWheelX, ImGuiKey_MouseWheelY}) {
            if (ImGui::GetKeyOwner(key) == owner->ID) ImGui::SetKeyOwner(key, ImGuiKeyOwner_NoOwner);
        }
    }
    g.WheelingWindow = nullptr;
    g.WheelingWindowRefMousePos = g.IO.MousePos;
    g.WheelingWindowReleaseTimer = 0.0f;
    g.WheelingWindowStartFrame = g.WheelingWindowScrolledFrame = -1;
    g.WheelingWindowWheelRemainder = g.WheelingAxisAvg = ImVec2();
}

void frame(SDL_Window* window) {
    ime.frameKind = TextInputKind::Default;
    if (extrasJukeboxTick) extrasJukeboxTick();
    for (ImDrawList* list : projectedLists) IM_DELETE(list);
    projectedLists.clear();
    if (st.lookWanted) {
        // The setup screen's image gives the game's look (gameLookFrom): here,
        // between two frames, where the fonts and the style can change.
        st.lookWanted = false;
        if (!skin::native() && skin::init(st.lookImage)) {
            st.unit = 0;   // its style (updateScale)
            sfx::opened(); // and its sounds
        }
    }
    skin::refreshArt();
    updateScale(window);
    ImGuiIO& io = ImGui::GetIO();
    const bool mousePrompt = st.mouseAsk || st.mouseAskOpen;
    const bool mouseEnabled = st.photo || skin::menuMouse() || mousePrompt;
#ifdef XG_UI_SEARCH_TEST
    if (io.BackendRendererUserData != nullptr)
#endif
        ImGui_ImplVulkan_NewFrame();
    uiPointer::newFrame(mouseEnabled, mousePrompt || (!st.second && skin::menuPointerVisible(mouseEnabled)));
    {
        // ImGui in window pixels: each game pixel a whole block of them
        // (uiEvent brings the mouse into pixels too).
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        ImGui::GetIO().DisplaySize = ImVec2((float)pw, (float)ph);
        ImGui::GetIO().DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        menu::setFrameTiming(io, (float)hwVSyncPeriod());
    }
    feedButtons(!st.photo && st.frames == st.openedAt);
    if (st.padQuiet) {
        st.padQuiet = st.padInput.held;
    }
    // A binding takes the gamepad; the buttons that opened the menu (Guide,
    // L3+R3, anything else held) are not a press in it. Navigation is off
    // meanwhile, but ImGui keeps following the buttons (clearing HasGamepad
    // would forget them, and a button still held would then press).
    if (capturing() || st.padQuiet) {
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    } else {
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    }
    if (st.photo || st.look || st.naming || st.reading) {
        // The picture alone, the name entry or the full page of the help: its bar (its screen) reads the keys
        // and buttons itself, and the panel's cursor stays where it was (no Esc or confirm reaches it).
        io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad);
    } else {
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    }
    bool allowMouse = mouseEnabled || st.emulatedMouse;
    if (!allowMouse) {
        st.mouse = ImVec2(-FLT_MAX, -FLT_MAX);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }
    // A click can reach ImGui one frame before the invalid position queued below.
    if (!allowMouse || st.leaving) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    } else {
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    }
    // The menu comes in and goes as the game's sub-menus do (motion.h),
    // turned about the window's centre.
    st.centre = ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2);
    bool moving = st.leaving || st.motionFrame < menuMotion::OPENING_FRAMES;
    menuMotion::View view = st.leaving ? menuMotion::leaving(st.centre, skin::unit(), st.motionFrame)
                                       : menuMotion::opening(st.centre, skin::unit(), st.motionFrame);
    if ((!mouseEnabled && st.emulatedMouse) ||
        (!st.setup && !st.backlog && !st.second && !st.ask && ImGui::IsMousePosValid(&st.mouse))) {
        // Touch and scripted positions still follow the menu's animation.
        ImVec2 mouse = st.mouse;
        if (moving && ImGui::IsMousePosValid(&mouse)) {
            if (st.leaving) mouse = ImVec2(-FLT_MAX, -FLT_MAX);
            else if (!view.inverse(mouse, &mouse)) mouse = ImVec2(-FLT_MAX, -FLT_MAX);
        }
        io.AddMousePosEvent(mouse.x, mouse.y);
    }
    ImGuiWindow* pagePane = smooth.w;
    const bool pageFocus = st.opened && (!st.setup || st.preGameSettings) && !st.backlog && !st.second && !st.ask && !st.look &&
                           !st.naming && !st.reading &&
                           settingsPageKeys() && settingsPagingAllowed() && GImGui->NavWindow == pagePane;
    settingsPaging.reserve(pageFocus ? pagePane : nullptr);
    const ImGuiID popup = topPopupId();
    const bool wasReading = st.reading;
    // Include the sampled buttons and anything queued alongside F1. Releases still reach ImGui.
    if (st.leaving) discardClosingPresses();
    ImGui::NewFrame();
    cancelScrollClick();
    skin::beginFrame();
    if (st.photo) {
        PadPhotoCamera axes = padPhotoCamera(&st.padInput, keyHeld, ImGui::IsKeyDown(ImGuiKey_GamepadL2));
        if (st.photoRefresh) photoPanelRedraw();
        st.photoStep = photo::frame(axes, SDL_GetTicksNS());
    } else if (st.backlog) {
        if (drawBacklog()) st.closing = true;
    } else if (st.second) {
        if (drawSecondText()) st.closing = true;
    } else if (st.ask && st.askState) {
        if (drawStatePrompt()) st.closing = true;
    } else if (st.ask && st.askDisc) {
        if (drawDiscQuestion()) st.closing = true;
#ifndef __ANDROID__
    } else if (st.ask && st.askCrash) {
        if (drawCrashQuestion()) st.closing = true;
#endif
#ifdef XG_UPDATER
    } else if (st.ask) {
        if (drawUpdateQuestion()) st.closing = true;
#endif
    } else if (st.look || st.naming || st.reading) {
        const bool stays = st.look ? shaderLookFrame() : st.naming ? nameEntryFrame() : readingFrame();
        if (!stays) {
            st.look = st.naming = st.reading = false;
            st.padQuiet = true; // the button that left it is no press in the menu
            st.restoreContent = st.inContent; // a click on it took the cursor: back where it was
            if (!st.opened) { // (the full page of an entry of the list)
                st.focusSections = true;
                st.initialEntry = st.previewEntry;
                st.arrowEntry = -1;
                ImGui::SetNavCursorVisible(!st.pointing); // (ImGui hid it: the full page takes the keys from it)
            }
        }
    } else {
        drawFrame();
    }
    if (!st.photo && !st.second) sounds();
    skin::endFrame(st.listWindow);
    ImGui::Render();
    if (st.imeOwned) imeUpdate();
    if (topPopupId() != popup || st.reading != wasReading) releaseWheel();
    ImDrawData* data = ImGui::GetDrawData();
    for (int i = 0; i < data->CmdLists.Size; i++) {
        ImDrawList* original = data->CmdLists[i];
        bool hides = skin::hidesContents(original);
        if (!moving && !hides) continue;
        ImDrawList* copy = original->CloneOutput();
        projectedLists.push_back(copy);
        data->CmdLists[i] = copy;
        if (hides) skin::hideUnopened(original, copy); // a message box still opening: its frame alone
        if (moving) menuMotion::drawList(copy, view, st.leaving);
    }
    // The touch pad over everything, where it is over the game: still while
    // the menu comes in and goes (touch.c takes its fingers, uiEvent).
    // Changing its rows previews it whether it shows or not (sections.cpp).
    if (!st.photo && touchShown() && !st.askState) {
        if (touchPadList == nullptr) touchPadList = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
        ImDrawList* pad = touchPadList;
        pad->_ResetForNewFrame();
        pad->PushTexture(io.Fonts->TexRef);
        pad->PushClipRect(ImVec2(0, 0), io.DisplaySize, false);
        touchpadDraw(pad, io.DisplaySize.x, io.DisplaySize.y);
        pad->PopClipRect();
        pad->PopTexture();
        data->AddDrawList(pad);
    }
    // A notice over the menu and the pad (a disc chosen, a shader preset's key).
    PresentNotice notice;
    if (noticeOwned && presentNoticeGet(&notice)) {
        if (noticeList == nullptr) noticeList = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
        ImDrawList* list = noticeList;
        list->_ResetForNewFrame();
        list->PushTexture(io.Fonts->TexRef);
        list->PushClipRect(ImVec2(0, 0), io.DisplaySize, false);
        // Photo mode's panel stands in that corner while the photo has its caption, and so does the field for a line
        // of one's own. The notice goes beside it where a file's whole path has room, else below it, above the caption.
        float left = 0;
        const float unit = float(skin::unitFor(int(io.DisplaySize.x), int(io.DisplaySize.y))), glow = 8 * skin::unit();
        for (const char* name : {"##photo", "##photo-line"}) {
            const ImGuiWindow* window = st.photo ? ImGui::FindWindowByName(name) : nullptr;
            if (!window || !window->Active || window->Pos.y >= 88 * unit) continue;
            const float end = window->Pos.x + window->Size.x + glow, bottom = window->Pos.y + window->Size.y + glow;
            const float beside = io.DisplaySize.x - end, below = std::min(photo::captionTop(), io.DisplaySize.y) - bottom;
            if (beside < 310 * unit && below >= 80 * unit) notice.below = std::max(notice.below, int(bottom));
            else if (beside >= 160 * unit) left = end;
        }
        drawNotice(list, int(io.DisplaySize.x), int(io.DisplaySize.y), notice, left);
        list->PopClipRect();
        list->PopTexture();
        data->AddDrawList(list);
    }
    data->TotalVtxCount = data->TotalIdxCount = 0;
    for (ImDrawList* list : data->CmdLists) {
        data->TotalVtxCount += list->VtxBuffer.Size; data->TotalIdxCount += list->IdxBuffer.Size;
    }
    st.escapeFree = !popupOpen() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput;
    st.rendered = true;
    arenaFinishMenuFrame();
}

// ---- suspend and resume -------------------------------------------------------------

// The system sends the program to the background (SDL's app lifecycle: a
// handheld's suspend, a phone's app switch), or minimises its window with
// pause_minimized on: the game waits in the vblank, as it does while this
// menu is open: its clock stands still (hw.c hwPause: the time away is
// taken out, so it goes on where it was, without catching up), the sound
// fades out and back in (spu/output.c), nothing is drawn. Back (foreground,
// restored, shown): it goes on at the next vblank's pace.
bool pauseMinimized() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("pause_minimized", "pause_minimized: 1 pauses the game while its window is minimised "
                                            "(0, default: it plays on)");
    }
    return settingsBool("pause_minimized", 0) != 0;
}

void lifecycle(const SDL_Event* e) {
    switch (e->type) {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        st.suspendWanted = true;
        st.suspendWhy = "the system put it in the background";
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
        if (pauseMinimized()) {
            st.suspendWanted = true;
            st.suspendWhy = "its window is minimised";
        }
        break;
    case SDL_EVENT_WILL_ENTER_FOREGROUND:
    case SDL_EVENT_DID_ENTER_FOREGROUND:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
        st.suspendWanted = false;
        break;
    default:
        break;
    }
    if (st.suspendWanted || e->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        cancelMenuTouch();
        if (st.photo) std::fill_n(keyHeld, SDL_SCANCODE_COUNT, false);
        st.wantSecond = false; // its key's release may go elsewhere
        if (st.second) st.closing = true;
    }
}

// The scripted foreground (XG_UI_SCRIPT "background <ms>").
void scriptedResume() {
    if (st.resumeAt != 0 && SDL_GetTicksNS() >= st.resumeAt) {
        st.resumeAt = 0;
        SDL_Event e = {};
        e.type = SDL_EVENT_WILL_ENTER_FOREGROUND;
        SDL_PushEvent(&e);
        e.type = SDL_EVENT_DID_ENTER_FOREGROUND;
        SDL_PushEvent(&e);
    }
}

// One wait across the menu and any time it spends suspended. A quick
// settings change or desktop switch should not move anything off the card.
struct PauseMemory {
    uint64_t deadline = SDL_GetTicksNS() + 5 * SDL_NS_PER_SECOND;
    bool shown = false;

    void tick() {
        if (deadline && SDL_GetTicksNS() >= deadline) {
            gpuPauseMemory(1, shown);
            deadline = 0;
        }
    }
    void resume() {
        if (!deadline) gpuPauseMemory(0, shown);
    }
};

// In the vblank (uiVBlank) or the menu's loop: until it is back.
void suspend(PauseMemory* menu) {
    uint64_t from = SDL_GetTicksNS();
    unsigned vblank = hwVSyncCount();
    fprintf(stderr, "ui: paused at vblank %u: %s\n", vblank, st.suspendWhy ? st.suspendWhy : "background");
    PauseMemory background;
    if (!menu) {
        hwPause(1);
        spuOutputPause(1);
    }
    rumbleStopAll(); // no pad vibrating while away
    while (st.suspendWanted && !quitRequested()) {
        padPumpEvents(); // the window's events, quitting too
        scriptedResume();
        if (st.suspendWanted) (menu ? *menu : background).tick();
        hwPausedFrame(); // (the stall watchdog: waiting here is no stall)
        padWaitEvent(50); // (SDL's wait pumps too, and this can be the game's stack: pad.h)
    }
    if (!menu) {
        background.resume();
        spuOutputPause(0);
        hwPause(0);
    }
    fprintf(stderr, "ui: going on at vblank %u after %.2f s away\n", hwVSyncCount(),
            (double)(SDL_GetTicksNS() - from) * 1e-9);
    if (getenv("XG_UI_SUSPEND_LOG") != nullptr) st.resumeLog = 30;
    st.lastVBlankNs = 0;
}

// F1 wins over the two dialogue controls. A requested page alone leaves them
// and the disc question (uiVBlank) first in line.
enum class Opening { None, Settings, Backlog, Second };

Opening nextOpening() {
    if (st.want) return Opening::Settings;
    if (st.wantBacklog) return Opening::Backlog;
    if (st.wantSecond) return Opening::Second;
    return st.extrasNext.empty() ? Opening::None : Opening::Settings;
}

bool ordinaryMenu() {
    return !st.photo && !st.setup && !st.backlog && !st.second && !st.ask;
}

bool initializeOpen() {
    sceneHideEffects(0); // A different input loop may receive the release.
    skin::clearTouchSlider();
    st.open = true;
    mouseCancelInput(); // The menu or Extras can take a release the game will never see.
    st.closing = false;
    st.leaving = false;
    st.motionFrame = menuMotion::OPENING_FRAMES;
    st.preGameSettings = false;
    st.extrasFailed = false;
    st.extrasTarget.clear();
    st.resetWanted = st.quitWanted = false;
    st.resetAsk = st.quitAsk = st.engineAsk = st.mouseAsk = st.mouseAskOpen = false;
    // Any question left open when the menu closed is over (ImGui keeps popups on its stack):
    // otherwise the next key would answer it, or popupOpen() would stay true on the section list.
    if (!GImGui->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, true);
    st.resetScroll = false;
    st.look = false;
    st.naming = false;
    st.reading = false;
    int first[SECTION_COUNT];
    arcOrder(true, first);
    st.section = st.setup ? st.setupSection : first[0];
    st.shownSection = -1;
    st.arrowEntry = -1;
    st.arcTop = 0; // the cursor starts on the first section
    st.arcWheel = 0;
    st.focusSections = !st.wizard;
    st.enterContent = st.wizard;
    st.inContent = false;
    st.opened = st.wizard;
    st.jumpFocus = false;
    // Where it was left (menu_reopen): the section, and with its pane open the pane as it was,
    // its scroll and its cursor (ImGui still has them: nothing ran while the menu was closed).
    // Not into the Extras, which would start at once: the cursor on their entry.
    const bool here = ordinaryMenu();
    const bool page = here && !st.extrasNext.empty(); // openExtrasNext
    const bool resume = here && !page && st.left.valid && menuReopen();
    if (page || (here && st.wantExtras)) {
        st.section = EXTRAS;
        st.opened = true;
        st.focusSections = false;
        if (page) st.extrasTarget = std::move(st.extrasNext);
        st.extrasNext.clear();
    } else if (resume) {
        st.section = st.left.section;
        st.arcTop = st.left.arcTop;
        st.opened = st.left.opened && st.section != EXTRAS;
        st.focusSections = !st.opened;
        st.jumpFocus = st.opened;
        if (st.opened) st.shownSection = st.section;
    }
    st.escapeFree = false;
    st.padQuiet = true;
    st.emulatedMouse = false;
    if (!skin::menuMouse()) st.mouse = ImVec2(-FLT_MAX, -FLT_MAX);
    st.lastNav = 0;
    st.openedAt = st.frames;
    // Keep the previous pane's submenu while visiting the requested page.
    return resume || (page && st.temporaryExtras && st.left.opened && st.left.section != EXTRAS && menuReopen());
}

void stopTextInput(SDL_Window* window) {
    // Release the backend's input window. NewFrame copies PlatformImeData for
    // comparison, so even an unchanged caret requests input again on reopen.
    ImGuiContext& g = *GImGui;
    g.PlatformImeData = {};
    ime.frameKind = TextInputKind::Default;
    ime.wantedKind = TextInputKind::Default;
    ime.restartPending = false;
    ime.restartWaitFrames = 0;
    if (auto setIme = g.PlatformIO.Platform_SetImeDataFn)
        setIme(&g, ImGui::GetMainViewport(), &g.PlatformImeData);
    ime.window = nullptr;
    ime.data = {};
    ime.dirty = false;
    ime.activeField = 0;
    ime.activeKind = TextInputKind::Default;
    if (window != nullptr && SDL_TextInputActive(window)) imeStop(window);
}

bool beginLeaving(bool turns) {
    // A second tap during entry cancels it without snapping to a
    // fully open panel. Screens without a turn have no exit to draw.
    if (!turns || st.motionFrame < menuMotion::OPENING_FRAMES) return false;
    // End a held drag before frame() hides the pointer. An active slider
    // would read the invalid mouse position as its minimum.
    ImGuiContext& g = *GImGui;
    skin::clearTouchSlider();
    if (g.ActiveIdSource == ImGuiInputSource_Mouse && g.IO.MouseDown[ImGuiMouseButton_Left]) ImGui::ClearActiveID();
    st.leaving = true;
    st.motionFrame = 0;
    return true;
}

void finishClose() {
    // The last event pump and script step can run without another frame.
    if (st.leaving) discardClosingPresses();
    cancelMenuTouch();
    st.open = false;
    st.arcWheel = 0;
    if (!ordinaryMenu()) return;
    if (st.temporaryExtras) {
        st.temporaryExtras = false;
    } else {
        st.left = {true, st.section, st.opened || opt::inSubmenu(st.section), st.arcTop};
    }
}

// The cursor as the menu found it, its default shape (run's close: on Android on the thread's own stack, pointer.h).
static bool closeCursorVisible;

static void closeCursor(void) {
    SDL_SetCursor(SDL_GetDefaultCursor());
    if (closeCursorVisible) SDL_ShowCursor();
    else SDL_HideCursor();
}

void closeInput(bool cursorWasVisible) {
    runScript(false, st.frames, true);
    releaseButtons();
    // Nothing of the menu's left on the window: text input, mouse capture, its cursor shape.
    stopTextInput(presentWindow());
    SDL_CaptureMouse(false);
    closeCursorVisible = cursorWasVisible;
    gameStackForJava(closeCursor);
    ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange);
}

void resumeScript() {
    for (int i = 0; i < st.releaseCount; i++) {
        // What the script pressed to open the menu is let go in it (no vblanks now).
        if (st.releases[i].onVBlank) {
            // (The second language stays while its key is held: as many frames as the script had vblanks left.)
            const unsigned long left = st.second && st.releases[i].at > hwVSyncCount() ? st.releases[i].at - hwVSyncCount() : 0;
            st.releases[i].onVBlank = false;
            st.releases[i].at = st.frames + std::max(2ul, left);
        }
    }
}

void run() {
    uint64_t motionStart = SDL_GetTicksNS();
    const uint64_t periodNs = (uint64_t)(hwVSyncPeriod() * 1e9);
    const bool turns = !st.setup && !st.backlog && !st.second && !st.ask;
    const bool cursorWasVisible = SDL_CursorVisible();
    if (!skin::native() && skin::init()) {
        st.unit = 0; // the game's look now (a disc came after a first opening without one): its style
    }
    hwPause(1);
    spuOutputPause(1);
    rumbleStopAll(); // the game is paused: its vibration too (the extras open from here)
    {
        int lw = 0, lh = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(presentWindow(), &lw, &lh);
        SDL_GetWindowSizeInPixels(presentWindow(), &pw, &ph);
        fprintf(stderr, "ui: %s open (vblank %u, window %dx%d, %dx%d pixels); the game is paused\n", openedAs(),
                hwVSyncCount(), lw, lh, pw, ph);
    }
    PauseMemory memory;
    const bool resume = initializeOpen();
    if (turns) st.motionFrame = 0; // a second press can arrive before the first redraw
    sfx::opened();
    if (st.second) {
        // No sound: the line changes, no window comes.
    } else if (st.backlog) {
        backlogOpened();
    } else if (st.ask && st.askState) {
        statePromptOpened();
    } else if (st.ask && st.askDisc) {
        discQuestionOpened(); // as the update question's box (no sound)
#ifndef __ANDROID__
    } else if (st.ask && st.askCrash) {
        crashQuestionOpened(); // the same
#endif
#ifdef XG_UPDATER
    } else if (st.ask) {
        updateQuestionOpened(); // the question's box opens as the game's message boxes (no sound)
#endif
    } else if (!st.setup) {
        sfx::play(sfx::OPEN); // as a sub-menu's box starts turning in (processLoadSaveMenuSub1)
    }
    resumeScript();
    // ImGui's keys are as they were (uiEvent passes it the releases made while
    // closed), so a key held from the game is no press in the menu.
    ImGui::SetNavCursorVisible(!st.backlog && !st.second);
    if (!st.backlog && !st.second) sectionsOpened(resume && st.opened);
    uint64_t next = SDL_GetTicksNS();
    while (true) {
        if (quitRequested() || netplayMenuPoll()) break;
        padPumpEvents(); // the window's events: ImGui's through uiEvent, the hotkeys, quitting
        runScript(false, st.frames);
        if (st.closing && !st.leaving) {
            if (matchWaitHeld()) break; // a match was asked for: the page stays on the window until its first picture
            // As a sub-menu starts turning away (processLoadSaveMenuSub1Alt2).
            if (!st.ask && !st.second) sfx::play(st.setup || st.backlog ? sfx::BACK : sfx::CLOSE); // the question: its choice sounded
            if (!beginLeaving(turns)) break;
            motionStart = SDL_GetTicksNS();
        }
        if (st.suspendWanted) {
            suspend(&memory); // nothing drawn meanwhile; the menu as it was after
            next = SDL_GetTicksNS();
        }
        if (turns) st.motionFrame = menuMotion::frameAt(SDL_GetTicksNS() - motionStart, periodNs, st.leaving);
        if (st.leaving && st.motionFrame == menuMotion::LEAVING_FRAMES) break;
        frame(presentWindow());
        if (!st.closing && !st.backlog && !st.second && !st.ask && st.opened && st.section == EXTRAS && canOpenExtras()) {
            // Switch contexts after Render, before presenting the settings pane.
            st.rendered = false;
            std::string target = std::move(st.extrasTarget);
            st.extrasTarget.clear();
            int result = !target.empty() && extrasOpenFromMenuAt != nullptr
                             ? extrasOpenFromMenuAt(target.c_str())
                             : extrasOpenFromMenu();
            if (result < 0) {
                st.extrasFailed = true;
            } else {
                restoreInputAfterExtras();
                st.enterContent = st.restoreContent = st.inContent = st.opened = false;
                st.focusSections = true;
                if (result > 0) st.closing = true;
            }
            next = SDL_GetTicksNS();
            continue;
        }
        gpuPresentMenu(st.shot);
        memory.shown = true;
        if (!st.closing && !st.leaving) memory.tick();
        st.shot = NULL;
        st.rendered = false;
        hwPausedFrame();
        st.frames++;
        uint64_t now = SDL_GetTicksNS();
        next += periodNs;
        if (st.leaving) next = std::min(next, motionStart + periodNs * menuMotion::LEAVING_FRAMES);
        if (next > now) {
            SDL_DelayNS(next - now);
        } else {
            next = now;
        }
    }
    closeInput(cursorWasVisible);
    achievementsMenuClosed();
    finishClose();
    if (settingsSave()) {
        st.saveWarned = false;
    } else if (settingsSaveFailed() && !st.saveWarned && !st.setup) {
        st.saveWarned = true;
        presentNoticeInTurn(0, N_("The file cannot be written"), N_("Settings not saved"));
    }
    if (extrasJukeboxEnd) extrasJukeboxEnd();
    if (st.second) secondTextEnd();
    memory.resume();
    spuOutputPause(0);
    hwPause(0);
    fprintf(stderr, "ui: %s closed; the game goes on\n", openedAs());
    // Restart game or Quit chosen and confirmed on the commands' arc: the game is
    // un-paused and the menu is closed, so it is safe to hand over. The reset
    // is only requested here: the game's checkSoftReboot does it at its own
    // safe point, never inside a vblank callback where its longjmp would
    // strand the clock (system/quit.c quitRequest is safe to call anywhere).
    if (st.resetWanted) {
        portRequestSoftReset();
    }
    if (st.quitWanted) {
        quitRequest(); /* the game thread quits at its next safe point (system/quit.c) */
    }
}

} // namespace

#ifdef XG_UI_SEARCH_TEST
// Run a small ImGui page with the menu's IME callback in place of the SDL backend's.
void searchTestWithIme(SDL_Window* window, void (*check)(SDL_Window*)) {
    auto& callback = ImGui::GetPlatformIO().Platform_SetImeDataFn;
    const auto backend = callback;
    const auto saved = ime;
    const auto savedCall = imeCall;
    ime = {};
    callback = setImeData;
    check(window);
    stopTextInput(window);
    callback = backend;
    ime = saved;
    imeCall = savedCall;
}

void searchTestImeUpdate() {
    imeUpdate(); // frame() also checks for changes after Render, even with an unchanged caret.
}

void searchTestRestoreInputAfterExtras() {
    restoreInputAfterExtras();
}

void resetSearchTestMenu() {
    st = {};
    st.ready = true; // The fixture has initialized the ImGui and SDL backends.
    smooth = {};
}

// The setup screen, or the first start's wizard, for the next frame to open: as uiDiscSetup.
void searchTestOpenSetup(bool wizard) {
    resetSearchTestMenu();
    discSetupOpened("US", false, !wizard);
    st.setup = st.want = true;
    st.startupMenu = !wizard;
    st.wizard = wizard;
    st.setupSection = wizard ? 0 : (int)SETUP_PRESETS;
    st.initialEntry = wizard ? -1 : (int)SETUP_SECTIONS + 1;
}

int searchTestMenuFrame(SDL_Window* window) {
    if (!st.open) {
        // Start at the running game's settings arc, after the opening animation.
        st.open = true;
        st.section = STATES;
        st.shownSection = -1;
        st.arrowEntry = -1;
        st.focusSections = true;
        st.frames = menuMotion::OPENING_FRAMES;
    }
    padPumpEvents();
    frame(window);
    ++st.frames;
    return st.section;
}

int searchTestToggleFrame(SDL_Window* window) {
    padPumpEvents();
    if (!st.open) {
        const Opening opening = nextOpening();
        if (opening == Opening::None || opening == Opening::Second) return -1;
        st.backlog = opening == Opening::Backlog;
        st.want = st.wantBacklog = st.wantSecond = false;
        const bool resume = initializeOpen(); // (this and the next two as run() does)
        if (st.backlog) backlogOpened();
        ImGui::SetNavCursorVisible(!st.backlog);
        if (!st.backlog) sectionsOpened(resume && st.opened);
        // Draw the settled menu without waiting for the opening animation.
        st.frames += menuMotion::OPENING_FRAMES;
    } else if (st.closing) {
        stopTextInput(window);
        achievementsMenuClosed();
        finishClose();
        st.backlog = false;
        return -1;
    }
    frame(window);
    ++st.frames;
    return st.section;
}

// Opens and closes the settings over the game, or one of the screens that share the menu.
void searchTestOpenAs(bool setup, bool backlog, bool ask) {
    st.setup = setup, st.backlog = backlog, st.ask = ask;
    initializeOpen();
    finishClose();
    st.setup = st.backlog = st.ask = false;
}

// Step the settings menu's exit one vblank at a time before searchTestToggleFrame finishes it.
bool searchTestLeavingFrame(SDL_Window* window) {
    padPumpEvents();
    if (!st.open || !st.closing) return false;
    if (!st.leaving && !beginLeaving(true)) return false;
    if (st.motionFrame >= menuMotion::LEAVING_FRAMES) return false;
    frame(window);
    ++st.frames;
    ++st.motionFrame;
    return true;
}

void searchTestSetReady(bool ready) {
    st.ready = ready;
}

// The first setup at one of its steps, as uiDiscSetup opens it (discSetupOpened comes first); -1: it is over.
void searchTestSetup(int step) {
    st.setup = st.wizard = st.want = step >= 0;
    st.setupSection = std::max(step, 0);
}

bool searchTestTogglePending() {
    return st.want;
}

bool searchTestClosing() {
    return st.closing;
}

const HelpPage* searchTestHelpPage() {
    return st.open && st.reading ? &reading.page : nullptr;
}

bool searchTestResetWanted() {
    return st.resetWanted;
}

int searchTestArcTop() {
    return st.arcTop;
}

ImGuiID searchTestQueryId() {
    return st.section == SEARCH && smooth.w ? smooth.w->GetID("##query") : 0;
}

ImVec2 searchTestScrollbarPoint(bool description) {
    const Layout boxes = layout(0);
    const ImRect& box = description ? boxes.help : boxes.sheet;
    return ImVec2(box.Min.x + 4 * boxes.u, box.GetCenter().y);
}

LegendFamily searchTestLegendFamily() {
    return inputUse.family();
}

std::string searchTestLegendText() {
    return searchTestLastLegend;
}

std::string searchTestHelpBoxText() {
    return searchTestLastHelp;
}

std::string searchTestExtrasTarget() {
    return st.extrasTarget;
}

bool searchTestOpened() {
    return st.opened;
}

bool searchTestCategoryHeader(std::string* title, std::string* count, ImVec2* prev, ImVec2* next,
                              bool* prevDim, bool* nextDim, float* titleRight, float* countLeft) {
    if (title) *title = searchTestLastHeader.title;
    if (count) *count = searchTestLastHeader.count;
    if (prev) *prev = searchTestLastHeader.prev.GetCenter();
    if (next) *next = searchTestLastHeader.next.GetCenter();
    if (prevDim) *prevDim = searchTestLastHeader.prevDim;
    if (nextDim) *nextDim = searchTestLastHeader.nextDim;
    if (titleRight) *titleRight = searchTestLastHeader.titleRight;
    if (countLeft) *countLeft = searchTestLastHeader.countLeft;
    return !searchTestLastHeader.count.empty();
}
#endif

// ---- for sections.cpp ------------------------------------------------------------------

// A character's width at the current font size, for textWrapCut.
static float glyphAdvance(unsigned c, void* font) {
    ImFontBaked* baked = ((ImFont*)font)->GetFontBaked(ImGui::GetFontSize());
    return baked->GetCharAdvance((ImWchar)c) * (ImGui::GetFontSize() / baked->Size);
}

// The cut at width for one text's textEachLine or textJoinLines (textwrap.h): ImGui's word
// wrap, or for a paragraph with CJK in it textWrapCut, which breaks Japanese between
// characters and keeps 。」 off a line's start (xg-em4y). A paragraph's first line asks
// which, for all its lines: its end tells it from the one before.
static auto lineCut(float width) {
    return [width, font = ImGui::GetFont(), size = ImGui::GetFontSize(), paragraphEnd = (const char*)nullptr,
            cjk = false](const char* p, const char* lineEnd) mutable -> const char* {
        if (lineEnd != paragraphEnd) {
            paragraphEnd = lineEnd;
            cjk = textHasCjk(p, lineEnd);
        }
        return cjk ? textWrapCut(p, lineEnd, width, glyphAdvance, font) :
                     font->CalcWordWrapPosition(size, p, lineEnd, width);
    };
}

void textLines(const char* text) {
    // ImGui's wrapped text puts its lines a font height (13) apart; the
    // game's are 16 apart (processLoadSaveMenuSub5, the lists): each line an
    // item of its own. In the menu's language (l10n.h).
    text = tr(text);
    const char* end = text + strlen(text);
    if (text == end) {
        ImGui::NewLine();
        return;
    }
    textEachLine(text, end, lineCut(ImGui::GetContentRegionAvail().x), [](const char* a, const char* b) {
        if (a == b) {
            ImGui::NewLine();
        } else {
            ImGui::TextUnformatted(a, b);
        }
    });
}

void wrapText(const char* text, float width, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    if (text == nullptr || width <= 0.0f) {
        snprintf(out, size, "%s", text != nullptr ? text : "");
        return;
    }
    std::string lines = textJoinLines(text, text + strlen(text), lineCut(width));
    snprintf(out, size, "%s", lines.c_str());
}

namespace {

// `text`, or as many whole characters of it as `room` holds with "..." after them.
std::string cutText(const char* text, float room) {
    if (ImGui::CalcTextSize(text).x <= room) return text;
    room -= ImGui::CalcTextSize("...").x;
    if (room < 0) return "";
    const char *to = text, *end = text + strlen(text);
    while (to < end) {
        const char* next = textCharEnd(to, end);
        if (ImGui::CalcTextSize(text, next).x > room) break;
        to = next;
    }
    return std::string(text, to) + "...";
}

// The lines of a box as drawn between x0 and x1 (drawLine): a name whole, on more lines where it is too
// long for one, its value beside the last, or under it without room there. That is room for all of it
// (whole), else for the number of "2 changed": the rest is cut. What is indented stands a letter in.
float lineLeft(const PreviewLine& line, float x0) {
    return line.indent ? x0 + 12 * skin::unit() : x0;
}

float valueRoom(const PreviewLine& line, float x0, float x1) {
    return x1 - lineLeft(line, x0) - ImGui::CalcTextSize(line.name.c_str()).x - 8 * skin::unit();
}

std::vector<PreviewLine> drawnLines(const std::vector<PreviewLine>& lines, float x0, float x1, bool whole) {
    std::vector<PreviewLine> rows;
    for (const PreviewLine& line : lines) {
        textEachLine(line.name.c_str(), line.name.c_str() + line.name.size(), lineCut(x1 - lineLeft(line, x0)),
                     [&](const char* a, const char* b) { rows.push_back({std::string(a, b), "", false, 0, line.indent}); });
        rows.back() = {rows.back().name, line.value, line.changed, line.count, line.indent};
        const std::string least = whole ? line.value : line.count > 0 ? std::to_string(line.count) : "";
        if (least.empty() || ImGui::CalcTextSize(least.c_str()).x <= valueRoom(rows.back(), x0, x1)) continue;
        rows.back().value.clear();
        rows.push_back({"", line.value, line.changed, line.count});
    }
    return rows;
}

// A value is cut short of its name; of "2 changed" the number stays.
void drawLine(ImDrawList* dl, const PreviewLine& line, float x0, float x1, float y) {
    dl->AddText(ImVec2(lineLeft(line, x0), y), ImGui::GetColorU32(ImGuiCol_Text), line.name.c_str());
    const float room = valueRoom(line, x0, x1);
    skin::pushOptionText(line.changed);
    std::string value = cutText(line.value.c_str(), room);
    if (line.count > 0 && value != line.value) value = std::to_string(line.count);
    dl->AddText(ImVec2(x1 - ImGui::CalcTextSize(value.c_str()).x, y), ImGui::GetColorU32(ImGuiCol_Text), value.c_str());
    skin::popOptionText();
}

// The preview's box: the section's name and how many of its settings differ from their defaults, then
// what is in it (menu.h SectionPreview), as many lines as fit.
void previewBox(ImDrawList* dl, const ImRect& box, float u, const char* name, const SectionPreview& shown) {
    skin::box(dl, box.Min, box.Max);
    char count[64] = "";
    if (shown.changed > 0) snprintf(count, sizeof count, tr("%d changed"), shown.changed);
    std::vector<PreviewLine> lines{{name, count, true, shown.changed}};
    lines.insert(lines.end(), shown.lines.begin(), shown.lines.end());
    const float x0 = box.Min.x + 16 * u, x1 = box.Max.x - 12 * u, pitch = skin::rowHeight();
    std::vector<PreviewLine> rows = drawnLines(lines, x0, x1, false);
    const size_t fit = (size_t)fmaxf(1.0f, floorf((box.GetHeight() - (kListTop + 2) * u) / pitch));
    if (rows.size() > fit) {
        rows.resize(fit);
        rows.back() = {"...", ""};
    }
    float y = box.Min.y + kListTop * u;
    for (const PreviewLine& row : rows) {
        drawLine(dl, row, x0, x1, y);
        y += pitch;
    }
}

// The full page of the help (helpBox opens it): all there is to say of what the cursor is on, in one box from
// the top of a page's to the bottom of the help box, in place of the screen it was opened on, which stays as it
// is meanwhile. An option's page is run each frame for its words (options.h readHelp), so they are right after a
// reset too. Its opening keys, Back and confirm close it: false, with this frame still drawn.
bool readingFrame() {
    const float u = skin::unit(), pitch = skin::rowHeight();
    const bool pad = !st.padQuiet, live = !st.closing, settings = !st.setup || st.preGameSettings;
    const bool confirm = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
                         (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false));
    const bool stays = !live || !(backClicked() || backPressed(pad, true) || helpPressed(pad) || confirm);
    if (!stays) sfx::play(sfx::BACK);

    const Layout L = layout(0);
    const ImRect box(L.sheet.Min, ImVec2(L.sheet.Max.x, L.help.Max.y));
    beginScreenWindow("Help");
    HelpPage& page = reading.page;
    page = {reading.title, "", {{reading.text}}};
    char count[64] = "";
    int changed = 0;
    if (reading.section != SECTION_COUNT) {
        const SectionPreview& shown = sectionPreview(reading.section);
        changed = shown.changed;
        if (changed > 0) snprintf(count, sizeof count, tr("%d changed"), changed);
        if (!shown.lines.empty()) page.lines.push_back({"\n"});
        page.lines.insert(page.lines.end(), shown.lines.begin(), shown.lines.end());
    } else if (reading.row.section != SECTION_COUNT) {
        auto setupPage = [](int) { drawSetupSection(st.section, st.wizard); };
        opt::readHelp(settings ? drawSection : setupPage, reading.row, live && settings && resetPressed(pad), page);
    }

    const float headH = std::max(16.0f * u, pitch), top = box.Min.y + headH + kListTop * u;
    const float x0 = box.Min.x + kListText * u, x1 = box.Max.x - 12 * u;
    const std::vector<PreviewLine> rows = drawnLines(page.lines, x0, x1, true);
    const int fit = std::max(1, (int)((box.Max.y - kListTop * u - top) / pitch)); // whole rows, as the game's lists
    ImGui::SetCursorScreenPos(ImVec2(box.Min.x + 12 * u, top));
    ImGui::SetNextWindowContentSize(ImVec2(0, rows.size() * pitch));
    ImGui::BeginChild("text", ImVec2(box.GetWidth() - 12 * u, fit * pitch), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    ImGuiWindow* text = ImGui::GetCurrentWindow();
    if (ImGui::IsWindowAppearing()) text->Scroll.y = 0.0f; // each from its top
    const float at = text->Scroll.y, stick = rightStickY();
    const int step = (int)(stepped(ImGuiKey_DownArrow) || (pad && stepped(ImGuiKey_GamepadDpadDown))) -
                     (int)(stepped(ImGuiKey_UpArrow) || (pad && stepped(ImGuiKey_GamepadDpadUp)));
    const int leaf = (int)ImGui::IsKeyPressed(ImGuiKey_PageDown) - (int)ImGui::IsKeyPressed(ImGuiKey_PageUp);
    const float to = std::clamp(at + (step + leaf * std::max(1, fit - 1)) * pitch + (fabsf(stick) > 0.2f ? stick * 6.0f * u : 0.0f),
                                0.0f, text->ScrollMax.y);
    if (live && to != at) {
        ImGui::SetScrollY(to);
        if (step != 0 || leaf != 0) sfx::play(sfx::MOVE);
    }

    st.paneDrawList = text->DrawList;
    st.paneDrawList->PushClipRectFullScreen();
    skin::box(st.paneDrawList, box.Min, box.Max);
    paneHeader(box, u, headH, {tr("< Back"), page.page.c_str(), page.name.empty() ? nullptr : page.name.c_str(), count, changed});
    st.paneDrawList->PopClipRect();
    const int first = std::clamp((int)lroundf(at / pitch), 0, std::max(0, (int)rows.size() - fit));
    for (int i = first; i < std::min((int)rows.size(), first + fit); i++)
        drawLine(st.paneDrawList, rows[i], x0, x1, top + (i - first) * pitch);
    ImGui::EndChild();
    paneScrollBar(box, text, u);
    drawLegend(L.foot, u, {false, (int)rows.size() > fit, false, false, settings && page.changed, false, true});
    ImGui::End();
    return stays;
}

} // namespace

void nextModal() {
    // The message box in the middle of the window, up to 360 game pixels wide.
    float u = skin::unit();
    ImGuiIO& io = ImGui::GetIO();
    float w = std::min(360 * u, io.DisplaySize.x - 40 * u);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, io.DisplaySize.y - 16 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kMessageText * u, kMessageText * u));
    st.modalStyles++;
}

void modalStyleEnd() {
    if (st.modalStyles > 0) {
        ImGui::PopStyleVar(st.modalStyles);
        st.modalStyles = 0;
    }
}

int drawMouseAskPopup(bool& ask, bool& open, bool pad, bool opensAnimation) {
    if (ask) {
        ask = false;
        if (!popupOpen()) ImGui::OpenPopup("##mouse-ask");
    }
    nextModal();
    bool modal = ImGui::BeginPopupModal("##mouse-ask", nullptr,
                                        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                            ImGuiWindowFlags_NoSavedSettings);
    modalStyleEnd();
    if (!modal) {
        open = false;
        return -2;
    }
    skin::frameWindow(opensAnimation);
    open = true;
    textLines(N_("The mouse is off in this menu."));
    const int pick = dialogButtons({{tr("Use the mouse")}, {tr("Keep it off")}});
    int result = -2;
    if (pick == 0) {
        sfx::play(sfx::CHOOSE);
        skin::setMenuMouse(true);
        open = false;
        result = 1;
        ImGui::CloseCurrentPopup();
    } else if (pick == 1) {
        sfx::play(sfx::CHOOSE);
        skin::setMenuMouse(false);
        open = false;
        result = 0;
        ImGui::GetIO().ClearInputMouse();
        ImGui::CloseCurrentPopup();
    } else if (messageCancelled(pad)) {
        sfx::play(sfx::BACK);
        open = false;
        result = -1;
        ImGui::GetIO().ClearInputMouse();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return result;
}

void bindingsReset() {
    st.bindClosed = true;
}

void followCursor() {
    st.lastContentNav = 0;
}

float scale() {
    return st.unit > 0 ? st.unit : 1.0f;
}

void OptionHelp::begin() {
    rows.clear();
    window = ImGui::GetCurrentWindow();
    activeHelp = this;
}

std::string OptionHelp::finish() {
    activeHelp = nullptr;
    at = {};
    if (rows.empty()) return {};
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiIO& io = g.IO;
    float y = -FLT_MAX;
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMousePosValid() &&
        (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        y = io.MousePos.y;
    } else if (g.NavWindow && g.NavId && g.NavCursorVisible &&
               ImGui::IsWindowChildOf(g.NavWindow, window, false, false)) {
        y = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]).GetCenter().y;
    }
    if (y != -FLT_MAX) {
        selected = 0;
        while (selected + 1 < rows.size() && rows[selected + 1].y <= y) ++selected;
    }
    selected = std::min(selected, rows.size() - 1);
    at = rows[selected].row;
    size_t described = selected;
    while (described > 0 && rows[described].text.empty()) --described;
    return rows[described].text;
}

bool OptionHelp::draw(const std::string& text, ImVec2 min, ImVec2 max, float u, float rightStick) {
    if (previousText != text) {
        previousText = text;
        scroll = 0.0f;
        autoWait = 90;
        manual = false;
    }
    ImRect help(min, max);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();
    skin::box(dl, min, max);
    dl->PopClipRect();
    const ImGuiIO& io = ImGui::GetIO();
    const float descLeft = 12 * u, descRight = kMessageText * u;
    // As many whole lines as fit (textLines: a line and the gap below it, 16 game pixels at the
    // font's 100%): at another font size a line cut by the view would show against the frame.
    const float pitch = ImGui::GetTextLineHeightWithSpacing(), gap = ImGui::GetStyle().ItemSpacing.y;
    const float lines = floorf((help.GetHeight() - (kMessageText + 3) * u) / pitch + 0.01f);
    const float viewH = fmaxf(ImGui::GetFontSize(), lines * pitch - gap);
    ImGui::SetCursorScreenPos(ImVec2(help.Min.x + descLeft, help.Min.y + kMessageText * u));
    ImGui::SetNextWindowScroll(ImVec2(0.0f, scroll));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("description", ImVec2(help.GetWidth() - descLeft - descRight, viewH),
                      ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    textLines(text.empty() ? tr("Choose an option for its description.") : text.c_str());
    ImGuiWindow* dw = ImGui::GetCurrentWindow();
    float contentH = dw->DC.CursorPos.y - dw->DC.CursorStartPos.y - ImGui::GetStyle().ItemSpacing.y;
    maxScroll = fmaxf(0.0f, contentH - viewH);
    bool hovered = ImGui::IsWindowHovered();
    bool helpClicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ImGui::EndChild();
    if (maxScroll > 0.0f) {
        if (hovered && io.MouseWheel != 0.0f && !popupOpen()) {
            scroll -= io.MouseWheel * 16.0f * u;
            manual = true;
        } else if (fabsf(rightStick) > 0.2f && !popupOpen()) {
            scroll += rightStick * 4.0f * u;
            manual = true;
        } else if (!manual && skin::descAutoScroll() && !popupOpen()) {
            if (autoWait > 0) {
                --autoWait;
            } else if (scroll < maxScroll) {
                scroll = fminf(maxScroll, scroll + 0.35f * u);
                if (scroll >= maxScroll) autoWait = -120;
            } else if (++autoWait >= 0) {
                scroll = 0.0f;
                autoWait = 90;
            }
        }
        scroll = std::clamp(scroll, 0.0f, maxScroll);
        float trackH = help.GetHeight(), inner = trackH - 16 * u;
        float shown = viewH / (viewH + maxScroll);
        float thumbH = floorf(fmaxf(6 * u, inner * shown) / u) * u;
        float thumbY = floorf((inner - thumbH) * (scroll / maxScroll) / u) * u;
        dl->PushClipRectFullScreen();
        skin::scrollBar(dl, help.Min, trackH, thumbY, thumbH);
        if (scroll < maxScroll - 0.5f * u) {
            skin::scrollArrow(dl, ImVec2(help.Max.x - 10 * u, help.Max.y - 7 * u), false);
        }
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(help.Min);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##desc_scroll", ImVec2(8 * u, trackH));
        ImGui::PopItemFlag();
        if (ImGui::IsItemActive()) {
            lastDescScrollId = ImGui::GetItemID();
            captureScrollbarTouch();
            float at = (io.MousePos.y - help.Min.y - 8 * u - thumbH / 2) / fmaxf(1.0f, inner - thumbH);
            scroll = std::clamp(at * maxScroll, 0.0f, maxScroll);
            manual = true;
            helpClicked = false;
        }
    } else {
        scroll = 0.0f;
    }
    return helpClicked;
}

void markBlock() {
    if (opt::indexing()) return; // (the Search page's invisible pass)
    float y = ImGui::GetCursorScreenPos().y;
    markPagingRow();
    if (!activeHelp || activeHelp == &settingsHelp) blocks.push_back(y);
    if (activeHelp && activeHelp->window == ImGui::GetCurrentWindow()) activeHelp->rows.push_back({y, {}, {}});
}

void markEnd() {
    if (opt::indexing()) return;
    if (activeHelp && activeHelp->window == ImGui::GetCurrentWindow() && !activeHelp->rows.empty())
        activeHelp->rows.push_back({ImGui::GetCursorScreenPos().y, {}, {}});
}

void markRow(const HelpRow& row) {
    if (activeHelp && activeHelp->window == ImGui::GetCurrentWindow() && !activeHelp->rows.empty()) activeHelp->rows.back().row = row;
}

void markPagingRow() {
    settingsPaging.block();
}

void markGroupBlock() {
    settingsPaging.heading();
    if (!activeHelp || activeHelp == &settingsHelp) groupTops.push_back(ImGui::GetCursorScreenPos().y);
    markBlock();
}

SDL_Window* window() {
    return presentWindow();
}

void requestTextInputKind(TextInputKind kind) {
    ime.frameKind = kind;
}

const char* resetKeysText() {
    return resetText();
}

void closeMenu() {
    st.closing = true;
}

void lookAtPicture() {
    st.look = lookAvailable();
}

void showNameEntry() {
    st.naming = st.open && !st.backlog && !st.second && !st.ask;
}

const char* menuButtonLegend(const char* button) {
    if (usingPad()) {
        const char* b = !strcmp(button, "confirm") ? menuConfirmButton() : !strcmp(button, "cancel") ? menuCancelButton() : button;
        return footerPadLabel(b);
    }
    const char* key = buttonKeyName(button);
    return key != nullptr ? key : "";
}

// A direct in-game viewer takes over the window before the script can let
// go of its opening chord. Only advance the virtual device, never the menu.
void stepVirtualPad(unsigned long frame) {
    if (st.vpad) runScript(false, st.frames + frame, false, true);
}

bool menuUsesPad() {
    return usingPad();
}

void noteInput(const SDL_Event* e, bool mouseEnabled) {
    noteInputImpl(e, mouseEnabled);
}

float touchPadFloor() {
    return touchPadFloorImpl();
}

ImGuiID descScrollActiveId() {
    return lastDescScrollId;
}

bool lookAvailable() {
    return st.open && !st.setup && !st.preGameSettings && !st.backlog && !st.second && !st.ask;
}

bool takeDebugMenuReturn() {
    const bool returning = st.wantExtras;
    st.wantExtras = false;
    return returning;
}

static void openExtrasNext(const char* target, bool temporary) {
    st.extrasNext = target;
    st.temporaryExtras = temporary;
    if (!temporary) st.want = true; // returning from the heroes' menu has F1's priority
}

void openExtrasNext(const char* target) {
    openExtrasNext(target, false);
}

void askEngineRestart(int engine, EngineAsk by) {
    if (!lookAvailable() || netplayBusy() || engine < 0 || engine == engineThis() || engineExecutable(engine) == nullptr)
        return;
    st.engineAsk = true;
    st.engineAskFor = engine;
    st.engineAskBy = by;
}

bool keyIsHeld(int scancode) {
    return scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT && keyHeld[scancode];
}

bool padHeld(const char* button) {
    const bool typing = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
    return buttonHeld(padButton(button), typing, SDL_SCANCODE_UNKNOWN, false);
}

bool padKeyBound(SDL_Scancode key) {
    if (key == SDL_SCANCODE_UNKNOWN) return false;
    for (int b = 0; b < PAD_BUTTONS; b++)
        for (int slot = 0; slot < PAD_KEYS; slot++)
            if (::padKey(b, slot) == key) return true;
    return false;
}

std::string controlKeysText(const char* keySetting, const char* buttonSetting, const char* defaultKey,
                            unsigned defaultButton, bool yieldToGame) {
    GameControl c = gameControlParse(settingsGet(keySetting), settingsGet(buttonSetting), defaultKey, defaultButton);
    if (yieldToGame &&
        (c.key == SDL_SCANCODE_F1 || c.key == SDL_SCANCODE_AC_BACK || padKeyBound((SDL_Scancode)c.key))) {
        c.key = 0;
    }
    std::string keys;
    if (c.key) keys = hotkeyLabel({(SDL_Scancode)c.key, c.mods}).text;
    if (c.key && c.button) keys += ", ";
    bool first = true;
    for (const auto& b : gameControlButtons) {
        if (!(c.button & b.bit)) continue;
        if (!first) keys += "+";
        first = false;
        keys += (char)SDL_toupper(b.name[0]);
        keys += b.name + 1;
    }
    return keys;
}

bool enteredSection() {
    return st.entered;
}

bool menuReopen() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_reopen", "menu_reopen: 1 (default) opens the F1 menu where it was left earlier in "
                                        "this run (its section and its cursor); 0 always on the section list");
    }
    return settingsBool("menu_reopen", 1) != 0;
}

void setMenuReopen(bool on) {
    menuReopen(); // (described)
    settingsSetInt("menu_reopen", on ? 1 : 0);
    settingsSave();
}

bool menuPreview() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_preview", "menu_preview: 1 (default) shows what is in a section beside the F1 menu's "
                                         "section list; 0 leaves the list alone");
    }
    return settingsBool("menu_preview", 1) != 0;
}

void setMenuPreview(bool on) {
    menuPreview(); // (described)
    settingsSetInt("menu_preview", on ? 1 : 0);
    settingsSave();
}

void showSetupSection(int section) {
    st.preGameSettings = false;
    st.section = section;
    st.opened = true;
    st.resetScroll = true;
    st.enterContent = true;
}

void gameLookFrom(const char* image) {
    if (skin::native() || image == nullptr || image[0] == '\0' || strcmp(image, st.lookImage) == 0) {
        return;
    }
    snprintf(st.lookImage, sizeof st.lookImage, "%s", image);
    st.lookWanted = true;
}

void openPreGameSettings() {
    st.setupSection = st.section;
    st.preGameSettings = true;
    st.section = 0;
    st.opened = false;
    st.focusSections = true;
    st.arcTop = 0;
    sfx::play(sfx::CHOOSE);
}

void hint(const char* fmt, ...) {
    if (opt::previewing()) return; // (the section list's pass over a page: opt::previewPage)
    va_list ap;
    va_start(ap, fmt);
    char text[4096];
    vsnprintf(text, sizeof(text), tr(fmt), ap); // l10n.h: the format in the menu's language
    va_end(ap);
    opt::noteHint(text); // the Search page's index
    if (activeHelp && activeHelp->window == ImGui::GetCurrentWindow()) {
        if (activeHelp->rows.empty()) markBlock();
        std::string& description = activeHelp->rows.back().text;
        if (!description.empty()) description += "\n";
        description += text;
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    textLines(text);
    ImGui::PopStyleColor();
}

void overrideNote(const char* key) {
    if (settingsPinned(key)) {
        hint("Locked for this online session: both players play with the host's setting.");
        return;
    }
    const char* v = settingsOverride(key);
    if (v == NULL) {
        return;
    }
    char name[64] = "XG_";
    size_t n = 3;
    for (const char* p = key; *p != '\0' && n + 1 < sizeof(name); p++) {
        name[n++] = (char)(isalnum((unsigned char)*p) ? toupper((unsigned char)*p) : '_');
    }
    name[n] = '\0';
    hint("Set by the environment: %s=%s (a change here replaces it for this run)", name, v);
}

} // namespace menu

using namespace menu;

// ui/wrapped.h: global, for the extras too.
void wrappedText(const char* fmt, ...) {
    va_list ap, again;
    va_start(ap, fmt);
    va_copy(again, ap);
    int n = vsnprintf(nullptr, 0, fmt, again);
    va_end(again);
    std::vector<char> buf(n > 0 ? (size_t)n + 1 : 1, '\0');
    if (n > 0) vsnprintf(buf.data(), buf.size(), fmt, ap);
    va_end(ap);
    const char* text = buf.data();
    const char* end = text + (n > 0 ? n : 0);
    if (!textHasCjk(text, end)) {
        ImGui::TextWrapped("%s", text); // exactly as before
        return;
    }
    // TextWrapped's width: to the wrap position pushed, else the content region's edge.
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float width = ImGui::CalcWrapWidthForPos(w->DC.CursorPos, w->DC.TextWrapPos < 0.0f ? 0.0f : w->DC.TextWrapPos);
    std::string lines = textJoinLines(text, end, lineCut(width));
    ImGui::TextUnformatted(lines.data(), lines.data() + lines.size()); // one item, TextWrapped's line spacing
}

void wrappedPath(const char* path) {
    if (path == nullptr) return;
    const char* end = path + strlen(path);
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float width = w != nullptr ? ImGui::CalcWrapWidthForPos(w->DC.CursorPos, w->DC.TextWrapPos < 0.0f ? 0.0f : w->DC.TextWrapPos)
                               : 0.0f;
    if (width <= 0.0f) {
        ImGui::TextUnformatted(path, end);
        return;
    }
    std::string lines = textJoinLines(path, end, [width, font = ImGui::GetFont()](const char* p, const char* lineEnd) {
        return textWrapPathCut(p, lineEnd, width, glyphAdvance, font);
    });
    ImGui::TextUnformatted(lines.data(), lines.data() + lines.size());
}

// ---- ui.h ----------------------------------------------------------------------------------

// The clock, audio and the saved game belong to photo.c. Leave the
// settings menu's page, opening animation and save-on-close out of this.
extern "C" int uiPhotoBegin(int kind) {
    if (st.open || !presentWindow() || !begin() || !st.vkReady) return 0;
    st.photo = true;
    st.rendered = false;
    st.photoCursor = SDL_CursorVisible();
    st.photoRefresh = false;
    if (!skin::native() && skin::init()) st.unit = 0;
    initializeOpen();
    updateScale(presentWindow());
    resumeScript();
    sfx::opened();
    ImGui::SetNavCursorVisible(false);
    feedButtons(true); // what opened the photo is no press in it
    photo::begin(kind, SDL_GetTicksNS());
    return 1;
}

extern "C" int uiPhotoFrame(void) {
    runScript(false, st.frames);
    if (st.closing || !presentWindow() || !st.vkReady) return PHOTO_END;
    if (st.suspendWanted) {
        PauseMemory memory;
        suspend(&memory);
        memory.resume();
        if (quitRequested() || st.closing || !presentWindow() || !st.vkReady) return PHOTO_END;
        st.photoRefresh = true;
    }
    frame(presentWindow());
    st.frames++;
    // Keep this draw list for the next presentation, including a new
    // picture drawn by the game. Script shots name this frame exactly.
    if (st.shot) {
        gpuPresentMenu(st.shot);
        st.shot = nullptr;
    }
    st.photoRefresh = false;
    return st.photoStep;
}

extern "C" void uiPhotoEnd(void) {
    if (!st.photo) return;
    st.rendered = false;
    st.shot = nullptr;
    closeInput(st.photoCursor);
    finishClose();
    // A window close or an abandoned picture can leave a press queued
    // without a frame to consume it. The next screen starts with a clean slate.
    ImGui::ClearActiveID();
    ImGui::GetIO().ClearEventsQueue();
    ImGui::GetIO().ClearInputKeys();
    ImGui::GetIO().ClearInputMouse();
    st.photo = false;
}

extern "C" void uiRequestToggle(void) {
    if (st.open && capturing()) {
        return; /* ignore the menu shortcut while binding a gamepad button */
    }
    if (st.open) {
        st.closing = true;
    } else {
        st.want = true;
    }
}

extern "C" void uiRequestBacklog(void) {
    if (st.open) {
        if (st.backlog) st.closing = true; /* its key again: closed */
        return;
    }
    st.wantBacklog = true;
}

extern "C" void uiRequestSecondText(void) {
    if (!st.open) st.wantSecond = true;
}

extern "C" int uiTextSwapBlocked(void) {
    return st.open || nextOpening() != Opening::None;
}

extern "C" void uiRequestExtras(const char* viewer) {
    if (st.open || !viewer || !*viewer || netplayBusy()) return;
    openExtrasNext(viewer, true);
}

extern "C" void portRequestExtras(void) {
    st.want = st.wantExtras = true;
}

extern "C" int uiIsOpen(void) {
    return st.open;
}

extern "C" int uiPlayerInput(void) {
    if (touchShown()) return UI_INPUT_TOUCH;
    int pads = 0; // counted: a touch counts as a controller in inputUse
    SDL_free(SDL_GetGamepads(&pads));
    if (pads > 0 && inputUse.family() != LegendFamily::KeyboardMouse) return UI_INPUT_PAD;
    return touchMode() != 0 ? UI_INPUT_TOUCH : UI_INPUT_KEYS;
}

extern "C" int uiEvent(const SDL_Event* e) {
    if (e->type == SDL_EVENT_LOCALE_CHANGED) {
        l10nLocaleChanged();
        return 1;
    }
    noteInput(e, st.open ? (st.photo || skin::menuMouse()) : mouseGameEnabled() != 0);
    lifecycle(e);
    const bool keyEvent = (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) &&
                          e->key.scancode < SDL_SCANCODE_COUNT;
    if (keyEvent) {
        if (!e->key.repeat) {
            keyHeld[e->key.scancode] = e->key.down;
            // A chord and the release of its modifier can arrive in one batch.
            // Remember it before the rewind poll sees just the remaining key.
            if (!st.open && rewindEnabled()) rewindKeyHeld(keyHeld);
        }
        if (!e->key.down) consumedKeyHeld[e->key.scancode] = false;
    }
    // Handle release before any menu or modal can take the event. Releasing
    // Shift first must restore the effects without toggling F12's art packs.
    if (sceneEffectsHidden() &&
        (st.suspendWanted || e->type == SDL_EVENT_WINDOW_FOCUS_LOST || e->type == SDL_EVENT_WINDOW_MINIMIZED ||
         (e->type == SDL_EVENT_KEY_UP && (e->key.scancode == compareKey.key ||
                                         !hotkeyMatches(compareKey, compareKey.key, e->key.mod)))))
        sceneHideEffects(0);
    if (netplayNoticeModal) {
        if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
            SDL_Scancode key = e->key.scancode;
            if (key == SDL_SCANCODE_X || key == SDL_SCANCODE_C || key == SDL_SCANCODE_RETURN ||
                key == SDL_SCANCODE_KP_ENTER || key == SDL_SCANCODE_ESCAPE) netplayNoticeModal = false;
        } else if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (e->gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || e->gbutton.button == SDL_GAMEPAD_BUTTON_EAST)
                netplayNoticeModal = false;
        } else if (e->type == SDL_EVENT_FINGER_UP ||
                   (e->type == SDL_EVENT_MOUSE_BUTTON_UP && e->button.button == SDL_BUTTON_LEFT)) {
            netplayNoticeModal = false;
        }
        return e->type != SDL_EVENT_QUIT &&
               !(e->type >= SDL_EVENT_WINDOW_FIRST && e->type <= SDL_EVENT_WINDOW_LAST);
    }
    if (!st.open) {
        if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && engineThis() == ENGINE_ENHANCED) {
            Hotkey key = parseHotkey(settingsGet("effects_compare_key"), "Shift+F12");
            if (hotkeyMatches(key, e->key.scancode, e->key.mod)) {
                compareKey = key;
                sceneHideEffects(1);
                return 1;
            }
        }
        // Keys and buttons let go while the game runs: ImGui must not find
        // them still down when the menu opens again.
        if (st.ready && (e->type == SDL_EVENT_KEY_UP || e->type == SDL_EVENT_MOUSE_BUTTON_UP)) {
            ImGui_ImplSDL3_ProcessEvent(e);
        }
        return 0;
    }
    // F1 can share this batch with a display hotkey. Keep it out of the game
    // and keep repeats of any swallowed key out of the next menu.
    const bool closing = st.closing && !st.setup && !st.backlog && !st.second && !st.ask;
    if (closing && keyEvent && e->key.down) {
        consumedKeyHeld[e->key.scancode] = true;
        return 1;
    }
    if (!closing && capturing() && captureEvent(e)) {
        // ImGui saw the press that opened Bind and still needs its release.
        if (e->type == SDL_EVENT_KEY_UP) feedMenuKey(e);
        if (keyEvent && e->key.down && !e->key.repeat) consumedKeyHeld[e->key.scancode] = true;
        if (!capturing()) st.bindClosed = true;
        return 1;
    }
    if (keyEvent && e->key.repeat && (st.photo || consumedKeyHeld[e->key.scancode])) return 1;
    // The touch pad drawn over the menu (frame()): a finger on one of its
    // controls is the pad's, with its mouse, and moves about as a controller
    // does (buttonHeld); the other touches tap and drag the menu.
    if (!st.photo && !st.askState && touchMenuEvent(e)) {
        return 1;
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (e->key.scancode == SDL_SCANCODE_F1) {
            if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
                if (st.preGameSettings) {
                    st.preGameSettings = false;
                    st.reading = false;
                    st.section = st.setupSection;
                    st.opened = st.wizard;
                    st.focusSections = !st.wizard;
                    if (st.wizard) st.enterContent = true;
                    else st.initialEntry = SETUP_SECTIONS;
                } else {
                    st.closing = true;
                }
            }
            return 1;
        }
        // The display hotkeys and Alt+Enter work in the menu too (pad.c), except while a save-state
        // confirmation modal owns input (avoid F7/F8/F9 hotkeys behind the prompt).
        if (!st.askState &&
            ((e->key.scancode >= SDL_SCANCODE_F2 && e->key.scancode <= SDL_SCANCODE_F12) ||
             ((e->key.scancode == SDL_SCANCODE_RETURN || e->key.scancode == SDL_SCANCODE_KP_ENTER) &&
              (e->key.mod & SDL_KMOD_ALT)))) {
            if (st.photo && e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat &&
                ((e->key.scancode >= SDL_SCANCODE_F3 && e->key.scancode <= SDL_SCANCODE_F6 &&
                  !(e->key.scancode == SDL_SCANCODE_F4 && (e->key.mod & SDL_KMOD_SHIFT))) ||
                 e->key.scancode == SDL_SCANCODE_RETURN || e->key.scancode == SDL_SCANCODE_KP_ENTER))
                st.photoRefresh = true;
            return 0;
        }
        feedMenuKey(e);
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.which == SDL_TOUCH_MOUSEID && e->button.button == SDL_BUTTON_LEFT)
            st.touch = {e->button.windowID, 0, true};
        if (!uiPointer::emulated(e->button.which) && canAskMouse()) {
            st.mouseAsk = true;
            st.mouse = ImVec2(e->button.x * st.pixelsPerUnit, e->button.y * st.pixelsPerUnit);
            st.emulatedMouse = false;
            ImGui::GetIO().AddMousePosEvent(st.mouse.x, st.mouse.y);
            return 1;
        }
        uiPointer::processEvent(*e, st.pixelsPerUnit, st.mouse, st.emulatedMouse, st.photo || skin::menuMouse() || st.mouseAskOpen);
        return 1;
    case SDL_EVENT_MOUSE_WHEEL:
        if (!uiPointer::emulated(e->wheel.which) && (e->wheel.x != 0.0f || e->wheel.y != 0.0f) && canAskMouse()) {
            st.mouseAsk = true;
            st.mouse = ImVec2(e->wheel.mouse_x * st.pixelsPerUnit, e->wheel.mouse_y * st.pixelsPerUnit);
            st.emulatedMouse = false;
            ImGui::GetIO().AddMousePosEvent(st.mouse.x, st.mouse.y);
            return 1;
        }
        uiPointer::processEvent(*e, st.pixelsPerUnit, st.mouse, st.emulatedMouse, st.photo || skin::menuMouse() || st.mouseAskOpen);
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        uiPointer::processEvent(*e, st.pixelsPerUnit, st.mouse, st.emulatedMouse,
                                st.photo || skin::menuMouse() || st.mouseAsk || st.mouseAskOpen);
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        uiPointer::processEvent(*e, st.pixelsPerUnit, st.mouse, st.emulatedMouse, st.photo || skin::menuMouse() || st.mouseAskOpen);
        return 1;
    case SDL_EVENT_FINGER_MOTION: {
        if (st.photo || (st.touch.scrollbar && e->tfinger.fingerID == st.touch.finger)) return 1;
        // A finger dragged up or down scrolls what it is on, as a wheel
        // (SDL makes the finger a mouse too: taps are clicks).
        int w = 0, h = 0;
        SDL_Window* win = SDL_GetWindowFromID(e->tfinger.windowID);
        if (win != NULL && SDL_GetWindowSizeInPixels(win, &w, &h) && h > 0) {
            ImGui::GetIO().AddMouseWheelEvent(0, e->tfinger.dy * h / (40 * scale()));
        }
        return 1;
    }
    case SDL_EVENT_FINGER_DOWN:
        if (st.touch.awaitingFinger) {
            st.touch.finger = e->tfinger.fingerID;
            st.touch.awaitingFinger = false;
        }
        return 1;
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        if (e->tfinger.fingerID == st.touch.finger) {
            if (e->type == SDL_EVENT_FINGER_CANCELED) cancelMenuTouch();
            else st.touch = {};
        }
        return 1;
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        ImGui_ImplSDL3_ProcessEvent(e);
        return 1;
    default:
        // Window, focus and device events: ImGui sees them, and so does pad.c.
        ImGui_ImplSDL3_ProcessEvent(e);
        return 0;
    }
}

uint64_t titlecard::nowMs() { return SDL_GetTicks(); }

extern "C" int uiVBlank(void) {
    // Post outside uiRecord so even an unchanged, held picture can start a title.
    static const std::string testTitle = [] {
        const char* text = envText("XG_TITLE_CARD_TEST");
        return text ? text : "";
    }();
    if (!testTitle.empty() && !titleCardShown()) titleCardShow(testTitle.c_str(), 2500);
    if (!st.scriptLoaded) {
        st.scriptLoaded = true;
        loadScript();
    }
    if (st.stepCount > 0) {
        runScript(true, hwVSyncCount());
    }
    if (st.suspendWanted) {
        suspend(nullptr);
    }
    static const bool suspendLog = getenv("XG_UI_SUSPEND_LOG") != nullptr;
    if (suspendLog) {
        // XG_UI_SUSPEND_LOG: the real time between the vblanks after a
        // resume (the pace goes on: no burst of catching up), and after a
        // second without vblanks and without an event (the system slept, a
        // debugger stopped it: hw.c skips its clock ahead then).
        uint64_t now = SDL_GetTicksNS();
        if (st.lastVBlankNs != 0 && now - st.lastVBlankNs > 1000000000ull && st.resumeLog == 0) {
            fprintf(stderr, "ui: no vblank for %.2f s without an event (vblank %u)\n",
                    (double)(now - st.lastVBlankNs) * 1e-9, hwVSyncCount());
            st.resumeLog = 30;
        } else if (st.resumeLog > 0 && st.lastVBlankNs != 0) {
            fprintf(stderr, "ui: after resume: vblank %u %.2f ms\n", hwVSyncCount(),
                    (double)(now - st.lastVBlankNs) * 1e-6);
            st.resumeLog--;
        }
        st.lastVBlankNs = now;
    }
    // A trust, damaged-signature or other-engine restart prompt for a save state load (savestate.h).
    if (XG_STATE_HAVE(statePromptPending) && statePromptPending(nullptr)) {
        if (!netplayActive() && begin()) {
            st.ask = st.askState = true;
            run();
            st.ask = st.askState = false;
            st.want = false;
            if (statePromptPending(nullptr) && XG_STATE_HAVE(statePromptDecide)) statePromptDecide(0, 0);
            return 1;
        }
        if (XG_STATE_HAVE(statePromptDecide)) statePromptDecide(0, 0);
    }
    // The game waits for the other disc and none was found (cd/swap.c): the question, once a
    // wait. Not in a run nobody watches, nor online (the other player's game would wait too).
    if (!st.want && !st.wantBacklog && !st.wantSecond && cdSwapTakeMissing() && cdSetupInteractive() && !netplayActive() && begin()) {
        st.ask = st.askDisc = true;
        run();
        st.ask = st.askDisc = false;
        st.want = false;
        return 1;
    }
    const Opening opening = nextOpening();
    if (opening == Opening::None) return 0;
    bool second = opening == Opening::Second;
    if (second && !secondTextSettled()) return 0; // the press waits for the screen
    st.want = st.wantBacklog = st.wantSecond = false;
    if (!begin()) {
        return 0;
    }
    if (second) {
        st.padInput = padMenuInput(false); // padHeld's: read only while something is open
        hwPause(1); // reading the screen and the discs takes its time, and none of the game's
        spuOutputPause(1);
        if (!secondTextBegin()) {
            spuOutputPause(0);
            hwPause(0);
            return 0;
        }
    }
    st.backlog = opening == Opening::Backlog;
    st.second = second;
    run();
    st.backlog = st.second = false;
    return 1;
}

extern "C" int uiDiscSetup(const char* region, int flags, char* chosen, unsigned long size) {
    if (!begin()) return 0;
    achievementsBeginSetup();
    if (!st.scriptLoaded) { st.scriptLoaded = true; loadScript(); }
    bool startup = (flags & UI_SETUP_STARTUP) != 0;
    discSetupOpened(region, (flags & UI_SETUP_NO_DISC) != 0, startup);
    st.setup = true;
    st.startupMenu = startup;
    st.wizard = !startup;
    st.setupSection = startup ? SETUP_PRESETS : (st.wizard ? 0 : (flags & UI_SETUP_BIOS) ? SETUP_BIOS : SETUP_DISCS);
    st.initialEntry = startup ? (int)SETUP_SECTIONS + 1 : -1; // startup: cursor ready on Start
    run();
    st.setup = false;
    st.startupMenu = false;
    st.wizard = false;
    st.preGameSettings = false;
    st.initialEntry = -1;
    st.want = false;
    if (discSetupAccepted() && chosen != nullptr && size > 0) {
        snprintf(chosen, size, "%s", discSetupChosen());
    }
    return discSetupAccepted();
}

extern "C" int uiDiscSetupReleaseSwitch(char* folder, unsigned long size) {
    return discSetupReleaseSwitch(folder, size) ? 1 : 0;
}

extern "C" int uiAskCrash(void) {
#ifdef __ANDROID__
    return 0; // the app itself tells of a crash (CrashReportActivity.java)
#else
    if (!crashQuestionWanted() || !begin()) return 0;
    if (!st.scriptLoaded) { st.scriptLoaded = true; loadScript(); }
    st.ask = st.askCrash = true;
    run();
    st.ask = st.askCrash = false;
    st.want = false;
    return 1;
#endif
}

#ifdef XG_UPDATER
extern "C" void uiAskUpdates(void) {
    if (!begin()) return;
    if (!st.scriptLoaded) { st.scriptLoaded = true; loadScript(); }
    st.ask = true;
    run();
    st.ask = false;
    st.want = false;
}
#endif

extern "C" void uiVulkanReady(const UiVulkan* dev) {
    st.dev = *dev;
    st.haveDevice = true;
    sectionsVulkan(dev->physical, dev->getInstanceProcAddr, dev->instance);
    // In every run's log, so that one a player adds to a bug report says what it ran on.
    char system[1024];
    sysinfoLine(system, sizeof(system));
    fprintf(stderr, "ui: system: %s\n", system);
}

// The overlay's pipeline for a target of format f: the first target's, or a
// swapchain of another format.
static void ensurePipeline(VkFormat f) {
    if (f == st.pipelineFormat) return;
    if (st.pipelineFormat != VK_FORMAT_UNDEFINED) {
        PFN_vkDeviceWaitIdle waitIdle = (PFN_vkDeviceWaitIdle)loadVk("vkDeviceWaitIdle", &st.dev);
        waitIdle((VkDevice)st.dev.device);
    }
    ImGui_ImplVulkan_PipelineInfo pi = {};
    pi.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    pi.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    pi.PipelineRenderingCreateInfo.pColorAttachmentFormats = &f;
    ImGui_ImplVulkan_CreateMainPipeline(&pi);
    st.pipelineFormat = f;
}

// Before the game starts (main.c), where the touch pad or a notice
// (drawNotice) can show over it: the menu's look read from the disc, ImGui's device objects and the overlay's
// pipeline made, and the font atlas uploaded, all while the GPU is idle.
// Left to the pad's first picture they cost that vblank 33-48 ms on the
// Pixel (a Gear battle's start), most of it the atlas's upload, which waits
// for the queue to go idle (imgui_impl_vulkan.cpp UpdateTexture) behind the
// picture being drawn (xg-mrj.3.25).
extern "C" void uiPrepare(void) {
    if (touchMode() == 0 && SDL_getenv("XG_HEADLESS") != nullptr) return; // also the notices' (drawNotice)
    Uint64 from = SDL_GetTicksNS();
    if (!begin()) return;
    noticeOwned = st.vkReady && skin::native(); // from the first picture on (uiRecord), the start's notices too
    presentNoticeDrawer(noticeOwned);
    int format = gpuPresentFormat();
    if (format != 0) ensurePipeline((VkFormat)format);
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(presentWindow(), &w, &h);
    if (w > 0 && h > 0) {
        // A frame with nothing in it: what ImGui's first frame makes (the atlas).
        ImGui_ImplVulkan_NewFrame();
        gameStackForJava(ImGui_ImplSDL3_NewFrame); // (its cursor calls: pointer.h)
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(float(w), float(h));
        io.DisplayFramebufferScale = ImVec2(1, 1);
        ImGui::NewFrame();
        ImGui::Render();
        for (ImTextureData* tex : ImGui::GetPlatformIO().Textures)
            if (tex->Status != ImTextureStatus_OK) ImGui_ImplVulkan_UpdateTexture(tex);
    }
    fprintf(stderr, "ui: ready before the game (the touch pad, notices): %.1f ms\n", (double)(SDL_GetTicksNS() - from) * 1e-6);
}

extern "C" void uiNetplayNotice(const char* text, int wait) {
    if (text == nullptr) {
        netplayNotice.clear();
        return;
    }
    if (SDL_getenv("XG_HEADLESS") != nullptr || presentWindow() == nullptr) return;
    netplayNotice = tr(text);
    netplayNoticeUntil = SDL_GetTicks() + 2000;
    if (!wait || !begin()) return;
    netplayNoticeModal = true;
    while (netplayNoticeModal) {
        gpuPresentMenu(nullptr);
        hwPausedFrame();
        padPumpEvents();
        SDL_Delay(16);
    }
    netplayNotice.clear();
}

static void drawNetplayNotice(ImDrawList* dl, int w, int h) {
    float oldUnit = skin::unit();
    float unit = float(skin::unitFor(w, h));
    skin::setUnit(unit);
    ImFont* font = skin::dialogueFont();
    if (font == nullptr) font = ImGui::GetFont();
    float size = 14 * unit;
    float wrap = std::max(1.0f, std::min(264 * unit, w * 0.8f - 24 * unit));
    ImVec2 content = font->CalcTextSizeA(size, FLT_MAX, wrap, netplayNotice.c_str());
    const char* ok = tr("OK");
    ImVec2 confirm = font->CalcTextSizeA(size, FLT_MAX, 0, ok);
    // On the game's pixel grid: whole game pixels across and down, from a whole
    // window pixel, so the frame's pieces meet where the menu's do.
    float boxW = ceilf((std::max(content.x, confirm.x) + 24 * unit) / unit) * unit;
    float boxH = ceilf((content.y + (netplayNoticeModal ? 25 : 14) * unit) / unit) * unit;
    ImVec2 min(floorf((w - boxW) * 0.5f), floorf((h - boxH) * 0.5f));
    // Over the game no menu frame has run skin::beginFrame, so the overlay
    // samples linearly: each frame piece's edge would blend in its neighbours
    // in the atlas (seams where the pieces meet, dots at the corners). Texel
    // for texel as the menu draws it, then back for what follows.
    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (pio.DrawCallback_SetSamplerNearest != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
    skin::box(dl, min, ImVec2(min.x + boxW, min.y + boxH));
    dl->AddText(font, size, ImVec2(min.x + 12 * unit, min.y + 7 * unit),
                IM_COL32_WHITE, netplayNotice.c_str(), nullptr, wrap);
    if (netplayNoticeModal) {
        dl->AddText(font, size, ImVec2(floorf((w - confirm.x) * 0.5f), min.y + content.y + 10 * unit),
                    IM_COL32(226, 184, 255, 255), ok);
    }
    if (pio.DrawCallback_SetSamplerLinear != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
    skin::setUnit(oldUnit);
}

static void drawGauntletClock(ImDrawList* dl, int w, int h, unsigned elapsed, unsigned best,
                              const TouchControl* controls, int count) {
    ImFont* font = skin::dialogueFont();
    if (font == nullptr) return;
    int unit = skin::unitFor(w, h);
    float size = float(gauntletClockSize(unit));
    char time[32], line[192];
    gauntletTimeText(elapsed, time, sizeof time);
    int width = int(ceilf(font->CalcTextSizeA(size, FLT_MAX, 0, time).x));
    int fullWidth = 0;
    if (best) {
        char record[32], label[128];
        snprintf(label, sizeof label, tr("Best %s"), gauntletTimeText(best, record, sizeof record));
        snprintf(line, sizeof line, "%s   %s", time, label);
        fullWidth = int(ceilf(font->CalcTextSizeA(size, FLT_MAX, 0, line).x));
    }
    GauntletClockLayout at = gauntletClockPlace(w, h, unit, width, fullWidth, controls, count);
    if (at.x < 0) return;
    const char* text = at.best ? line : time;
    // One font pixel of outline. Sample whole texels, as for a notice.
    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (pio.DrawCallback_SetSamplerNearest != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
    float pixel = size / 14;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            if (x || y) dl->AddText(font, size, ImVec2(at.x + x * pixel, at.y + y * pixel), IM_COL32_BLACK, text);
        }
    }
    dl->AddText(font, size, ImVec2(float(at.x), float(at.y)), IM_COL32_WHITE, text);
    if (pio.DrawCallback_SetSamplerLinear != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
}

static bool placeMinigameMark(MinigameMark& mark, int rect[4]) {
    float dx, dy, x, y, x0, y0, x1, y1;
    if (!minigameMarkGet(&dx, &dy) || !presentDisplayToWindow(dx, dy, &x, &y) || !presentPictureRect(rect))
        return false;
    // Measure one game pixel near the origin even when the head is far off screen.
    if (!presentDisplayToWindow(0, 0, &x0, &y0) || !presentDisplayToWindow(1, 1, &x1, &y1)) return false;
    mark = minigameMarkPlace(x, y, x1 - x0, y1 - y0, rect);
    return true;
}

static void drawMinigameMark(ImDrawList* dl, const MinigameMark& m, const int rect[4]) {
    // A dark triangle with a light inset keeps the outline inside the six pixels.
    ImVec2 left(m.left.x, m.left.y), right(m.right.x, m.right.y), tip(m.tip.x, m.tip.y);
    ImVec2 center(tip.x, (left.y + right.y + tip.y) / 3);
    auto inset = [center](ImVec2 p) { return ImLerp(center, p, 0.6f); };
    dl->PushClipRect(ImVec2(rect[0], rect[1]), ImVec2(rect[0] + rect[2], rect[1] + rect[3]), true);
    dl->AddTriangleFilled(left, right, tip, IM_COL32(24, 20, 36, 255));
    dl->AddTriangleFilled(inset(left), inset(right), inset(tip), IM_COL32(255, 248, 194, 255));
    dl->PopClipRect();
}

extern "C" void uiRecord(void* cmd, int w, int h, int format, const int* picture) {
    const bool notice = !netplayNotice.empty() && (netplayNoticeModal || SDL_GetTicks() < netplayNoticeUntil);
    // The notices are ours while the game's look is here: present.c leaves
    // its bitmap line out of the pictures after this one (the picture where
    // they change hands shows the bitmap alone, never both). Not ready yet
    // (uiPrepare skipped): made ready for the next, once.
    static bool tried;
    if (!st.ready && !tried && SDL_getenv("XG_HEADLESS") == nullptr &&
        (presentNoticeGet(nullptr) || titleCardShown() || achievementsOverlayActive())) {
        tried = true;
        begin();
    }
    bool owned = noticeOwned;
    noticeOwned = st.ready && st.vkReady && skin::native();
    presentNoticeDrawer(noticeOwned);
    PresentNotice shown;
    const bool overGame = !st.open || notice; // else the menu's frame has it, or the extras hide it
    const bool gameNotice = owned && noticeOwned && overGame && presentNoticeGet(&shown);
    int rect[4];
    const bool card = titlecard::ready(st.open, picture != nullptr) && presentPictureRect(rect);
    const bool achOverlay = achievementsOverlayReady(st.open);
    if (overGame) {
        // Over the game: a movie's captions, Perfect Works' movie subtitles (pwsubs.cpp), the touch pad
        // (touchpad.cpp), a minigame mark, the gauntlet timer, a notice, a title, or achievement notices/indicators.
        const char* text = picture ? regionalSubtitle() : nullptr;
        bool pad = touchShown() != 0;
        bool pwSubs = pwSubsShown(picture);
        MinigameMark triangle{};
        const bool mark = !st.open && placeMinigameMark(triangle, rect);
        unsigned elapsed, best;
        const bool timer = pcGauntletClock(&elapsed, &best) != 0;
        if ((!text && !pad && !mark && !notice && !pwSubs && !gameNotice && !timer && !card && !achOverlay) || !begin()) return;
        if (!skin::native()) text = nullptr;
        // Zoom may put the movie's edges outside the presentation target.
        // Captions belong to the visible picture, including after a resize.
        ImVec2 visibleMin, visibleMax;
        float visibleWidth = 0, visibleHeight = 0;
        if (text) {
            visibleMin = ImVec2(float(std::max(0,picture[0])), float(std::max(0,picture[1])));
            visibleMax = ImVec2(float(std::min(w,picture[0]+picture[2])), float(std::min(h,picture[1]+picture[3])));
            visibleWidth=visibleMax.x-visibleMin.x, visibleHeight=visibleMax.y-visibleMin.y;
            if (visibleWidth<16 || visibleHeight<24) text = nullptr;
        }
        if (!text && !pad && !mark && !notice && !pwSubs && !gameNotice && !timer && !card && !achOverlay) return;
        skin::refreshArt();
        ImGui_ImplVulkan_NewFrame();
        gameStackForJava(ImGui_ImplSDL3_NewFrame); // (its cursor calls: pointer.h)
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(float(w), float(h));
        io.DisplayFramebufferScale = ImVec2(1, 1);
        ImGui::NewFrame();
        ImDrawList* overlay=ImGui::GetForegroundDrawList();
        if (pwSubs) pwSubsDraw(overlay, picture);
        if (text) skin::caption(overlay, text, visibleMin, visibleMax);
        if (mark) drawMinigameMark(overlay, triangle, rect);
        if (pad) touchpadDraw(overlay, float(w), float(h));
        TouchControl controls[32];
        int count = pad && (timer || card || achOverlay) ? touchControls(controls, IM_COUNTOF(controls), float(w), float(h)) : 0;
        if (timer) drawGauntletClock(overlay, w, h, elapsed, best, controls, count);
        if (notice) drawNetplayNotice(overlay, w, h);
        int below = gameNotice ? drawNotice(overlay, w, h, shown) : presentPanelBottom();
        if (card) {
            static const int look = envIntClamp(envInt("XG_TITLE_CARD_LOOK", 1), 1, 3);
            titlecard::draw(overlay, look, rect, skin::unitFor(w, h), below, controls, count);
        }
        if (achOverlay) {
            int achRect[4] = {0, 0, w, h};
            if (!presentPictureRect(achRect)) {
                achRect[0] = 0;
                achRect[1] = 0;
                achRect[2] = w;
                achRect[3] = h;
            }
            achievementsOverlayDraw(overlay, w, h, achRect, below, controls, count);
        }
        ImGui::Render();
    } else if (!st.rendered || !st.vkReady) {
        presentNoticeHidden(); // the extras' picture
        return;
    }
    ImDrawData* dd = ImGui::GetDrawData();
    if (dd == NULL || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0) {
        return;
    }
    ensurePipeline((VkFormat)format);
    // The game's picture darkened as its own menu darkens it: 0x80 of 0xFF
    // off each channel of its 5-bit colours (16 of 31: 132 of 255 in 8 bits).
    if (st.open && !st.photo && !st.look && !st.second) dim::record((VkCommandBuffer)cmd, w, h, (VkFormat)format, 132.0f / 255.0f);
    // Drawn to the target's size whatever the window's is now.
    dd->FramebufferScale = ImVec2(w / dd->DisplaySize.x, h / dd->DisplaySize.y);
    ImGui_ImplVulkan_RenderDrawData(dd, (VkCommandBuffer)cmd);
}

// photoTake draws the picture inside a frame of the panel, a larger one after it. Neither takes part in that
// frame: a list and draw data of its own, and the letters of its size uploaded here.
extern "C" void uiRecordPicture(void* cmd, int w, int h, int format) {
    if (!st.photo || !st.vkReady || !photo::frameShown()) return;
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (pictureList == nullptr) pictureList = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
    ImDrawList* list = pictureList;
    // New letters can move them all to a larger texture, which a list follows only inside a frame: then once more,
    // with every letter there.
    for (int pass = 0; pass < 2; pass++) {
        const ImTextureData* letters = atlas->TexData;
        list->_ResetForNewFrame();
        list->PushTexture(atlas->TexRef);
        list->PushClipRect(ImVec2(0, 0), ImVec2(float(w), float(h)), false);
        list->AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest, nullptr);
        photo::framePicture(list, ImVec2(float(w), float(h)));
        list->PopClipRect();
        list->PopTexture();
        if (atlas->TexData == letters) break;
    }
    for (ImTextureData* tex : atlas->TexList)
        if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates)
            ImGui_ImplVulkan_UpdateTexture(tex);
    ensurePipeline((VkFormat)format);
    ImDrawData data;
    data.Valid = true;
    data.DisplaySize = ImVec2(float(w), float(h));
    data.FramebufferScale = ImVec2(1, 1);
    data.OwnerViewport = ImGui::GetMainViewport();
    data.AddDrawList(list);
    ImGui_ImplVulkan_RenderDrawData(&data, (VkCommandBuffer)cmd);
}

extern "C" void uiVulkanShutdown(void) {
    for (ImDrawList* list : projectedLists) IM_DELETE(list);
    projectedLists.clear();
    if (pictureList != nullptr) IM_DELETE(pictureList);
    pictureList = nullptr;
    if (touchPadList != nullptr) IM_DELETE(touchPadList); // registered with the context's shared data
    touchPadList = nullptr;
    if (noticeList != nullptr) IM_DELETE(noticeList);
    noticeList = nullptr;
    noticeOwned = false;
    presentNoticeDrawer(0);
    dim::shutdown();
    if (st.vkReady) {
        menu::refreshTextureList(ImGui::GetCurrentContext());
        ImGui_ImplVulkan_Shutdown();
        st.vkReady = false;
    }
    achievementsVulkanShutdown();
    st.haveDevice = false;
}
