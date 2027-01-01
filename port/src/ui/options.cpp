// The settings menu's rows, groups, search, changed markers and presets
// (options.h).

#include <SDL3/SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <set>
#include <array>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "wrapped.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "cd/cd.h"
#include "cd/regional.h"
#include "gpu/gpu.h"
#include "gpu/budget.h"
#include "gpu/interpolation.h"
#include "gpu/moviepack.h"
#include "gpu/portrait_pack.h"
#include "gpu/shaderchain.h"
#include "pc_wide.h"
#include "spu/output.h"
#include "system/achievements.h"
#include "system/engine.h"
#include "system/gameplay.h"
#include "system/hw.h"
#include "system/minigame.h"
#include "system/mouse.h"
#include "system/ps1time.h"
#include "system/pad.h"
#include "system/photo.h"
#include "system/rewind.h"
#include "system/statepad.h"
#include "system/rumble.h"
#include "system/secondscreen.h"
#include "system/settings.h"
#include "system/speedup.h"
#include "system/touch.h"
#include "system/battlespeed.h"
#include "system/fieldspeed.h"
#include "system/backlog.h"
#include "system/gametext.h"
#include "system/perfectworks.h"
#include "update/update_check.h"
int diagnosticsOverlay(void); /* port/src/ui/diagnostics.cpp: the performance overlay (perf_overlay) */
void diagnosticsSetOverlay(int on);
int pcFreeCameraEnabled(void); /* port/src/system/freecam.c */
void pcFreeCameraSet(int on);
int pcBattleCameraMode(void); /* port/src/system/battlecam.c */
void pcBattleCameraSetMode(int mode);
int pcFreeCameraWallTransparency(void);
void pcFreeCameraSetWallTransparency(int on);
int pcFirstPersonEnabled(void);
void pcFirstPersonSet(int on);
int pcFirstPersonNavigation(void);
void pcFirstPersonNavigationSet(int on);
int gvkDeviceIntegrated(void); /* port/src/gpu/vk.c: Auto's GPU budget is 8 ms by default there */
int gvkDeviceDiscrete(void);
}

namespace menu {
namespace opt {
// The names' labels and values (the table keeps pointers into them; nameLabelsRefresh writes them in place once
// the spellings are read off the discs).
static std::vector<std::array<char, 72>>* nameLabelBuffers;
static std::vector<std::array<std::array<char, 96>, 3>>* nameValueBuffers; // Disc, English, Japanese

const char* const sceneMsaaNames[3] = {N_("Off"), "2x", "4x"};
const char* const anisotropyNames[4] = {N_("Off"), "2x", "4x", "8x"};
const int anisotropyLevels[4] = {0, 2, 4, 8};
const char* const sceneScaleNames[13] = {N_("Match Resolution"), "1x", "2x", "3x", "4x", "5x", "6x",
                                         "7x", "8x", "9x", "10x", "11x", "12x"};
const char* const aspectShapes[7] = {"4:3tv", "4:3fill", "1:1", "16:9", "16:10", "21:9", "32:9"};
const char* const aspectNames[7] = {N_("4:3 TV"),     N_("4:3 fill"),  N_("1:1 square pixels"), N_("16:9 wide"),
                                    N_("16:10 wide"), N_("21:9 wide"), N_("32:9 wide")};
const char* const aspectHints[7] = {
    N_("The picture as a TV showed it: the 4:3 frame, Xenogears' 216 lines at their size and place."),
    N_("The picture stretched to fill 4:3 (its 216 lines drawn 11% taller)."),
    N_("Each PS1 pixel square: 320x216 is 1.48:1."),
    N_("Widescreen: more of the scene at the sides. Movies stay 4:3."),
    N_("Widescreen: more of the scene at the sides. Movies stay 4:3."),
    N_("Widescreen: more of the scene at the sides. Movies stay 4:3."),
    N_("Widescreen: more of the scene at the sides. Movies stay 4:3."),
};

namespace {

// ---- the settings the menu knows ------------------------------------------------------

// A setting: its row's label, badges and description; how to read it, change it (through its
// module, so it applies as the menu's own control would) and its default; its values' names (the
// row's drop-down, the presets' confirmation). Integer-valued (get/set/def, an argument for the
// ones that come in families: a texture kind, an enemy stat), or text-valued. An entry that is not
// tracked is a key a row shows that is no setting to compare or reset (a file or folder chosen, a
// hotkey, the window's size): the table names it so that every row's keys are its.
struct Spec {
    std::string key;
    const char* label = nullptr; // N_(): the row's label, and the setting's name in a preset's confirmation
    const char* title = nullptr; // N_(): that name instead, where the label leans on its section
    const char* brief = nullptr; // short message box text, with full instructions in Help and Search
    std::vector<const char*> about; // N_(): the row's description, a line each (specRow)
    const char* const* hints = nullptr; // N_(): a line more for each value (names' order), after about
    int flags = 0;                // RESTART, ENHANCED: what the row's description says first
    const char* also = nullptr;   // further keys its row shows (a hotkey of its own), separated by spaces
    int arg = 0;
    int (*get)(int) = nullptr;
    void (*set)(int, int) = nullptr;
    int (*def)(int) = nullptr;
    int defValue = 0;
    const char* const* names = nullptr; // a name for each of values (or for 0..count-1)
    const int* values = nullptr;
    int count = 0;
    const char* unit = ""; // numbers without names: "%", " ms"
    const char* (*getText)() = nullptr;
    void (*setText)(const char*) = nullptr;
    const char* defText = "";
    const char* const* texts = nullptr; // a text-valued setting's values that have names (names, count)
    // What players call it, or the trouble it is about ("lag, input lag"), where its name and description
    // say it otherwise: English, never shown, for Search alone. Only what the setting really does.
    const char* searched = nullptr;
    bool tracked = true;  // a setting with a default (else only named: no marker, no reset, no preset)
    bool mine = true; // kept by "Save my current setup" (not a device's own)
    bool resetAll = true; // restored by "Reset all to defaults" (resetAllChanges says what it leaves)
    // Its row shows in Simple settings too: a setting most players change, or one that turns an
    // optional enhancement on or off or picks its strength (not its fine-tuning, the machine's
    // timing, diagnostics, files and folders). xg-wnid; docs/F1_MENU_MAP.md.
    bool simple = false;

    Spec& inSimple() {
        simple = true;
        return *this;
    }
    Spec& summarize(const char* text) {
        brief = text;
        return *this;
    }
    Spec& describe(std::initializer_list<const char*> lines) {
        about.assign(lines);
        return *this;
    }
    Spec& badges(int f) {
        flags = f;
        return *this;
    }
    Spec& perValue(const char* const* lines) {
        hints = lines;
        return *this;
    }
    Spec& titled(const char* t) {
        title = t;
        return *this;
    }
    Spec& alsoKeys(const char* keys) {
        also = keys;
        return *this;
    }
    Spec& foundBy(const char* words) {
        searched = words;
        return *this;
    }
    Spec& notInPresets() { // (Reset all still resets it)
        mine = false;
        return *this;
    }
    Spec& rowOnly() { // reset by its row alone: not in My setup, nor reset by Reset all (resetAllChanges)
        mine = false;
        resetAll = false;
        return *this;
    }

    bool text() const { return getText != nullptr; }
    int value() const { return get ? get(arg) : 0; }
    int fallback() const { return def ? def(arg) : defValue; }
    bool isChanged() const {
        if (!tracked) return false;
        if (text()) {
            const char* v = getText();
            return strcmp(v ? v : "", defText) != 0;
        }
        return value() != fallback();
    }
    void restore() const {
        if (!tracked) return;
        if (text()) setText(defText);
        else if (set) set(arg, fallback());
    }
    // The entry of names that `v` is (-1: none).
    int indexOf(int v) const {
        for (int i = 0; names != nullptr && i < count; i++) {
            if ((values ? values[i] : i) == v) return i;
        }
        return -1;
    }
    std::string show(int v) const {
        int i = indexOf(v);
        if (i >= 0) return tr(names[i]);
        char t[48];
        snprintf(t, sizeof t, "%d%s", v, unit);
        return t;
    }
    std::string showText(const char* v) const {
        if (v == nullptr) v = "";
        for (int i = 0; texts != nullptr && i < count; i++) {
            if (strcmp(texts[i], v) == 0) return tr(names[i]);
        }
        return v;
    }
    std::string showNow() const { return text() ? showText(getText()) : show(value()); }
    // The value (or the default) in its row's words, never as it is stored: Custom for a number that is none of
    // the names (listChoice), "" for a text without a name (a path, a shape typed: its page says it, mainValue).
    std::string words(bool byDefault = false) const {
        if (text()) {
            const char* v = byDefault ? defText : getText();
            for (int i = 0; texts != nullptr && i < count; i++) {
                if (strcmp(texts[i], v != nullptr ? v : "") == 0) return tr(names[i]);
            }
            return "";
        }
        int v = byDefault ? fallback() : value();
        // A slider with a unit may also name individual positions (Auto and Off).
        return names != nullptr && !*unit && indexOf(v) < 0 ? tr("Custom") : show(v);
    }
    std::string showDefault() const { return text() ? showText(defText) : show(fallback()); }
};

const char* const offOn[] = {N_("Off"), N_("On")};
const char* const appearanceNames[] = {N_("Original"), N_("Linear"),        N_("Edge"),   N_("Upscaled 2x"),
                                       N_("Upscaled 4x"), N_("Texture pack"), N_("Enhanced text"), N_("Cel 2x"),
                                       N_("Cel 4x"),   N_("Cel 8x")};
const char* const prePixelateNames[4] = {N_("Off"), N_("1x (PS1)"), N_("2x (Hi-Bit)"), N_("4x")};
const char* const preBlurNames[4] = {N_("Nearest (Crisp)"), N_("Bilinear"), N_("Soft blur"), N_("Soft blur (strong)")};
const char* const prePs1ColorNames[3] = {N_("Off"), N_("Subtle"), N_("Authentic (RGB555 + dither)")};
const char* const upscaleNames[] = {N_("Auto"), N_("1x (PS1 resolution)"), N_("2x"), N_("3x"),
                                    N_("4x"), N_("5x"), N_("6x"), N_("7x"), N_("8x"), N_("9x"), N_("10x"),
                                    N_("11x"), N_("12x"), N_("Fit to display")};
static_assert(IM_COUNTOF(upscaleNames) == HIRES_UPSCALE_FIT + 1);
const char* const filterNames[] = {N_("Nearest"), N_("Linear"), N_("Sharp"), N_("Bicubic"), N_("xBR (edges)")};
const char* const movieFilterNames[] = {N_("Same as the filter"), N_("Nearest"), N_("Linear"),
                                        N_("Sharp"), N_("Bicubic"), N_("xBR (edges)")};
const char* const colourNames[] = {N_("True colour"), N_("15-bit"), N_("15-bit fine"), N_("Raw 8-bit")};
const char* const rateNames[] = {N_("Native (59.8 Hz)"), N_("60 Hz"), N_("120 Hz"), N_("144 Hz"), N_("240 Hz")};
const int rateValues[] = {0, 60, 120, 144, 240};
const char* const speedNames[] = {NC_("speed", "Original"), N_("2x"), N_("3x"), N_("4x"), N_("8x"), N_("Instant")};
const char* const holdNames[] = {N_("Off"), N_("2x"), N_("3x"), N_("4x"), N_("5x"),
                                 N_("6x"), N_("7x"), N_("8x"), N_("Instant")};
const int holdValues[] = {0, 2, 3, 4, 5, 6, 7, 8, 1};
const int speedValues[] = {1, 2, 3, 4, 8, 0};
const char* const autoNames[] = {N_("Off"), N_("1 s"), N_("2 s"), N_("3 s"), N_("5 s"), N_("8 s")};
const int autoValues[] = {0, 1, 2, 3, 5, 8};
const char* const budgetNames[] = {"128 MB", "256 MB", "512 MB", "1 GB"};
const int budgetValues[] = {128, 256, 512, 1024};
const char* const gpuMbNames[] = {N_("256 MB"), N_("512 MB"), N_("1 GB"), N_("2 GB"), N_("4 GB")};
const int gpuMbValues[] = {256, 512, 1024, 2048, 4096};

// A yes/no or number key the module reads from settings.ini each time.
int keyInt(const char* key, int def) { return settingsInt(key, def); }

// Every getter in the table reads the setting as it is set, never what is in effect now: the
// changed marker, the presets' comparison and My setup see the player's choice whichever engine
// runs (xg-89ft.27). Where a module's own getter gives what is in effect, the table reads the
// stored value instead: the scene effects' levels (sceneLevelSetting; sceneGlow and the like are
// 0 in the Original engine), Half-resolution large surfaces (hiresCoarseLarge: the Enhanced
// engine only), 60 Hz battles (pcGameplayBattle60: 0 in the Original engine's build), Motion
// smoothing (interpolationSetting: off without Speedup) and the portraits' filters (textureFilter:
// Nearest while a portrait pack draws them, xg-89ft.68). These read settings.ini as their modules
// read it at start.
int storedBool(const char* key, int def) { return settingsBool(key, def) != 0 ? 1 : 0; }
// A texture filter key's value (texture_filter_portrait...) as texture_filter.c reads it.
int storedFilter(int kind) {
    const char* key = textureFilterKey(kind);
    const char* v = key != nullptr ? settingsGet(key) : nullptr;
    if (v != nullptr && SDL_strcasecmp(v, "linear") == 0) return TEXTURE_FILTER_LINEAR;
    if (v != nullptr && SDL_strcasecmp(v, "edge") == 0) return TEXTURE_FILTER_EDGE;
    return TEXTURE_FILTER_NEAREST;
}
void keySet(const char* key, int v) {
    settingsSetInt(key, v);
    settingsSave();
}
// A game text category's source (text_dialogue...) as settings.ini words it (system/gametext.c):
// disc, other, image or pack:<id>.
template <int C>
const char* sourceText() {
    static std::string v;
    int source = gameTextSource(C);
    const char* pack = gameTextPack(C);
    v = source == GT_SOURCE_OTHER   ? "other"
        : source == GT_SOURCE_IMAGE ? "image"
        : source == GT_SOURCE_PACK  ? std::string("pack:") + (pack != nullptr ? pack : "")
                                    : "disc";
    return v.c_str();
}
template <int C>
void setSourceText(const char* v) {
    if (v == nullptr) v = "";
    if (strcmp(v, "other") == 0) gameTextSetSource(C, GT_SOURCE_OTHER, nullptr);
    else if (strcmp(v, "image") == 0) gameTextSetSource(C, GT_SOURCE_IMAGE, nullptr);
    else if (strncmp(v, "pack:", 5) == 0 && v[5] != '\0') gameTextSetSource(C, GT_SOURCE_PACK, v + 5);
    else gameTextSetSource(C, GT_SOURCE_DISC, nullptr);
}

std::vector<Spec>& table() {
    static std::vector<Spec> t;
    if (!t.empty()) return t;
    auto add = [&](const char* key, const char* label, int (*get)(int), void (*set)(int, int), int def,
                   const char* const* names = offOn, int count = 2, const int* values = nullptr) -> Spec& {
        Spec s;
        s.key = key;
        s.label = label;
        s.get = get;
        s.set = set;
        s.defValue = def;
        s.names = names;
        s.count = names ? count : 0;
        s.values = values;
        t.push_back(s);
        return t.back();
    };
    auto addText = [&](const char* key, const char* label, const char* (*get)(), void (*set)(const char*),
                       const char* def) -> Spec& {
        Spec s;
        s.key = key;
        s.label = label;
        s.getText = get;
        s.setText = set;
        s.defText = def;
        t.push_back(s);
        return t.back();
    };
    // A key a row shows that is no setting to compare or reset: a file or folder chosen, a hotkey,
    // the window's size, the update a player skipped (label: the row's it starts, if one does).
    auto known = [&](const char* key, const char* label) -> Spec& {
        Spec s;
        s.key = key;
        s.label = label;
        s.tracked = false;
        s.mine = false;
        s.resetAll = false;
        t.push_back(s);
        return t.back();
    };
    // Display
    Spec& aspect = addText("aspect", N_("Aspect"), [] { return presentAspectText(); },
                           [](const char* v) { presentSetAspectText(v); }, "4:3tv").inSimple().perValue(aspectHints)
                       .foundBy("widescreen, ultrawide, aspect ratio, black bars");
    aspect.texts = aspectShapes;
    aspect.names = aspectNames;
    aspect.count = IM_COUNTOF(aspectNames);
    static const char* const framing[] = {N_("Original"), N_("Expanded")};
    add("expanded_vertical", N_("Vertical framing"), [](int) { return presentExpandedVertical(); },
        [](int, int v) { presentSetExpandedVertical(v); }, 0, framing).inSimple()
        .describe({N_("Expanded draws more above and below fields, battles and the world map, including menu backdrops. "
                      "The title zooms to fill.")});
    static const char* const scales[] = {N_("Fit"), N_("Integer"), N_("Stretch")};
    static const char* const scaleHints[] = {N_("As large as the window allows, in the aspect's shape."),
                                             N_("Each PS1 pixel a whole number of window pixels: sharp and even."),
                                             N_("The whole window, whatever its shape.")};
    add("scale", N_("Scale"), [](int) { return presentScaleMode(); }, [](int, int v) { presentSetScale(v); }, 0, scales, 3).inSimple()
        .perValue(scaleHints);
    static const char* const fills[] = {N_("Bars"), N_("Zoom"), N_("Blur")};
    add("widefill", N_("Wide fill"), [](int) { return presentFillMode(); }, [](int, int v) { presentSetFill(v); }, 0,
        fills, 3).inSimple()
        .foundBy("black bars")
        .describe({N_("Beside a 4:3 picture in a wide frame (movies): black bars, the picture zoomed to the frame's width "
                      "(top and bottom cut), or the picture blurred.")});
    static const char* const compassNames[] = {N_("Screen edge"), N_("4:3 frame"), N_("16:9 frame"), N_("21:9 frame"),
                                               N_("Off")};
    add("field_compass", N_("Field compass"), [](int) { return (int)pcFieldCompassAnchor(); },
        [](int, int v) { keySet("field_compass", v); }, PC_FIELD_COMPASS_SCREEN_EDGE, compassNames,
        IM_COUNTOF(compassNames))
        .describe({N_("Where a wide picture shows the compass of a field: at the screen's edge, or where a narrower "
                      "frame's edge would be. Off: no compass.")})
        .mine = false;
    add("minigame_marker", N_("Mark your character"),
        [](int) { return storedBool("minigame_marker", MINIGAME_MARKER_DEFAULT); },
        [](int, int v) {
            settingsDescribe("minigame_marker", "Minigames: mark your character online, 1 (default) or 0 "
                                               "(F1 > Extras > Minigames)");
            keySet("minigame_marker", v);
        },
        MINIGAME_MARKER_DEFAULT).inSimple()
        .describe({N_("In an online minigame, a small mark over the character you play. Only your own screen shows it.")})
        .mine = false;
    add("fullscreen", N_("Fullscreen"),
        [](int) {
            // SDL applies a fullscreen request asynchronously. Use the accepted
            // preference until the window event arrives, also during setup.
            return settingsBool("fullscreen", presentWindow() ? !!(SDL_GetWindowFlags(presentWindow()) &
                                                                   SDL_WINDOW_FULLSCREEN) : PRESENT_FULLSCREEN_DEFAULT);
        },
        [](int, int v) {
            if (presentWindow()) presentSetFullscreen(v);
            else keySet("fullscreen", v);
        }, PRESENT_FULLSCREEN_DEFAULT).inSimple()
        .foundBy("windowed, borderless")
        .describe({N_("F11 or Alt+Enter too.")})
        .rowOnly(); // the window, as its size and position
    // The window's size (its row's own control; kept as the window is resized): not reset.
    known("window_width", N_("Window size")).inSimple().foundBy("windowed");
    known("window_height", N_("Window size"));
#ifndef __ANDROID__
    static const char* const secondScreens[] = {N_("Off"), N_("In a window"), N_("Fills the other display")};
    add("second_screen", N_("Second screen"), [](int) { return secondScreenMode(); },
        [](int, int v) { secondScreenSetMode(v); }, SECOND_SCREEN_OFF, secondScreens, IM_COUNTOF(secondScreens))
        .inSimple()
        .describe({N_("A second window with the play time and your money. It can fill another display.")})
        .rowOnly();
#endif
    add("hdr_output", N_("HDR output"), [](int) { return gpuHdrRequested(); },
        [](int, int v) { gpuSetHdrRequested(v); }, 0).inSimple()
        .describe({N_("Brighter lights and effects on an HDR display. The display, the system and the graphics driver "
                      "must support HDR.")})
        .mine = false;
    // Numbers (nits, a percentage), not Off and On.
    add("hdr_paper_white", N_("HDR paper white"), [](int) { return gpuHdrPaperWhite(); },
        [](int, int v) { gpuSetHdrPaperWhite(v); }, GPU_HDR_PAPER_WHITE_DEFAULT, nullptr).mine = false;
    {
        Spec& s = add("hdr_highlights", N_("HDR highlight strength"), [](int) { return gpuHdrHighlightStrength(); },
                      [](int, int v) { gpuSetHdrHighlightStrength(v); }, GPU_HDR_HIGHLIGHT_DEFAULT, nullptr);
        s.unit = "%";
        s.mine = false;
    }
    add("upscale", N_("Resolution"), [](int) { return hiresUpscale(); }, [](int, int v) { hiresSetUpscale(v); }, 1,
        upscaleNames, IM_COUNTOF(upscaleNames)).inSimple()
        .foundBy("4k, 1440p, 1080p, blurry, pixelated, sharper, slow, low fps, lag, battery");
    add("scene_render_scale", N_("3D scene resolution"), [](int) { return hiresSceneScale(); },
        [](int, int v) { hiresSetSceneScale(v); }, 0, sceneScaleNames, IM_COUNTOF(sceneScaleNames))
        .foundBy("scene render scale, render scale")
        .describe({N_("A lower resolution for the 3D scene alone, to go easier on a slow graphics card. Text, the HUD "
                      "and people drawn as sprites stay at Resolution; Gears are part of the scene.")})
        .mine = false;
    add("scene_msaa", N_("Smooth edges (MSAA)"), [](int) { return hiresSceneMsaa() / 2; },
        [](int, int v) { hiresSetSceneMsaa(v * 2); }, 0, sceneMsaaNames, IM_COUNTOF(sceneMsaaNames)).inSimple()
        .foundBy("scene msaa, exact scene msaa, exact smooth edges, antialiasing, anti-aliasing, jaggies, jagged edges").mine = false;
    add("scene_msaa_exact", N_("Exact smooth edges (MSAA)"), [](int) { return hiresSceneMsaaExact(); },
        [](int, int v) { hiresSetSceneMsaaExact(v); }, 0)
        .foundBy("scene msaa, exact scene msaa")
        .describe({N_("GPUs that cannot order pixels themselves, such as every Radeon, smooth scene edges from the geometry "
                      "instead of multisampling: much faster there, slightly different at edges. On: they multisample "
                      "as well. Other GPUs always do.")});
    add("texture_anisotropy", N_("Anisotropic filtering"), [](int) {
        auto at = std::find(std::begin(anisotropyLevels), std::end(anisotropyLevels), hiresAnisotropy());
        return (int)(at - std::begin(anisotropyLevels));
    }, [](int, int v) {
        if (v >= 0 && v < IM_COUNTOF(anisotropyLevels)) hiresSetAnisotropy(anisotropyLevels[v]);
    }, 0, anisotropyNames, IM_COUNTOF(anisotropyNames)).inSimple()
        .describe({N_("Reduces shimmer on angled 3D textures, including texture packs.")})
        .mine = false;
    {
        static const char* const modes[] = {N_("Auto"), N_("Off")};
        static const int values[] = {HIRES_GPU_BUDGET_AUTO, 0};
        Spec& s = add("upscale_gpu_ms", N_("GPU budget"), [](int) { return hiresGpuBudgetChoice(); },
                      [](int, int v) { hiresSetGpuBudget(v); }, 0, modes, 2, values)
                      .foundBy("auto gpu limit, gpu frame budget, slow, low fps, lag");
        s.def = [](int) { return gvkDeviceIntegrated() > 0 ? HIRES_GPU_BUDGET_AUTO : 0; };
        s.unit = " ms";
        s.mine = false; // the device's
    }
    static const char* const orderingNames[] = {N_("Auto"), N_("Split batches"), N_("Ordered fallback")};
    static const int orderingValues[] = {GPU_ORDERING_AUTO, GPU_ORDERING_SPLIT, GPU_ORDERING_FALLBACK};
    add("gpu_ordered_batches", N_("GPU ordering"), [](int) { return gpuOrderingMode(); },
        [](int, int v) { gpuSetOrderingMode(v); }, GPU_ORDERING_AUTO, orderingNames, 3, orderingValues)
        .describe({N_("Hardware ordering always takes priority. On other GPUs, Auto prefers accelerated tile reads, then "
                      "ordered compute. The ordered fallback uses about 24 MiB of GPU memory.")})
        .mine = false;
    static const char* const waits[] = {N_("Sleep between frames"), N_("Spin (steady clock)")};
    add("vsync_wait", N_("CPU wait"), [](int) { return hwSpinWait() != 0 ? 1 : 0; },
        [](int, int v) { hwSetSpinWait(v); }, 0, waits)
        .foundBy("vsync wait, v-sync, stutter, battery")
        .summarize(N_("Sleep saves power. Spin keeps one CPU core busy for steadier timing."))
        .describe({N_("Sleep rests the game thread until its next event, so the CPU may clock down between frames. Spin "
                      "keeps it busy-waiting: a steady CPU clock and vblanks delivered on time, with one core always busy "
                      "and more power used.")});
    add("display_lock", N_("Display lock"), [](int) { return keyInt("display_lock", 0) != 0 ? 1 : 0; },
        [](int, int v) {
            settingsDescribe("display_lock", "display_lock: 1 ties the game's vblank to the display's refresh when they "
                                             "are within display_lock_tolerance Hz (FIFO; the game that much faster or "
                                             "slower), 0 off (default)");
            keySet("display_lock", v != 0 ? 1 : 0);
        },
        0)
        .foundBy("vsync, v-sync, stutter, judder, lag, input lag")
        .summarize(N_("Matches the game and audio to a display near 59.83 Hz. Smoother motion may add input lag."))
        .describe({N_("On: when the display refreshes within Lock tolerance of the game's 59.83 Hz, the game runs "
                      "at the display's rate instead (at most 0.4%% faster or slower, its sound too) and each picture is "
                      "shown exactly once, with no repeated or dropped frame. Adds the FIFO queue's latency. Off by "
                      "default. Applies within a second.")});
    {
        // In hundredths of a hertz (settings.ini has it as a decimal).
        Spec& s = add("display_lock_tolerance", N_("Lock tolerance"),
                      [](int) {
                          const char* v = settingsGet("display_lock_tolerance");
                          return v != NULL && v[0] != '\0' ? (int)lround(atof(v) * 100) : 5;
                      },
                      [](int, int v) {
                          char text[16];
                          snprintf(text, sizeof text, "%d.%02d", v / 100, v % 100);
                          settingsSet("display_lock_tolerance", text);
                          settingsSave();
                      },
                      5, nullptr);
        static const char* const names[] = {N_("0.01 Hz"), N_("0.02 Hz"), N_("0.05 Hz"), N_("0.10 Hz"),
                                            N_("0.15 Hz"), N_("0.20 Hz"), N_("0.24 Hz")};
        static const int values[] = {1, 2, 5, 10, 15, 20, 24};
        s.names = names;
        s.values = values;
        s.count = 7;
        s.describe({N_("The largest difference between the display's refresh and the game's vblank rate that Display "
                       "lock locks. 0.05 Hz by default; a display at exactly 60.00 Hz is 0.17 Hz from the game's rate, so "
                       "it needs 0.20 or more.")});
    }
    add("upscale_color", N_("Colour"), [](int) { return hiresColor(); }, [](int, int v) { hiresSetColor(v); }, 0,
        colourNames, 4);
    static const char* const dofLevels[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong")};
    add("depth_of_field", N_("Depth of field"), [](int) { return sceneLevelSetting("depth_of_field"); },
        [](int, int v) { sceneSetDof(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, scenery and characters behind and in front of the party "
                      "soften. Dialogue, portraits and the HUD stay sharp, and the PS1 picture itself is not changed. Off "
                      "by default.")})
        .badges(ENHANCED);
    static const char* const dofRanges[] = {N_("Narrow"), N_("Normal"), N_("Wide")};
    add("depth_of_field_focus", N_("Focus range"), [](int) { return sceneDofFocus(); },
        [](int, int v) { sceneSetDofFocus(v); }, 1, dofRanges, 3)
        .describe({N_("How deep the sharp range around the party is. Narrow softens more of the scene; Wide only what is "
                      "far behind or close to the camera.")})
        .badges(ENHANCED);
    add("depth_of_field_dialogue", N_("Dialogue focus"), [](int) { return sceneDofDialogue(); },
        [](int, int v) { sceneSetDofDialogue(v); }, 1, offOn, 2).inSimple()
        .describe({N_("In fields, while someone speaks the focus moves to them and the room around them softens a little "
                      "more, easing in and back out over half a second. On by default, with Depth of field.")})
        .badges(ENHANCED);
    add("depth_of_field_battle", N_("Battle focus"), [](int) { return sceneDofBattle(); },
        [](int, int v) { sceneSetDofBattle(v); }, 0, offOn, 2).inSimple()
        .describe({N_("With Depth of field on, keep the acting fighter and their targets in focus. Between turns the focus follows the camera.")})
        .badges(ENHANCED);
    add("tilt_shift", N_("Tilt-shift"), [](int) { return sceneLevelSetting("tilt_shift"); },
        [](int, int v) { sceneSetTiltShift(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields and on the world map, the picture blurs toward its edges, faintly at first and most at "
                      "the edge, the miniature look. With Depth of field on too, the stronger blur of the two shows. "
                      "Dialogue, portraits and the HUD stay sharp. Off by default.")})
        .badges(ENHANCED);
    add("lighting", N_("Lighting"), [](int) { return sceneLevelSetting("lighting"); },
        [](int, int v) { sceneSetLighting(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, the scenery gets light from above, shade in corners and "
                      "under overhangs, and light from bright spots such as lamps and fires. Dialogue, portraits and the "
                      "HUD are not touched, and the PS1 picture itself is not changed. Off by default.")})
        .badges(ENHANCED);
    add("lighting_firelight", N_("Firelight"), [](int) { return sceneFirelight(); },
        [](int, int v) { sceneSetFirelight(v); }, 1, offOn, 2)
        .titled(N_("Firelight flicker"))
        .describe({N_("Indoors, at night and in battles, fires, torches and lamps flicker: the light they throw on what is "
                      "around them and their glow rise and fall, each fire in its own rhythm, and they keep their painted "
                      "brightness under the lighting's shade. Windows, the sky and white or blue lights stay steady. On by "
                      "default, with Lighting, Glow, Lamp halos or Lamp shadows.")})
        .badges(ENHANCED);
    add("lighting_characters", N_("Character light"), [](int) { return sceneLightCharacters(); },
        [](int, int v) { sceneSetLightCharacters(v); }, 1, offOn, 2)
        .titled(N_("Light on characters"))
        .describe({N_("The characters take the lighting too: brighter on the side toward the sun with a thin warm edge "
                      "there, darker on the far side, shade at their feet in corners, and a glow from what is near white. "
                      "On by default, with Lighting.")})
        .badges(ENHANCED);
    add("glow", N_("Glow"), [](int) { return sceneLevelSetting("glow"); },
        [](int, int v) { sceneSetGlow(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, bright areas such as lamps, fires and windows glow softly. "
                      "Off by default.")})
        .badges(ENHANCED);
    add("lamp_halos", N_("Lamp halos"), [](int) { return sceneLevelSetting("lamp_halos"); },
        [](int, int v) { sceneSetLampHalos(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Indoors, at night and in battles, a small soft halo hangs in the air round lamps, lit windows and "
                      "fires, hidden behind what stands nearer. Dialogue, portraits and the HUD are not touched. Off by "
                      "default.")})
        .badges(ENHANCED);
    add("shadows", N_("Shadows"), [](int) { return sceneLevelSetting("shadows"); },
        [](int, int v) { sceneSetShadows(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, the scenery casts shadows from a sun set when each place "
                      "starts, and the characters cast theirs too. Dialogue, portraits and the HUD are not touched. Off by "
                      "default.")})
        .badges(ENHANCED);
    add("lamp_shadows", N_("Lamp shadows"), [](int) { return sceneLevelSetting("lamp_shadows"); },
        [](int, int v) { sceneSetLampShadows(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Indoors, at night and in battles, a character near a lamp or a fire casts its shadow away from "
                      "it instead of from the sun, flickering with the flame; where the ground is painted dark, the "
                      "lamp lights a pool on it that the shadow cuts. Dialogue, portraits and the HUD are not touched. "
                      "Off by default.")})
        .badges(ENHANCED);
    add("fog", N_("Fog"), [](int) { return sceneLevelSetting("fog"); },
        [](int, int v) { sceneSetFog(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, a haze that thickens past the characters, in the colour "
                      "of the farthest scenery. Small rooms barely change. Dialogue, portraits and the HUD are not "
                      "touched. Off by default.")})
        .badges(ENHANCED);
    add("color_grade", N_("Colour grade"), [](int) { return sceneLevelSetting("color_grade"); },
        [](int, int v) { sceneSetGrade(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, shadows a little cool and highlights a little warm, with a "
                      "touch more colour and contrast. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    add("color_grade_area", N_("Adapt to the area"), [](int) { return sceneGradeArea(); },
        [](int, int v) { sceneSetGradeArea(v); }, 1, offOn, 2)
        .describe({N_("The colour grade also leans gently into each place's own colour: a sandy place a little warmer, a "
                      "green one a little greener, a dark one a little bluer in its shadows. Dialogue, portraits and the "
                      "HUD are not touched. On by default, with Colour grade.")})
        .badges(ENHANCED);
    add("particles", N_("Particles"), [](int) { return sceneLevelSetting("particles"); },
        [](int, int v) { sceneSetParticles(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, fine dust drifting where the place is lit, and warm "
                      "embers where it is dark. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    static const char* const particleSizes[] = {N_("Small"), NC_("size", "Medium"), N_("Large")};
    add("particle_size", N_("Particle size"), [](int) { return sceneParticleSize(); },
        [](int, int v) { sceneSetParticleSize(v); }, 0, particleSizes, 3)
        .describe({N_("How big the particles are. Small by default.")})
        .badges(ENHANCED);
    add("sun_glare", N_("Sun glare"), [](int) { return sceneLevelSetting("sun_glare"); },
        [](int, int v) { sceneSetSunGlare(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("On the world map and in fields outdoors by day, a soft warm glow spills in from the sun's side of "
                      "the picture, with a few faint lens rings across it, where sky or far scenery shows that way. "
                      "Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    add("particles_footsteps", N_("Footstep dust"), [](int) { return sceneFootstepDust(); },
        [](int, int v) { sceneSetFootstepDust(v); }, 1, offOn, 2).inSimple()
        .describe({N_("Characters kick up a little dust where they walk on sand, dirt or a dusty floor, more when they "
                      "run, a step paler than the ground, lingering a moment. On by default, with Particles.")})
        .badges(ENHANCED);
    add("particles_place", N_("Particles by place"), [](int) { return sceneParticlesPlace(); },
        [](int, int v) { sceneSetParticlesPlace(v); }, 0, offOn, 2).inSimple()
        .describe({N_("In some places the particles are the place's own instead of dust and embers: snow over snowfields, "
                      "fireflies in forests at night, sand on the wind in the desert and spray round a ship at sea. "
                      "Dialogue, portraits and the HUD are not touched. Off by default, with Particles.")})
        .badges(ENHANCED);
    add("vignette", N_("Vignette"), [](int) { return sceneLevelSetting("vignette"); },
        [](int, int v) { sceneSetVignette(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, the picture's edges a little darker, drawing the eye to "
                      "the middle. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    // Keep contrast (xg-rgcf.5.32): the finished picture's range brought back toward the game's own.
    add("contrast_keep", N_("Keep contrast"), [](int) { return sceneLevelSetting("contrast_keep"); },
        [](int, int v) { sceneSetContrastKeep(v); }, 0, dofLevels, 4)
        .describe({N_("With other effects on, the picture can lose some of its range: haze lifts the darkest parts "
                      "and shade lowers the brightest. This measures both ends of each picture and brings them back "
                      "toward the game's own, part of the way or all of it (Strong), easing as the scene changes. It does "
                      "nothing with every effect off. Off by default.")})
        .badges(ENHANCED);
    static const char* const blacks[] = {N_("Off"), N_("Gentle"), N_("Deep")};
    add("true_blacks", N_("True blacks"), [](int) { return sceneLevelSetting("true_blacks"); },
        [](int, int v) { sceneSetTrueBlacks(v); }, 0, blacks, 3).inSimple()
        .describe({N_("Darken the deepest shadows while keeping lit areas unchanged. Gentle keeps more shadow detail. "
                      "Deep turns the darkest shades black.")})
        .badges(ENHANCED);
    add("matte_environments", N_("Matte environments"), [](int) { return sceneLevelSetting("matte_environments"); },
        [](int, int v) { sceneSetMatteEnvironments(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Lift and cool the darkest shadows and soften highlights on the scenery. Character sprites have "
                      "their own matte setting. Off by default.")})
        .badges(ENHANCED);
    add("matte_characters", N_("Matte characters"), [](int) { return sceneLevelSetting("matte_characters"); },
        [](int, int v) { sceneSetMatteCharacters(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Soften bright edges and highlights on character sprites while keeping their colours and dark "
                      "outlines. Dialogue, portraits and the HUD stay unchanged. Off by default.")})
        .badges(ENHANCED);
    static const char* const grains[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong"), N_("Follow matte")};
    add("film_grain_environments", N_("Film grain environments"),
        [](int) { return sceneLevelSetting("film_grain_environments"); },
        [](int, int v) { sceneSetFilmGrainEnvironments(v); }, SCENE_GRAIN_MATTE, grains, 5).inSimple()
        .describe({N_("Add a still grain to the scenery. Follow matte matches the grain to Matte environments. "
                      "Off removes it even with matte on.")})
        .badges(ENHANCED);
    add("film_grain_characters", N_("Film grain characters"),
        [](int) { return sceneLevelSetting("film_grain_characters"); },
        [](int, int v) { sceneSetFilmGrainCharacters(v); }, SCENE_GRAIN_MATTE, grains, 5).inSimple()
        .describe({N_("Add a still grain to character sprites in fields and battles. Follow matte matches the grain "
                      "to Matte characters. Off removes it even with matte on.")})
        .badges(ENHANCED);
    add("bokeh", N_("Bokeh"), [](int) { return sceneLevelSetting("bokeh"); },
        [](int, int v) { sceneSetBokeh(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("With the depth of field or the tilt-shift on, lamps, windows and sparks in the blurred parts of the "
                      "picture open into soft discs. A bright wall or sky makes none, and neither do the characters. Off "
                      "by default.")})
        .badges(ENHANCED);
    add("metal_sheen", N_("Metal sheen"), [](int) { return sceneLevelSetting("metal_sheen"); },
        [](int, int v) { sceneSetMetalSheen(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Gears, ships and the other models the game lights itself take a highlight from the room's sun, as "
                      "metal does. Painted scenery and the characters are not touched. Off by default.")})
        .badges(ENHANCED);
    add("water_glints", N_("Water glints"), [](int) { return sceneLevelSetting("water_glints"); },
        [](int, int v) { sceneSetWaterGlints(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("The open sea round a ship and the pools in a room sparkle toward the room's sun: short glints that "
                      "gather on the waves and twinkle. At Medium and Strong the water also throws a moving light on the "
                      "walls beside it, on the bed of a pool and on whoever stands in it. Dialogue, portraits and the HUD "
                      "are not touched. Off by default.")})
        .badges(ENHANCED);
    add("reflections", N_("Reflections"), [](int) { return sceneLevelSetting("reflections"); },
        [](int, int v) { sceneSetReflections(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("Reflect nearby scenery and characters on selected water and polished floors. Water ripples and floors give a softer reflection. Try the tavern in Lahan.")})
        .badges(ENHANCED);
    add("light_shafts", N_("Light shafts"), [](int) { return sceneLevelSetting("light_shafts"); },
        [](int, int v) { sceneSetLightShafts(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In rooms, woods and towns, light spills in shafts from windows and openings, and soft "
                      "sunbeams slant down from above. Out in the open (at sea, in the desert, on the world map) there are "
                      "none. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    add("cloud_shadows", N_("Cloud shadows"), [](int) { return sceneLevelSetting("cloud_shadows"); },
        [](int, int v) { sceneSetCloudShadows(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("On the world map and in fields outdoors, the soft shadows of clouds drift slowly over the ground. "
                      "Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    add("leaf_shadows", N_("Leaf shadows"), [](int) { return sceneLevelSetting("leaf_shadows"); },
        [](int, int v) { sceneSetLeafShadows(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In forests by day, the shadows of leaves sway and drift over the ground in place of the clouds' "
                      "shadows. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    static const char* const filterHints[] = {
        N_("Sharp pixels, as the PS1 drew them."),
        N_("Smoothed pixels (bilinear)."),
        N_("Crisp pixels, all the same size at any scale: only where two meet is a window pixel blended."),
        N_("Smooth (bicubic); made for movies."),
        N_("The pixel art's edges smoothed (xBR): diagonals and curves without steps."),
    };
    add("present_filter", N_("Filter"), [](int) { return presentFilter(); }, [](int, int v) { presentSetFilter(v); }, 0,
        filterNames, 5).inSimple()
        .foundBy("blurry, pixelated, sharper")
        .perValue(filterHints);
    // Display > Movies: the movies' own filter.
    add("present_movie_filter", N_("Movie filter"), [](int) { return presentMovieFilter() - PRESENT_FILTER_SAME; },
        [](int, int v) { presentSetMovieFilter(v + PRESENT_FILTER_SAME); }, 0, movieFilterNames, 6).inSimple()
        .describe({N_("For the movies: the filter in Display > Quality, or one of their own (bicubic suits them).")});
    static const char* const pauseBlur[] = {N_("Original"), N_("High-res")};
    add("upscale_cpu_effects", N_("Pause blur"), [](int) { return hiresCpuEffects(); },
        [](int, int v) { hiresSetCpuEffects(v); }, 0, pauseBlur)
        .titled(N_("High-resolution pause blur"))
        .describe({N_("Keeps rendered detail through the Gear arena pause blur above 1x. Uses the original blur radius and "
                      "colour steps. Off by default.")});
    static const char* const largeSurfaces[] = {N_("Full resolution"), N_("Half resolution")};
    add("upscale_large", N_("Large surfaces"), [](int) {
        const char* value = settingsGet("upscale_large"); // as hires.c reads it (hiresCoarseLarge: in effect)
        return value != nullptr && strcmp(value, "half") == 0 ? 1 : 0;
    },
        [](int, int v) { hiresSetCoarseLarge(v); }, 0, largeSurfaces)
        .titled(N_("Half-resolution large surfaces"))
        .foundBy("slow, low fps, battery")
        .describe({N_("Arenas, Gears and screen-covering layers drawn at half the upscale; text, the HUD and small things "
                      "stay at full. Cheaper on handheld GPUs; 2x2 blocks on their edges. Off by default.")})
        .badges(ENHANCED);
    add("geometry_precision", N_("Steady 3D (subpixel)"), [](int) { return hiresPrecision(); },
        [](int, int v) { hiresSetPrecision(v); }, 0).inSimple()
        .describe({N_("Stops walls, floors and models wobbling as the camera moves. On by itself when Resolution is "
                      "above 1x.")})
        .foundBy("subpixel geometry, wobble, wobbly, jitter")
        .def = [](int) { return hiresUpscale() != 1 ? 1 : 0; };
    add("perspective_textures", N_("Straight textures (perspective)"), [](int) { return hiresPerspective(); },
        [](int, int v) { hiresSetPerspective(v); }, 1)
        .foundBy("texture swim, warping, warped, wobbly textures")
        .describe({N_("Keeps floor and wall patterns from bending as the camera moves. Needs Steady 3D (subpixel).")});
    add("geometry_slivers", N_("Restore thin surfaces"), [](int) { return hiresSlivers(); },
        [](int, int v) { hiresSetSlivers(v); }, 0)
        .describe({N_("Keeps thin terrain, shadows and custom surfaces visible when PS1 pixel rounding would remove them. "
                      "Off by default.")});
    add("geometry_seam_guard", N_("Close surface gaps"), [](int) { return hiresSeamGuard(); },
        [](int, int v) { hiresSetSeamGuard(v); }, 1)
        .describe({N_("Slightly overlaps opaque edges that met through PS1 pixel rounding."),
                   N_("Costs some speed at high resolutions.")});
    // The appearance categories (Display > Textures and art).
    static const struct {
        const char* key;
        const char* label;
        int kind;
    } kinds[] = {{"texture_style_3d", N_("3D textures"), PC_TEX_3D},     {"texture_style_sprite", N_("Sprites"), PC_TEX_SPRITE},
                 {"texture_style_hud", N_("HUD"), PC_TEX_HUD},          {"texture_style_battle_hud", N_("Battle HUD"), PC_TEX_BATTLE_HUD},
                 {"texture_style_text", N_("Text"), PC_TEX_TEXT},       {"texture_style_icon", N_("Battle icons"), PC_TEX_ICON}};
    for (const auto& k : kinds) {
        add(k.key, k.label, [](int kind) { return textureAppearance(kind); },
            [](int kind, int v) { textureSetAppearance(kind, v); }, 0, appearanceNames, 10)
            .inSimple()
            .arg = k.kind;
    }
    add("texture_filter_interface", N_("Interface art"), [](int) { return textureInterfaceFilter(); },
        [](int, int v) { textureSetInterfaceFilter(v); }, TEXTURE_FILTER_NEAREST, appearanceNames, TEXTURE_FILTER_COUNT).inSimple()
        .describe({N_("Smoothing for textured artwork in the in-game menus. Applies with upscaling or Steady 3D (subpixel).")});
    static const struct {
        const char* key;
        const char* label;
        int kind;
    } portraits[] = {{"texture_filter_portrait", N_("Dialogue portraits"), PC_TEX_PORTRAIT},
                     {"texture_filter_menu_portrait", N_("Menu portraits"), PC_TEX_MENU_PORTRAIT},
                     {"texture_filter_battle_portrait", N_("Battle portraits"), PC_TEX_BATTLE_PORTRAIT}};
    for (const auto& k : portraits) {
        add(k.key, k.label, [](int kind) { return storedFilter(kind); }, [](int kind, int v) { textureSetFilter(kind, v); },
            0, appearanceNames, 3)
            .inSimple()
            .arg = k.kind;
    }
    // The portraits' art: the game's, a portrait pack's set (by its id) or the texture pack's pictures.
    static const char* const portraitTexts[] = {"original", PORTRAIT_TEXTURE_PACK};
    static const char* const portraitNames[] = {N_("Original"), N_("Texture pack")};
    auto portraitSet = [&](const char* key, const char* label, const char* (*get)(), void (*set)(const char*)) {
        Spec& s = addText(key, label, get, set, "original");
        s.texts = portraitTexts;
        s.names = portraitNames;
        s.count = 2;
    };
    portraitSet("portrait_set", N_("Dialogue portrait art"), [] { return portraitPackSelected(); },
                [](const char* v) { portraitPackSelect(v); });
    portraitSet("menu_portrait_set", N_("Menu portrait art"), [] { return portraitMenuPackSelected(); },
                [](const char* v) { portraitMenuPackSelect(v); });
    portraitSet("battle_portrait_set", N_("Battle portrait art"), [] { return portraitBattlePackSelected(); },
                [](const char* v) { portraitBattlePackSelect(v); });
    static const char* const textEdges[] = {NC_("text edges", "Hard"), N_("Smooth")};
    add("text_smooth", N_("Text edges"), [](int) { return textureGlyphSmooth() != 0 ? 1 : 0; },
        [](int, int v) { textureSetGlyphSmooth(v); }, 1, textEdges)
        .describe({N_("With Text -> Enhanced text: the letters' edges blend into the picture and their outline meets the "
                      "face softly. Hard keeps the crisp edges of the 8x glyphs.")});
    // Per-class pre-shader look modifiers (Display > Pre-shader look; upstream of Shaders).
    static const struct {
        const char* pixKey;
        const char* blurKey;
        const char* ps1Key;
        const char* pixTitle;
        const char* blurTitle;
        const char* ps1Title;
        const char* words;
        int kind;
    } preClasses[] = {
        {"pre_pixelate_3d", "pre_blur_3d", "pre_ps1_color_3d",
         N_("3D environments & models: Pixelate"), N_("3D environments & models: Blur"), N_("3D environments & models: PS1 colour"),
         "3d, environment, scenery, gear, model", PC_TEX_3D},
        {"pre_pixelate_sprite", "pre_blur_sprite", "pre_ps1_color_sprite",
         N_("Field sprites: Pixelate"), N_("Field sprites: Blur"), N_("Field sprites: PS1 colour"),
         "field, sprite, character, npc", PC_TEX_SPRITE},
        {"pre_pixelate_battle_sprite", "pre_blur_battle_sprite", "pre_ps1_color_battle_sprite",
         N_("Battle sprites: Pixelate"), N_("Battle sprites: Blur"), N_("Battle sprites: PS1 colour"),
         "battle, sprite, enemy", PC_TEX_BATTLE_SPRITE},
        {"pre_pixelate_portrait", "pre_blur_portrait", "pre_ps1_color_portrait",
         N_("Dialogue portraits: Pixelate"), N_("Dialogue portraits: Blur"), N_("Dialogue portraits: PS1 colour"),
         "dialogue, portrait, face", PC_TEX_PORTRAIT},
        {"pre_pixelate_menu_portrait", "pre_blur_menu_portrait", "pre_ps1_color_menu_portrait",
         N_("Menu portraits: Pixelate"), N_("Menu portraits: Blur"), N_("Menu portraits: PS1 colour"),
         "menu, portrait, face", PC_TEX_MENU_PORTRAIT},
        {"pre_pixelate_battle_portrait", "pre_blur_battle_portrait", "pre_ps1_color_battle_portrait",
         N_("Battle portraits: Pixelate"), N_("Battle portraits: Blur"), N_("Battle portraits: PS1 colour"),
         "battle, portrait, face", PC_TEX_BATTLE_PORTRAIT},
        {"pre_pixelate_hud", "pre_blur_hud", "pre_ps1_color_hud",
         N_("HUD: Pixelate"), N_("HUD: Blur"), N_("HUD: PS1 colour"),
         "hud, ui, frame, window", PC_TEX_HUD},
        {"pre_pixelate_battle_hud", "pre_blur_battle_hud", "pre_ps1_color_battle_hud",
         N_("Battle HUD: Pixelate"), N_("Battle HUD: Blur"), N_("Battle HUD: PS1 colour"),
         "battle, hud, ui, gauge", PC_TEX_BATTLE_HUD},
        {"pre_pixelate_icon", "pre_blur_icon", "pre_ps1_color_icon",
         N_("Battle icons: Pixelate"), N_("Battle icons: Blur"), N_("Battle icons: PS1 colour"),
         "battle, icon, cursor", PC_TEX_ICON},
        {"pre_pixelate_text", "pre_blur_text", "pre_ps1_color_text",
         N_("Text: Pixelate"), N_("Text: Blur"), N_("Text: PS1 colour"),
         "font, letters, dialogue", PC_TEX_TEXT},
        {"pre_pixelate_battle_text", "pre_blur_battle_text", "pre_ps1_color_battle_text",
         N_("Battle text: Pixelate"), N_("Battle text: Blur"), N_("Battle text: PS1 colour"),
         "battle, font, letters, enemy names, item list, dialogue", PC_TEX_BATTLE_TEXT},
    };
    for (const auto& c : preClasses) {
        add(c.pixKey, N_("Pixelate"), [](int kind) { return texturePrePixelate(kind); },
            [](int kind, int v) { textureSetPrePixelate(kind, v); }, PRE_PIXELATE_OFF, prePixelateNames, PRE_PIXELATE_COUNT)
            .titled(c.pixTitle)
            .inSimple()
            .foundBy(c.words)
            .describe({N_("Snaps this element's artwork to a retro pixel grid locked to the display pixel grid."),
                       N_("Applies live on the GPU before Display > Shaders, above 1x scale or with Steady 3D (subpixel).")})
            .arg = c.kind;
        add(c.blurKey, N_("Blur"), [](int kind) { return texturePreBlur(kind); },
            [](int kind, int v) { textureSetPreBlur(kind, v); }, PRE_BLUR_NEAREST, preBlurNames, PRE_BLUR_COUNT)
            .titled(c.blurTitle)
            .inSimple()
            .foundBy(c.words)
            .describe({N_("Nearest (Crisp) adds no blur; Bilinear and Soft blur soften standalone at full detail or combined with Pixelate."),
                       N_("Runs before Display > Shaders so CRT presets stack cleanly on top.")})
            .arg = c.kind;
        add(c.ps1Key, N_("PS1 colour"), [](int kind) { return texturePrePs1Color(kind); },
            [](int kind, int v) { textureSetPrePs1Color(kind, v); }, PRE_PS1_COLOR_OFF, prePs1ColorNames, PRE_PS1_COLOR_COUNT)
            .titled(c.ps1Title)
            .inSimple()
            .foundBy(c.words)
            .describe({N_("Off uses the Colour setting as is; Subtle mixes half with PS1 15-bit RGB555; Authentic applies full RGB555 with 4x4 dither on shaded draws."),
                       N_("Matches the element's active Pixelate grid and runs before Display > Shaders.")})
            .arg = c.kind;
        if (c.kind != PC_TEX_BATTLE_HUD && c.kind != PC_TEX_BATTLE_TEXT) continue;
        for (size_t i = t.size() - 3; i < t.size(); i++) // these three
            t[i].about.insert(t[i].about.begin(),
                              N_("Battle HUD covers HP, damage numbers and the command ring. Battle text covers names, "
                                 "lists, messages and Enemy info."));
    }
    add("pre_3d_edge_snap", N_("3D edge snap"), [](int) { return texturePreEdgeSnap3d(); },
        [](int, int v) { textureSetPreEdgeSnap3d(v); }, 0)
        .inSimple()
        .foundBy("pixelate, 3d, polygon, edge, jagged, ps1, grid")
        .describe({N_("Snaps diagonal 3D polygon edges to the 3D pixelation grid when 3D Pixelate is on and 3D Blur is Nearest (Crisp)."),
                   N_("Lowers 3D scene rasterisation to the active grid (up to the display copy scale) and turns off Smooth edges (MSAA) while active.")});
    addText("present_shader", N_("Shader"),
            [] {
                shaderChainEdit(0);
                return shaderChainPath();
            },
            [](const char* v) {
                shaderChainEdit(0);
                shaderChainSetPath(v);
            },
            "").foundBy("scanlines, crt");
    addText("present_shader_dir", N_("Shader folder"),
            [] {
                const char* v = settingsGet("present_shader_dir");
                return v != nullptr ? v : "";
            },
            [](const char* v) {
                settingsSet("present_shader_dir", v);
                settingsSave();
            },
            "").inSimple()
        .foundBy("scanlines, crt");
    // The movies' shader: the picture's, none, the built-in smoothing (named here: the row's list,
    // shaders.cpp, takes them, after them its own preset's path), or a preset's path.
    static const char* const movieShaderTexts[] = {"same", "none", "builtin:movie-smooth.slangp"};
    static const char* const movieShaderNames[] = {N_("As the picture"), NC_("movie shader", "None"),
                                                   N_("Smooth (built in)")};
    Spec& movieShader = addText("present_movie_shader", N_("Movie shader"),
                                [] {
                                    shaderChainEdit(1);
                                    int mode = shaderChainMovieMode();
                                    return mode == 2 ? shaderChainPath() : mode == 1 ? "none" : "same";
                                },
                                [](const char* v) {
                                    shaderChainEdit(1);
                                    shaderChainSetPath(v);
                                },
                                "same").inSimple();
    movieShader.texts = movieShaderTexts;
    movieShader.names = movieShaderNames;
    movieShader.count = 3;
    // The picture the preset in use takes (shaders.cpp's Shader picture), kept for each preset in a
    // list (present_shader_native: the paths of those at the PS1's resolution): the row changes the
    // preset in use's; Reset all, which leaves none in use, and My setup leave the list as it is.
    static const char* const shaderPictures[] = {N_("Upscaled"), N_("PS1 resolution")};
    add("present_shader_native", N_("Shader picture"),
        [](int) {
            shaderChainEdit(0);
            return shaderChainNative();
        },
        [](int, int v) {
            shaderChainEdit(0);
            shaderChainSetNative(v);
            settingsSave();
        },
        0, shaderPictures)
        .describe({N_("What this preset is given: the picture at the Resolution setting, or that picture averaged down "
                      "to the PlayStation's own resolution. CRT presets draw a scanline for each of its lines; scalers "
                      "and sharpeners usually suit the upscaled picture. Kept for each preset.")})
        .mine = false;
    // Each preset's parameters, kept as the player moved them (shaders.cpp's rows; Defaults there).
    known("present_shader_params", N_("Parameters"));
    known("present_movie_shader_params", N_("Movie parameters"));
    // TV colour (gpu/tvcolor.h): Display > TV colour
    add("tv_color", N_("TV colour"), [](int) { return presentTvColorOn(); },
        [](int, int v) { presentSetTvColorOn(v); }, 0).inSimple()
        .foundBy("crt")
        .describe({N_("The picture's colours as a CRT television showed them: the set's own white, phosphors and knobs. "
                      "With a shader preset, the preset is given the picture in these colours. The Faithful and "
                      "Enhanced presets turn it on.")});
    add("tv_white", N_("White point"), [](int) { return presentTvWhite(); },
        [](int, int v) { presentSetTvWhite(v); }, 9300, nullptr)
        .unit = " K";
    static const char* const phosphorNames[] = {N_("CRT (SMPTE C)"), N_("The display's")};
    add("tv_phosphors", N_("Phosphors"), [](int) { return presentTvPhosphors(); },
        [](int, int v) { presentSetTvPhosphors(v); }, 0, phosphorNames, 2)
        .describe({N_("A CRT's red, green and blue (SMPTE C, the NTSC sets' and monitors'), or the display's own: then "
                      "only the white and the knobs change the colours.")});
    add("tv_tint", N_("Tint"), [](int) { return presentTvTint(); }, [](int, int v) { presentSetTvTint(v); }, 0,
        nullptr);
    add("tv_saturation", N_("Saturation"), [](int) { return presentTvSaturation(); },
        [](int, int v) { presentSetTvSaturation(v); }, 100, nullptr)
        .unit = "%";
    static const char* const driveLabels[3] = {N_("Red drive"), N_("Green drive"), N_("Blue drive")};
    static const char* const driveKeys[3] = {"tv_red", "tv_green", "tv_blue"};
    for (int beam = 0; beam < 3; beam++) {
        Spec& s = add(driveKeys[beam], driveLabels[beam], [](int b) { return presentTvDrive(b); },
                      [](int b, int v) { presentSetTvDrive(b, v); }, 100, nullptr);
        s.arg = beam;
        s.unit = "%";
    }
    add("menu_scale", N_("Menu size"), [](int) { return skin::scalePercent(); },
        [](int, int v) { skin::setScalePercent(v); }, skin::SCALE_DEFAULT, nullptr).inSimple()
        .unit = "%";
    add("menu_font_scale", N_("Menu font size"), [](int) { return skin::fontScalePercent(); },
        [](int, int v) { skin::setFontScalePercent(v); }, skin::FONT_SCALE_DEFAULT, nullptr).inSimple()
        .foundBy("bigger text, larger text, text size")
        .unit = "%";
    // (The player's own: no built-in preset sets it.)
    add("menu_preview", N_("Preview pane"), [](int) { return menuPreview() ? 1 : 0; },
        [](int, int v) { setMenuPreview(v != 0); }, 1).inSimple()
        .describe({N_("Shows a short description beside the section list.")});
    static const char* const darkHints[] = {N_("This menu's windows in the game's own half-clear grey."),
                                            N_("This menu's windows darker than the game's grey.")};
    add("menu_dark", N_("Dark mode"), [](int) { return skin::darkWindows() ? 1 : 0; },
        [](int, int v) { skin::setDarkWindows(v != 0); }, 0)
        .perValue(darkHints);
    add("menu_desc_autoscroll", N_("Auto-scroll"), [](int) { return skin::descAutoScroll() ? 1 : 0; },
        [](int, int v) { skin::setDescAutoScroll(v != 0); }, 1)
        .titled(N_("Auto-scroll descriptions"))
        .describe({N_("Long descriptions in the message box scroll gently on their own after a brief pause. The "
                      "right stick and mouse wheel scroll them at any time.")});
    add("menu_reopen", N_("Remember menu position"), [](int) { return menuReopen() ? 1 : 0; },
        [](int, int v) { setMenuReopen(v != 0); }, 1)
        .foundBy("menu opens, where it was left, section list")
        .describe({N_("F1 returns to the last row until you quit the game. Turn off to open the section list.")});
    add("interface_messages", N_("Interface messages"), [](int) { return settingsBool("interface_messages", 1); },
        [](int, int v) {
            keySet("interface_messages", v);
            presentSetMessages(settingsBool("interface_messages", 1));
        }, 1)
        .inSimple()
        .describe({N_("Show messages and hints in the corner while playing.")})
        .mine = false;
    static const char* const levels[] = {N_("Simple"), N_("Advanced")};
    add("menu_mode", N_("Settings mode"), [](int) { return simpleSettings() ? 0 : 1; },
        [](int, int v) { settingsSet("menu_mode", v ? "advanced" : "simple"); settingsSave(); },
        1, levels).inSimple().rowOnly();
    static const char* const shortcuts[] = {N_("Guide or both sticks"), N_("Guide button"), N_("Both stick clicks"),
                                            N_("Button combo")};
    static_assert(IM_COUNTOF(shortcuts) == PAD_MENU_COUNT);
    add("menu_shortcut", N_("Menu shortcut"), [](int) { return padMenuShortcut(); },
        [](int, int v) {
            settingsDescribe("menu_shortcut", "menu_shortcut: 0 Guide or both sticks, 1 Guide, 2 both sticks, 3 custom pair");
            keySet("menu_shortcut", v);
        }, PAD_MENU_EITHER, shortcuts, PAD_MENU_COUNT)
        .inSimple()
        .describe({N_("Choose how to open settings on the controller. F1 always works.")})
        .mine = false;
    add("treasure_shortcut", N_("Treasure shortcut"), [](int) { return settingsBool("treasure_shortcut", 0); },
        [](int, int v) {
            settingsDescribe("treasure_shortcut", "treasure_shortcut: 1 lets Select+Cross show or hide the area's items");
            keySet("treasure_shortcut", v);
        }, 0).inSimple()
        .foundBy("select+cross, item list, area items")
        .describe({N_("On the field, press Select+Cross to show or hide this area's items. You can always open "
                      "Extras > Reference > Treasure.")});
    add("treasure_show_names", N_("Show unfound item names"),
        [](int) { return settingsBool("treasure_show_names", 0); },
        [](int, int v) {
            settingsDescribe("treasure_show_names", "treasure_show_names: 1 reveals names before finding the items");
            keySet("treasure_show_names", v);
        }, 0).inSimple()
        .foundBy("spoilers, hidden items")
        .describe({N_("Treasure and the field list show ? until you find an item. Turn this on to see its name in advance.")})
        .mine = false; // Keep the player's spoiler preference when loading any preset.
    add("menu_on_startup", N_("Show setup at launch"), [](int) { return settingsBool("menu_on_startup", 0) != 0 ? 1 : 0; },
        [](int, int v) {
            settingsDescribe("menu_on_startup",
                             "menu_on_startup: 1 opens the pre-game menu before the game starts (0, default: launch straight in)");
            keySet("menu_on_startup", v != 0 ? 1 : 0);
        },
        0)
        .foundBy("startup menu, show menu on startup, --menu")
        .describe({N_("Show the pre-game menu on every launch.")});
    // The interface's language (ui_language): the player's, kept by Reset all and out of My setup.
    // (Their lists name each language in that language.)
    static const char languages[] = "german, spanish, french, italian, japanese, portuguese, russian, chinese";
    known("ui_language", N_("Interface language")).inSimple().foundBy(languages);
    // Packs
    add("movie_replacements", N_("Pack movies"), [](int) { return moviePackEnabled(); },
        [](int, int v) { moviePackSetEnabled(v); }, 1).inSimple();
    static const char* const preloads[] = {N_("At their first draw"), N_("While the room loads")};
    add("sprite_preload", N_("Sprite preload"),
        [](int) {
            const char* v = settingsGet("sprite_preload");
            return v != NULL && strcmp(v, "0") == 0 ? 0 : 1;
        },
        [](int, int v) {
            keySet("sprite_preload", v);
            texturePackReload(); // read again with the packs
        },
        1, preloads)
        .describe({N_("A room's sprite pack cels and poses, and the party's poses, decoded in the background as the room "
                      "loads (the default), or each when it is first drawn (less memory, a hitch where a new one "
                      "appears). Reloads the packs.")});
    add("texture_pack_gpu_mb", N_("Pack GPU memory"), [](int) { return keyInt("texture_pack_gpu_mb", 512); },
        [](int, int v) { keySet("texture_pack_gpu_mb", v); }, 512, gpuMbNames, 5, gpuMbValues)
        .describe({N_("The GPU memory texture pack images may take (at most a quarter of the GPU's). 512 MB by default; "
                      "more keeps more of a large pack ready, less leaves room on a small or shared GPU.")})
        .badges(RESTART)
        .mine = false;
    // The packs' folders (read where they are) and the order of two of them: the player's choices,
    // left by Reset all (resetAllChanges).
    known("texture_pack", N_("Texture pack")).inSimple();
    known("beetle_pack", N_("Beetle PSX pack")).inSimple();
    static const char* const beetleOrders[] = {N_("Our texture pack first"), N_("Beetle pack first")};
    add("beetle_pack_order", N_("Beetle PSX pack"), [](int) { return texturePackBeetleFirst(); },
        [](int, int v) { texturePackBeetleSetFirst(v); }, 0, beetleOrders)
        .rowOnly();
    known("ui_packs", N_("HUD packs")).inSimple();
    known("portrait_packs", N_("Portrait packs")).inSimple();
    known("sprite_packs", N_("Sprite packs")).inSimple();
    known("glyph_packs", N_("Glyph packs")).inSimple();
    known("texture_dump", N_("Discovery"));
    add("dump_png_uncompressed", N_("Uncompressed discovery PNGs"), [](int) { return moviePackDumpStored(); },
        [](int, int v) {
            moviePackSetDumpStored(v);
            settingsSave();
        },
        0)
        .describe({N_("Discovery writes uncompressed PNGs for textures and movie frames (faster to read back).")});
    // Audio
    add("volume", N_("Volume"), [](int) { return keyInt("volume", 100); },
        [](int, int v) {
            settingsSetInt("volume", v);
            spuOutputApplySettings();
            settingsSave();
        },
        100, nullptr).inSimple()
        .unit = "%";
    add("binaural_headphones", N_("Binaural audio"), [](int) { return spuHeadphonesEnabled(); },
        [](int, int v) { spuHeadphonesSet(v); }, 0).inSimple()
        .titled(N_("Binaural (headphones)"))
        .describe({N_("Hear instruments and sound effects across a front soundstage on stereo headphones. Movie audio "
                      "keeps its original mix.")});
    static const char* const battleMusic[] = {NC_("music", "The game's"), N_("Keep the area's song")};
    add("battle_music", N_("Random battle music"), [](int) { return pcGameplayBattleMusicSetting(); },
        [](int, int v) { pcGameplaySetBattleMusic(v); }, 0, battleMusic, 2).inSimple()
        .describe({N_("Keep the area's song: a random battle starts without a change of music, and the song goes on after "
                      "it. Where an area has only wind, cave or factory sounds, and in a few other places, the battle "
                      "song plays. Bosses and story battles always keep their music. The game's: the battle song in "
                      "every random battle, as on the PlayStation.")});
    add("audio_latency", N_("Latency"), [](int) { return keyInt("audio_latency", 40); },
        [](int, int v) {
            settingsSetInt("audio_latency", v);
            spuOutputApplySettings();
            settingsSave();
        },
        40, nullptr)
        .foundBy("lag, crackling")
        .unit = " ms";
    add("audio_latency_max", N_("Latency ceiling"), [](int) { return keyInt("audio_latency_max", 150); },
        [](int, int v) {
            settingsSetInt("audio_latency_max", v);
            spuOutputApplySettings();
            settingsSave();
        },
        150, nullptr)
        .unit = " ms";
    static const char* const audioLanguages[] = {N_("English"), N_("Japanese")};
    add("japanese_battle_voices", N_("Battle voices"), [](int) { return settingsBool("japanese_battle_voices", 0); },
        [](int, int v) { regionalSetBattle(v); }, 0, audioLanguages, 2).inSimple()
        .foundBy("undub, dub, dual audio")
        .describe({N_("Uses your Japanese discs.")})
        .badges(RESTART);
    add("japanese_cutscene_audio", N_("Cutscene audio"), [](int) { return regionalMovieEnabled(); },
        [](int, int v) { regionalSetMovie(v); }, 0, audioLanguages, 2).inSimple()
        .foundBy("undub, dub, dual audio")
        .describe({N_("Applies to the next cutscene. Keeps this version's video and text.")});
    known("japanese_disc1", N_("Japanese Disc 1")).inSimple();
    known("japanese_disc2", N_("Japanese Disc 2")).inSimple();
    static const char* const subtitles[] = {N_("Off"), N_("US dialogue"), N_("Japanese translation"), N_("Text pack")};
    add("cutscene_subtitles", N_("Subtitles"), [](int) { return regionalSubtitlesEnabled(); },
        [](int, int v) { regionalSetSubtitles(v); }, 0, subtitles, 4).inSimple();
    // The movies' own source images (Language and text > Subtitles).
    known("movie_video", N_("Subtitles"));
    known("movie_image1", N_("Subtitles"));
    known("movie_image2", N_("Subtitles"));
    static const char* const captionTexts[] = {"auto"};
    static const char* const captionNames[] = {N_("Interface language")}; // (the others: gametext.cpp's row)
    Spec& captions = addText("cutscene_caption_language", N_("Caption language"), [] { return regionalCaptionLanguage(); },
                             [](const char* v) { regionalSetCaptionLanguage(v); }, "auto").inSimple()
                         .foundBy(languages);
    captions.texts = captionTexts;
    captions.names = captionNames;
    captions.count = 1;
    static const char* const soundCaptions[] = {N_("Off"), N_("Voices"), N_("All sounds")};
    add("cutscene_sound_captions", N_("Sound captions"), [](int) { return regionalSoundCaptions(); },
        [](int, int v) { regionalSetSoundCaptions(v); }, 0, soundCaptions, 3).inSimple()
        .foundBy("closed captions, deaf")
        .describe({N_("With subtitles on, also captions sounds, for players who can't hear them: Voices such as "
                      "[screams], or all sounds such as [explosion] too.")});
    add("cutscene_lyrics", N_("Song lyrics"), [](int) { return regionalLyrics(); },
        [](int, int v) { regionalSetLyrics(v); }, 0, offOn, 2).inSimple()
        .describe({N_("With subtitles on, shows the words of the songs in the movies.")});
    static const char* const invented[] = {N_("Script spelling"), N_("As spoken")};
    add("cutscene_invented_language", N_("Invented language"), [](int) { return regionalInventedSpoken(); },
        [](int, int v) { regionalSetInventedSpoken(v); }, 0, invented, 2).inSimple()
        .describe({N_("Lines in the game's invented language: as the English script spells them, or as the Japanese "
                      "voice says them (Japanese translation track).")});
    // The game text's sources, a category each (gametext.cpp's rows; system/gametext.h): the disc's,
    // the other release's, the text image's or a pack's, and its pictures with text: the player's
    // choice of language, which Reset all and My setup leave as they leave the interface's.
    static const char* const sourceTexts[] = {"", "disc", "other", "image"};
    static const char* const sourceNamesUs[] = {N_("Off"), N_("Disc"), N_("Japanese"), N_("Text image")};
    static const char* const sourceNamesJp[] = {N_("Off"), N_("Disc"), N_("English"), N_("Text image")};
    const char* otherRegion = gameTextOtherRegion();
    const bool otherJp = otherRegion == nullptr || strcmp(otherRegion, "JP") == 0;
    auto textSource = [&](const char* key, const char* label, const char* (*get)(), void (*set)(const char*)) {
        Spec& s = addText(key, label, get, set, "disc");
        s.texts = sourceTexts + 1;
        s.names = (otherJp ? sourceNamesUs : sourceNamesJp) + 1;
        s.count = 3;
        s.rowOnly();
    };
    textSource("text_dialogue", N_("Dialogue"), sourceText<GT_DIALOGUE>, setSourceText<GT_DIALOGUE>);
    textSource("text_battle", N_("Battle text"), sourceText<GT_BATTLE>, setSourceText<GT_BATTLE>);
    textSource("text_menus", N_("Game menus"), sourceText<GT_MENUS>, setSourceText<GT_MENUS>);
    textSource("text_names", N_("Names, items"), sourceText<GT_NAMES>, setSourceText<GT_NAMES>);
    Spec& second = addText("text_second", N_("Second language"),
                           [] { const char* v = settingsGet("text_second"); return v ? v : ""; },
                           [](const char* v) { settingsSet("text_second", v); settingsSave(); }, "");
    second.texts = sourceTexts;
    second.names = otherJp ? sourceNamesUs : sourceNamesJp;
    second.count = 4;
    second.rowOnly().inSimple().alsoKeys("text_second_key text_second_button text_swap_key text_swap_button")
        .foundBy("swap languages, select+triangle, ctrl+t");
    known("text_second_key", N_("Second language"));
    known("text_second_button", N_("Second language"));
    known("text_swap_key", N_("Second language"));
    known("text_swap_button", N_("Second language"));
    static const char* const pictureKeys[2] = {"text_battle_pictures", "text_menus_pictures"};
    static const char* const pictureLabels[2] = {N_("Battle pictures with text"), N_("Menu pictures with text")};
    static const int pictureKinds[2] = {GT_BATTLE, GT_MENUS};
    for (int i = 0; i < 2; i++) {
        Spec& s = add(pictureKeys[i], pictureLabels[i], [](int c) { return gameTextPictures(c); },
                      [](int c, int v) { gameTextSetPictures(c, v); }, 0);
        s.arg = pictureKinds[i];
        s.describe({N_("The word pictures (menu and battle labels) from the same source: its own, or the pack's "
                       "pictures. From the next menu or battle.")})
            .rowOnly();
    }
    // Names as the player spells them (system/gametext.h "names"; gametext.cpp nameRows): per name the disc's
    // spelling, the original English release's, the Japanese release's or the player's own (rowOnly; the row draws
    // its own drop-down, each value previewing the spelling it gives). Value 2, the
    // retranslation's spelling earlier releases offered, is the disc's and never shown. Labels and previews are
    // the spellings read off the discs (nameLabelsRefresh): none until then. Custom: the player's own spelling,
    // written on the name entry screen (name_entry.cpp); name_<key>_custom keeps it, its row (Your spelling) shown
    // while Custom is chosen.
    static std::vector<std::array<char, 72>> nameLabels;
    static std::vector<std::array<std::array<char, 96>, 3>> valueTexts;
    static std::vector<std::string> customKeys;
    static std::vector<std::vector<const char*>> nameValues;
    nameLabels.reserve(gtNamesCount()); // c_str()s and buffers the table keeps: never moved
    valueTexts.reserve(gtNamesCount());
    customKeys.reserve(gtNamesCount());
    nameValues.reserve(gtNamesCount());
    for (int i = 0; i < gtNamesCount(); i++) {
        nameLabels.emplace_back();
        nameLabels.back()[0] = 0;
        valueTexts.emplace_back();
        auto& v = valueTexts.back();
        snprintf(v[0].data(), v[0].size(), "Disc");
        snprintf(v[1].data(), v[1].size(), "English");
        snprintf(v[2].data(), v[2].size(), "Japanese");
        nameValues.push_back({v[0].data(), v[1].data(), v[0].data(), v[2].data(), N_("Custom")});
        Spec& s = add(("name_" + std::string(gtNameKey(i))).c_str(), nameLabels.back().data(),
                      [](int n) { return gtNameChoice(n); }, [](int n, int v) { gtNameSetChoice(n, v); }, GT_NAME_DISC,
                      nameValues.back().data(), GT_NAME_CHOICES);
        s.arg = i;
        s.rowOnly().inSimple();
        customKeys.push_back("name_" + std::string(gtNameKey(i)) + "_custom");
        known(customKeys.back().c_str(), N_("Your spelling")).inSimple();
    }
    nameLabelBuffers = &nameLabels;
    nameValueBuffers = &valueTexts;
    // The text images chosen (files).
    known("text_image1", N_("Text images"));
    known("text_image2", N_("Text images"));
    // Controls
    // The four full Enhanced setups select Circle to confirm. The other presets, My setup and
    // Reset all leave the player's choice alone. Each release keeps a setting
    // of its own, which brings in the other's buttons: so the same two names, its own buttons first. The page draws
    // the running release's (sections.cpp controlsSection).
    static const char* const schemesUs[] = {N_("US: Cross confirms"), N_("Japanese: Circle confirms")};
    static const char* const schemesJp[] = {N_("Japanese: Circle confirms"), N_("US: Cross confirms")};
    static const char* const schemeHelp =
        N_("Which button confirms and which cancels, with Triangle and Square to match.");
    static const char* const schemeWords = "swap buttons, confirm button";
    add("jp_controls_us", N_("Control scheme"), [](int) { return padRegionalControls(0); },
        [](int, int v) { padSetRegionalControls(0, v); }, 0, schemesUs).inSimple()
        .foundBy(schemeWords)
        .describe({schemeHelp})
        .rowOnly();
    // A disc that comes with the Japanese buttons (pad.h padDiscControlsFollowed): the row on such a disc, whose
    // reset gives them back.
    add("disc_controls", N_("Control scheme"), [](int) { return padDiscControlsFollowed(); },
        [](int, int v) { padSetDiscControlsFollowed(v); }, 1, schemesUs).inSimple()
        .foundBy(schemeWords)
        .rowOnly();
    add("us_controls_jp", N_("Control scheme"), [](int) { return padRegionalControls(1); },
        [](int, int v) { padSetRegionalControls(1, v); }, 0, schemesJp).inSimple()
        .foundBy(schemeWords)
        .describe({schemeHelp})
        .rowOnly();
    add("auto_run", N_("Auto-run"), [](int) { return pcGameplayAutoRunSetting(); },
        [](int, int v) { pcGameplaySetAutoRun(v); }, 0).inSimple()
        .describe({N_("The party runs in fields without a button held, on foot or in a Gear. Hold the run button (Cancel) "
                      "to walk, and to make the shorter jump. Rooms where the game allows no running stay as they are, "
                      "and online play uses the original. Off: the original, hold the button to run.")});
    add("equip_pages", N_("Page through equipment"), [](int) { return pcGameplayEquipPagesSetting(); },
        [](int, int v) { pcGameplaySetEquipPages(v); }, 0).inSimple()
        .describe({N_("On the Equip screens and in shops, L1 and R1 move a page at a time through a list, as in the item list. "
                      "Off: the original, one line at a time.")});
    add("menu_comfort", N_("Comfort buttons"), [](int) { return pcGameplayMenuComfort(); },
        [](int, int v) { pcGameplaySetMenuComfort(v); }, 0).inSimple()
        .foundBy("sort items, best weapon, square")
        .describe({N_("In the game's own menu, Square does more. On the Item page it puts the items in order: by kind, "
                      "and pressed again by name. The order goes into your save as if you had moved the items yourself."),
                   N_("On the Equip screens it gives the member or the Gear shown the strongest weapon you have, by "
                      "attack power. Accessories, and guns with their ammunition, stay your choice.")});
    add("party_change_anywhere", N_("Party change (experimental)"), [](int) { return pcGameplayPartyChangeAnywhereSetting(); },
        [](int, int v) { pcGameplaySetPartyChangeAnywhere(v); }, 0).inSimple()
        .foundBy("members, swap")
        .describe({N_("Save first. On foot in a field, hold L2 alone for half a second to swap party members. For now "
                      "this works only on certain visits to Margie's cabin on the Yggdrasil, the guest lounge in Shevat "
                      "palace and the area around the rendezvous in Krelian's laboratory. More rooms will follow. "
                      "Always off online.")});
    add("pad_background", N_("Background input"), [](int) { return padBackgroundInput(); },
        [](int, int v) { padSetBackgroundInput(v); }, 0)
        .titled(N_("Controller works when the window is not focused"))
        .describe({N_("Off: the controller is ignored while another window has the focus. On: it plays either way.")});
    add("pad_stick_dpad", N_("Left stick as D-pad"), [](int) { return padStickDpad(); },
        [](int, int v) { padSetStickDpad(v); }, 1).inSimple()
        .titled(N_("Left stick drives the D-pad"))
        .describe({N_("Left stick drives the D-pad directions.")});
    add("pad_stick_deadzone", N_("Stick dead zone"), [](int) { return padStickDeadzone(); },
        [](int, int v) { padSetStickDeadzone(v); }, 50, nullptr)
        .foundBy("drift, stick drift")
        .unit = "%";
    // No preset sets it: the player's own controller (pad.h PAD_SYMBOLS_*, in this order).
    static const char* const buttonSymbols[] = {N_("Automatic"), N_("PlayStation"), N_("Xbox"), N_("Nintendo"),
                                                N_("Keyboard")};
    static_assert(IM_COUNTOF(buttonSymbols) == PAD_SYMBOLS_COUNT);
    add("button_symbols", N_("Button symbols"), [](int) { return padButtonSymbols(); },
        [](int, int v) { padSetButtonSymbols(v); }, PAD_SYMBOLS_AUTO, buttonSymbols, PAD_SYMBOLS_COUNT).inSimple()
        .describe({N_("The symbols the game's prompts and the menus show for a controller's buttons. Automatic: the "
                      "controller's own. PlayStation, Xbox or Nintendo: that family's on any controller, each for "
                      "the button in its place."),
                   N_("Keyboard: the keys bound to the buttons, drawn as keys.")});
    add("mouse_game", N_("Mouse in the game"), [](int) { return mouseGameEnabled(); },
        [](int, int v) { keySet("mouse_game", v != 0 ? 1 : 0); }, 0).inSimple()
        .describe({N_("Left click confirms, right click cancels, the wheel moves the cursor, the side buttons are L1 and "
                      "R1.")});
    add("mouse_point", N_("Click menu entries"), [](int) { return mousePointEnabled(); },
        [](int, int v) { keySet("mouse_point", v != 0 ? 1 : 0); }, 0)
        .describe({N_("A click on a main menu command or an item moves the game's cursor there and chooses it (an item: "
                      "click it again to use it).")});
    add("mouse_target", N_("Click battle targets"), [](int) { return mouseTargetEnabled(); },
        [](int, int v) { keySet("mouse_target", v != 0 ? 1 : 0); }, 0)
        .describe({N_("While the game asks for a target, a click on one chooses it. In an attack it aims; a click on the "
                      "aimed target is the confirm button.")});
    add("mouse_camera", N_("Drag to turn camera"), [](int) { return mouseCameraEnabled(); },
        [](int, int v) { keySet("mouse_camera", v != 0 ? 1 : 0); }, 0)
        .titled(N_("Drag to turn the camera"))
        .describe({N_("Drag sideways with the right button in fields and on the world map, as L1 and R1 turn it.")});
    add("menu_mouse", N_("Mouse in F1 menu"), [](int) { return skin::menuMouse() ? 1 : 0; },
        [](int, int v) { skin::setMenuMouse(v != 0); }, 0).inSimple()
        .describe({N_("Allow mouse hover, clicks and scroll wheel in the F1 settings menu, its Extras, and the startup "
                      "screen (off by default; touch input still works).")});
    add("menu_pointer", N_("Mouse pointer"), [](int) { return static_cast<int>(skin::menuPointer()); },
        [](int, int v) { skin::setMenuPointer(static_cast<skin::MenuPointer>(v)); },
        skin::MENU_POINTER_AUTO, skin::menuPointerNames, skin::MENU_POINTER_COUNT)
        .describe({N_("Show or hide the pointer in F1, its Extras, and the startup screen. Automatic follows Mouse in F1 "
                      "menu.")});
    static const char* const touchModes[] = {N_("Off"), N_("On"), N_("Automatic")};
    static const char* const touchLayouts[] = {N_("Buttons"), N_("Buttons and sticks")};
#ifdef __ANDROID__
    const int touchDefault = 2;
#else
    const int touchDefault = 0;
#endif
    // The touch pad is the device's: a setup saved on one is not another's.
    add("touch_pad", N_("Touch pad"), [](int) { return touchMode(); }, [](int, int v) { touchSetMode(v); },
        touchDefault, touchModes, 3).inSimple()
        .describe({N_("Automatic: shown from your first touch until you use a controller or a keyboard. The menu button "
                      "opens this menu, the four squares the hotkeys' row (save and load states, the disc, the picture). "
                      "Back opens and leaves the menu.")})
        .mine = false;
    add("touch_pad_layout", N_("Layout"), [](int) { return touchLayout(); },
        [](int, int v) { touchSetLayout(v); }, 0, touchLayouts, 2).inSimple()
        .titled(N_("Touch pad layout"))
        .describe({N_("Buttons and sticks adds a left stick that works like the D-pad. The free and battle cameras use "
                      "the right stick to turn and tilt. Hold L2 and move the stick up or down to zoom. Tap the "
                      "button over the stick to reset the view. The eye toggles first-person look on the Enhanced engine.")})
        .mine = false;
    {
        Spec& s = add("touch_pad_opacity", N_("Touch opacity"), [](int) { return touchOpacityPercent(); },
                      [](int, int v) { touchSetOpacityPercent(v); }, 50, nullptr).inSimple()
                      .titled(N_("Touch pad opacity"));
        s.unit = "%";
        s.mine = false;
    }
    {
        Spec& s = add("touch_pad_size", N_("Touch size"), [](int) { return touchSizePercent(); },
                      [](int, int v) { touchSetSizePercent(v); }, 100, nullptr).inSimple()
                      .titled(N_("Touch pad size"));
        s.unit = "%";
        s.mine = false;
    }
    add("free_camera", N_("Free camera"), [](int) { return pcFreeCameraEnabled(); },
        [](int, int v) { pcFreeCameraSet(v); }, 0).inSimple()
        .foundBy("zoom in, zoom out, rotate")
        .describe({N_("Turn and tilt the camera around the party with the right stick: on the world map with either "
                      "engine, in fields only with the Enhanced engine. Hold L2 and move the stick up or down to zoom "
                      "(keyboard: J/L turn, I/K tilt, U/O zoom). R3 or Home resets the view even with the stick held. "
                      "Scenes and rooms with a fixed camera keep the game's.")});
    static const char* const battleCamera[] = {NC_("camera", "The game's"), N_("Right stick")};
    add("battle_camera", N_("Battle camera"), [](int) { return pcBattleCameraMode(); },
        [](int, int v) { pcBattleCameraSetMode(v); }, 0, battleCamera, 2).inSimple()
        .foundBy("zoom in, zoom out, rotate, orbit")
        .describe({N_("Turn and tilt the camera in battles with the right stick. Hold L2 and move the stick up or down "
                      "to zoom (keyboard: J/L turn, I/K tilt, U/O zoom). R3 or Home resets the view even with the stick "
                      "held. Attacks keep their original camera moves, then your view returns. The Enhanced presets "
                      "select Right stick.")});
    add("free_camera_wall_transparency", N_("Wall transparency"), [](int) { return pcFreeCameraWallTransparency(); },
        [](int, int v) { pcFreeCameraSetWallTransparency(v); }, 0)
        .describe({N_("Fade walls and scenery that hide the character while using the free camera.")})
        .badges(ENHANCED);
    add("first_person_look", N_("First-person look"), [](int) { return pcFirstPersonEnabled(); },
        [](int, int v) { pcFirstPersonSet(v); }, 0).inSimple()
        .describe({N_("Press V or hold L2 and click L3 to enter or leave. Look with the right stick, I/J/K/L, or a right "
                      "mouse drag.")})
        .badges(ENHANCED);
    add("first_person_navigation", N_("First-person move"), [](int) { return pcFirstPersonNavigation(); },
        [](int, int v) { pcFirstPersonNavigationSet(v); }, 0).inSimple()
        .titled(N_("First-person navigation"))
        .describe({N_("With first-person look enabled, move relative to the view. When navigation is off, moving leaves "
                      "first-person view.")})
        .badges(ENHANCED);
    add("photo_mode", N_("Photo mode"), [](int) { return photoModeOn(); },
        [](int, int v) { photoModeSet(v); }, 0).inSimple()
        .foundBy("picture, screenshot")
#ifdef __ANDROID__
        .summarize(N_("Tap Photo or press Select + Circle to pause and take a picture. Photos go to the gallery."))
        .describe({N_("Tap Photo in the touch pad's top row, or press Select + Circle together on a gamepad: the game "
                      "stands still, text windows and menus go, and the camera is yours. Pictures go to the gallery. "
                      "In the Original engine the camera turns only as the game's own does. Not in movies, menus and "
                      "online play. While it is on, Select does its own job as you let it go.")});
#else
        .summarize(N_("Press P or Select + Circle to pause and hide the menus. Confirm saves a photo. Cancel resumes play."))
        .describe({N_("Press P, or Select + Circle together on a gamepad: the game stands still, text windows and menus "
                      "go, and the camera is yours. The confirm button saves the picture in your pictures folder, the "
                      "cancel button goes back to the same moment. In the Original engine the camera turns only as the "
                      "game's own does. Not in movies, menus and online play. While it is on, Select does its own job as "
                      "you let it go.")});
#endif
    static const char* const photoSizes[] = {N_("Screen size"), N_("Twice as large"), N_("Four times as large")};
    static const int photoScales[] = {1, 2, 4};
    add("photo_size", N_("Photo size"), [](int) { return photoSize(); },
        [](int, int v) { photoSetSize(v); }, 1, photoSizes, 3, photoScales).inSimple()
        .describe({N_("How large photo mode saves a picture. The larger ones are drawn finer, not only enlarged, up "
                      "to 12 times the PlayStation's resolution; with Resolution at 1x the pixels stay the PlayStation's. "
                      "With a TV shader a picture always has screen size.")});
    add("camera_invert_x", N_("Invert horizontal"), [](int) { return padCameraInvertX(); },
        [](int, int v) {
            padSetCameraInvertX(v);
            settingsSave();
        },
        0).inSimple()
        .describe({N_("Invert the right stick's horizontal turning for free camera, battle camera, world map and "
                      "first-person look.")});
    add("camera_invert_y", N_("Invert vertical"), [](int) { return padCameraInvertY(); },
        [](int, int v) {
            padSetCameraInvertY(v);
            settingsSave();
        },
        0).inSimple()
        .describe({N_("Invert the right stick's vertical tilting for free camera, battle camera, world map and "
                      "first-person look.")});
    add("camera_turn_speed", N_("Horizontal speed"), [](int) { return padCameraTurnSpeed(); },
        [](int, int v) {
            padSetCameraTurnSpeed(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .titled(N_("Camera horizontal speed"))
        .unit = "%";
    add("camera_tilt_speed", N_("Vertical speed"), [](int) { return padCameraTiltSpeed(); },
        [](int, int v) {
            padSetCameraTiltSpeed(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .titled(N_("Camera vertical speed"))
        .unit = "%";
    add("camera_stick_deadzone", N_("Right stick dead zone"), [](int) { return padCameraDeadzone(); },
        [](int, int v) {
            padSetCameraDeadzone(v);
            settingsSave();
        },
        20, nullptr)
        .foundBy("drift, stick drift")
        .unit = "%";
    static const char* const vibration[] = {N_("Off"), N_("The game's"), NC_("vibration", "Enhanced")};
    static const char* const vibrationHints[] = {
        N_("No controller vibration."),
        N_("As on a DualShock. Xenogears itself vibrates only in the gear battling arena, with the arena's Vibration "
           "option on."),
        N_("Adds vibration for hits taken and dealt, knock-outs, Gear impacts, deathblows, camera shakes and selected "
           "sounds such as heartbeats and heavy footsteps.")};
    add("vibration", N_("Vibration"), [](int) { return rumbleMode(); },
        [](int, int v) {
            rumbleSetMode(v);
            settingsSave();
        },
        RUMBLE_GAME, vibration, 3).inSimple()
        .foundBy("rumble")
        .perValue(vibrationHints);
    add("vibration_strength", N_("Vibration strength"), [](int) { return rumbleStrength(); },
        [](int, int v) {
            rumbleSetStrength(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .foundBy("rumble")
        .unit = "%";
    // Gameplay
    add("speedup", N_("Speedup"), [](int) { return speedupEnabled() != 0 ? 1 : 0; },
        [](int, int v) { speedupSetEnabled(v); }, 0).inSimple()
        .foundBy("loading times, load times, slowdown")
        .describe({N_("Shorter waits, not a faster game: for that, Battle speed and Field speed. Reduces card and "
                      "loading waits and stalls in fields and battles, and turns on Motion smoothing. Gameplay, movies "
                      "and audio stay at normal speed. Off: the original timing.")});
    add("ps1_frame_rate", N_("PS1 frame rate"), [](int) { return ps1timeFrameRateOn() != 0 ? 1 : 0; },
        [](int, int v) { ps1timeSetFrameRate(v); }, 0)
        .summarize(N_("Recreates PS1 frame drops at normal game speed. Unavailable online or with speed boosts."))
        .describe({N_("Draws heavy scenes as slowly as the PS1 did: each picture takes the vblanks the console's CPU "
                      "needed for it, from a model of its time (an idle Gear battle shows a new picture every third "
                      "vblank). The game keeps its speed. Original engine only; Speedup, Battle speed, Field speed and "
                      "online play leave it off. Off: every picture the game asks for, as fast as the PC draws it.")});
    static const char* const battleSpeedNames[] = {N_("Off"), "1x", N_("2x"), N_("4x")};
    static const int battleSpeedValues[] = {0, 1, 2, 4};
    add("battle_speed", N_("Battle speed"), [](int) { return battleSpeedChosen(); },
        [](int, int v) { battleSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues).inSimple()
        .foundBy("fast forward, turbo")
        .summarize(N_("Tab or Select + R2 cycles battle speed. Menus and dialogue stay at 1x. Off disables the shortcut."))
        .describe({N_("Character and Gear battles at 2x or 4x: the game runs that many of its own frames per picture, so "
                      "turns, damage and every random roll come as at 1x, only sooner. Music keeps its tempo; sound "
                      "effects keep their pitch. Menus, target selection, dialogue and the first moments of each attack "
                      "name run at 1x. In a battle, Tab (or Select + R2 together on a gamepad) steps 1x, 2x, 4x. Off: "
                      "the original speed, and the control does nothing."),
                   N_("Space toggles Battle speed and Field speed together. Set speed_key in settings.ini to change the key or use none to disable it.")})
        .alsoKeys("battle_speed_key speed_key");
    add("field_speed", N_("Field speed"), [](int) { return fieldSpeedChosen(); },
        [](int, int v) { fieldSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues).inSimple()
        .foundBy("fast forward, turbo")
        .summarize(N_("Tab or Select + R2 speeds up travel, scenes and dialogue. Menus, movies and battles keep their own speed."))
        .describe({N_("The field and the world map at 2x or 4x, their scenes and dialogue included: the game runs that "
                      "many of its own frames per picture. Menus, movies and battles keep their own speed (Battle speed "
                      "is the battles'). On the field and the world map, Tab (or Select + R2 together on a "
                      "gamepad) steps 1x, 2x, 4x; while this is on, Select there does its own job (the area map, the "
                      "minimap) as you let it go, and nothing when pressed with L1, R1, L2, R2 or Square. Off and 1x: "
                      "the original speed; off, the control does nothing."),
                   N_("Space toggles Battle speed and Field speed together. Set speed_key in settings.ini to change the key or use none to disable it.")})
        .alsoKeys("field_speed_key speed_key");
    // The speed controls' hotkeys are read by battlespeed.c.
    known("battle_speed_key", N_("Battle speed"));
    known("field_speed_key", N_("Field speed"));
    known("speed_key", N_("Game speed toggle"));
    add("speedup_transitions", N_("Speedup transitions"), [](int) { return transitionSpeedChosen() != 0 ? 1 : 0; },
        [](int, int v) { transitionSpeedSetChosen(v); }, 0)
        .summarize(N_("Speeds up menu transitions, room changes and battle intros by 4x. Music stays at normal speed."))
        .describe({N_("Opening the main menu from the field or the world map and closing it, going from room to room on "
                      "the field, and the way into a battle (the wait after an encounter, the shatter and the battle's "
                      "loading), at 4x: the fades, the loads and the animations pass in a quarter of the time (with "
                      "Speedup as well, about half a second for the menu each way, a quarter of a second for a room "
                      "change and under a second into a battle). The menu itself, the field, the battle and every "
                      "other screen keep their speed; music keeps its tempo. Off: the original transitions.")});
    add("dialogue_backlog", N_("Dialogue backlog"), [](int) { return backlogChosen() != 0 ? 1 : 0; },
        [](int, int v) { backlogSetChosen(v); }, 0).inSimple()
        .summarize(N_("H or Select + Square opens recent dialogue and captions. Triangle switches languages in the log."))
        .describe({N_("Keeps the text the game shows (the field's and the world map's windows, a battle's story lines and "
                      "a movie's captions), so a line passed too soon can be read again: H, or Select + Square together "
                      "on a gamepad, opens it over the paused game, in the game's own window and letters. Up and Down "
                      "scroll, L1 and R1 a page; the cancel button, H or Select + Square closes it. While it is on, "
                      "Select on the field, the world map and in battles does its own job as you let it go, and nothing "
                      "when pressed with Square or a shoulder button. Off: nothing is kept."),
                   N_("The log opens in your configured language. Press Triangle to switch languages in the log only.")});
    static const char* const hz60[] = {N_("Off: 30 frames per second"), N_("On: 60 frames per second")};
    add("field60", N_("60 Hz fields"), [](int) { return pcGameplayField60(); },
        [](int, int v) { pcGameplaySetField60(v); }, 0, hz60).inSimple()
        .foundBy("60fps, fps, frame rate")
        .describe({N_("Walking and the camera move at 60 frames per second in fields instead of 30. Speed, scripts "
                      "and random encounters stay as on the PlayStation. The few rooms made for 20 or 15 frames per "
                      "second follow 20 and 15 fps rooms. Takes effect at once.")})
        .badges(ENHANCED)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("worldmap60", N_("60 Hz world map"), [](int) { return pcGameplayWorldmap60(); },
        [](int, int v) { pcGameplaySetWorldmap60(v); }, 0, hz60).inSimple()
        .foundBy("60fps, fps, frame rate")
        .describe({N_("The world map moves at 60 frames per second instead of 30. Speed and random encounters stay "
                      "as on the PlayStation; its story scenes keep 30. Takes effect at once.")})
        .badges(ENHANCED)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("battle60", N_("60 Hz battles"),
        [](int) { return storedBool("battle60", engineThis() == ENGINE_ENHANCED ? 1 : 0); }, // as gameplay.c reads it
        [](int, int v) { pcGameplaySetBattle60(v); }, 0, hz60).inSimple()
        .foundBy("60fps, fps, frame rate")
        .describe({N_("Gears and what follows them move at 60 frames per second in battle. Turns, damage and luck "
                      "stay exactly the PlayStation's. Takes effect at once.")})
        .badges(ENHANCED)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    static const char* const slowRooms[] = {N_("Authored rate"), N_("60 Hz")};
    add("field60slow", N_("20 and 15 fps rooms"),
        [](int) { return pcGameplayField60SlowSetting(); },
        [](int, int v) {
            settingsDescribe("field60slow", "field60slow: 1 (default) runs the fields authored at 20 or 15 frames per "
                                            "second at 60 Hz with 60 Hz fields, 0 keeps their own cadence");
            keySet("field60slow", v != 0 ? 1 : 0);
        },
        1, slowRooms)
        .describe({N_("A few rooms in the original game run at 20 or 15 frames per second instead of 30. With 60 Hz "
                      "fields on, 60 Hz smooths them to 60 as well (the default); Authored rate keeps their original "
                      "20 or 15.")})
        .badges(ENHANCED | RESTART);
    add("interpolation", N_("Motion smoothing"),
        [](int) { return storedBool("interpolation", 1); }, // as interpolation.c reads it
        [](int, int v) { interpolationSetEnabled(v); }, 1).inSimple()
        .foundBy("frame rate, lag, input lag")
        .describe({N_("Fields and the world map move smoothly, with pictures added between the game's own. Each comes "
                      "a little later: usually 33 ms, up to 67 ms in slower scenes."),
                   N_("Works with Speedup on. Gameplay, animation pictures, text, lighting and audio keep their "
                      "original timing. Scene cuts use the original picture.")});
    add("interpolation_hz", N_("Motion display rate"), [](int) { return presentationRate(); },
        [](int, int v) { presentationSetRate(v); }, 60, rateNames, 5, rateValues)
        .foundBy("frame rate, fps, 120hz, 144hz, 240hz")
        .describe({N_("How many pictures a second Motion smoothing shows. Choose your display's refresh rate: more "
                      "than it can show is wasted work."),
                   N_("60 Hz by default with Speedup on. Shader presets and unsupported scenes keep the original "
                      "rate. VRR depends on your display and desktop.")});
    add("original_bug_fixes", N_("Original-game bug fixes"), [](int) { return pcGameplayOriginalBugFixes(); },
        [](int, int v) { pcGameplaySetOriginalBugFixes(v); }, 0).inSimple()
        .summarize(N_("Mends mistakes of the original game in its shops, menus, portraits, battles and field sounds."))
        .describe({N_("Mends mistakes of the original game in its shops, menus, portraits, battles and field sounds."),
                   N_("Fixes Gear-shop Ether amp, Billy's ammo elements on equipment/status refresh, Billy's item shop "
                      "attack preview, missing/stray portrait pixels on the next portrait load, Def UP, a name's "
                      "final 's' (US), the shop's Buy/Sell/Exit arrow (US), MP for EP in the party menu, field sound "
                      "loops a menu cut off, and a "
                      "jump pressed just as a random battle comes (the battle then starts when you land)."),
                   N_("Closes the gap in Fei's arm when he runs away from the camera.")});
    // A Perfect Works Build disc (system/perfectworks.h): its rows show only with one in the drive.
    add("perfect_works", N_("Perfect Works"), [](int) { return perfectWorksSetting(); },
        [](int, int v) { perfectWorksSetSetting(v); }, 1).inSimple()
        .rowOnly();
    add("perfect_works_original_words", N_("Original word pictures"), [](int) { return perfectWorksOriginalWords(); },
        [](int, int v) { perfectWorksSetOriginalWords(v); }, 0)
        .describe({N_("The words the menus and battles draw as pictures (New Game, Deathblows...) as the original "
                      "release has them, read from your unpatched US disc beside these discs, instead of as Perfect "
                      "Works redrew them. A menu or battle shows them the next time it opens.")})
        .rowOnly();
    add("perfect_works_fixes", N_("Perfect Works fixes"), [](int) { return perfectWorksFixesSetting(); },
        [](int, int v) { perfectWorksSetFixes(v); }, 0)
        .describe({N_("Where Perfect Works' own program does not do what its documents describe, plays it as they "
                      "describe. Off: as Perfect Works ships.")})
        .rowOnly();
    add("uninterrupted_combos", N_("Uninterrupted combos"), [](int) { return pcGameplayUninterruptedCombos(); },
        [](int, int v) { pcGameplaySetUninterruptedCombos(v); }, 0).inSimple()
        .describe({N_("A Combo's deathblows follow one another without a break: no charge-up pose before each one after "
                      "the first, and the jump back into the ready stance only where a deathblow needs it (to start on "
                      "the enemy's far side, or well away from where the last one ended). The moves, their damage, AP "
                      "and deathblow learning stay the game's own. Off: the original.")});
    add("disable_battle_flashes", N_("Disable battle flashes"), [](int) { return pcGameplayDisableBattleFlashes(); },
        [](int, int v) { pcGameplaySetDisableBattleFlashes(v); }, 0).inSimple()
        .foundBy("epilepsy, photosensitive, seizure, flashing")
        .describe({N_("Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes "
                      "when performing attacks. Fades to and from black stay as they are. Off: the original.")});
    static const char* const difficulty[] = {N_("Normal"), N_("Hard")};
    add("difficulty", N_("Difficulty"), [](int) { return pcGameplayHardMode(); },
        [](int, int v) { pcGameplaySetHardMode(v); }, 0, difficulty).inSimple()
        .foundBy("hard mode")
        .describe({N_("Hard usually uses 2x enemy HP and 1.5x attack and ether, with boss, story and support exceptions. "
                      "Character starts and Gear equipment stay original. Battle changes apply when the next fight "
                      "loads. Advanced settings also set each enemy stat apart.")});
    static const char* const statNames[] = {N_("Enemy HP"),      N_("Enemy attack"),        N_("Enemy ether"),
                                            N_("Enemy defence"), N_("Enemy ether defence"), N_("Enemy agility")};
    for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT && stat < 6; stat++) {
        Spec& s = add(pcGameplayEnemyKey(stat), statNames[stat], [](int a) { return pcGameplayEnemyMultiplier(a); },
                      [](int a, int v) { pcGameplaySetEnemyMultiplier(a, v); }, 100, nullptr);
        s.arg = stat;
        s.unit = "%";
        if (stat < 2) s.searched = "easy mode"; // (HP and attack, below 100%)
    }
    add("encounter_rate", N_("Random encounters"), [](int) { return pcGameplayEncounterRate(); },
        [](int, int v) { pcGameplaySetEncounterRate(v); }, 100, nullptr).inSimple()
        .foundBy("no encounters, random battles")
        .unit = "%";
    static const char* const rewardNames[] = {N_("EXP from random battles"), N_("Gold from random battles"),
                                              N_("EXP from story battles"), N_("Gold from story battles")};
    static const char* const rewardWords[] = {"random exp, xp, experience, grind, level up",
                                              "random gold, money, grind",
                                              "scripted exp, scripted, xp, experience",
                                              "scripted gold, scripted, money"};
    for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT && reward < 4; reward++) {
        Spec& s = add(pcGameplayRewardKey(reward), rewardNames[reward], [](int a) { return pcGameplayRewardMultiplier(a); },
                      [](int a, int v) { pcGameplaySetRewardMultiplier(a, v); }, 100, nullptr);
        s.arg = reward;
        s.simple = reward == GAMEPLAY_REWARD_EXP || reward == GAMEPLAY_REWARD_GOLD; // (scripted: fine-tuning)
        s.unit = "%";
        s.searched = rewardWords[reward];
    }
    add("deathblow_learning", N_("Deathblow learning"), [](int) { return pcGameplayDeathblowLearning(); },
        [](int, int v) { pcGameplaySetDeathblowLearning(v); }, 100, nullptr).inSimple()
        .unit = "%";
    add("deathblow_hints", N_("Deathblow hints"), [](int) { return pcGameplayDeathblowCoachSetting(); },
        [](int, int v) { pcGameplaySetDeathblowCoach(v); }, 0).inSimple()
        .foundBy("skills, practice")
        .describe({N_("On the Skills page, hints replace the progress bar. The percentage stays. A hidden Deathblow "
                      "shows ?????? in place of its name."),
                   N_("The hints cycle through the button strings you still need and how many more times to use each. "
                      "They also show the required level (LV) if yours is too low. Only attacks on foot count. Longer "
                      "strings also train the shorter ones in them.")});
    static const char* const enemyInfo[] = {N_("Off"), N_("Always"), N_("HP once beaten")};
    add("enemy_info", N_("Enemy info"), [](int) { return pcGameplayEnemyInfoMode(); },
        [](int, int v) { pcGameplaySetEnemyInfoMode(v); }, 0, enemyInfo, 3).inSimple()
        .summarize(N_("Tap Select to see enemy HP and status. When targeting, only the selected enemy appears."))
        .describe({N_("Select, pressed and released on its own, opens and closes a window at the bottom center of the "
                      "battle with each enemy's name, HP and active statuses, named as the game names them; while you "
                      "choose a target, only the enemy under the cursor. Hidden enemies are not listed; weaknesses stay "
                      "hidden. HP once beaten: an enemy's HP appears only once you have defeated that kind of enemy "
                      "before, as the extras' bestiary records it (kept with your settings, across games: a boss beaten "
                      "in one game shows its HP in the next). Select with L1, R1, L2 or R2 is another control (Select + "
                      "R2: battle speed).")});
    static const char* const turnModes[] = {N_("Off"), N_("After Select"), N_("Always")};
    add("turn_order", N_("Turn order"), [](int) { return pcGameplayTurnOrderMode(); },
        [](int, int v) { pcGameplaySetTurnOrder(v); }, GAMEPLAY_TURN_ORDER_OFF, turnModes, IM_COUNTOF(turnModes))
        .inSimple()
        .describe({N_("With After Select, tap Select to show or hide the order. With Always, it stays on for the whole "
                      "battle. The column on the right starts with whoever acts now."),
                   N_("Darker pictures, shown only in the first five places, are estimates because the game sets part "
                      "of each wait at random only when a turn ends. The list ends once everyone still fighting has "
                      "appeared. It never shows what an enemy will do. Off in versus battles and online.")});
    static const char* const turnCounts[] = {"3", "4", "5", "6", "7", "8"};
    static const int turnValues[] = {3, 4, 5, 6, 7, 8};
    add("turn_order_count", N_("Turns shown"), [](int) { return pcGameplayTurnOrderCount(); },
        [](int, int v) { pcGameplaySetTurnOrderCount(v); }, 8, turnCounts, IM_COUNTOF(turnCounts), turnValues)
        .inSimple().foundBy("turn order")
        .describe({N_("Show up to this many turns. A fast fighter can appear twice before everyone has "
                      "appeared once.")});
    add("battle_retry", N_("Retry lost battles"), [](int) { return pcGameplayBattleRetry(); },
        [](int, int v) { pcGameplaySetBattleRetry(v); }, 0).inSimple()
        .describe({N_("When the party falls in a battle that would end the game, choose Retry to fight it again from its "
                      "start, with the items, HP and Gears you had. Story battles you are meant to lose stay as they are. "
                      "Difficulty changed here before you choose applies to the retry.")});
    // Cheats (gameplay.c, port/src/game/battle/cheats.c): four on/off, one-hit kills by battle class.
    static const char* const cheatNames[] = {N_("Invincible party"), N_("Infinite EP"), N_("Infinite Gear fuel"),
                                              N_("Items not used up"), N_("One-hit kills")};
    static const char* const cheatHelp[] = {
        N_("Party members take no damage in battle, on foot or in a Gear, and no status knocks them out. Damage "
           "numbers still show. Story battles you are meant to lose stay as they are. Off: the original."),
        N_("The party's EP is full in every battle, and Ethers and abilities cost none. Enemies cannot drain it. "
           "Off: the original."),
        N_("Gears start every battle with a full tank, and attacks and Gear abilities use no fuel. Enemies cannot "
           "drain it. Off: the original."),
        N_("Items used in battle or from the menu stay in your inventory. Off: the original."),
        N_("Any hit from the party that does damage defeats the enemy. Random battles: only the encounters the "
           "encounter rate controls. All battles: bosses and story fights too. Story battles you are meant to lose "
           "stay as they are. Off: the original.")};
    static const char* const oneHitNames[] = {N_("Off"), N_("Random battles"), N_("All battles")};
    for (int cheat = 0; cheat < PC_CHEAT_COUNT && cheat < 5; cheat++) {
        bool oneHit = cheat == PC_CHEAT_ONE_HIT_KILLS;
        Spec& s = add(pcGameplayCheatKey(cheat), cheatNames[cheat], [](int a) { return pcGameplayCheatSetting(a); },
                      [](int a, int v) { pcGameplaySetCheat(a, v); }, 0, oneHit ? oneHitNames : offOn, oneHit ? 3 : 2);
        s.arg = cheat;
        s.simple = true; // optional, as the enhancements are (user)
        if (cheat == PC_CHEAT_INVINCIBLE) s.searched = "god mode, easy mode";
        s.describe({cheatHelp[cheat]});
    }
    add("text_speed", N_("Text speed"), [](int) { return pcGameplayTextSpeed(); },
        [](int, int v) { pcGameplaySetTextSpeed(v); }, 1, speedNames, 6, speedValues).inSimple()
        .describe({N_("How fast dialogue appears. Pauses stay. Timed and slow text, such as lines that close by "
                      "themselves or are cut off, keeps its original pace.")});
    add("text_hold_fast", N_("Text speed while holding confirm"), [](int) { return pcGameplayTextHold(); },
        [](int, int v) {
            settingsDescribe("text_hold_fast", "Dialogue text while holding confirm: 0=off, 1=instant, 2..8=steps per frame");
            keySet("text_hold_fast", v);
        }, 0, holdNames, IM_COUNTOF(holdNames), holdValues).inSimple()
        .describe({N_("Choose how text appears while holding confirm. Off keeps the normal speed. "
                      "For settings from 2x through 8x, the faster of the normal and selected speeds applies. "
                      "Instant shows the rest of the page at once. Press again to advance a page manually.")});
    add("text_auto_advance", N_("Auto-advance text"), [](int) { return pcGameplayTextAutoAdvance(); },
        [](int, int v) { pcGameplaySetTextAutoAdvance(v); }, 0, autoNames, 6, autoValues).inSimple()
        .describe({N_("A finished page continues by itself after this long, in fields and battle. Choices always wait "
                      "for you.")});
    add("chest_messages", N_("Chest item messages"), [](int) { return pcGameplayChestMessages(); },
        [](int, int v) { pcGameplaySetChestMessages(v); }, 1).inSimple()
        .foundBy("chest notifications, loot, pickup")
        .describe({N_("Show what you found in the game's dialogue window. Turn this off to collect items from chests "
                      "without pressing confirm. You'll still see a warning if your inventory is full.")});
    // Saves
    add("state_buttons", N_("Save state buttons"), [](int) { return stateButtonsOn() != 0 ? 1 : 0; },
        [](int, int v) { stateButtonsSet(v); }, 0)
        .foundBy("quick save, quick load")
        .describe({N_("On a gamepad: Select+R1 saves to the selected slot and Select+L1 loads it. While this is on, "
                      "Select alone reaches the game when you let go of it, not when you press it.")});
    add("rewind", N_("Rewind"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.on != 0 ? 1 : 0;
        },
        [](int, int v) { rewindSetOn(v); }, 0)
        .describe({N_("Hold R (End when R plays a button) or Select+L2 on a gamepad to go back; let go to play on "
                      "from there.")});
    static const char* const secondNames[] = {"10 s", "30 s", "60 s", "120 s"};
    static const int secondValues[] = {10, 30, 60, 120};
    add("rewind_seconds", N_("How far back"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.seconds;
        },
        [](int, int v) { rewindSetSeconds(v); }, 30, secondNames, 4, secondValues)
        .describe({N_("The seconds of play rewind keeps (with Rewind on). 30 s by default.")});
    static const char* const smoothness[] = {N_("Smoothest"), N_("Balanced"), N_("Best performance")};
    static const int intervalValues[] = {1, 2, 4};
    add("rewind_interval", N_("Rewind smoothness"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.interval;
        },
        [](int, int v) { rewindSetInterval(v); }, 2, smoothness, 3, intervalValues)
        .foundBy("capture every n frames, rewind interval")
        .describe({N_("Capture every 1, 2 or 4 frames. More frequent captures make rewind smoother but use more CPU.")});
    add("rewind_budget", N_("Rewind memory"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.budget;
        },
        [](int, int v) { rewindSetBudget(v); }, 256, budgetNames, 4, budgetValues)
        .describe({N_("The memory rewind takes at most: when it is full, the oldest captures go first. 256 MB by "
                      "default.")});
    static const char* const threadCounts[] = {"1", "2", "4"};
    add("rewind_lanes", N_("Compare threads"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.lanes;
        },
        [](int, int v) { rewindSetLanes(v); }, 4, threadCounts, 3, intervalValues)
        .describe({N_("More threads can speed up rewind captures on CPUs with spare cores.")})
        .mine = false;
    // The memory cards in the slots and the discs (images chosen; Saves, System > Discs and BIOS).
    known("card1", N_("Image"));
    known("card2", N_("Image"));
    known("disc2", N_("Other disc")).inSimple();
    known("bios", N_("BIOS (kanji)")).inSimple();
    add("disc_swap", N_("Automatic disc swap"), [](int) { return cdSwapAutomatic(); },
        [](int, int v) { cdSwapSetAutomatic(v); }, 1).inSimple()
        .describe({N_("Swap automatically when the game asks for the other disc.")});
    // System
    static const char* const engines[] = {N_("Original"), N_("Enhanced")};
    add("engine", N_("Engine"), [](int) { return engineSetting() >= 0 ? engineSetting() : engineThis(); },
        [](int, int v) { engineSetSetting(v); }, 0, engines).inSimple()
        .badges(RESTART)
        .def = [](int) { return engineThis(); };
    add("pause_minimized", N_("Pause when minimised"), [](int) { return settingsBool("pause_minimized", 0); },
        [](int, int v) {
            settingsDescribe("pause_minimized", "pause_minimized: 1 pauses the game while its window is minimised "
                                                "(0, default: it plays on)");
            keySet("pause_minimized", v != 0 ? 1 : 0);
        },
        0)
        .describe({N_("While the window is minimised the game waits as while this menu is open: its clock stands still "
                      "and the sound fades out and back. A handheld's suspend and an app switch always pause it.")});
    // The player's choice of contact is independent of presets and Reset all.
    // Only releases with the updater can act on the preference.
    static const char* const updateNames[] = {N_("Ask at the next start"), N_("Once a day"), N_("Never")};
    add("update_check", N_("Check for updates"), [](int) { return (int)updateSetting(); },
        [](int, int v) {
            updateSetSetting((UpdateSetting)v);
#ifdef XG_UPDATER
            if (v == UPDATE_ON) updateStart(0); // due at once when never checked (or a day ago)
#endif
        },
        UPDATE_ASK, updateNames, 3).inSimple()
        .describe({N_("Once a day at most, the game asks GitHub for the latest release's update file and its signature "
                      "(two small files), or the project's site (exodus.agartha.digital) if GitHub does not answer; "
                      "nothing about you is sent. A new version shows here and in a corner note. Ask: the question "
                      "before the game, at the next start.")})
        .rowOnly();
    known("update_skip", N_("New version")).inSimple();
    // Achievements (achievements.cpp): casual mode only, off by default. The player's account, not a look: no preset
    // sets it, nor My setup, so the preset chosen stays the active one with it on.
    static const char* const achievementNames[] = {N_("Off"), N_("Casual")};
    add("achievements", N_("Achievements"), [](int) { return achievementsSetting(); },
        [](int, int v) { achievementsSetSetting(v); }, 0, achievementNames, 2).inSimple().notInPresets()
        .describe({N_("Earn this game's achievements on your RetroAchievements account (retroachievements.org) "
                      "in its casual mode. Off: nothing is sent. Casual: the game sends your user name and "
                      "sign-in key, which disc you play, what you earn and when, how long you play and roughly "
                      "where you are in the story. RetroAchievements also sees your IP address, the port's "
                      "version and your system.")});
    // Diagnostics (diagnostics.cpp): the overlay and its hotkeys.
    static const char* const overlayNames[] = {N_("Off"), N_("On: a panel in the corner")};
    add("perf_overlay", N_("Performance overlay"), [](int) { return diagnosticsOverlay(); },
        [](int, int v) { diagnosticsSetOverlay(v); }, 0, overlayNames)
        .foundBy("fps counter")
        .alsoKeys("perf_overlay_key");
    known("perf_overlay_key", N_("Performance overlay"));
    known("perf_log_key", N_("Performance log"));
    known("effects_compare_key", N_("Compare effects"));
    known("replacements_ab_key", N_("Compare replacements"));
    // My setup's store (Presets).
    known("preset_mine", N_("My setup"));
    return t;
}

const Spec* findSpec(const char* key, size_t n = std::string::npos) {
    std::string k = n == std::string::npos ? std::string(key) : std::string(key, n);
    for (const Spec& s : table()) {
        if (s.key == k) return &s;
    }
    return nullptr;
}

// The table's entries for a row's keys (separated by spaces). A key the table does not have is
// said once (every row's keys are the table's: tools/test_options_table.py).
std::vector<const Spec*> specsOf(const char* keys) {
    static std::vector<std::string> unknown;
    std::vector<const Spec*> out;
    for (const char* p = keys; p != nullptr && *p != '\0';) {
        while (*p == ' ') p++;
        const char* end = p;
        while (*end != '\0' && *end != ' ') end++;
        if (end > p) {
            const Spec* s = findSpec(p, (size_t)(end - p));
            if (s != nullptr) {
                out.push_back(s);
            } else if (std::find(unknown.begin(), unknown.end(), std::string(p, end)) == unknown.end()) {
                unknown.emplace_back(p, end);
                fprintf(stderr, "ui: a row names %s, which the options table does not have\n", unknown.back().c_str());
            }
        }
        p = end;
    }
    return out;
}

bool anyChanged(const std::vector<const Spec*>& specs) {
    for (const Spec* s : specs) {
        if (s->isChanged()) return true;
    }
    return false;
}

void restoreAll(const std::vector<const Spec*>& specs) {
    for (const Spec* s : specs) {
        if (s->isChanged()) {
            fprintf(stderr, "ui: reset %s (%s -> %s)\n", s->key.c_str(), s->showNow().c_str(), s->showDefault().c_str());
            s->restore();
        }
    }
    settingsSave();
}

// ---- pages, groups and rows --------------------------------------------------------------

enum Mode { MODE_NORMAL, MODE_FILTER, MODE_INDEX, MODE_PREVIEW, MODE_READ };
Mode mode = MODE_NORMAL;

// A category of a category page (opt::categories): one of its groups, as the page's root lists them.
struct Category {
    std::string id;    // the group's heading (N_)
    int rows = 0;      // its rows (and plain blocks) the settings mode in use shows
    int names = 0;     // the names given to words so far (a part's rows by their part's, once)
    std::string words; // its rows' labels, translated: its description at the page's root
};

struct Page {
    bool active;
    bool categories;               // a category page: its root lists its groups, one opens its rows
    std::string activeCategory;    // the group open (MODE_NORMAL; empty: the list)
    std::vector<Category> cats;    // this pass's groups
    int section;
    bool stackedPage, stacked;
    bool tableOpen;
    bool tableOverride; // IDStack has pg.groupTableId pushed over a split/fullWidth table
    int tableIdDepth; // IDStack size right after BeginTable (preserved across fullWidth)
    ImGuiID groupTableId; // first table ID of the current group/part (kept stable across auto-stacking)
    float labelColWidth; // fixed column 0 width of the current 2-column table
    int tables;
    int splitTables;
    std::string group;
    int groupFlags;
    bool groupOpen;
    std::string part; // the part of the group its rows are in now (opt::part; empty: none)
    bool partNamed;   // that part is in its category's words
    bool markPending; // the group's heading began a block: its first row joins it
    bool tail;        // the last row's own description lines (and inline Reset) are still to be written
    const char* tailNote; // a specRow's key: its override note (overrideNote) after the row's lines
    bool rowChanged;
    bool aligned;     // the row's controls are in a group: right-aligned to the pane's edge
    bool rowLeft;     // this row starts at the column's left edge even when single-line (paths, boxes, plainValue)
    bool fullRow;     // underLabel() opened a 1-column table for this row (closed on emitTail)
    PathCols pathCols; // page/group column widths for pathLine()
    ImGuiID alignId;
    float alignAvail; // full right-column width for this row (invalidates stale rowWidths on resize)
    float alignShift; // x shift applied this frame (0 on an unshifted measurement pass)
    ImVec2 labelEnd;  // the lower right corner of the row's label
    float controlX;   // where a line of its controls starts
    bool reached;     // one of them starts left of that, over what the label leaves free (reachLeft)
    std::string rowLabel;
    std::vector<const Spec*> rowSpecs;
    int changedInGroup;
    std::string submenu;         // submenu currently being traversed (empty at root)
    std::string submenuLabel;
    std::string activeSubmenu;   // submenu open in this section (MODE_NORMAL)
    bool visitedSubmenu;         // the open category still offers this submenu
    std::string extrasTarget;    // current viewer, also for Only changed without an index
    bool inActiveSubmenu;        // currently inside activeSubmenu's body
    bool activeSubmenuSimple;    // that submenu says SIMPLE (Simple settings draw its plain() blocks)
    bool headingPending;         // a part's heading, or in Simple settings the group's, waits for its first shown row
    bool indexedRow;             // the last row() registered an entry in entries.back() during MODE_INDEX
    int changedInSubmenu;
    std::string lastHeading; // the Search page: the section and group shown last
} pg;

struct RowRecord {
    float y;
    float labelX; // where the label starts: the cursor's pointer goes left of it
    std::vector<const Spec*> specs;
    bool plain = false; // not a row: a plain() block's start (no label to point at)
    float controlY = -FLT_MAX; // where its control's line starts, when that is under the label's
    float endY = FLT_MAX; // a Search heading can end the row before the next row starts
};
std::vector<RowRecord> rowsNow;
int currentRow = -1; // the row the cursor (or the mouse) was on last frame
bool currentChanged; // and whether it differs from its default (the footer's reset hint)
std::map<std::string, bool> groupOpenState;   // section/group: a collapsed group opened
std::map<std::string, int> groupChangedCount; // section/group: its rows that differ, last drawn
std::map<int, std::string> sectionSubmenu;      // section -> active submenu id
std::map<int, std::string> sectionSubmenuLabel; // section -> active submenu label (N_())
std::map<int, std::string> returnSubmenu;       // section -> submenu id to focus after popping back
std::map<std::string, int> submenuChangedCount; // section/submenu -> changed row count
bool submenuEntered;
// Right-aligned values: each row's controls' width last frame (they are laid
// out from where that width ends at the pane's right edge), and the rows whose
// controls take more than a line (left as they are: shifting them would wrap them).
std::map<ImGuiID, float> rowWidths;
std::map<ImGuiID, float> rowColAvail;
std::map<ImGuiID, bool> rowNoAlign;

// The Search page's index: each row's words.
struct Entry {
    int section = -1;
    std::string submenu, submenuLabel, group, label, text, keys, part;
    std::string about;  // what its help box says (text has every value's lines)
    std::string values; // its values' names: the table's, or the page's own list (offers)
    std::string hidden; // its settings' Spec::searched
    std::string wish;   // the words of the wish it grants
    bool ownValues = false;
    // For matchOf, in lower case: the label and group, the keys, values, hidden words and wish, all the text.
    std::string lowName, lowKeys, lowValues, lowHidden, lowWish, lowText;
};
std::vector<Entry> entries;
bool indexReady;
int indexed;      // sections done of one being made
int indexSerial;  // l10nSerial() when it was made
bool indexSimple; // made of Simple settings alone

// The full page of the help (readHelp): the row or the category it is of, and its rows as the page has them.
const HelpRow* wanted;
struct ReadRow {
    std::string label, part;
    std::vector<const Spec*> specs;
    bool changed;
    bool noChoice = false;  // value is a reason (opt::noChoice), not a choice of the setting
    skin::RowWords control; // what its first drop-down or slider shows
    std::string text;       // its description, a line each
};
std::vector<ReadRow> readRows;

char query[128];
bool changedOnly, searchFocus;
std::vector<std::string> terms; // the query's words, in lower case,
std::string allTerms;           // and with one space between them
int matches;
bool inDescriptions; // drawing the results that match in their description alone, after the others
unsigned described;  // the sections that have some (a bit each)
bool blockBegun;     // their heading began a block: the first of them joins it
struct Target {
    bool set;
    int section;
    std::string submenu, submenuLabel, group, label, part, extrasTarget;
};
Target firstMatch;
#ifdef XG_UI_SEARCH_TEST
// rowsNow has no labels and omits clipped results. The fixture clears this before each frame.
std::vector<Target> searchTestMatches;
std::vector<const Spec*> searchTestCursor; // the settings of the row the cursor was on last frame

struct SearchTestBox {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::string label; // rendered button label (empty for InputText / combo / raw ImGui::Button)
    bool isButton = false;
    bool isCombo = false;
    bool wrapped = false;
    std::vector<std::string> wrappedLines;
};
struct SearchTestRowLayout {
    int section = -1;
    std::string group;
    std::string label;
    float paneLeft = 0, paneRight = 0;
    float paneTop = 0, paneBottom = 0;
    float colLeft = 0, colRight = 0;
    float reachLeft = FLT_MAX; // where a drop-down wider than the column starts
    float fullLeft = 0, fullRight = 0;
    float fullRowY = FLT_MAX;
    bool stacked = false;
    bool fullRow = false;
    bool hasPathLine = false;
    bool pathVisible = false;
    bool pathOneLine = false;
    bool pathExtraReserved = false;
    float pathExtraWidth = 0.0f;
    float pathFieldX0 = 0, pathFieldX1 = 0;
    float pathBrowseX0 = 0, pathBrowseX1 = 0;
    float pathUseX0 = 0, pathUseX1 = 0;
    bool hasPlainValue = false;
    float plainExpectedRight = 0.0f;
    bool plainWrapped = false;
    float textMinX = FLT_MAX, textMaxX = -FLT_MAX;
    bool hasText = false;
    std::vector<SearchTestBox> boxes;
    int idxStart = 0;
    bool active = false;
};
std::vector<SearchTestRowLayout> searchTestRowLayouts;
SearchTestRowLayout searchTestCurRow;
bool searchTestCaptureRows = false;
std::map<std::string, ImGuiID> searchTestPathInputIds;
std::map<std::string, bool> searchTestPathStacked;

static void searchTestAddBox(const SearchTestBox& box) {
    for (SearchTestBox& prev : searchTestCurRow.boxes) {
        if (fabsf(prev.x0 - box.x0) <= 1.5f && fabsf(prev.y0 - box.y0) <= 1.5f &&
            fabsf(prev.x1 - box.x1) <= 1.5f && fabsf(prev.y1 - box.y1) <= 1.5f) {
            if (prev.label.empty() && !box.label.empty()) prev = box;
            return;
        }
    }
    searchTestCurRow.boxes.push_back(box);
}

static void searchTestScanDrawList() {
    if (!searchTestCaptureRows || !searchTestCurRow.active) return;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win == nullptr || win->DrawList == nullptr) return;
    ImDrawList* dl = win->DrawList;
    const int nIdx = dl->IdxBuffer.Size, nVtx = dl->VtxBuffer.Size;
    const ImVec2 whiteUv = dl->_Data != nullptr ? dl->_Data->TexUvWhitePixel : ImVec2(-1.0f, -1.0f);
    const float minH = ImGui::GetFrameHeight() - 2.0f;
    for (int i = searchTestCurRow.idxStart; i + 5 < nIdx;) {
        const ImDrawIdx i0 = dl->IdxBuffer[i], i1 = dl->IdxBuffer[i + 1], i2 = dl->IdxBuffer[i + 2];
        const ImDrawIdx i3 = dl->IdxBuffer[i + 3], i4 = dl->IdxBuffer[i + 4], i5 = dl->IdxBuffer[i + 5];
        if (i0 == i3 && i2 == i4 && i0 < nVtx && i1 < nVtx && i2 < nVtx && i5 < nVtx) {
            const ImDrawVert& v0 = dl->VtxBuffer[i0];
            const ImDrawVert& v1 = dl->VtxBuffer[i1];
            const ImDrawVert& v2 = dl->VtxBuffer[i2];
            const ImDrawVert& v3 = dl->VtxBuffer[i5];
            const float qx0 = std::min({v0.pos.x, v1.pos.x, v2.pos.x, v3.pos.x});
            const float qx1 = std::max({v0.pos.x, v1.pos.x, v2.pos.x, v3.pos.x});
            const float qy0 = std::min({v0.pos.y, v1.pos.y, v2.pos.y, v3.pos.y});
            const float qy1 = std::max({v0.pos.y, v1.pos.y, v2.pos.y, v3.pos.y});
            auto isWhite = [&](ImVec2 uv) {
                return fabsf(uv.x - whiteUv.x) < 1e-4f && fabsf(uv.y - whiteUv.y) < 1e-4f;
            };
            const bool solid = isWhite(v0.uv) && isWhite(v1.uv) && isWhite(v2.uv) && isWhite(v3.uv);
            const ImU32 col = v0.col;
            const int r = (int)(col & 0xff), g = (int)((col >> 8) & 0xff), b = (int)((col >> 16) & 0xff),
                      a = (int)((col >> 24) & 0xff);
            if (solid) {
                // Button / FrameBg is RGB (0, 0, 15) with alpha > 0; Hovered/Active is white with alpha 15..45.
                const bool frameFill = (r <= 2 && g <= 2 && b >= 12 && b <= 18 && a >= 10) ||
                                       (r >= 250 && g >= 250 && b >= 250 && a >= 15 && a <= 45);
                if (frameFill && qy1 - qy0 >= minH && qx1 - qx0 >= 8.0f &&
                    qy1 > searchTestCurRow.paneTop && qy0 < searchTestCurRow.paneBottom) {
                    searchTestAddBox({qx0, qy0, qx1, qy1, "", false, false, false, {}});
                }
            } else if (a > 0 && qx1 > qx0 && qy1 > qy0 &&
                       qy1 > searchTestCurRow.paneTop && qy0 < searchTestCurRow.paneBottom) {
                searchTestCurRow.hasText = true;
                searchTestCurRow.textMinX = std::min(searchTestCurRow.textMinX, qx0);
                searchTestCurRow.textMaxX = std::max(searchTestCurRow.textMaxX, qx1);
            }
            i += 6;
        } else {
            i += 3;
        }
    }
    searchTestCurRow.idxStart = nIdx;
}
#endif
struct {
    bool pending, scroll;
    int section;
    std::string submenu, submenuLabel, group, label, part, extrasTarget;
    int settle = 0; // frames its page's layout may still change in
} jump;

std::string groupKey(int section, const std::string& group) {
    char s[16];
    snprintf(s, sizeof s, "%d/", section);
    return s + group;
}

struct TouchLabelState {
    ImGuiID id = 0;
    ImVec2 downPos = ImVec2(0.0f, 0.0f);
};
TouchLabelState touchLabel;

// Touch-only label tap tracking: detects a non-dragged touchscreen tap inside hitRect
// without adding any ImGui widget or DrawList quad, leaving desktop mouse clicks untouched.
bool touchRowTapped(ImGuiID rowId, const ImRect& hitRect) {
    if (mode != MODE_NORMAL || indexing() || GImGui == nullptr) return false;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* win = g.CurrentWindow;
    if (win == nullptr || win->SkipItems) return false;
    const ImGuiIO& io = g.IO;
    if (io.MouseSource != ImGuiMouseSource_TouchScreen) {
        touchLabel.id = 0;
        return false;
    }
    auto isBgActive = [&](ImGuiID id) {
        return id == 0 || id == win->MoveId || (win->RootWindow != nullptr && id == win->RootWindow->MoveId);
    };
    if (!g.OpenPopupStack.empty() || io.MouseWheel != 0.0f || !isBgActive(g.ActiveId)) {
        touchLabel.id = 0;
        return false;
    }
    if (!io.MouseDown[ImGuiMouseButton_Left] && !io.MouseReleased[ImGuiMouseButton_Left]) {
        touchLabel.id = 0;
        return false;
    }
    ImRect clipped = hitRect;
    clipped.ClipWith(win->InnerClipRect);
    if (clipped.IsInverted()) {
        if (touchLabel.id == rowId) touchLabel.id = 0;
        return false;
    }
    if (io.MouseClicked[ImGuiMouseButton_Left] && g.HoveredWindow == win && isBgActive(g.ActiveIdPreviousFrame) &&
        clipped.Contains(io.MousePos)) {
        touchLabel.id = rowId;
        touchLabel.downPos = io.MousePos;
    }
    if (touchLabel.id != rowId) return false;
    const float dx = fabsf(io.MousePos.x - touchLabel.downPos.x);
    const float dy = fabsf(io.MousePos.y - touchLabel.downPos.y);
    if (dx >= io.MouseDragThreshold || dy >= io.MouseDragThreshold || !isBgActive(g.ActiveIdPreviousFrame)) {
        touchLabel.id = 0;
        return false;
    }
    if (io.MouseReleased[ImGuiMouseButton_Left]) {
        touchLabel.id = 0;
        return g.HoveredWindow == win && clipped.Contains(io.MousePos);
    }
    return false;
}

std::string submenuKey(int section, const std::string& id) {
    char s[16];
    snprintf(s, sizeof s, "s%d/", section);
    return s + id;
}

bool hiddenBySubmenu() {
    if (mode != MODE_NORMAL) return false;
    if (pg.categories && (pg.activeCategory.empty() || pg.group != pg.activeCategory)) return true;
    return !pg.activeSubmenu.empty() && !pg.inActiveSubmenu;
}

static float fontScaleUp() {
    const float fs = skin::fontScale();
    return fs > 1.0f ? fs : 1.0f;
}

// From here on column 1 is drawn over what the label (ending at `labelEnd`) leaves free of its own column too.
static void pushReach(float labelEnd) {
    const ImGuiWindow* win = ImGui::GetCurrentWindow(); // (the column's own clip starts at the column)
    ImGui::PushClipRect(ImVec2(std::max(labelEnd, win->InnerClipRect.Min.x), win->ClipRect.Min.y), win->ClipRect.Max,
                        false);
}

// A value wider than its column stays on its label's line where the label leaves it the room: it starts further
// left. The width it has then, or 0 without that room (or behind another control).
static float reachLeft(float need) {
    if (!pg.aligned || indexing()) return 0.0f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (fabsf(at.x - pg.controlX) > 0.5f) return 0.0f;
    const float right = pg.controlX - pg.alignShift + pg.alignAvail;
    const float left = floorf(right - ceilf(need));
    if (left < pg.labelEnd.x + ImGui::GetStyle().ItemSpacing.x) return 0.0f;
    if (!pg.reached) pushReach(pg.labelEnd.x); // (until endAligned)
    pg.reached = true;
    ImGui::SetCursorScreenPos(ImVec2(left, at.y));
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active)
        searchTestCurRow.reachLeft = std::min(searchTestCurRow.reachLeft, left);
#endif
    return right - left;
}

static void underLabel();

// Room for a drop-down or slider that needs more than its column (skin::setRowFit): the width it has now.
static float fitRowWidth(float need, bool steady) {
    const float reach = steady ? 0.0f : reachLeft(need);
    if (reach > 0.0f) return reach;
    underLabel();
    return skin::valueWidth();
}

static float maxWordWidth(const char* text) {
    if (text == nullptr || text[0] == '\0') return 0.0f;
    float widest = 0.0f;
    for (const char* p = text; *p != '\0';) {
        while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
        const char* start = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') ++p;
        if (p > start) widest = std::max(widest, ImGui::CalcTextSize(start, p).x);
    }
    return widest;
}

// Move the navigation cursor to the next focusable item without activating it
// (ImGui::SetKeyboardFocusHere sets ImGuiNavMoveFlags_Activate, which traps
// keyboard/gamepad navigation inside InputText boxes).
void focusNextItem() {
    if (GImGui == nullptr) return;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    if (window == nullptr || g.DragDropActive || g.MovingWindow != nullptr) return;
    ImGui::SetNavWindow(window);
    const ImGuiNavMoveFlags moveFlags = ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi;
    const ImGuiScrollFlags scrollFlags =
        window->Appearing ? (ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_AlwaysCenterY)
                          : (ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
    ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down, moveFlags, scrollFlags);
    g.NavTabbingDir = 1;
    g.NavTabbingCounter = 1;
}

static float twoColLabelWidth(float avail) {
    float cellPad = ImGui::GetStyle().CellPadding.x * 4.0f;
    float valueCol = std::min(avail * 0.52f, 224.0f * scale() * fontScaleUp());
    float labelW = avail - valueCol - cellPad;
    float minLabel = std::min(avail * 0.44f, 96.0f * scale());
    if (labelW < minLabel) labelW = minLabel;
    return labelW;
}

void openTable() {
    if (pg.tableOpen) return;
    char id[32];
    if (pg.groupTableId == 0) snprintf(id, sizeof id, "##rows%d", pg.tables++);
    else snprintf(id, sizeof id, "##rows%d_%d", pg.tables > 0 ? pg.tables - 1 : 0, pg.splitTables++);
    // StretchSame (not StretchProp): gives column 1 its full width on frame 1
    // instead of a tiny auto-fit measurement width that would collapse combos.
    pg.tableOpen = ImGui::BeginTable(id, pg.stacked ? 1 : 2, ImGuiTableFlags_SizingStretchSame);
    if (!pg.tableOpen) return;
    pg.tableOverride = false;
    if (GImGui != nullptr && GImGui->CurrentWindow != nullptr && GImGui->CurrentWindow->IDStack.Size > 0) {
        if (pg.groupTableId == 0) {
            pg.groupTableId = GImGui->CurrentWindow->IDStack.back();
        } else {
            GImGui->CurrentWindow->IDStack.push_back(pg.groupTableId);
            pg.tableOverride = true;
        }
        pg.tableIdDepth = GImGui->CurrentWindow->IDStack.Size;
    } else {
        pg.tableIdDepth = 0;
    }
    if (!pg.stacked) {
        pg.labelColWidth = twoColLabelWidth(ImGui::GetContentRegionAvail().x);
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, pg.labelColWidth);
    } else {
        pg.labelColWidth = 0.0f;
    }
    ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthStretch);
}

void closeTable(bool keepGroupId = false) {
    if (pg.tableOpen) {
        if (pg.tableOverride && GImGui != nullptr && GImGui->CurrentWindow != nullptr &&
            GImGui->CurrentWindow->IDStack.Size > 1) {
            GImGui->CurrentWindow->IDStack.pop_back();
        }
        pg.tableOverride = false;
        ImGui::EndTable();
    }
    pg.tableOpen = false;
    pg.tableIdDepth = 0;
    pg.labelColWidth = 0.0f;
    if (!keepGroupId) pg.groupTableId = 0;
}

// The next table starts right below `under`, where a row's label ends, not below the row's whole height: its value
// stands nearer to it than to the next row's.
static void startUnder(float under) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(at.x, std::min(at.y, under + ImGui::GetStyle().ItemSpacing.y)));
}

// `under`: what of the row is above it ends there (0: nothing is).
static bool openFullTable(float under = 0.0f) {
    closeTable(true);
    if (pg.stacked || indexing()) return pg.tableOpen;
    if (pg.groupTableId == 0) {
        char rid[32];
        snprintf(rid, sizeof rid, "##rows%d", pg.tables++);
        pg.groupTableId = ImGui::GetID(rid);
    }
    if (under > 0.0f) startUnder(under);
    // A 1-column table keeps left and right CellPadding matching the surrounding 2-column rows,
    // so stacked boxes start directly under column 0's labels and end at column 1's right edge.
    char id[32];
    snprintf(id, sizeof id, "##full%d", pg.splitTables++);
    pg.tableOpen = ImGui::BeginTable(id, 1, ImGuiTableFlags_SizingStretchSame);
    if (pg.tableOpen) {
        pg.tableOverride = false;
        if (pg.groupTableId != 0 && GImGui != nullptr && GImGui->CurrentWindow != nullptr) {
            GImGui->CurrentWindow->IDStack.push_back(pg.groupTableId);
            pg.tableOverride = true;
        }
        pg.tableIdDepth = GImGui != nullptr && GImGui->CurrentWindow != nullptr ? GImGui->CurrentWindow->IDStack.Size : 0;
        ImGui::TableSetupColumn("full", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        skin::setRowAvail(ImGui::GetContentRegionAvail().x);
    }
    pg.fullRow = true;
    return pg.tableOpen;
}

// The end of the row's controls' group, its width kept for the next frame's alignment.
void endAligned() {
    if (!pg.aligned) return;
    pg.aligned = false;
    if (pg.reached) ImGui::PopClipRect();
    pg.reached = false;
    ImGui::EndGroup();
    skin::setRowAvail(0.0f);
    skin::setRowFit(nullptr);
    ImVec2 size = ImGui::GetItemRectSize();
    rowWidths[pg.alignId] = size.x;
    rowColAvail[pg.alignId] = pg.alignAvail;
    // Multi-line, left-aligned, or full-width rows stay unshifted (shifting an avail-relative
    // widget like -1 or -buttons would shrink it by the shift every frame).
    if (pg.rowLeft || size.y > skin::rowHeight() * 1.5f || (pg.alignShift == 0.0f && size.x >= pg.alignAvail - 1.5f)) {
        rowNoAlign[pg.alignId] = true;
    } else {
        rowNoAlign.erase(pg.alignId);
    }
}

// The row's controls go on a line of their own under its label, as wide as the page's rows.
static void underLabel() {
    if (!pg.active || !pg.tail || pg.fullRow) return; // (no row shown, or already there)
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) searchTestScanDrawList();
#endif
    // Preserve any PushID() scopes opened inside the row before switching tables.
    ImGuiWindow* idWin = GImGui != nullptr ? GImGui->CurrentWindow : nullptr;
    ImVector<ImGuiID> savedIds;
    if (idWin != nullptr && pg.tableOpen && pg.tableIdDepth > 0 && idWin->IDStack.Size > pg.tableIdDepth) {
        const int extra = idWin->IDStack.Size - pg.tableIdDepth;
        savedIds.resize(extra);
        for (int i = 0; i < extra; ++i) savedIds[i] = idWin->IDStack[pg.tableIdDepth + i];
        idWin->IDStack.resize(pg.tableIdDepth);
    }
    float under = 0.0f;
    if (pg.aligned) {
        endAligned(); // its lines (the tail's too) still the row's
        under = std::max(pg.labelEnd.y, ImGui::GetItemRectMax().y);
    }
    if (openFullTable(under)) {
        rowsNow.back().controlY = ImGui::GetCursorScreenPos().y;
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            ImGuiWindow* win = ImGui::GetCurrentWindow();
            searchTestCurRow.fullRow = true;
            searchTestCurRow.fullLeft = ImGui::GetCursorScreenPos().x;
            searchTestCurRow.fullRight = searchTestCurRow.fullLeft + ImGui::GetContentRegionAvail().x;
            searchTestCurRow.fullRowY = ImGui::GetCursorScreenPos().y;
            searchTestCurRow.idxStart = win->DrawList->IdxBuffer.Size;
        }
#endif
    }
    if (idWin != nullptr) {
        for (int i = 0; i < savedIds.Size; ++i) idWin->IDStack.push_back(savedIds[i]);
    }
}

// The last row's own line, after its controls (Start or Delete resets a changed row: finishPage).
void emitTail() {
    if (!pg.tail) return;
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) {
        searchTestScanDrawList();
        searchTestCurRow.active = false;
        searchTestRowLayouts.push_back(std::move(searchTestCurRow));
        searchTestCurRow = {};
    }
#endif
    endAligned();
    if (pg.fullRow) {
        ImGui::Dummy(ImVec2(0, 0)); // (a gap: the next label further from this value than its own is)
        closeTable(true);
        pg.fullRow = false;
    }
    skin::setRowAvail(0.0f);
    skin::setRowFit(nullptr);
    skin::setRowTap(false);
    skin::setRowChanged(false);
    skin::readRow(nullptr);
    if (mode != MODE_INDEX && pg.tailNote != nullptr) overrideNote(pg.tailNote);
    pg.tail = false; // (this line is the row's too: noteHint)
}

// UTF-8 in lower case: ASCII and the letters of the menu's languages, two bytes each (À to Þ, Œ, А to Я, Ё).
void lower(std::string& s) {
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) s[i] = (char)tolower(c);
        if (c < 0xC3 || c > 0xD0 || i + 1 == s.size()) continue;
        int letter = (c & 0x1F) << 6 | (s[i + 1] & 0x3F);
        if ((letter >= 0xC0 && letter <= 0xDE && letter != 0xD7) || (letter >= 0x410 && letter <= 0x42F)) letter += 0x20;
        else if (letter == 0x152) letter++;
        else if (letter == 0x401) letter += 0x50;
        s[i] = (char)(0xC0 | letter >> 6);
        s[++i] = (char)(0x80 | (letter & 0x3F));
    }
}

void readQuery() {
    std::string q = query;
    lower(q);
    terms.clear();
    allTerms.clear();
    for (size_t at = 0, end; at < q.size(); at = end + 1) {
        end = std::min(q.find(' ', at), q.size());
        if (end == at) continue;
        terms.push_back(q.substr(at, end - at));
        allTerms += (allTerms.empty() ? "" : " ") + terms.back();
    }
}

// The entry's words as matchOf compares them (a name without its context, "speed\004Original").
void lowerWords(Entry& e) {
    const char *label = e.label.c_str(), *group = e.group.c_str();
    e.lowName = std::string(tr(label)) + "\n" + l10nPlain(label) + "\n" + tr(group) + "\n" + l10nPlain(group) +
                "\n" + tr(e.part.c_str()) + "\n" + l10nPlain(e.part.c_str());
    if (e.section == EXTRAS) e.lowName += std::string("\nExtras\n") + tr(sectionNames[EXTRAS]);
    if (!e.submenuLabel.empty()) e.lowName += "\n" + e.submenuLabel + "\n" + tr(e.submenuLabel.c_str());
    e.lowKeys = e.keys;
    e.lowValues = e.values;
    e.lowHidden = e.hidden;
    e.lowWish = e.wish;
    e.lowText = e.text + "\n" + e.keys + "\n" + e.group;
    for (std::string* words : {&e.lowName, &e.lowKeys, &e.lowValues, &e.lowHidden, &e.lowWish, &e.lowText}) lower(*words);
}

// Whether a word of `words` begins with `term` ("hz" in "144 hz", not "lag" in "flag"); phrase: only the first
// of each line or of what stands between two commas.
bool begins(const std::string& words, const std::string& term, bool phrase = false) {
    for (size_t at = words.find(term); at != std::string::npos; at = words.find(term, at + 1)) {
        if (at == 0 || words[at - 1] == '\n') return true;
        const unsigned char before = (unsigned char)words[at - 1], lead = at > 1 ? (unsigned char)words[at - 2] : 0;
        if (phrase) {
            if (before == ' ' && lead == ',') return true;
        } else if (before < 0x80 ? !isalnum(before) : lead < 0xC3 || lead > 0xDF) { // (é, я: two bytes, a letter)
            return true;
        }
    }
    return false;
}

enum Match { NO_MATCH, DESCRIPTION_MATCH, NAME_MATCH };

// Every word of the query is the row's. By name: in its label or group, or at the start of a word of its keys and
// its values' names, or among its hidden words (one word alone: the first of what one of them says, so "mode"
// finds no "hard mode"), or the query begins its wish. Else also anywhere in its description and keys.
Match matchOf(const Entry* e, const char* label) {
    Entry alone;
    if (e == nullptr) { // no such row as the index was made: its label
        alone.label = label;
        lowerWords(alone);
        e = &alone;
    }
    if (!terms.empty() && (begins(e->lowHidden, allTerms, true) || begins(e->lowWish, allTerms, true))) return NAME_MATCH;
    Match match = NAME_MATCH;
    for (const std::string& term : terms) {
        // "xp" is the EXP rows' shortcut. A hit inside "experimental" would take it over.
        const bool named = term == "xp" ? begins(e->lowName, term) : e->lowName.find(term) != std::string::npos;
        if (named || begins(e->lowKeys, term) || begins(e->lowValues, term) ||
            (terms.size() > 1 && begins(e->lowHidden, term)))
            continue;
        if (e->lowText.find(term) == std::string::npos) return NO_MATCH;
        match = DESCRIPTION_MATCH;
    }
    return match;
}

const Entry* entryFor(int section, const std::string& submenu, const std::string& group, const char* label,
                      const std::string& part = std::string()) {
    for (const Entry& e : entries) {
        if (e.section == section && e.submenu == submenu && e.label == label && e.group == group && e.part == part)
            return &e;
    }
    return nullptr;
}

// The group has its page's own name (Presets): the page's title says it already.
bool titleGroup() {
    return pg.section >= 0 && pg.group == sectionNames[pg.section];
}

// The row of a setting: the one that names it first.
const Entry* entryOf(const char* key) {
    const size_t n = strlen(key);
    for (const Entry& e : entries) {
        if (e.keys.compare(0, n, key) == 0 && (e.keys.size() == n || e.keys[n] == ' ')) return &e;
    }
    return nullptr;
}

// A row's place as the player walks there: "Display > Picture".
std::string placeOf(int section, const std::string& submenuLabel, const std::string& group,
                    const std::string& part = std::string()) {
    std::string place = tr(sectionNames[section]);
    bool nested = !submenuLabel.empty() && categoryPage(section);
    if (!submenuLabel.empty() && !nested) place = place + " > " + tr(submenuLabel.c_str());
    if (!group.empty() && group != submenuLabel && group != sectionNames[section]) // (named as its page: titleGroup)
        place = place + " > " + tr(group.c_str());
    if (nested) place = place + " > " + tr(submenuLabel.c_str());
    if (!part.empty()) place = place + " > " + tr(part.c_str());
    return place;
}

// Opens a row's place, the cursor on the row (takeJump).
void jumpTo(int section, const std::string& submenu, const std::string& submenuLabel, const std::string& group,
            const std::string& label, const std::string& part = std::string(),
            const std::string& extrasTarget = std::string()) {
    jump = {true, false, section, submenu, submenuLabel, group, label, part, extrasTarget};
    sfx::play(sfx::CHOOSE);
}

// The Search page while nothing is typed: what players wish for, in their words, and the setting that
// grants it. Its place is its row's in the index, never written here: a row that moves takes its wish along.
const struct {
    const char* words; // N_()
    const char* key;
} wishes[] = {
    {N_("Widescreen"), "aspect"},
    {N_("A sharper picture"), "upscale"},
    {N_("Faster battles and walking"), "battle_speed"},
    {N_("Faster text"), "text_speed"},
    {N_("Fewer random battles"), "encounter_rate"},
    {N_("More EXP and gold"), "exp_multiplier"},
    {N_("Easier or harder battles"), "difficulty"},
    {N_("Subtitles in the movies"), "cutscene_subtitles"},
#ifndef VERSION_JP // (its battles are in Japanese already)
    {N_("Japanese voices"), "japanese_battle_voices"},
#endif
    {N_("No flashes in battle"), "disable_battle_flashes"},
    {N_("Bigger menu text"), "menu_font_scale"},
};

void wishRows() {
    const ImGuiContext& g = *GImGui;
    for (const auto& w : wishes) {
        const Entry* e = entryOf(w.key);
        if (e == nullptr) continue; // no such row in this build or mode
        markBlock();
        markRow({e->section, e->submenu, e->group, e->label, e->keys, e->part}); // (its full page is the setting's own)
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float right = at.x + ImGui::GetContentRegionAvail().x;
        rowsNow.push_back({at.y, at.x, {}, true}); // (the cursor's row: no setting of this page to reset)
        ImGui::PushID(w.key);
        // Purple, as a row's label: under the cursor, or under the mouse once that is in charge.
        skin::pushOptionText(ImGui::GetID("###wish") == (g.NavCursorVisible ? g.NavId : g.HoveredIdPreviousFrame));
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
        const bool chosen = ImGui::Selectable((std::string(tr(w.words)) + "###wish").c_str(), false);
        ImGui::PopStyleColor(3);
        skin::popOptionText();
        ImGui::PopID();
        if (ImGui::IsItemFocused()) skin::pointerRow(ImGui::GetCurrentWindow(), at.x, at.y, at.y + ImGui::GetTextLineHeight());
        // The place at the right, cut where the words leave no room for all of it.
        const std::string place = placeOf(e->section, e->submenuLabel, e->group, e->part);
        const ImVec2 size = ImGui::CalcTextSize(place.c_str());
        const float left = std::max(right - size.x, at.x + ImGui::CalcTextSize(tr(w.words)).x + 8 * scale());
        if (left < right) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(left, at.y), ImVec2(right, at.y + size.y),
                                      right, place.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
        }
        hint("%s", (e->about.empty() ? e->text : e->about).c_str());
        if (chosen) jumpTo(e->section, e->submenu, e->submenuLabel, e->group, e->label, e->part);
    }
}
// The Search page: the result's section (and submenu/group) above it, choosing it opens there.
void resultHeading(const char* label, const std::string& extrasTarget = std::string()) {
    std::string heading = placeOf(pg.section, pg.submenuLabel, pg.group, pg.part);
    if (heading == pg.lastHeading) return;
    closeTable();
    pg.lastHeading = heading;
    // The spacing belongs to the heading. Keep the first boundary if a result's table is clipped.
    if (!rowsNow.empty() && rowsNow.back().endY == FLT_MAX) rowsNow.back().endY = ImGui::GetCursorScreenPos().y;
    ImGui::Dummy(ImVec2(0, 4 * scale()));
    if (!blockBegun) markBlock();
    blockBegun = false;
    ImGui::PushID(heading.c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    // Nested paths can exceed the pane, especially with a large menu font.
    const float width = ImGui::GetContentRegionAvail().x;
    if (ImGui::CalcTextSize(heading.c_str()).x > width) {
        char wrapped[1024];
        wrapText(heading.c_str(), width, wrapped, sizeof wrapped);
        heading = wrapped;
    }
    if (skin::selectable(heading.c_str(), false))
        jumpTo(pg.section, pg.submenu, pg.submenuLabel, pg.group, label, pg.part, extrasTarget);
    ImGui::PopStyleColor();
    ImGui::PopID();
    if (pg.section == EXTRAS) hint("Choose to open %s.", tr(sectionNames[pg.section]));
    else hint("Choose to open %s at this setting.", tr(sectionNames[pg.section]));
}

// A category as the section list's preview reads it (previewPage), in the page's order.
struct PreviewCategory {
    std::string name;              // its group's heading (N_)
    int flags = 0;                 // and flags
    int rows = 0;                  // its rows (and plain blocks) the settings mode in use shows
    const char* mainKey = nullptr; // mainRow's
    const Spec* main = nullptr;    // the setting whose value stands for it
    bool worded = false;           // mainValue's words do, and the settings they show
    std::string words;
    std::vector<const Spec*> wordedSpecs;
    std::vector<std::vector<const Spec*>> changed; // for each row that differs, its settings that do
};
std::vector<PreviewCategory> previewed;

// A file or folder the player chose ("none": told to use none).
bool fileChosen(const Spec* s) {
    const char* v = s->tracked ? nullptr : settingsGet(s->key.c_str());
    return v != nullptr && v[0] != '\0' && SDL_strcasecmp(v, "none") != 0;
}

void previewRow(const char* keys) {
    if (previewed.empty()) previewed.emplace_back(); // (above the first heading)
    PreviewCategory& c = previewed.back();
    c.rows++;
    std::vector<const Spec*> differ;
    for (const Spec* s : specsOf(keys)) {
        if (s->tracked && (c.main == nullptr || (c.mainKey != nullptr && s->key == c.mainKey))) c.main = s;
        if (s->isChanged() || ((c.flags & COUNT_FILES) && fileChosen(s))) differ.push_back(s);
    }
    if (!differ.empty()) c.changed.push_back(std::move(differ));
}

} // namespace

// ---- options.h -------------------------------------------------------------------------

bool indexing() { return mode == MODE_INDEX || mode == MODE_PREVIEW || mode == MODE_READ; }
bool filtering() { return mode == MODE_FILTER; }
bool previewing() { return mode == MODE_PREVIEW; }
bool reading() { return mode == MODE_READ; }
bool rowsOnly() { return indexing() || inDescriptions; }

static bool simpleFilter;

void filterSimple(bool simple) { simpleFilter = simple; }

// The submenus that said SIMPLE (submenuKey), as their root rows were drawn: one open when
// Simple settings come on stays open only if it is one of them.
static std::set<std::string> simpleSubmenus;
// The parent category, or "" for a submenu directly off the section.
static std::map<std::string, std::string> knownSubmenus;

// Simple settings show a row that says SIMPLE, or whose setting (its first key) the table marks.
static bool simpleRow(const char* keys, int flags) {
    if (flags & SIMPLE) return true;
    if (keys == nullptr) return false;
    const char* end = strchr(keys, ' ');
    const Spec* s = findSpec(keys, end ? (size_t)(end - keys) : std::string::npos);
    return s != nullptr && s->simple;
}

// A part's heading (opt::part), and in Simple settings the group's (a plain one: no collapsed groups
// there): drawn with its first shown row, so one none of whose rows show leaves no heading behind.
static void pendingHeading() {
    if (!pg.headingPending) return;
    pg.headingPending = false;
    closeTable();
    if (!titleGroup())
        ImGui::Dummy(ImVec2(0, (pg.tables > 0 || ImGui::GetCursorPosY() > 8 * scale()) ? 6 * scale() : 0));
    markGroupBlock();
    pg.markPending = true; // the heading shows with its first row
    if (titleGroup()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    ImGui::SeparatorText(tr((pg.part.empty() ? pg.group : pg.part).c_str()));
    ImGui::PopStyleColor();
}

void beginPage(const char* id, int section, bool stacked) {
    pg.active = true;
    pg.section = section;
    pg.stackedPage = stacked;
    pg.stacked = stacked || ImGui::GetContentRegionAvail().x < 244.0f * scale() * fontScaleUp();
    pg.tableOpen = false;
    pg.tableOverride = false;
    pg.tableIdDepth = 0;
    pg.groupTableId = 0;
    pg.labelColWidth = 0.0f;
    pg.tables = 0;
    pg.splitTables = 0;
    pg.group.clear();
    pg.extrasTarget.clear();
    pg.groupFlags = 0;
    pg.groupOpen = true;
    pg.part.clear();
    pg.markPending = false;
    pg.tail = false;
    pg.rowChanged = false;
    pg.aligned = false;
    pg.reached = false;
    pg.rowLeft = false;
    pg.fullRow = false;
    pg.pathCols = {};
    pg.alignShift = 0.0f;
    pg.rowLabel.clear();
    pg.rowSpecs.clear();
    pg.changedInGroup = 0;
    pg.submenu.clear();
    pg.submenuLabel.clear();
    if (simpleFilter && inSubmenu(section) && knownSubmenus.count(submenuKey(section, sectionSubmenu[section])) &&
        !simpleSubmenus.count(submenuKey(section, sectionSubmenu[section])))
        clearSubmenu(section);
    pg.activeSubmenu = mode == MODE_NORMAL ? sectionSubmenu[section] : std::string();
    pg.visitedSubmenu = false;
    pg.inActiveSubmenu = false;
    pg.activeSubmenuSimple = false;
    pg.headingPending = false;
    pg.indexedRow = false;
    pg.changedInSubmenu = 0;
    pg.categories = false;
    pg.activeCategory.clear();
    pg.cats.clear();
    ImGui::PushID(id);
}

// The sections that are category pages, and their categories as last drawn (stepCategory).
static std::set<int> categorySections;
static std::map<int, std::vector<Category>> lastCategories;

void categories() {
    pg.categories = true;
    categorySections.insert(pg.section);
    const auto parent = knownSubmenus.find(submenuKey(pg.section, pg.activeSubmenu));
    if (parent != knownSubmenus.end() && !parent->second.empty()) {
        pg.activeCategory = parent->second;
    } else {
        pg.activeCategory = pg.activeSubmenu;
        pg.activeSubmenu.clear();
    }
}

bool inCategory(int section) {
    return categorySections.count(section) && inSubmenu(section) &&
           !knownSubmenus.count(submenuKey(section, sectionSubmenu[section]));
}

bool categoryPage(int section) {
    return categorySections.count(section) != 0;
}

bool stepCategory(int section, int step) {
    auto it = lastCategories.find(section);
    if (it == lastCategories.end() || !inCategory(section)) return false;
    std::vector<const Category*> shown;
    int at = -1;
    for (const Category& c : it->second) {
        if (c.rows == 0) continue;
        if (c.id == sectionSubmenu[section]) at = (int)shown.size();
        shown.push_back(&c);
    }
    int to = at + step;
    if (at < 0 || to < 0 || to >= (int)shown.size()) return false;
    sectionSubmenu[section] = shown[to]->id;
    sectionSubmenuLabel[section] = shown[to]->id;
    submenuEntered = true; // (the menu puts the cursor on its first row)
    return true;
}

bool categoryPosition(int section, int* index, int* count) {
    auto it = lastCategories.find(section);
    if (it == lastCategories.end() || !inCategory(section)) return false;
    int at = 0, total = 0;
    for (const Category& c : it->second) {
        if (c.rows == 0) continue;
        total++;
        if (c.id == sectionSubmenu[section]) at = total;
    }
    if (at == 0) return false;
    if (index) *index = at;
    if (count) *count = total;
    return true;
}

// A category page's root: its categories in two columns, as the game's Items window lists items;
// the one chosen opens (the menu's submenu), Back returns to it here. Its description (the help
// box) names its settings.
static std::map<int, std::string> focusedCategory; // per section: the category the cursor was on last frame

static void drawCategories() {
    std::string focusedNow;
    struct Keep { // (every return: this frame's cursor is next frame's)
        std::string& now;
        ~Keep() { focusedCategory[pg.section] = now; }
    } keep{focusedNow};
    std::vector<const Category*> shown;
    for (const Category& c : pg.cats)
        if (c.rows > 0) shown.push_back(&c);
    if (shown.empty()) return;
    ImGui::PushID("##categories");
    if (ImGui::BeginTable("##categories", 2, ImGuiTableFlags_SizingStretchSame)) {
        for (size_t i = 0; i < shown.size(); i++) {
            const Category& c = *shown[i];
            if (i % 2 == 0) {
                ImGui::TableNextRow(0, skin::rowHeight());
                ImGui::TableSetColumnIndex(0);
                markBlock(); // a row of two: scrolling shows it whole
            } else {
                ImGui::TableSetColumnIndex(1);
            }
            if (returnSubmenu[pg.section] == c.id) {
                ImGui::SetKeyboardFocusHere();
                returnSubmenu[pg.section].clear();
            }
            ImGui::PushID(c.id.c_str());
            const ImVec2 at = ImGui::GetCursorScreenPos();
            // A row of the page (for the cursor's row and the menu's count): no setting, no pointer of
            // finishPage's (two share a line; this one draws its own).
            rowsNow.push_back({at.y, at.x, {}, true});
            // As a row's label: purple under the cursor (as the rows, the item it was on last frame),
            // no band behind it.
            const bool cursor = focusedCategory[pg.section] == c.id;
            skin::pushOptionText(cursor);
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
            const bool chosen = ImGui::Selectable((std::string(tr(c.id.c_str())) + "###category").c_str(), false, 0,
                                                  ImVec2(0, skin::rowHeight()));
            ImGui::PopStyleColor(3);
            skin::popOptionText();
            const bool focused = ImGui::IsItemFocused();
            ImGui::PopID();
            if (focused) {
                focusedNow = c.id;
                skin::pointerRow(ImGui::GetCurrentWindow(), at.x, at.y, at.y + skin::rowHeight());
                markRow({pg.section, "", c.id, "", "", ""});
                hint("%s", c.words.c_str());
            }
            if (chosen) {
                sectionSubmenu[pg.section] = c.id;
                sectionSubmenuLabel[pg.section] = c.id;
                submenuEntered = true;
                sfx::play(sfx::CHOOSE);
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void endPage() {
    emitTail();
    closeTable();
    if (!rowsNow.empty() && rowsNow.back().endY == FLT_MAX) rowsNow.back().endY = ImGui::GetCursorScreenPos().y;
    markEnd();
    if (!pg.group.empty() && !indexing() && !hiddenBySubmenu())
        groupChangedCount[groupKey(pg.section, pg.group)] = pg.changedInGroup;
    if (pg.categories && mode == MODE_NORMAL) {
        lastCategories[pg.section] = pg.cats;
        if (pg.activeCategory.empty()) {
            drawCategories();
        } else {
            // The category open shows nothing in this mode (Simple chosen inside one of Advanced's): its list.
            bool any = false;
            for (const Category& c : pg.cats) any |= c.id == pg.activeCategory && c.rows > 0;
            if (!any) clearSubmenu(pg.section);
            else if (!pg.activeSubmenu.empty() && !pg.visitedSubmenu) popSubmenu(pg.section);
        }
    }
    pg.active = false;
    ImGui::PopID();
}

void group(const char* heading, int flags) {
    emitTail();
    closeTable();
    if (mode == MODE_PREVIEW) {
        pg.groupFlags = flags;
        previewed.emplace_back();
        previewed.back().name = heading;
        previewed.back().flags = flags;
        return;
    }
    if (!pg.group.empty() && !indexing() && !hiddenBySubmenu())
        groupChangedCount[groupKey(pg.section, pg.group)] = pg.changedInGroup;
    pg.group = heading;
    pg.groupFlags = flags;
    pg.part.clear();
    pg.pathCols = {};
    pg.changedInGroup = 0;
    pg.stacked = pg.stackedPage || (flags & STACKED) ||
                 ImGui::GetContentRegionAvail().x < 244.0f * scale() * fontScaleUp();
    std::string key = groupKey(pg.section, heading);
    if (pg.categories) {
        Category c;
        c.id = heading;
        pg.cats.push_back(c);
        pg.groupOpen = true;
        pg.markPending = false;
        pg.headingPending = false;
        return;
    }
    if ((flags & COLLAPSED) && jump.scroll && jump.section == pg.section && jump.group == heading) {
        groupOpenState[key] = true; // a search result in it
    }
    pg.groupOpen = simpleFilter || !(flags & COLLAPSED) || groupOpenState[key];
    pg.markPending = false;
    pg.headingPending = false;
    if (mode != MODE_NORMAL || heading[0] == '\0' || hiddenBySubmenu()) return;
    if (simpleFilter) {
        pg.headingPending = true; // pendingHeading(), with its first Simple row
        return;
    }
    if (titleGroup()) {
        markGroupBlock();
        pg.markPending = true; // the group begins with its first row
        return;
    }
    ImGui::Dummy(ImVec2(0, (pg.tables > 0 || ImGui::GetCursorPosY() > 8 * scale()) ? 6 * scale() : 0));
    if (flags & COLLAPSED) {
        // A line the cursor can choose: "+ Advanced (2 changed)".
        markGroupBlock();
        int changedCount = groupChangedCount[key];
        char text[160];
        if (changedCount > 0) {
            snprintf(text, sizeof text, tr("%s %s (%d changed)"), pg.groupOpen ? "-" : "+", tr(heading), changedCount);
        } else {
            snprintf(text, sizeof text, "%s %s", pg.groupOpen ? "-" : "+", tr(heading));
        }
        ImGui::PushID(heading);
        bool chosen = skin::selectable(text, false);
        ImGui::PopID();
        if (chosen) {
            groupOpenState[key] = !pg.groupOpen;
            pg.groupOpen = !pg.groupOpen;
        }
        hint(pg.groupOpen ? "Choose to hide these settings again." : "Settings most players never need: choose to show them.");
    } else {
        markGroupBlock();
        pg.markPending = true; // the heading shows with its first row
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        ImGui::SeparatorText(tr(heading));
        ImGui::PopStyleColor();
    }
}

void part(const char* heading) {
    emitTail();
    closeTable();
    pg.part = heading;
    pg.partNamed = false;
    pg.markPending = false;
    pg.headingPending = mode == MODE_NORMAL && pg.groupOpen && !hiddenBySubmenu();
}

float resetReserve() {
    return 0.0f; // no inline Reset any more (Start or Delete resets the cursor's row)
}

bool beginSubmenu(const char* id, const char* label, const char* summary, const char* about, int flags) {
    emitTail();
    if (!pg.active) return true;
    knownSubmenus[submenuKey(pg.section, id)] = pg.categories ? pg.group : "";
    if (flags & SIMPLE) simpleSubmenus.insert(submenuKey(pg.section, id));
    if (simpleFilter && !(flags & SIMPLE)) return false;
    if (mode != MODE_NORMAL) {
        pg.submenu = id;
        pg.submenuLabel = label;
        pg.changedInSubmenu = 0;
        return true;
    }
    if (pg.categories && pg.activeCategory != pg.group) return false;
    if (!pg.activeSubmenu.empty()) {
        if (pg.activeSubmenu != id) return false;
        pg.visitedSubmenu = true;
        sectionSubmenuLabel[pg.section] = label;
        closeTable();
        pg.submenu = id;
        pg.submenuLabel = label;
        pg.inActiveSubmenu = true;
        pg.activeSubmenuSimple = (flags & SIMPLE) != 0;
        pg.headingPending = false; // the submenu's own groups head its rows
        pg.changedInSubmenu = 0;
        return true;
    }
    // Root view: a single 1-line clickable submenu row in the table.
    pendingHeading();
    openTable();
    if (!pg.tableOpen) return false;
    if (ImGui::TableGetRowIndex() >= 0) ImGui::Dummy(ImVec2(0, 0));
    ImGui::TableNextRow(0, skin::rowHeight());
    ImGui::TableSetColumnIndex(0);
    if (!pg.markPending) markBlock();
    pg.markPending = false;
    bool focused = false;
    if (mode != MODE_INDEX) {
        focused = (int)rowsNow.size() == currentRow;
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, {}});
    }
    if (!pg.stacked) ImGui::AlignTextToFramePadding();
    const ImVec2 rowStart = ImGui::GetCursorScreenPos();
    const float col0Width = ImGui::GetContentRegionAvail().x;
    const ImGuiID subRowId = ImGui::GetID(id);
    int changedCount = submenuChangedCount[submenuKey(pg.section, id)];
    const char* labelText = tr(label);
    skin::pushOptionText(focused);
    if (col0Width > 0.0f && ImGui::CalcTextSize(labelText, nullptr, false).x > col0Width) {
        wrappedText("%s", labelText);
    } else {
        ImGui::TextUnformatted(labelText);
    }
    skin::popOptionText();
    const ImVec2 labelEnd = ImGui::GetItemRectMax();
    const float labelEndY = std::max(labelEnd.y, rowStart.y + skin::rowHeight());
    float rowRightX = rowStart.x + col0Width;
    if (!pg.stacked) {
        ImGui::TableSetColumnIndex(1);
        rowRightX = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    }
    if (returnSubmenu[pg.section] == id) {
        ImGui::SetKeyboardFocusHere();
        returnSubmenu[pg.section].clear();
    }
    char right[160];
    if (summary != nullptr && summary[0] != '\0') {
        snprintf(right, sizeof right, "%s  >", summary);
    } else if (changedCount > 0) {
        snprintf(right, sizeof right, tr("%d changed  >"), changedCount);
    } else {
        snprintf(right, sizeof right, "%s  >", tr("Open"));
    }
    bool stackedSub = false, reaches = false;
    const float rightW = ImGui::CalcTextSize(right).x;
    if (!pg.stacked) {
        const float col1Avail = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float left = at.x + floorf(col1Avail - rightW);
        if (col1Avail > 0.0f && rightW > col1Avail && left >= labelEnd.x + ImGui::GetStyle().ItemSpacing.x) {
            pushReach(labelEnd.x); // on the label's line, as a row's wide value (reachLeft)
            ImGui::SetCursorScreenPos(ImVec2(left, at.y));
            reaches = true;
        } else if (col1Avail > 0.0f && rightW > col1Avail) {
            closeTable(true);
            startUnder(labelEnd.y);
            char fid[32];
            snprintf(fid, sizeof fid, "##full%d", pg.splitTables++);
            pg.tableOpen = ImGui::BeginTable(fid, 1, ImGuiTableFlags_SizingStretchSame);
            if (pg.tableOpen) {
                pg.tableOverride = false;
                if (pg.groupTableId != 0 && GImGui != nullptr && GImGui->CurrentWindow != nullptr) {
                    GImGui->CurrentWindow->IDStack.push_back(pg.groupTableId);
                    pg.tableOverride = true;
                }
                pg.tableIdDepth =
                    GImGui != nullptr && GImGui->CurrentWindow != nullptr ? GImGui->CurrentWindow->IDStack.Size : 0;
                ImGui::TableSetupColumn("full", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                const float fullAvail = ImGui::GetContentRegionAvail().x;
                rowRightX = std::max(rowRightX, ImGui::GetCursorScreenPos().x + fullAvail);
                if (rightW < fullAvail) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(fullAvail - rightW));
                stackedSub = true;
            }
        } else if (rightW < col1Avail) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(col1Avail - rightW));
        }
    }
    ImGui::PushID(id);
    skin::pushOptionText(focused);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    if (mode != MODE_INDEX && ImGui::GetCursorScreenPos().y > rowStart.y + 1.0f)
        rowsNow.back().controlY = ImGui::GetCursorScreenPos().y; // (under its label: the pointer stays there)
    bool entered = ImGui::Selectable(right, false, 0, ImGui::CalcTextSize(right));
    ImGui::PopStyleColor(3);
    skin::popOptionText();
    ImGui::PopID();
    if (reaches) ImGui::PopClipRect();
    const float rowEndY = std::max(labelEndY, ImGui::GetItemRectMax().y);
    if (stackedSub) {
        ImGui::Dummy(ImVec2(0, 0)); // (emitTail's gap)
        closeTable(true);
    }
    if (!entered && rowRightX > rowStart.x &&
        touchRowTapped(subRowId, ImRect(rowStart.x, rowStart.y, rowRightX, rowEndY))) {
        entered = true;
    }
    if (entered) {
        sectionSubmenu[pg.section] = id;
        sectionSubmenuLabel[pg.section] = label;
        submenuEntered = true;
        sfx::play(sfx::CHOOSE);
    }
    if (about != nullptr && about[0] != '\0') {
        hint("%s", tr(about));
    } else {
        hint("Choose to open %s.", tr(label));
    }
    return false;
}

void endSubmenu() {
    emitTail();
    closeTable();
    if (mode == MODE_NORMAL && pg.inActiveSubmenu && !pg.submenu.empty()) {
        submenuChangedCount[submenuKey(pg.section, pg.submenu)] = pg.changedInSubmenu;
    }
    pg.inActiveSubmenu = false;
    pg.activeSubmenuSimple = false;
    pg.submenu.clear();
    pg.submenuLabel.clear();
}

bool atRoot() {
    return mode != MODE_NORMAL || pg.activeSubmenu.empty();
}

bool inSubmenu(int section) {
    auto it = sectionSubmenu.find(section);
    return it != sectionSubmenu.end() && !it->second.empty();
}

const char* submenuTitle(int section) {
    auto it = sectionSubmenuLabel.find(section);
    if (it == sectionSubmenuLabel.end() || it->second.empty()) return nullptr;
    return tr(it->second.c_str());
}

bool popSubmenu(int section) {
    auto it = sectionSubmenu.find(section);
    if (it == sectionSubmenu.end() || it->second.empty()) return false;
    returnSubmenu[section] = it->second;
    const auto parent = knownSubmenus.find(submenuKey(section, it->second));
    it->second = parent == knownSubmenus.end() ? "" : parent->second;
    sectionSubmenuLabel[section] = it->second;
    if (jump.section == section) jump = {};
    return true;
}

void clearSubmenu(int section) {
    if (jump.section == section && !(section == EXTRAS && jump.scroll)) jump = {};
    sectionSubmenu.erase(section);
    sectionSubmenuLabel.erase(section);
    returnSubmenu.erase(section);
}

void openCategory(int section, const char* id) {
    sectionSubmenu[section] = id;
    sectionSubmenuLabel[section] = id;
    returnSubmenu.erase(section);
}

OpenSubmenu openedSubmenu(int section) {
    return inSubmenu(section) ? OpenSubmenu{sectionSubmenu[section], sectionSubmenuLabel[section]} : OpenSubmenu{};
}

void openSubmenu(int section, const OpenSubmenu& submenu) {
    sectionSubmenu[section] = submenu.id;
    sectionSubmenuLabel[section] = submenu.label;
    returnSubmenu.erase(section);
}

bool takeSubmenuEnter() {
    if (!submenuEntered) return false;
    submenuEntered = false;
    return true;
}

// A line of the table's, or a hint without arguments, as hint() writes it ("%%" a percent sign).
static std::string hintText(const char* text) {
    std::string out;
    for (const char* p = text; *p != '\0'; p++) {
        out += *p;
        if (p[0] == '%' && p[1] == '%') p++;
    }
    return out;
}

// The row is the one the full page of the help is of, or one of its category's.
static bool rowWanted(const char* label, const std::string& keys) {
    return pg.group == wanted->group &&
           (wanted->label.empty() || (pg.submenu == wanted->submenu && pg.part == wanted->part &&
                                      wanted->label == label && wanted->keys == keys));
}

// A line of a row's words, once each.
static void noteLine(std::string& words, const char* text) {
    if (words.find(text) != std::string::npos) return;
    if (!words.empty()) words += "\n";
    words += text;
}

// A value's name (N_()) among a row's words, translated and in English. Not one that many settings have, or a
// number: "off" would find half the menu by them.
static void noteValue(Entry& e, const char* name) {
    static const char* const common[] = {"Off",  "On",     "Original", "Auto",   "Automatic", "Custom",
                                         "None", "Subtle", "Medium",   "Strong", "Disc"};
    if (e.keys.compare(0, 5, "name_") == 0) return; // (the game's names: spellings, in the rows' labels)
    const char* plain = l10nPlain(name);
    for (const char* c : common) {
        if (strcmp(plain, c) == 0) return;
    }
    const char* unit = plain + strspn(plain, "0123456789.");
    if (unit != plain) { // "4x", "144 Hz", but not "16:9 wide"
        unit += *unit == ' ';
        if (strlen(unit) <= 2 && (*unit == '\0' || isalpha((unsigned char)*unit))) return;
    }
    const bool state = strncmp(plain, "On: ", 4) == 0 || strncmp(plain, "Off: ", 5) == 0; // "On: 60 frames per second"
    for (const char* text : {tr(name), plain}) {
        const char* after = state ? strstr(text, ": ") : nullptr;
        if (after != nullptr) text = after + 2;
        if (!begins(e.values, text)) e.values += (e.values.empty() ? "" : "\n") + std::string(text);
    }
}

static bool rowWithHint(const char* label, const char* keys, int flags, const char* clippedHint) {
    emitTail();
    pg.indexedRow = false;
    if (!pg.active) return true; // outside a page (no table): the caller lays it out
    if (simpleFilter && !simpleRow(keys, flags)) return false;
    // (PAGE_ONLY: no setting; it counts nowhere, and is not in a category's full page, but in its own.)
    if ((flags & PAGE_ONLY) && (mode == MODE_FILTER || mode == MODE_INDEX || mode == MODE_PREVIEW ||
                                (mode == MODE_READ && wanted->label.empty()))) return false;
    if (mode == MODE_PREVIEW) {
        previewRow(keys);
        return false;
    }
    if (pg.categories && mode == MODE_NORMAL && !pg.cats.empty() && !(flags & PAGE_ONLY)) {
        Category& c = pg.cats.back();
        c.rows++;
        const bool inPart = !pg.part.empty();
        if (!inPart || !pg.partNamed) {
            if (c.names++ < 8) c.words += std::string(c.words.empty() ? "" : ", ") + tr(inPart ? pg.part.c_str() : label);
            else if (c.names == 9) c.words += ", ...";
        }
        pg.partNamed = inPart;
    }
    if (hiddenBySubmenu()) return false;
    const std::string keyList = keys != nullptr ? keys : "";
    if (mode == MODE_READ && !rowWanted(label, keyList)) return false;
    std::vector<const Spec*> specs = specsOf(keys);
    bool isChanged = mode != MODE_INDEX && anyChanged(specs);
    if (isChanged) {
        pg.changedInGroup++;
        if (pg.inActiveSubmenu) pg.changedInSubmenu++;
    }
    bool shown;
    if (mode == MODE_INDEX) {
        Entry e;
        e.section = pg.section;
        e.submenu = pg.submenu;
        e.submenuLabel = pg.submenuLabel;
        e.group = pg.group;
        e.label = label;
        e.keys = keyList;
        e.part = pg.part;
        // The table's description of the row's settings (each value's line too), as specRow writes
        // it: searchable even when this pass cannot open the row's table (the menu drawn transparent
        // as it fades in), and read from the table alone, so no row's body runs for it (xg-lnkr).
        for (const Spec* s : specs) {
            if (s->brief) noteLine(e.text, hintText(tr(s->brief)).c_str());
            for (const char* text : s->about) noteLine(e.text, hintText(tr(text)).c_str());
            for (int i = 0; s->hints != nullptr && i < s->count; i++) noteLine(e.text, hintText(tr(s->hints[i])).c_str());
            for (int i = 0; s->names != nullptr && i < s->count; i++) noteValue(e, s->names[i]);
            if (s->searched != nullptr) noteLine(e.hidden, s->searched);
            for (const auto& w : wishes) {
                if (s->key == w.key) e.wish = std::string(tr(w.words)) + "\n" + w.words;
            }
        }
        entries.push_back(std::move(e));
        pg.indexedRow = true;
        shown = true;
    } else if (mode == MODE_FILTER) {
        const Entry* entry = entryFor(pg.section, pg.submenu, pg.group, label, pg.part);
        const Match match = query[0] == '\0' ? NAME_MATCH : matchOf(entry, label);
        shown = match != NO_MATCH && (!changedOnly || isChanged);
        if (shown && match == DESCRIPTION_MATCH) described |= 1u << pg.section;
        if (shown && (match == DESCRIPTION_MATCH) != inDescriptions) shown = false; // among the other results
        if (shown) {
            const std::string& target = pg.extrasTarget;
            matches++;
#ifdef XG_UI_SEARCH_TEST
            searchTestMatches.push_back({true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label, pg.part, target});
#endif
            // Enter on a viewer's name still opens that viewer when a shortcut
            // setting (Treasure shortcut, for example) also matches earlier.
            bool exactViewer = false;
            if (!target.empty() && !allTerms.empty()) {
                std::string name = tr(label);
                lower(name);
                exactViewer = allTerms == name || allTerms == target;
                const size_t slash = target.find('/');
                if (slash != std::string::npos && allTerms == target.substr(0, slash) + " " + name)
                    exactViewer = true;
            }
            if (!firstMatch.set || exactViewer)
                firstMatch = {true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label, pg.part, target};
            resultHeading(label, target);
        }
    } else {
        shown = pg.groupOpen || mode == MODE_READ; // (a Search result's group may be closed)
    }
    if (!shown) return false;
    pendingHeading();
    const bool nameless = label[0] == '\0';
    const char* labelText = nameless ? "" : tr(label);
    pg.aligned = false;
    pg.rowLeft = false;
    pg.fullRow = false;
    pg.alignShift = 0.0f;
    float col0Budget = 0.0f;
    if (!pg.stacked && !nameless && !indexing()) {
        col0Budget = pg.tableOpen ? pg.labelColWidth : twoColLabelWidth(ImGui::GetContentRegionAvail().x);
    }
    const bool stackLabel = col0Budget > 0.0f && maxWordWidth(labelText) > col0Budget;
    if (stackLabel) {
        if (!openFullTable()) {
            if (mode == MODE_INDEX && clippedHint != nullptr) noteHint(hintText(tr(clippedHint)).c_str());
            return false;
        }
    } else {
        openTable();
        if (!pg.tableOpen) {
            // This call just registered entries.back(). The body cannot add its hint.
            if (mode == MODE_INDEX && clippedHint != nullptr) noteHint(hintText(tr(clippedHint)).c_str());
            return false;
        }
        // One clean line per option (scaled to menu_font_scale).
        if (ImGui::TableGetRowIndex() >= 0) ImGui::Dummy(ImVec2(0, 0));
        ImGui::TableNextRow(0, skin::rowHeight());
        ImGui::TableSetColumnIndex(0);
    }
    if (!pg.markPending) markBlock();
    pg.markPending = false;
    bool focused = false;
    if (!indexing()) {
        focused = !nameless && (int)rowsNow.size() == currentRow;
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, specs, nameless});
        if (!nameless) markRow({pg.section, pg.submenu, pg.group, label, keyList, pg.part});
    }
    const bool found = !nameless && mode == MODE_NORMAL && (jump.scroll || jump.settle > 0) && jump.section == pg.section &&
                       jump.submenu == pg.submenu && jump.part == pg.part && jump.label == label;
    const bool target = found && jump.scroll;
    if (target) {
        ImGui::SetScrollHereY(0.25f);
        jump.scroll = false;
        jump.settle = 3;
    } else if (found) {
        // The page's length and its tables' columns were not known in the first frame. The menu scrolls to the
        // control that took the cursor; a page without one (Controls > Hotkeys) is scrolled here.
        --jump.settle;
        if (ImGui::GetCurrentWindow()->DC.NavLayersActiveMask == 0) {
            ImGui::SetScrollHereY(0.25f);
            scrollAtOnce();
        }
    }
    const ImVec2 labelStart = ImGui::GetCursorScreenPos();
    const float col0Width = ImGui::GetContentRegionAvail().x;
    float labelEndY = labelStart.y + skin::rowHeight();
    pg.labelEnd = ImVec2(labelStart.x - ImGui::GetStyle().ItemSpacing.x, labelStart.y); // (none: all of its column is free)
    if (!nameless) {
        if (!pg.stacked && !pg.fullRow) ImGui::AlignTextToFramePadding();
        skin::pushOptionText(focused);
        const float labelAvail = col0Width;
        if (labelAvail > 0.0f && ImGui::CalcTextSize(labelText, nullptr, false).x > labelAvail) {
            wrappedText("%s", labelText);
        } else {
            ImGui::TextUnformatted(labelText);
        }
        skin::popOptionText();
        pg.labelEnd = ImGui::GetItemRectMax();
        labelEndY = std::max(labelEndY, pg.labelEnd.y);
    }
    const bool labelTapped = !nameless && GImGui != nullptr && col0Width > 0.0f &&
                             touchRowTapped(ImGui::GetID(label),
                                            ImRect(labelStart.x, labelStart.y, labelStart.x + col0Width, labelEndY));
    skin::setRowTap(labelTapped);
    if (!pg.stacked && !pg.fullRow) {
        ImGui::TableSetColumnIndex(1);
        if (!indexing()) {
            // The value on the right: laid out from last frame's width back from the edge.
            // Pass the full column width to skin::valueWidth() so shifting never shrinks combos.
            pg.alignId = nameless ? ImGui::GetID("##blank") + (ImGuiID)rowsNow.size() : ImGui::GetID(label);
            float avail = ImGui::GetContentRegionAvail().x;
            pg.alignAvail = avail;
            skin::setRowAvail(avail);
            skin::setRowFit(fitRowWidth);
            auto w = rowWidths.find(pg.alignId);
            auto ca = rowColAvail.find(pg.alignId);
            bool sameAvail = ca != rowColAvail.end() && fabsf(ca->second - avail) < 1.0f;
            if (!sameAvail) rowNoAlign.erase(pg.alignId);
            if (!rowNoAlign[pg.alignId] && sameAvail && w != rowWidths.end() && w->second > 0.0f && w->second < avail) {
                // Whole pixels, rounded down: the controls get at least last frame's width back.
                pg.alignShift = floorf(avail - w->second);
                if (pg.alignShift > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pg.alignShift);
            }
            ImGui::BeginGroup();
            pg.aligned = true;
            pg.controlX = ImGui::GetCursorScreenPos().x;
        }
    } else if (!indexing()) {
        skin::setRowAvail(ImGui::GetContentRegionAvail().x);
        skin::setRowFit(nullptr);
        if (!nameless) rowsNow.back().controlY = ImGui::GetCursorScreenPos().y;
    }
    // Before the description, of which the help box shows three lines: whether the row does anything now.
    // Start uses the engine and battle voices chosen in setup, before either is locked in.
    if ((flags & RESTART) && (keyList == "engine" || keyList == "japanese_battle_voices") && !lookAvailable())
        flags &= ~RESTART;
    auto sayWhen = [flags] {
        if ((flags & ENHANCED) && engineThis() != ENGINE_ENHANCED)
            hint("Only the Enhanced engine has this (System > Engine and updates).");
        else if (flags & RESTART) hint("Takes effect the next time the game starts.");
    };
    if (mode != MODE_INDEX && mode != MODE_READ) sayWhen();
    if (isChanged && mode != MODE_READ && pg.section >= 0) { // (the setup's pages reset nothing)
        // Then what it was, and how to get it back.
        // (Each default once: a row of several settings, Game text language's four, says Disc once.)
        std::string defaults;
        std::vector<std::string> said;
        for (const Spec* s : specs) {
            if (!s->isChanged()) continue;
            std::string d = s->showDefault();
            if (d.empty()) d = tr("none");
            if (std::find(said.begin(), said.end(), d) != said.end()) continue;
            said.push_back(d);
            if (!defaults.empty()) defaults += ", ";
            defaults += d;
        }
        hint("Changed from the default (%s): %s resets it.", defaults.c_str(), resetKeysText());
    }
    if (target) focusNextItem(); // the row's control gets the cursor without activating text input
    pg.tail = true;
    pg.tailNote = nullptr;
    pg.rowChanged = isChanged;
    skin::setRowChanged(isChanged);
    if (mode == MODE_READ) {
        readRows.push_back({label, pg.part, specs, isChanged, false, {}, ""});
        skin::readRow(&readRows.back().control);
        sayWhen(); // (the full page keeps a row's lines once the row is there)
    }
    pg.rowLabel = label;
    pg.rowSpecs = std::move(specs);
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && mode == MODE_NORMAL && !indexing()) {
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        searchTestCurRow = {};
        searchTestCurRow.active = true;
        searchTestCurRow.section = pg.section;
        searchTestCurRow.group = pg.group;
        searchTestCurRow.label = label;
        searchTestCurRow.paneLeft = win->InnerClipRect.Min.x;
        searchTestCurRow.paneRight = win->InnerClipRect.Max.x;
        searchTestCurRow.paneTop = win->InnerClipRect.Min.y;
        searchTestCurRow.paneBottom = win->InnerClipRect.Max.y;
        searchTestCurRow.stacked = pg.stacked;
        searchTestCurRow.fullRow = pg.fullRow;
        if (pg.fullRow) {
            searchTestCurRow.fullLeft = ImGui::GetCursorScreenPos().x;
            searchTestCurRow.fullRight = searchTestCurRow.fullLeft + ImGui::GetContentRegionAvail().x;
            searchTestCurRow.fullRowY = ImGui::GetCursorScreenPos().y;
        }
        searchTestCurRow.colLeft = ImGui::GetCursorScreenPos().x - pg.alignShift;
        const float colAvail = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
        searchTestCurRow.colRight = searchTestCurRow.colLeft + colAvail;
        searchTestCurRow.idxStart = win->DrawList->IdxBuffer.Size;
    }
#endif
    return true;
}

bool row(const char* label, const char* keys, int flags) {
    return rowWithHint(label, keys, flags, nullptr);
}

bool row(const char* label, const char* keys, int flags, const char* clippedHint) {
    return rowWithHint(label, keys, flags, clippedHint);
}

void nameLabelsRefresh() {
    static unsigned shown = 0;
    static int language = -1;
    if (nameLabelBuffers == nullptr || nameValueBuffers == nullptr) return;
    gtNamesOffered(GT_NAME_ORIGINAL); // every release's spellings read first: the id after them
    gtNamesOffered(GT_NAME_JAPANESE);
    gtNameSpelling(0, GT_NAME_DISC);
    const unsigned id = gtNamesSpellingsId();
    if (id == shown && language == l10nSerial()) return;
    shown = id;
    language = l10nSerial();
    static const char* const forms[3][2] = {{"Disc", "Disc (%s)"}, {"English", "English (%s)"},
                                            {"Japanese", "Japanese (%s)"}};
    static const int which[3] = {GT_NAME_DISC, GT_NAME_ORIGINAL, GT_NAME_JAPANESE};
    for (int i = 0; i < gtNamesCount() && i < (int)nameLabelBuffers->size(); i++) {
        std::array<char, 72>& label = (*nameLabelBuffers)[i];
        gtNameLabel(i, label.data(), label.size());
        for (int k = 0; k < 3; k++) {
            std::array<char, 96>& v = (*nameValueBuffers)[i][k];
            const char* spelling = gtNameSpelling(i, which[k]);
            if (spelling[0]) snprintf(v.data(), v.size(), tr(forms[k][1]), spelling);
            else snprintf(v.data(), v.size(), "%s", tr(forms[k][0]));
        }
    }
}

int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled, float width) {
    for (int i = 0; mode == MODE_INDEX && i < count; i++) offers(names[i]);
    int chosen = value;
    const char* preview = value >= 0 && value < count ? tr(names[value]) : tr("Custom");
    char hiddenId[128];
    const char* comboId = id;
    if (id != nullptr && id[0] != '#') {
        snprintf(hiddenId, sizeof hiddenId, "##%s", id);
        comboId = hiddenId;
    }
    if (skin::beginCombo(comboId, preview, 0, width)) {
        for (int i = 0; i < count; i++) {
            if (i < 32 && (disabled & (1u << i))) {
                ImGui::BeginDisabled();
                skin::comboItem(tr(names[i]), value == i);
                ImGui::EndDisabled();
                continue;
            }
            if (skin::comboItem(tr(names[i]), value == i)) chosen = i;
            if (value == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) {
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        if (mx.x > mn.x && mx.y > searchTestCurRow.paneTop && mn.y < searchTestCurRow.paneBottom) {
            searchTestAddBox({mn.x, mn.y, mx.x, mx.y, "", false, true, false, {}});
        }
    }
#endif
    return chosen;
}

bool settingRow(const char* key, const char* more, bool keyed, const char* clippedHint) {
    const Spec* s = findSpec(key);
    std::string keys = key;
    if (s != nullptr && s->also != nullptr) keys = keys + " " + s->also;
    if (more != nullptr && more[0] != '\0') keys = keys + " " + more;
    return rowWithHint(s != nullptr && s->label != nullptr ? s->label : key, keyed ? keys.c_str() : nullptr,
                       s != nullptr ? s->flags : 0, clippedHint);
}

bool settingRow(const char* key, const char* more, bool keyed) {
    return settingRow(key, more, keyed, nullptr);
}

void leftAlign() {
    if (!pg.aligned) return;
    pg.rowLeft = true;
}

static float buttonMinWidth(const char* label) {
    if (label == nullptr || label[0] == '\0') return 0.0f;
    const char* end = ImGui::FindRenderedTextEnd(label);
    return ceilf(ImGui::CalcTextSize(label, end).x) + ImGui::GetStyle().FramePadding.x * 2.0f;
}

PathCols pathCols(const char* browseLabel, std::initializer_list<const char*> useLabels, const char* extraLabel) {
    PathCols c;
    if (browseLabel != nullptr) c.browse = buttonMinWidth(tr(browseLabel));
    for (const char* u : useLabels) {
        if (u != nullptr) c.use = std::max(c.use, buttonMinWidth(tr(u)));
    }
    if (extraLabel != nullptr) c.extra = buttonMinWidth(tr(extraLabel));
    return c;
}

void setPathCols(PathCols cols) { pg.pathCols = cols; }
PathCols currentPathCols() { return pg.pathCols; }

void stackIfTooWide(std::initializer_list<const char*> labels) {
    if (!pg.active || !pg.tail || pg.stacked || pg.fullRow || indexing()) return;
    leftAlign();
    const float colW = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
    if (colW <= 0.0f) return;
    for (const char* label : labels) {
        if (label != nullptr && buttonMinWidth(label) > colW) {
            underLabel();
            return;
        }
    }
}

static bool drawActionButton(const char* label, float width) {
    const float avail = ImGui::GetContentRegionAvail().x;
    if (width <= 0.0f || avail <= 0.0f) return ImGui::Button(label);
    const ImGuiStyle& style = ImGui::GetStyle();
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float textW = ceilf(ImGui::CalcTextSize(label, end).x);
    if (textW + style.FramePadding.x * 2.0f <= width + 0.5f) {
        const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            if (mx.y > searchTestCurRow.paneTop && mn.y < searchTestCurRow.paneBottom) {
                searchTestAddBox({mn.x, mn.y, mx.x, mx.y, std::string(label, end), true, false, false, {}});
            }
        }
#endif
        return pressed;
    }
    // A narrow pane or long translation can need several lines in the same box.
    const float innerW = std::max(1.0f, width - style.FramePadding.x * 2.0f);
    std::string display(label, end);
    char wrapped[512] = "";
    wrapText(display.c_str(), innerW, wrapped, sizeof wrapped);
    if (wrapped[0] == '\0') {
        const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            if (mx.y > searchTestCurRow.paneTop && mn.y < searchTestCurRow.paneBottom) {
                searchTestAddBox({mn.x, mn.y, mx.x, mx.y, display, true, false, false, {}});
            }
        }
#endif
        return pressed;
    }
    std::vector<std::string> lines;
    for (const char* p = wrapped;;) {
        const char* nl = strchr(p, '\n');
        lines.emplace_back(p, nl ? (size_t)(nl - p) : strlen(p));
        if (!nl) break;
        p = nl + 1;
    }
    const float lineH = ImGui::GetTextLineHeight();
    const float h = (float)lines.size() * lineH + style.FramePadding.y * 2.0f;
    const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    const bool pressed = ImGui::Button(label, ImVec2(width, h));
    ImGui::PopStyleColor();
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) {
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        if (mx.y > searchTestCurRow.paneTop && mn.y < searchTestCurRow.paneBottom) {
            searchTestAddBox({mn.x, mn.y, mx.x, mx.y, display, true, false, true, lines});
        }
    }
#endif
    if (ImGui::IsItemVisible()) {
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(mn, mx, true);
        float y = mn.y + floorf((mx.y - mn.y - (float)lines.size() * lineH) * 0.5f);
        for (const std::string& line : lines) {
            const float lw = ImGui::CalcTextSize(line.c_str()).x;
            const float room = std::max(0.0f, width - 2 * style.FramePadding.x - lw);
            const float x = mn.x + floorf(style.FramePadding.x + room * style.ButtonTextAlign.x);
            dl->AddText(ImVec2(x, y), textCol, line.c_str());
            y += lineH;
        }
        dl->PopClipRect();
    }
    return pressed;
}

bool actionButton(const char* label, float width) {
    // Keep the whole target tappable. Only the caption moves. The Slang editor
    // keeps its Defaults button centred under its full-width parameter sliders.
    if (pg.tail && !pg.rowSpecs.empty()) {
        const auto& key = pg.rowSpecs.front()->key;
        if (key == "present_shader_params" || key == "present_movie_shader_params")
            return drawActionButton(label, width);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(1, 0.5f));
    const bool pressed = drawActionButton(label, width);
    ImGui::PopStyleVar();
    return pressed;
}

int actionRow(std::initializer_list<Action> actions) {
    leftAlign();
    const int n = (int)actions.size();
    if (n == 0) return -1;
    int soleEnabled = -1, enabledCount = 0;
    {
        int idx = 0;
        for (const Action& a : actions) {
            if (!a.disabled) {
                soleEnabled = idx;
                ++enabledCount;
            }
            ++idx;
        }
    }
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    float maxNeed = 0.0f;
    for (const Action& a : actions) maxNeed = std::max(maxNeed, buttonMinWidth(a.label));
    float colW = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
    if (colW > 0.0f && maxNeed > colW && pg.active && pg.tail && !pg.stacked && !pg.fullRow && !indexing()) {
        underLabel();
        colW = ImGui::GetContentRegionAvail().x;
    }
    if (colW <= 0.0f) {
        int clicked = -1, i = 0;
        for (const Action& a : actions) {
            if (i > 0) ImGui::SameLine();
            if (a.disabled) ImGui::BeginDisabled(true);
            if (ImGui::Button(a.label)) clicked = i;
            if (a.disabled) ImGui::EndDisabled();
            ++i;
        }
        if (skin::consumeRowTap() && clicked < 0 && enabledCount == 1) clicked = soleEnabled;
        return clicked;
    }
    const float share = floorf((colW - gap * (float)(n - 1)) / (float)n);
    const bool sideBySide = n == 1 || maxNeed <= share;
    int clicked = -1, i = 0;
    for (const Action& a : actions) {
        if (i > 0 && sideBySide) ImGui::SameLine(0.0f, gap);
        const float w = !sideBySide ? colW : (i + 1 < n ? share : colW - share * (float)(n - 1) - gap * (float)(n - 1));
        if (a.disabled) ImGui::BeginDisabled(true);
        if (actionButton(a.label, w)) clicked = i;
        if (a.disabled) ImGui::EndDisabled();
        ++i;
    }
    if (skin::consumeRowTap() && clicked < 0 && enabledCount == 1) clicked = soleEnabled;
    return clicked;
}

PathLineResult pathLine(const char* inputId, char* buf, size_t size, ImGuiInputTextFlags inputFlags,
                        const char* browseLabel, bool browseDisabled, const char* useLabel,
                        const char* extraLabel, bool wide, bool fieldStyle,
                        const char* prefix, float prefixW,
                        bool (*customInput)(char*, size_t, void*), void* customCtx) {
    PathLineResult res{};
    leftAlign();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const PathCols page = pg.pathCols;
    const char* browseTr = browseLabel != nullptr ? tr(browseLabel) : nullptr;
    const char* useTr = useLabel != nullptr ? tr(useLabel) : nullptr;
    const char* extraTr = extraLabel != nullptr ? tr(extraLabel) : nullptr;
    const bool hasBrowse = browseTr != nullptr;
    const bool hasUse = useTr != nullptr;
    const bool hasExtra = extraTr != nullptr || page.extra > 0.0f;
    const float col1 = hasBrowse ? std::max(page.browse, buttonMinWidth(browseTr)) : 0.0f;
    const float col2 = hasUse ? std::max(page.use, buttonMinWidth(useTr)) : 0.0f;
    const float col3 = extraTr != nullptr ? std::max(page.extra, buttonMinWidth(extraTr)) : page.extra;
    const int slotCount = (hasBrowse ? 1 : 0) + (hasUse ? 1 : 0) + (hasExtra ? 1 : 0);
    const float btnsTotal = (hasBrowse ? col1 : 0.0f) + (hasUse ? col2 : 0.0f) + (hasExtra ? col3 : 0.0f) +
                            gap * (float)std::max(0, slotCount - 1);
    const float maxBtn = std::max({col1, col2, col3});

    float avail = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
    if (avail > 0.0f && maxBtn > avail && pg.active && pg.tail && !pg.stacked && !pg.fullRow && !indexing()) {
        underLabel();
        avail = ImGui::GetContentRegionAvail().x;
    }

    auto drawInput = [&](float width) {
        ImGui::SetNextItemWidth(width);
        if (fieldStyle) skin::pushFieldText(inputId);
        bool enter = customInput != nullptr ? customInput(buf, size, customCtx)
                                            : ImGui::InputText(inputId, buf, size, inputFlags);
        if (fieldStyle) skin::popOptionText();
#ifdef XG_UI_SEARCH_TEST
        searchTestPathInputIds[pg.rowLabel] = ImGui::GetItemID();
        searchTestPathStacked[pg.rowLabel] = pg.stacked || pg.fullRow;
#endif
        return enter;
    };

    if (avail <= 0.0f) {
        if (prefix != nullptr) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(prefix);
            ImGui::SameLine();
        }
        res.enter = drawInput(-1.0f);
        if (browseTr != nullptr) {
            if (!wide) ImGui::SameLine();
            ImGui::BeginDisabled(browseDisabled);
            res.browse = ImGui::Button(browseTr);
            ImGui::EndDisabled();
        }
        if (useTr != nullptr) {
            if (browseTr != nullptr || !wide) ImGui::SameLine();
            res.use = ImGui::Button(useTr);
        }
        if (extraTr != nullptr) {
            ImGui::SameLine();
            res.extra = ImGui::Button(extraTr);
        }
        return res;
    }

    const float pBlock = (prefix != nullptr && prefixW > 0.0f) ? (prefixW + gap) : 0.0f;
    const float minField = std::max(44.0f * scale(), ImGui::GetFontSize() * 3.0f);
    const float oneLineField = avail - pBlock - (slotCount > 0 ? gap + btnsTotal : 0.0f);
    if (!wide && oneLineField >= minField) {
        if (prefix != nullptr) {
            const float rowStart = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(prefix);
            ImGui::SameLine();
            ImGui::SetCursorPosX(rowStart + pBlock);
        }
        res.enter = drawInput(oneLineField);
#ifdef XG_UI_SEARCH_TEST
        const ImVec2 fieldMn = ImGui::GetItemRectMin(), fieldMx = ImGui::GetItemRectMax();
        ImVec2 browseMn{}, browseMx{}, useMn{}, useMx{};
#endif
        if (browseTr != nullptr) {
            ImGui::SameLine(0.0f, gap);
            ImGui::BeginDisabled(browseDisabled);
            res.browse = actionButton(browseTr, col1);
#ifdef XG_UI_SEARCH_TEST
            browseMn = ImGui::GetItemRectMin();
            browseMx = ImGui::GetItemRectMax();
#endif
            ImGui::EndDisabled();
        }
        if (useTr != nullptr) {
            ImGui::SameLine(0.0f, gap);
            res.use = actionButton(useTr, col2);
#ifdef XG_UI_SEARCH_TEST
            useMn = ImGui::GetItemRectMin();
            useMx = ImGui::GetItemRectMax();
#endif
        }
        if (extraTr != nullptr) {
            ImGui::SameLine(0.0f, gap);
            res.extra = actionButton(extraTr, col3);
        }
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            searchTestCurRow.hasPathLine = true;
            searchTestCurRow.pathOneLine = true;
            searchTestCurRow.pathExtraReserved = extraTr == nullptr && page.extra > 0.0f;
            searchTestCurRow.pathExtraWidth = col3;
            if (fieldMx.y > searchTestCurRow.paneTop && fieldMn.y < searchTestCurRow.paneBottom) {
                searchTestAddBox({fieldMn.x, fieldMn.y, fieldMx.x, fieldMx.y, "", false, false, false, {}});
                searchTestCurRow.pathVisible = true;
                searchTestCurRow.pathFieldX0 = fieldMn.x;
                searchTestCurRow.pathFieldX1 = fieldMx.x;
                searchTestCurRow.pathBrowseX0 = browseMn.x;
                searchTestCurRow.pathBrowseX1 = browseMx.x;
                searchTestCurRow.pathUseX0 = useMn.x;
                searchTestCurRow.pathUseX1 = useMx.x;
            }
        }
#endif
        return res;
    }

    if (prefix != nullptr) {
        if (pBlock + minField <= avail) {
            const float rowStart = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(prefix);
            ImGui::SameLine();
            ImGui::SetCursorPosX(rowStart + pBlock);
            res.enter = drawInput(avail - pBlock);
        } else {
            ImGui::TextUnformatted(prefix);
            res.enter = drawInput(avail);
        }
    } else {
        res.enter = drawInput(avail);
    }
#ifdef XG_UI_SEARCH_TEST
    const ImVec2 fieldMn2 = ImGui::GetItemRectMin(), fieldMx2 = ImGui::GetItemRectMax();
    ImVec2 browseMn2{}, browseMx2{}, useMn2{}, useMx2{};
#endif

    if (slotCount == 0) return res;
    if (btnsTotal <= avail) {
        float w1 = col1, w2 = col2, w3 = col3;
        const float each = floorf((avail - gap * (float)(slotCount - 1)) / (float)slotCount);
        if (maxBtn <= each) {
            if (hasBrowse) w1 = each;
            if (hasUse) w2 = each;
            if (hasExtra) w3 = each;
        } else {
            const float add = floorf((avail - btnsTotal) / (float)slotCount);
            if (hasBrowse) w1 += add;
            if (hasUse) w2 += add;
            if (hasExtra) w3 += add;
        }
        const float used = (hasBrowse ? w1 : 0.0f) + (hasUse ? w2 : 0.0f) + (hasExtra ? w3 : 0.0f) +
                           gap * (float)(slotCount - 1);
        const float rem = avail - used;
        if (hasExtra) w3 += rem;
        else if (hasUse) w2 += rem;
        else if (hasBrowse) w1 += rem;

        bool first = true;
        if (browseTr != nullptr) {
            ImGui::BeginDisabled(browseDisabled);
            res.browse = actionButton(browseTr, w1);
#ifdef XG_UI_SEARCH_TEST
            browseMn2 = ImGui::GetItemRectMin();
            browseMx2 = ImGui::GetItemRectMax();
#endif
            ImGui::EndDisabled();
            first = false;
        }
        if (useTr != nullptr) {
            if (!first) ImGui::SameLine(0.0f, gap);
            res.use = actionButton(useTr, w2);
#ifdef XG_UI_SEARCH_TEST
            useMn2 = ImGui::GetItemRectMin();
            useMx2 = ImGui::GetItemRectMax();
#endif
            first = false;
        }
        if (extraTr != nullptr) {
            if (!first) ImGui::SameLine(0.0f, gap);
            res.extra = actionButton(extraTr, w3);
        }
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            searchTestCurRow.hasPathLine = true;
            searchTestCurRow.pathOneLine = false;
            searchTestCurRow.pathExtraReserved = extraTr == nullptr && page.extra > 0.0f;
            searchTestCurRow.pathExtraWidth = w3;
            if (fieldMx2.y > searchTestCurRow.paneTop && fieldMn2.y < searchTestCurRow.paneBottom) {
                searchTestAddBox({fieldMn2.x, fieldMn2.y, fieldMx2.x, fieldMx2.y, "", false, false, false, {}});
                searchTestCurRow.pathVisible = true;
                searchTestCurRow.pathFieldX0 = fieldMn2.x;
                searchTestCurRow.pathFieldX1 = fieldMx2.x;
                searchTestCurRow.pathBrowseX0 = browseMn2.x;
                searchTestCurRow.pathBrowseX1 = browseMx2.x;
                searchTestCurRow.pathUseX0 = useMn2.x;
                searchTestCurRow.pathUseX1 = useMx2.x;
            }
        }
#endif
    } else {
        if (browseTr != nullptr) {
            ImGui::BeginDisabled(browseDisabled);
            res.browse = actionButton(browseTr, avail);
            ImGui::EndDisabled();
        }
        if (useTr != nullptr) res.use = actionButton(useTr, avail);
        if (extraTr != nullptr) res.extra = actionButton(extraTr, avail);
#ifdef XG_UI_SEARCH_TEST
        if (searchTestCaptureRows && searchTestCurRow.active) {
            searchTestCurRow.hasPathLine = true;
            searchTestCurRow.pathOneLine = false;
            searchTestCurRow.pathExtraReserved = false;
            searchTestCurRow.pathExtraWidth = 0.0f;
            if (fieldMx2.y > searchTestCurRow.paneTop && fieldMn2.y < searchTestCurRow.paneBottom) {
                searchTestAddBox({fieldMn2.x, fieldMn2.y, fieldMx2.x, fieldMx2.y, "", false, false, false, {}});
                searchTestCurRow.pathVisible = true;
                searchTestCurRow.pathFieldX0 = fieldMn2.x;
                searchTestCurRow.pathFieldX1 = fieldMx2.x;
            }
        }
#endif
    }
    return res;
}

void plainValue(const char* text, bool disabled) {
    if (text == nullptr) text = "";
    if (mode == MODE_READ) {
        if (!readRows.empty()) readRows.back().control.value = text;
        return;
    }
    leftAlign();
    if (pg.active && pg.tail && !pg.stacked && !pg.fullRow && !indexing()) {
        const float colAvail = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
        const float colRoom = std::max(0.0f, colAvail - skin::valueRightInset(scale()));
        const float tw = ImGui::CalcTextSize(text).x;
        if (colAvail > 0.0f && tw > colRoom && (colRoom < 96.0f * scale() || maxWordWidth(text) > colRoom)) {
            underLabel();
        }
    }
    const float startX = ImGui::GetCursorScreenPos().x;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float right = (pg.stacked ? skin::valueWidth() : avail) - skin::valueRightInset(scale());
    const float room = std::max(0.0f, right);
    const float textW = ImGui::CalcTextSize(text).x;
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) {
        searchTestCurRow.hasPlainValue = true;
        searchTestCurRow.plainExpectedRight = startX + right;
        searchTestCurRow.plainWrapped = avail > 0.0f && textW > room;
    }
#endif
    (void)startX;
    if (disabled) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::AlignTextToFramePadding();
    if (avail <= 0.0f || textW <= room) {
        if (avail > 0.0f && room - textW > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(room - textW));
        ImGui::TextUnformatted(text);
    } else {
        const float wrapAt = room >= 48.0f * scale() ? room : avail;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapAt);
        wrappedText("%s", text);
        ImGui::PopTextWrapPos();
    }
    if (disabled) ImGui::PopStyleColor();
}

void noChoice(const char* key, const char* why) {
    const char* const text = tr(why);
    if (mode == MODE_READ) { // (the full page of the help shows it as the row's value)
        if (!readRows.empty()) {
            readRows.back().control.value = text;
            readRows.back().noChoice = true;
        }
        return;
    }
    leftAlign();
    if (pg.active && pg.tail && !pg.stacked && !pg.fullRow && !indexing()) {
        const float colAvail = pg.aligned ? pg.alignAvail : ImGui::GetContentRegionAvail().x;
        const float colRoom = std::max(0.0f, colAvail - skin::valueRightInset(scale()));
        const float tw = ImGui::CalcTextSize(text).x;
        if (colAvail > 0.0f && tw > colRoom && (colRoom < 96.0f * scale() || maxWordWidth(text) > colRoom)) {
            underLabel();
        }
    }
    const float startX = ImGui::GetCursorScreenPos().x;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float right = (pg.stacked ? skin::valueWidth() : avail) - skin::valueRightInset(scale());
    const float room = std::max(0.0f, right);
    const ImVec2 size = ImGui::CalcTextSize(text);
#ifdef XG_UI_SEARCH_TEST
    if (searchTestCaptureRows && searchTestCurRow.active) {
        searchTestCurRow.hasPlainValue = true;
        searchTestCurRow.plainExpectedRight = startX + right;
        searchTestCurRow.plainWrapped = avail > 0.0f && size.x > room;
    }
#endif
    (void)startX;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    ImGui::AlignTextToFramePadding();
    if (avail <= 0.0f || size.x <= room) {
        if (avail > 0.0f && room - size.x > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(room - size.x));
        const std::string id = std::string(text) + "###" + key;
        if (ImGui::Selectable(id.c_str(), false, 0, size)) sfx::play(sfx::BUZZ);
    } else {
        const float wrapAt = room >= 48.0f * scale() ? room : avail;
        char wrapped[512] = "";
        wrapText(text, wrapAt, wrapped, sizeof wrapped);
        const char* shown = wrapped[0] != '\0' ? wrapped : text;
        const ImVec2 wsize = ImGui::CalcTextSize(shown);
        const std::string id = std::string(shown) + "###" + key;
        if (ImGui::Selectable(id.c_str(), false, 0, ImVec2(std::min(avail, wsize.x), wsize.y))) sfx::play(sfx::BUZZ);
    }
    ImGui::PopStyleColor(3);
}

// Keep the complete instructions for the full Help page and index, even
// when a compact description fits the message box better.
static void describeRow(const Spec& s) {
    if (s.brief && !indexing()) {
        hint("%s", hintText(tr(s.brief)).c_str());
        return;
    }
    for (const char* text : s.about) hint("%s", hintText(tr(text)).c_str());
}

bool noChoiceRow(const char* key, const char* why) {
    if (!settingRow(key)) return false;
    noChoice(key, why);
    if (const Spec* s = findSpec(key)) describeRow(*s);
    return true;
}

bool specRow(const char* key, bool disabled, bool keyed) {
    if (!settingRow(key, nullptr, keyed)) return false;
    const Spec* s = findSpec(key);
    if (s == nullptr) return true; // (a row with its key for a label: the table lacks it)
    int at = s->indexOf(s->value());
    ImGui::BeginDisabled(disabled);
    int chosen = listChoice(("##" + s->key).c_str(), s->names, s->count, at);
    ImGui::EndDisabled();
    if (chosen >= 0 && chosen != at && s->set != nullptr) {
        s->set(s->arg, s->values ? s->values[chosen] : chosen);
        at = s->indexOf(s->value());
    }
    // The table's lines are formats without arguments ("%%" a percent sign), as hint() takes them.
    auto line = [](const char* text) { hint("%s", hintText(tr(text)).c_str()); };
    describeRow(*s);
    if (at >= 0 && s->hints != nullptr && !reading()) line(s->hints[at]); // (readHelp lists every value's)
    if (keyed) pg.tailNote = s->key.c_str();
    return true;
}

// Keep dependent rows in Search (and its jump destination), Help and the
// preview's changed counts. Merely hiding a control never resets its value.
bool showDependent(const char* key, bool enabled) {
    if (enabled || mode != MODE_NORMAL) return true;
    if (jump.label.empty() || jump.section != pg.section || jump.group != pg.group ||
        jump.submenu != pg.submenu || jump.part != pg.part) return false;
    const Spec* s = findSpec(key);
    return jump.label == (s && s->label ? s->label : key); // plain rows use their label
}

bool dependentRow(const char* key, bool disabled) {
    return showDependent(key, !disabled) && specRow(key, disabled);
}

const char* const* namesOf(const char* key, int* count) {
    const Spec* s = findSpec(key);
    if (count != nullptr) *count = s != nullptr ? s->count : 0;
    return s != nullptr ? s->names : nullptr;
}

int valueChoice(const char* key, int value) {
    const Spec* s = findSpec(key);
    if (s == nullptr || s->names == nullptr) return value;
    int at = s->indexOf(value);
    int chosen = listChoice(("##" + s->key).c_str(), s->names, s->count, at);
    return chosen >= 0 && chosen != at ? (s->values ? s->values[chosen] : chosen) : value;
}

bool plain() {
    emitTail();
    closeTable();
    // Simple settings: only inside a submenu or a group that says SIMPLE (Button bindings' table, Presets).
    const bool simpleOk = !simpleFilter || (pg.inActiveSubmenu && pg.activeSubmenuSimple) ||
                          (pg.active && (pg.groupFlags & SIMPLE_GROUP));
    if (pg.categories && mode == MODE_NORMAL && simpleOk && !pg.cats.empty() && pg.cats.back().rows == 0)
        pg.cats.back().rows = 1; // (a category of plain blocks alone)
    if (mode == MODE_PREVIEW && simpleOk && !previewed.empty()) previewed.back().rows++;
    bool shown = simpleOk && mode == MODE_NORMAL && !hiddenBySubmenu() && pg.groupOpen;
    if (shown) {
        pendingHeading();
        // The cursor in it is on no setting's row: the row above is not the one it highlights or resets.
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, {}, true});
    }
    return shown;
}

void fullWidth() {
    underLabel();
    // The pointer stands by each of its controls, not by the label.
    if (pg.active && pg.tail && !indexing() && !rowsNow.empty()) rowsNow.back().controlY = -FLT_MAX;
}

void noteHint(const char* text) {
    if (mode == MODE_INDEX && !entries.empty() && entries.back().section == pg.section) {
        noteLine(entries.back().text, text); // (the table's lines are there: noted as the row registered)
        noteLine(entries.back().about, text);
    } else if (mode == MODE_READ && pg.tail) {
        std::string& words = readRows.back().text;
        if (!words.empty()) words += "\n";
        words += text;
    }
}

void offers(const char* name, const char* about) {
    if (mode != MODE_INDEX || entries.empty() || entries.back().section != pg.section) return;
    Entry& e = entries.back();
    if (!e.ownValues) e.values.clear(); // the table's: this list says what the row really offers
    e.ownValues = true;
    noteValue(e, name);
    if (about != nullptr) noteLine(e.text, hintText(tr(about)).c_str());
}

bool cursorRowChanged() {
    return currentChanged;
}

// A row's settings put back to their defaults (true), or the sound for nothing to put back.
static bool resetRow(const std::vector<const Spec*>& specs) {
    const bool changed = anyChanged(specs);
    if (changed) restoreAll(specs);
    sfx::play(changed ? sfx::CHOOSE : sfx::BUZZ);
    return changed;
}

// The box of ownBox() that the cursor is on this frame, and the one that the reset key was pressed on in the last.
static struct {
    ImGuiID here, reset;
    bool changed;
} box;

bool ownBox(bool changed, const char* standard) {
    if (mode != MODE_NORMAL || GImGui == nullptr) return false;
    const ImGuiContext& g = *GImGui;
    const ImGuiID id = ImGui::GetItemID();
    const bool reset = id != 0 && box.reset == id;
    if (reset) box.reset = 0;
    // The cursor, or without one the mouse: as menu.cpp's finishRows finds a setting's row.
    const bool cursor = g.NavWindow == g.CurrentWindow && g.NavId != 0 && g.NavCursorVisible;
    if (cursor ? g.NavId == id : ImGui::IsItemHovered()) {
        box.here = id;
        box.changed = changed;
        if (changed) {
            hint("Changed from the default (%s): %s resets it.", standard[0] != '\0' ? standard : tr("none"),
                 resetKeysText());
        }
    }
    return reset;
}

bool finishPage(float cursorY, bool resetWanted) {
    currentRow = -1;
    for (int i = 0; cursorY != -FLT_MAX && i < (int)rowsNow.size() && rowsNow[i].y <= cursorY; i++) currentRow = i;
    if (currentRow >= 0 && cursorY >= rowsNow[currentRow].endY) currentRow = -1;
    currentChanged = box.here != 0 ? box.changed : currentRow >= 0 && anyChanged(rowsNow[currentRow].specs);
#ifdef XG_UI_SEARCH_TEST
    searchTestCursor = currentRow >= 0 ? rowsNow[currentRow].specs : std::vector<const Spec*>();
#endif
    if (currentRow >= 0 && !rowsNow[currentRow].plain) {
        // The cursor's pointer left of the row's label, not of its control (on the label's line, or the first under it).
        const RowRecord& row = rowsNow[currentRow];
        const bool under = row.controlY > row.y;
        const float end = (under ? row.controlY : row.y) + skin::rowHeight();
        const float next = currentRow + 1 < (int)rowsNow.size() ? rowsNow[currentRow + 1].y : end;
        skin::pointerRow(ImGui::GetCurrentWindow(), row.labelX, row.y, std::min(next, end), under ? row.y : -FLT_MAX);
    }
    box.reset = 0; // (one that its box did not take)
    bool done = false;
    if (resetWanted && box.here != 0) {
        done = box.changed;
        if (done) box.reset = box.here;
        sfx::play(done ? sfx::CHOOSE : sfx::BUZZ);
    } else if (resetWanted && currentRow >= 0) {
        done = resetRow(rowsNow[currentRow].specs);
    }
    box.here = 0;
    rowsNow.clear();
    return done;
}

void searchWords(const char* words) {
    if (mode == MODE_INDEX && pg.indexedRow && words != nullptr && words[0] != '\0' && !entries.empty()) {
        noteLine(entries.back().hidden, words);
    }
}

void extrasDestination(const char* target) {
    pg.extrasTarget = target;
}

void jumpToCards() {
    jump = {true, false, SAVES, "", "", "Memory cards", cdDiscSectorCount() ? "Card in" : "Save folder", "", ""};
}

void jumpToExtras(const char* target) {
    jump = {true, false, EXTRAS, "", "", "", "", "", target != nullptr ? target : ""};
    sfx::play(sfx::CHOOSE);
}

bool takeJump(int* section, std::string* extrasTarget) {
    if (!jump.pending) return false;
    jump.pending = false;
    // Extras links open a viewer. Only a setting inside it has a row to
    // focus. The viewer's name is in the search breadcrumb, not on its page.
    jump.scroll = jump.section != EXTRAS || !jump.part.empty();
    if (jump.section == EXTRAS) jump.part.clear();
    // The Original engine can show the preset but cannot change it. Focus the
    // switch above it so navigation doesn't skip to the next category instead.
    if (jump.section == DISPLAY && jump.group == "Effects" && jump.label == "HD-2D preset" && engineThis() == ENGINE_ORIGINAL)
        jump.label = "Engine";
    *section = jump.section;
    if (extrasTarget != nullptr) *extrasTarget = jump.extrasTarget;
    if (!jump.submenu.empty()) {
        sectionSubmenu[jump.section] = jump.submenu;
        sectionSubmenuLabel[jump.section] = jump.submenuLabel.empty() ? jump.submenu : jump.submenuLabel;
    } else if (categorySections.count(jump.section) && !jump.group.empty()) {
        sectionSubmenu[jump.section] = jump.group; // the row's category
        sectionSubmenuLabel[jump.section] = jump.group;
    } else {
        sectionSubmenu.erase(jump.section);
        sectionSubmenuLabel.erase(jump.section);
    }
    return true;
}

void focusSearch() { searchFocus = true; }

void invalidateSearchIndex() {
    indexReady = false;
    indexed = 0;
}

void opened(bool keepSubmenus) {
    invalidateSearchIndex();
    rowsNow.clear();
    if (!keepSubmenus) {
        sectionSubmenu.clear();
        sectionSubmenuLabel.clear();
        returnSubmenu.clear();
    }
    submenuEntered = false;
    rowWidths.clear();
    rowColAvail.clear();
    rowNoAlign.clear();
    touchLabel = {};
    jump = {};
}

bool changed(const char* key) {
    const Spec* s = findSpec(key);
    return s != nullptr && s->isChanged();
}

void reset(const char* key) {
    const Spec* s = findSpec(key);
    if (s != nullptr) s->restore();
}

void mainRow(const char* key) {
    if (mode == MODE_PREVIEW && !previewed.empty()) previewed.back().mainKey = key;
}

void mainValue(const std::string& words, const char* keys) {
    if (mode != MODE_PREVIEW || previewed.empty()) return;
    previewed.back().worded = true;
    previewed.back().words = words;
    previewed.back().wordedSpecs = specsOf(keys);
}

// How many of a category's rows differ. A row whose settings others show too counts by them alone (the
// Names preset over each name's own row; the other disc's row and Automatic disc swap).
static int rowsChanged(std::vector<std::vector<const Spec*>>& rows) {
    std::stable_sort(rows.begin(), rows.end(),
                     [](const std::vector<const Spec*>& a, const std::vector<const Spec*>& b) { return a.size() < b.size(); });
    std::set<const Spec*> seen;
    int n = 0;
    for (const std::vector<const Spec*>& row : rows) {
        bool more = false;
        for (const Spec* s : row) more |= seen.insert(s).second;
        n += more ? 1 : 0;
    }
    return n;
}

void previewPage(void (*drawPage)(int section), int section, SectionPreview& out) {
    // Nothing a page draws outside its rows shows either.
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const bool skipped = window->SkipItems;
    window->SkipItems = true;
    previewed.clear();
    mode = MODE_PREVIEW;
    drawPage(section);
    mode = MODE_NORMAL;
    pg.active = false;
    window->SkipItems = skipped;

    out = {};
    std::set<const Spec*> counted;
    for (const PreviewCategory& c : previewed) {
        for (const std::vector<const Spec*>& row : c.changed) counted.insert(row.begin(), row.end());
    }
    for (PreviewCategory& c : previewed) {
        if (c.rows == 0) continue; // (not on the page in this settings mode)
        int n = rowsChanged(c.changed);
        const Spec* main = c.worded || (c.flags & NO_MAIN) ? nullptr : c.main;
        bool mainChanged = main != nullptr && main->isChanged();
        // Settings the words show that no row of the page does (Simple's Shaders has no Shader row; All
        // effects' are the other categories'): one more, unless they are counted where their rows are.
        bool elsewhere = false;
        for (const Spec* s : c.wordedSpecs) {
            if (!s->isChanged()) continue;
            mainChanged = true;
            elsewhere |= counted.count(s) != 0;
        }
        if (c.worded && mainChanged && n == 0 && !elsewhere) n = 1;
        out.changed += n;
        if (c.name.empty()) continue;
        PreviewLine line;
        line.name = tr(c.name.c_str());
        line.changed = mainChanged || n > 0;
        if (c.worded || c.main != nullptr || (c.flags & NO_MAIN) || n > 0) {
            line.value = c.worded ? c.words : main != nullptr ? main->words() : "";
            if (n > 0 && (!mainChanged || line.value.empty())) {
                char text[64];
                snprintf(text, sizeof text, tr("%d changed"), n);
                line.value = text;
                line.count = n;
            } else if (line.value.empty()) {
                line.value = tr(NC_("value", "Defaults"));
            }
        }
        out.lines.push_back(std::move(line));
    }
}

// Pages drawn where nobody sees them, for what their rows say: `pages` draws them.
template <typename Pages>
static void runUnseen(Mode pass, Pages pages) {
    float width = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextWindowPos(ImVec2(-30000.0f, -30000.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, 60000.0f), ImGuiCond_Always);
    ImGui::Begin("##settings index", nullptr,
                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
    // Transparent from here, not before Begin: a window begun at alpha 0 skips its items, so no row's
    // table opens and no description (hint) would reach the index.
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
    mode = pass;
    pages();
    mode = MODE_NORMAL;
    pg.active = false;
    ImGui::PopStyleVar();
    ImGui::End();
}

void readHelp(void (*drawPage)(int section), const HelpRow& row, bool reset, HelpPage& page) {
    const bool category = row.label.empty();
    auto read = [&] {
        readRows.clear();
        wanted = &row;
        runUnseen(MODE_READ, [&] { drawPage(row.section); });
    };
    read();
    if (reset) {
        resetRow(category || readRows.empty() ? std::vector<const Spec*>() : readRows[0].specs);
        read();
    }
    page.name = tr(category ? row.group.c_str() : row.label.c_str());
    page.changed = !category && !readRows.empty() && readRows[0].changed;
    if (readRows.empty()) return;
    page.lines.clear();
    if (category) {
        std::string part;
        for (const ReadRow& r : readRows) {
            if (r.part != part) { // its rows under its name (opt::part)
                part = r.part;
                page.lines.push_back({"\n"});
                page.lines.push_back({tr(part.c_str())});
            }
            page.lines.push_back({tr(r.label.c_str()), r.control.value, r.control.changed, 0, !part.empty()});
        }
        return;
    }
    const ReadRow& r = readRows[0];
    const std::vector<std::string>& choices = r.control.choices;
    const bool onOff = choices == std::vector<std::string>{tr(offOn[0]), tr(offOn[1])};
    // What it is and its default, when the row shows one setting whose values have words.
    const Spec* s = nullptr;
    int settings = 0;
    for (const Spec* spec : r.specs) {
        if (!spec->tracked) continue;
        s = spec;
        settings++;
    }
    if (settings != 1) s = nullptr;
    if (s != nullptr && !r.noChoice && r.specs.front() == s) {
        std::string byDefault = s->words(true);
        if (!r.control.format.empty() && s->names == nullptr) {
            char text[64];
            snprintf(text, sizeof text, r.control.format.c_str(), s->fallback());
            byDefault = text;
        } else if (onOff && s->names == nullptr) {
            byDefault = tr(offOn[s->fallback() != 0]); // (a number the row shows as Off and On)
        }
        if (!r.control.value.empty() && !byDefault.empty()) {
            page.lines.push_back({tr(NC_("value", "Now")), r.control.value, r.control.changed});
            page.lines.push_back({tr("Default"), byDefault});
            page.lines.push_back({"\n"});
        }
    } else if (r.noChoice && !r.control.value.empty() && (s == nullptr || !(s->flags & ENHANCED))) {
        page.lines.push_back({r.control.value});
        page.lines.push_back({"\n"});
    }
    const bool each = s != nullptr && s->hints != nullptr;
    const bool list = !each && !onOff && choices.size() > 1 && choices.size() <= 20; // (not a folder's files: hundreds)
    if (!r.text.empty()) page.lines.push_back({r.text});
    if (!r.text.empty() && (each || list)) page.lines.push_back({"\n"});
    if (each) {
        for (int i = 0; i < s->count; i++) {
            page.lines.push_back({tr(s->names[i])});
            page.lines.push_back({hintText(tr(s->hints[i])), "", false, 0, true});
        }
    } else if (list) {
        std::string all;
        for (const std::string& choice : choices) all += (all.empty() ? "" : ", ") + choice;
        char text[2048];
        snprintf(text, sizeof text, tr("Choices: %s"), all.c_str());
        page.lines.push_back({text});
    }
}

void searchPage(void (*drawPage)(int section), int sections) {
    // Opened again: the index is made anew, so that it says what each setting is now.
    static int lastFrame = -2;
    const int frame = ImGui::GetFrameCount();
    if (frame != lastFrame && frame != lastFrame + 1) invalidateSearchIndex();
    lastFrame = frame;
    // The box and the filter: rows of their own, before the results.
    if (searchFocus) {
        ImGui::SetKeyboardFocusHere();
        searchFocus = false;
    }
    markBlock();
    ImGui::SetNextItemWidth(-1);
    bool enter = ImGui::InputTextWithHint("##query", tr("Search the settings"), query, sizeof query,
                                          ImGuiInputTextFlags_EnterReturnsTrue);
    if (query[0] == '\0' && !changedOnly) hint("Choose a wish, or type in the box.");
    hint("Words of a setting's name or description (all of them). Enter opens the first match; choosing a "
         "result's heading opens its section there. Ctrl+F comes here from any section.");
    markBlock();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("Show"));
    static const char* const shows[] = {N_("Every setting"), N_("Only changed")};
    ImGui::SameLine();
    {
        float w = skin::valueWidth();
        float avail = ImGui::GetContentRegionAvail().x;
        if (w < avail) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(avail - w));
    }
    if (skin::beginCombo("##search_show", tr(shows[changedOnly ? 1 : 0]))) {
        for (int i = 0; i < 2; i++) {
            if (skin::comboItem(tr(shows[i]), changedOnly == (i == 1))) changedOnly = i == 1;
            if (changedOnly == (i == 1)) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    hint("Only changed: the settings that differ from their defaults, wherever they are. "
         "%s on a setting resets it.", resetKeysText());
    const bool wishing = query[0] == '\0' && !changedOnly;
    // Build the index invisibly as the page opens (the wishes show their settings' places) and after a
    // change of the language, its translations, a row's key or the settings mode. The first time in a run
    // some sections read files: a few sections a frame then, while no words wait for it.
    if (indexSerial != l10nSerial() || indexSimple != simpleFilter) invalidateSearchIndex();
    if ((wishing || query[0] != '\0') && !indexReady) {
        const Uint64 began = SDL_GetTicksNS();
        static Uint64 spent;
        if (indexed == 0) {
            entries.clear();
            indexSerial = l10nSerial();
            indexSimple = simpleFilter;
            spent = 0;
        }
        runUnseen(MODE_INDEX, [&] {
            do drawPage(indexed++);
            while (indexed < sections && !(wishing && SDL_GetTicksNS() - began > 4000000));
        });
        spent += SDL_GetTicksNS() - began;
        if (indexed == sections) {
            for (Entry& e : entries) lowerWords(e);
            indexReady = true;
            indexed = 0;
            fprintf(stderr, "ui: search index: %d rows in %.1f ms\n", (int)entries.size(), (double)spent * 1e-6);
        }
    }
    if (wishing) {
        ImGui::Dummy(ImVec2(0, 4 * scale()));
        if (indexReady) wishRows();
        return;
    }
    matches = 0;
    firstMatch = {};
    readQuery();
    described = 0;
    mode = MODE_FILTER;
    for (int s = 0; s < sections; s++) {
        pg.lastHeading.clear();
        drawPage(s);
    }
    if (described != 0) {
        // Then the rows whose description alone has the words: their pages again, under ids of their own.
        if (!rowsNow.empty() && rowsNow.back().endY == FLT_MAX) rowsNow.back().endY = ImGui::GetCursorScreenPos().y;
        ImGui::Dummy(ImVec2(0, 6 * scale()));
        markBlock();
        blockBegun = true;
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        ImGui::SeparatorText(tr("In descriptions"));
        ImGui::PopStyleColor();
        inDescriptions = true;
        ImGui::PushID("##descriptions");
        for (int s = 0; s < sections; s++) {
            if ((described >> s & 1u) == 0) continue;
            pg.lastHeading.clear();
            drawPage(s);
        }
        ImGui::PopID();
        inDescriptions = blockBegun = false;
    }
    mode = MODE_NORMAL;
    pg.active = false;
    if (matches == 0) {
        ImGui::Spacing();
        markBlock();
        textLines(changedOnly && query[0] == '\0' ? "Every setting is at its default." : "No setting matches.");
        for (const Entry& e : entries) {
            if (!simpleFilter || query[0] == '\0' || e.label != "Settings mode") continue;
            char text[256];
            snprintf(text, sizeof text, tr("Advanced settings show more: %s."),
                     (placeOf(e.section, e.submenuLabel, e.group) + " > " + tr(e.label.c_str())).c_str());
            textLines(text);
            break;
        }
    }
    if (enter && firstMatch.set) {
        jumpTo(firstMatch.section, firstMatch.submenu, firstMatch.submenuLabel, firstMatch.group, firstMatch.label,
               firstMatch.part, firstMatch.extrasTarget);
    }
}

// ---- presets ---------------------------------------------------------------------------

namespace {

// A preset's value for a setting the table knows (text: a text-valued setting's).
struct PresetValue {
    const char* key;
    int value;
    const char* text;
};

struct Preset {
    const char* name;  // N_()
    const char* about; // N_()
    std::vector<PresetValue> values;
    bool requiresJapaneseDiscs = false;
    const char* brief = nullptr; // N_(): one sentence, where about is a long list (presetText)
    bool startAutoBudget = false;

    // A device default, not a required preset value. Even a saved Off is the player's choice.
    int initialGpuLimit(bool discrete, const char* saved) const {
        return startAutoBudget && discrete && !saved ? HIRES_GPU_BUDGET_AUTO : 0;
    }
};

// ---- the built-in presets' values

// Faithful sets every setting another built-in preset sets (checked at compile time below), so
// choosing it after any of them leaves nothing of theirs (xg-89ft.28): what the game does as
// shipped (faithfulValues), and for the port's own settings, where the game as shipped has no
// value, the table's default (faithfulAtDefault).
//
#define PRE_LOOK_VALUES(enhancedBlur)                    \
    {"pre_pixelate_3d", 0, nullptr},                     \
    {"pre_blur_3d", 0, nullptr},                         \
    {"pre_ps1_color_3d", 0, nullptr},                    \
    {"pre_pixelate_sprite", 0, nullptr},                 \
    {"pre_blur_sprite", 0, nullptr},                     \
    {"pre_ps1_color_sprite", 0, nullptr},                \
    {"pre_pixelate_battle_sprite", 0, nullptr},          \
    {"pre_blur_battle_sprite", 0, nullptr},              \
    {"pre_ps1_color_battle_sprite", 0, nullptr},         \
    {"pre_pixelate_portrait", 0, nullptr},               \
    {"pre_blur_portrait", enhancedBlur, nullptr},        \
    {"pre_ps1_color_portrait", 0, nullptr},              \
    {"pre_pixelate_menu_portrait", 0, nullptr},          \
    {"pre_blur_menu_portrait", enhancedBlur, nullptr},   \
    {"pre_ps1_color_menu_portrait", 0, nullptr},         \
    {"pre_pixelate_battle_portrait", 0, nullptr},        \
    {"pre_blur_battle_portrait", enhancedBlur, nullptr}, \
    {"pre_ps1_color_battle_portrait", 0, nullptr},       \
    {"pre_pixelate_hud", 0, nullptr},                    \
    {"pre_blur_hud", 0, nullptr},                        \
    {"pre_ps1_color_hud", 0, nullptr},                   \
    {"pre_pixelate_battle_hud", 0, nullptr},             \
    {"pre_blur_battle_hud", enhancedBlur, nullptr},      \
    {"pre_ps1_color_battle_hud", 0, nullptr},            \
    {"pre_pixelate_icon", 0, nullptr},                   \
    {"pre_blur_icon", 0, nullptr},                       \
    {"pre_ps1_color_icon", 0, nullptr},                  \
    {"pre_pixelate_text", 0, nullptr},                   \
    {"pre_blur_text", 0, nullptr},                       \
    {"pre_ps1_color_text", 0, nullptr},                  \
    {"pre_pixelate_battle_text", 0, nullptr},            \
    {"pre_blur_battle_text", 0, nullptr},                \
    {"pre_ps1_color_battle_text", 0, nullptr},           \
    {"pre_3d_edge_snap", 0, nullptr}

// faithfulValues: each is the table's default too, except where a comment says why not.
constexpr PresetValue faithfulValues[] = {
    {"engine", ENGINE_ORIGINAL, nullptr}, // the default is the engine that runs
    {"aspect", 0, "4:3tv"},
    {"expanded_vertical", 0, nullptr},
    {"upscale", 1, nullptr},
    {"photo_size", 1, nullptr},
    // The PS1's whole-pixel vertices. The default follows the resolution (off at 1x), but once
    // set it holds at 1x too (hires.c hiresSetUpscale), and the Enhanced presets set it on.
    {"geometry_precision", 0, nullptr},
    {"hdr_output", 0, nullptr},
    {"scene_msaa", 0, nullptr},
    {"texture_anisotropy", 0, nullptr},
    {"upscale_cpu_effects", 0, nullptr},
    {"present_filter", 0, nullptr},
    {"tv_color", 1, nullptr},          // a CRT set's colours: Japanese television's 9300 K white
    {"tv_white", 9300, nullptr},
    {"tv_phosphors", 0, nullptr},
    {"tv_tint", 0, nullptr},
    {"tv_saturation", 100, nullptr},
    {"tv_red", 100, nullptr},
    {"tv_green", 100, nullptr},
    {"tv_blue", 100, nullptr},
    {"present_movie_filter", 0, nullptr}, // the movies as the picture: Nearest
    {"present_shader", 0, ""},
    {"present_movie_shader", 0, "same"}, // the movies as the picture: no shader
    {"texture_style_3d", 0, nullptr},
    {"texture_style_sprite", 0, nullptr},
    {"texture_style_hud", 0, nullptr},
    {"texture_style_battle_hud", 0, nullptr},
    {"texture_style_text", 0, nullptr},
    {"texture_style_icon", 0, nullptr},
    {"texture_filter_interface", TEXTURE_FILTER_NEAREST, nullptr},
    {"texture_filter_portrait", 0, nullptr},
    {"texture_filter_menu_portrait", 0, nullptr},
    {"texture_filter_battle_portrait", 0, nullptr},
    {"portrait_set", 0, "original"},
    {"menu_portrait_set", 0, "original"},
    {"battle_portrait_set", 0, "original"},
    PRE_LOOK_VALUES(PRE_BLUR_NEAREST),
    // The disc's movies: on by default, an installed pack's movies play instead (moviepack.c).
    {"movie_replacements", 0, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"lamp_halos", 0, nullptr},
    {"shadows", 0, nullptr},
    {"lamp_shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"leaf_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"true_blacks", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"reflections", 0, nullptr},
    {"matte_environments", 0, nullptr},
    {"matte_characters", 0, nullptr},
    {"film_grain_environments", SCENE_GRAIN_MATTE, nullptr},
    {"film_grain_characters", SCENE_GRAIN_MATTE, nullptr},
    {"particles", 0, nullptr},
    // Only the game's own pictures: on by default, smoothing adds pictures between them while
    // Speedup is on (interpolation.c).
    {"interpolation", 0, nullptr},
    {"speedup", 0, nullptr},
    // Heavy scenes drawn as slowly as the PS1 drew them (ps1time.c: its CPU's time for each
    // frame's work, modelled; the Original engine without Speedup): off by default.
    {"ps1_frame_rate", 1, nullptr},
    // 30 Hz, as the PS1 ran them: the defaults are the running engine's (on in the Enhanced).
    {"field60", 0, nullptr},
    {"worldmap60", 0, nullptr},
    {"battle60", 0, nullptr},
    {"battle_speed", 0, nullptr},
    {"field_speed", 0, nullptr},
    {"speedup_transitions", 0, nullptr},
    {"dialogue_backlog", 0, nullptr},
    {"free_camera", 0, nullptr},
    {"battle_camera", 0, nullptr},
    {"first_person_look", 0, nullptr},
    {"photo_mode", 0, nullptr},
    {"binaural_headphones", 0, nullptr},
    {"battle_music", 0, nullptr},
    {"japanese_battle_voices", 0, nullptr},
    {"japanese_cutscene_audio", 0, nullptr},
    {"cutscene_subtitles", 0, nullptr},
    {"cutscene_sound_captions", 0, nullptr},
    {"cutscene_lyrics", 0, nullptr},
    {"auto_run", 0, nullptr},
    {"treasure_shortcut", 0, nullptr},
    {"equip_pages", 0, nullptr},
    {"menu_comfort", 0, nullptr},
    {"party_change_anywhere", 0, nullptr},
    {"vibration", RUMBLE_GAME, nullptr},
    {"original_bug_fixes", 0, nullptr},
    {"uninterrupted_combos", 0, nullptr},
    {"disable_battle_flashes", 0, nullptr},
    {"difficulty", 0, nullptr},
    {"enemy_hp", 100, nullptr},
    {"enemy_attack", 100, nullptr},
    {"enemy_ether", 100, nullptr},
    {"enemy_defence", 100, nullptr},
    {"enemy_ether_defence", 100, nullptr},
    {"enemy_agility", 100, nullptr},
    {"encounter_rate", 100, nullptr},
    {"exp_multiplier", 100, nullptr},
    {"gold_multiplier", 100, nullptr},
    {"scripted_exp_multiplier", 100, nullptr},
    {"scripted_gold_multiplier", 100, nullptr},
    {"deathblow_learning", 100, nullptr},
    {"deathblow_hints", 0, nullptr},
    {"enemy_info", 0, nullptr},
    {"turn_order", 0, nullptr},
    {"turn_order_count", 8, nullptr},
    {"battle_retry", 0, nullptr},
    {"cheat_invincible", 0, nullptr},
    {"cheat_infinite_ep", 0, nullptr},
    {"cheat_infinite_fuel", 0, nullptr},
    {"cheat_keep_items", 0, nullptr},
    {"cheat_one_hit_kills", 0, nullptr},
    {"text_speed", 1, nullptr},
    {"text_hold_fast", 0, nullptr},
    {"text_auto_advance", 0, nullptr},
    {"chest_messages", 1, nullptr},
};
// The port's own settings, with nothing of the game as shipped in them (the window, the menu,
// the host's sound and timing, input, the rewind buffer, the disc swap), and parts of what
// Faithful turns off (they act only above 1x or with subpixel vertices, with an effect, the
// Enhanced text, captions, Speedup, the 60 Hz fields or the free camera): the table's default.
constexpr const char* faithfulAtDefault[] = {
    "scale", "widefill", "hdr_paper_white", "vsync_wait", "display_lock", "display_lock_tolerance",
    "upscale_color", "upscale_large", "perspective_textures", "geometry_slivers", "geometry_seam_guard",
    "scene_msaa_exact",
    "depth_of_field_focus", "depth_of_field_dialogue", "depth_of_field_battle", "lighting_firelight", "lighting_characters",
    "color_grade_area", "particle_size", "particles_footsteps", "particles_place", "text_smooth",
    "menu_scale", "menu_font_scale", "menu_dark", "menu_desc_autoscroll", "sprite_preload",
    "volume", "audio_latency", "audio_latency_max", "cutscene_caption_language", "cutscene_invented_language",
    "pad_background", "pad_stick_dpad", "pad_stick_deadzone",
    "mouse_game", "mouse_point", "mouse_target", "mouse_camera",
    "free_camera_wall_transparency", "first_person_navigation", "camera_invert_x", "camera_invert_y",
    "camera_turn_speed", "camera_tilt_speed", "camera_stick_deadzone", "vibration_strength",
    "field60slow", "interpolation_hz",
    "rewind", "rewind_seconds", "rewind_interval", "rewind_budget", "disc_swap", "pause_minimized",
};

// Enhanced (Normal Mode); Hard Mode and the Undub ones change a few of its values.
constexpr PresetValue enhancedValues[] = {
    {"engine", ENGINE_ENHANCED, nullptr},
    {"aspect", 0, "16:9"},
    {"expanded_vertical", 1, nullptr},
    {"scale", 0, nullptr},
    {"widefill", 1, nullptr},
    {"hdr_output", 1, nullptr},
    {"hdr_paper_white", 126, nullptr},
    {"upscale", HIRES_UPSCALE_AUTO, nullptr},
    {"scene_msaa", 2, nullptr},        // 4x
    {"scene_msaa_exact", 0, nullptr},  // let GPUs without pixel ordering smooth edges from geometry
    {"texture_anisotropy", 3, nullptr},  // 8x filtering
    {"vsync_wait", 1, nullptr},
    {"display_lock", 1, nullptr},
    {"display_lock_tolerance", 20, nullptr},
    {"upscale_color", 1, nullptr},
    {"depth_of_field", 3, nullptr},
    {"depth_of_field_focus", 0, nullptr},
    {"depth_of_field_dialogue", 1, nullptr},
    {"depth_of_field_battle", 1, nullptr},
    {"tilt_shift", 3, nullptr},
    {"lighting", 2, nullptr},
    {"lighting_firelight", 1, nullptr},
    {"lighting_characters", 1, nullptr},
    {"glow", 2, nullptr},
    {"lamp_halos", 2, nullptr},
    {"shadows", 2, nullptr},
    {"lamp_shadows", 2, nullptr},
    {"fog", 2, nullptr},
    {"color_grade", 2, nullptr},
    {"color_grade_area", 1, nullptr},
    {"particles", 1, nullptr},
    {"particle_size", 0, nullptr},
    {"sun_glare", 2, nullptr},
    {"particles_footsteps", 1, nullptr},
    {"particles_place", 1, nullptr},
    {"vignette", 2, nullptr},
    {"contrast_keep", 2, nullptr},
    {"true_blacks", 2, nullptr},
    {"bokeh", 2, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 2, nullptr},
    {"reflections", 2, nullptr},
    {"light_shafts", 2, nullptr},
    {"cloud_shadows", 2, nullptr},
    {"leaf_shadows", 2, nullptr},
    {"present_filter", 0, nullptr},
    // a CRT set's colours, as Faithful's: Display > TV colour's Consumer TV (9300 K, a CRT's phosphors,
    // the knobs in the middle)
    {"tv_color", 1, nullptr},
    {"tv_white", 9300, nullptr},
    {"tv_phosphors", 0, nullptr},
    {"tv_tint", 0, nullptr},
    {"tv_saturation", 100, nullptr},
    {"tv_red", 100, nullptr},
    {"tv_green", 100, nullptr},
    {"tv_blue", 100, nullptr},
    {"present_movie_filter", 0, nullptr}, // same as the picture
    {"upscale_cpu_effects", 1, nullptr},
    {"upscale_large", 0, nullptr},
    {"geometry_precision", 1, nullptr},
    {"perspective_textures", 1, nullptr},
    {"geometry_slivers", 1, nullptr},
    {"geometry_seam_guard", 1, nullptr},
    {"texture_style_3d", 0, nullptr},
    {"texture_style_sprite", 0, nullptr},
    {"texture_style_hud", 0, nullptr},
    {"texture_style_battle_hud", 0, nullptr},
    {"texture_style_text", 0, nullptr},
    {"texture_style_icon", 0, nullptr},
    {"texture_filter_interface", TEXTURE_FILTER_NEAREST, nullptr},
    {"texture_filter_portrait", 0, nullptr},
    {"texture_filter_menu_portrait", 0, nullptr},
    {"texture_filter_battle_portrait", 0, nullptr},
    {"portrait_set", 0, "original"},
    {"menu_portrait_set", 0, "original"},
    {"battle_portrait_set", 0, "original"},
    PRE_LOOK_VALUES(PRE_BLUR_BILINEAR),
    {"text_smooth", 0, nullptr},
    {"present_shader", 0, ""},
    {"present_movie_shader", 0, "builtin:movie-smooth.slangp"},
    {"menu_scale", 100, nullptr},
    {"menu_font_scale", 85, nullptr},
    {"menu_dark", 1, nullptr},
    {"menu_desc_autoscroll", 1, nullptr},
    {"movie_replacements", 0, nullptr},
    {"sprite_preload", 1, nullptr},
    {"volume", 100, nullptr},
    {"binaural_headphones", 0, nullptr},
    {"audio_latency", 60, nullptr},
    {"audio_latency_max", 150, nullptr},
    {"japanese_battle_voices", 0, nullptr},
    {"japanese_cutscene_audio", 0, nullptr},
    {"cutscene_subtitles", 0, nullptr},
    {"cutscene_caption_language", 0, "auto"}, // the Japanese translation track in the interface's language
    {"cutscene_sound_captions", 0, nullptr},
    {"cutscene_lyrics", 0, nullptr},
    {"cutscene_invented_language", 0, nullptr},
    {"auto_run", 0, nullptr},
    {"treasure_shortcut", 1, nullptr},
    {"equip_pages", 0, nullptr},
    {"menu_comfort", 1, nullptr},
    {"party_change_anywhere", 0, nullptr},
    {"pad_background", 0, nullptr},
    {"pad_stick_dpad", 1, nullptr},
    {"pad_stick_deadzone", 50, nullptr},
    {"mouse_game", 0, nullptr},
    {"mouse_point", 0, nullptr},
    {"mouse_target", 0, nullptr},
    {"mouse_camera", 0, nullptr},
    {"free_camera", 1, nullptr},
    {"battle_camera", 1, nullptr},
    {"photo_mode", 1, nullptr},
    {"photo_size", 4, nullptr},
    {"free_camera_wall_transparency", 0, nullptr},
    {"first_person_look", 1, nullptr},
    {"first_person_navigation", 1, nullptr},
    {"camera_invert_x", 0, nullptr},
    {"camera_invert_y", 0, nullptr},
    {"camera_turn_speed", 100, nullptr},
    {"camera_tilt_speed", 100, nullptr},
    {"camera_stick_deadzone", 20, nullptr},
    {"vibration", 2, nullptr},
    {"vibration_strength", 100, nullptr},
    {"speedup", 1, nullptr},
    {"ps1_frame_rate", 0, nullptr},
    {"battle_speed", 0, nullptr},
    {"field_speed", 0, nullptr},
    {"speedup_transitions", 0, nullptr},
    {"dialogue_backlog", 1, nullptr},
    {"field60", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"interpolation", 1, nullptr},
    {"interpolation_hz", 60, nullptr},
    {"original_bug_fixes", 1, nullptr},
    {"uninterrupted_combos", 0, nullptr},
    {"disable_battle_flashes", 0, nullptr},
    {"difficulty", 0, nullptr},
    {"enemy_hp", 100, nullptr},
    {"enemy_attack", 100, nullptr},
    {"enemy_ether", 100, nullptr},
    {"enemy_defence", 100, nullptr},
    {"enemy_ether_defence", 100, nullptr},
    {"enemy_agility", 100, nullptr},
    // A quarter as many random battles. Story fights still happen at the same rate.
    {"encounter_rate", 25, nullptr},
    {"exp_multiplier", 400, nullptr},
    {"gold_multiplier", 400, nullptr},
    {"scripted_exp_multiplier", 100, nullptr},
    {"scripted_gold_multiplier", 100, nullptr},
    {"deathblow_learning", 400, nullptr}, // per attack in either kind of battle
    {"enemy_info", GAMEPLAY_ENEMY_INFO_BEATEN, nullptr},
    {"turn_order", GAMEPLAY_TURN_ORDER_SELECT, nullptr},
    {"battle_retry", 1, nullptr},
    {"cheat_invincible", 0, nullptr},
    {"cheat_infinite_ep", 0, nullptr},
    {"cheat_infinite_fuel", 0, nullptr},
    {"cheat_keep_items", 0, nullptr},
    {"cheat_one_hit_kills", 0, nullptr},
    {"text_speed", 1, nullptr},
    {"text_hold_fast", 2, nullptr},
    {"text_auto_advance", 0, nullptr},
    {"chest_messages", 1, nullptr},
    {"rewind", 1, nullptr},
    {"rewind_seconds", 120, nullptr},
    {"rewind_interval", 2, nullptr},
    {"rewind_budget", 1024, nullptr},
    {"disc_swap", 1, nullptr},
    {"pause_minimized", 0, nullptr},
};
// The full Enhanced presets also configure the window, controls and text
// sources. These are independent of the Faithful rendering/gameplay reset.
// Keep them in the regular change list for confirmation, matching and Undo.
constexpr PresetValue enhancedSetup[] = {
    {"fullscreen", 1, nullptr},
    {"menu_mode", 1, nullptr},
    {"menu_shortcut", PAD_MENU_EITHER, nullptr},
#if VERSION_JP
    {"us_controls_jp", 0, nullptr},
#else
    {"jp_controls_us", 1, nullptr},
#endif
    {"text_dialogue", 0, "disc"},
    {"text_battle", 0, "disc"},
    {"text_battle_pictures", 0, nullptr},
    {"text_menus", 0, "disc"},
    {"text_menus_pictures", 0, nullptr},
    {"text_names", 0, "disc"},
    {"text_second", 0, "other"},
};
// Hard Mode changes enemy difficulty, keeping the same encounter and reward balance.
constexpr PresetValue enhancedHard[] = {
    {"difficulty", 1, nullptr},
};
// Undub: Japanese battle voices, Japanese cutscene audio and Japanese-translation subtitles.
constexpr PresetValue enhancedUndub[] = {
    {"japanese_battle_voices", 1, nullptr},
    {"japanese_cutscene_audio", 1, nullptr},
    {"cutscene_subtitles", 2, nullptr},
};
constexpr PresetValue crispValues[] = {
    {"engine", ENGINE_ENHANCED, nullptr},
    {"aspect", 0, "16:9"},
    {"expanded_vertical", 1, nullptr},
    {"upscale", 0, nullptr},
    {"present_filter", 0, nullptr},
    {"tv_color", 0, nullptr},
    PRE_LOOK_VALUES(PRE_BLUR_NEAREST),
    {"field60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
    {"speedup", 1, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"lamp_halos", 0, nullptr},
    {"shadows", 0, nullptr},
    {"lamp_shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"leaf_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"true_blacks", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"reflections", 0, nullptr},
    {"matte_environments", 0, nullptr},
    {"matte_characters", 0, nullptr},
    {"film_grain_environments", SCENE_GRAIN_MATTE, nullptr},
    {"film_grain_characters", SCENE_GRAIN_MATTE, nullptr},
    {"particles", 0, nullptr},
};
constexpr PresetValue enhanced60Values[] = {
    {"engine", ENGINE_ENHANCED, nullptr},
    {"field60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
};
// Keep the Enhanced cameras and framing on phones, but avoid the display copy even
// when switching from a preset with subpixel geometry or scene effects.
constexpr PresetValue phonePerformanceValues[] = {
    {"engine", ENGINE_ENHANCED, nullptr},
    {"aspect", 0, "16:9"},
    {"expanded_vertical", 1, nullptr},
    {"scale", 0, nullptr},
    {"widefill", 1, nullptr},
    {"upscale", 1, nullptr},
    {"geometry_precision", 0, nullptr},
    {"geometry_slivers", 0, nullptr},
    {"scene_msaa", 0, nullptr},
    {"texture_anisotropy", 0, nullptr},
    {"upscale_cpu_effects", 0, nullptr},
    {"present_filter", 0, nullptr},
    {"present_movie_filter", 0, nullptr},
    {"present_shader", 0, ""},
    {"present_movie_shader", 0, "same"},
    PRE_LOOK_VALUES(PRE_BLUR_NEAREST),
    {"interpolation", 0, nullptr},
    {"interpolation_hz", 60, nullptr},
    {"vsync_wait", 1, nullptr},
    {"display_lock", 1, nullptr},
    {"display_lock_tolerance", 20, nullptr},
    {"field60", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
    {"free_camera", 1, nullptr},
    {"battle_camera", 1, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"lamp_halos", 0, nullptr},
    {"shadows", 0, nullptr},
    {"lamp_shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"leaf_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"true_blacks", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"reflections", 0, nullptr},
    {"matte_environments", 0, nullptr},
    {"matte_characters", 0, nullptr},
    {"film_grain_environments", SCENE_GRAIN_MATTE, nullptr},
    {"film_grain_characters", SCENE_GRAIN_MATTE, nullptr},
    {"particles", 0, nullptr},
};
constexpr PresetValue performanceValues[] = {
    {"upscale", 2, nullptr},
    {"scene_msaa", 0, nullptr},
    {"upscale_large", 1, nullptr},
    {"upscale_cpu_effects", 0, nullptr},
    {"present_shader", 0, ""},
    PRE_LOOK_VALUES(PRE_BLUR_NEAREST),
    {"interpolation_hz", 60, nullptr},
    {"vsync_wait", 0, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"lamp_halos", 0, nullptr},
    {"shadows", 0, nullptr},
    {"lamp_shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"leaf_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"true_blacks", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"reflections", 0, nullptr},
    {"matte_environments", 0, nullptr},
    {"matte_characters", 0, nullptr},
    {"film_grain_environments", SCENE_GRAIN_MATTE, nullptr},
    {"film_grain_characters", SCENE_GRAIN_MATTE, nullptr},
    {"particles", 0, nullptr},
};
#undef PRE_LOOK_VALUES
constexpr PresetValue streamingValues[] = {
    {"audio_latency", 100, nullptr},
    {"audio_latency_max", 250, nullptr},
};

// ---- the compile-time check: every setting a built-in preset sets, Faithful sets

constexpr bool sameKey(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
template <size_t N>
constexpr bool sets(const PresetValue (&list)[N], const char* key) {
    for (size_t i = 0; i < N; i++) {
        if (sameKey(list[i].key, key)) return true;
    }
    return false;
}
template <size_t N>
constexpr bool sets(const char* const (&list)[N], const char* key) {
    for (size_t i = 0; i < N; i++) {
        if (sameKey(list[i], key)) return true;
    }
    return false;
}
constexpr bool faithfulSets(const char* key) { return sets(faithfulValues, key) || sets(faithfulAtDefault, key); }
// Every key of the list Faithful sets too.
template <size_t N>
constexpr bool faithfulCovers(const PresetValue (&list)[N]) {
    for (size_t i = 0; i < N; i++) {
        if (!faithfulSets(list[i].key)) return false;
    }
    return true;
}
// Every key of a variant's changes is one of the base list's.
template <size_t N, size_t M>
constexpr bool changesOnly(const PresetValue (&changes)[N], const PresetValue (&base)[M]) {
    for (size_t i = 0; i < N; i++) {
        if (!sets(base, changes[i].key)) return false;
    }
    return true;
}
// No key twice in a list, nor in both of Faithful's.
template <size_t N>
constexpr bool once(const PresetValue (&list)[N]) {
    for (size_t i = 0; i < N; i++) {
        for (size_t j = i + 1; j < N; j++) {
            if (sameKey(list[i].key, list[j].key)) return false;
        }
    }
    return true;
}
constexpr bool faithfulOnce() {
    if (!once(faithfulValues)) return false;
    for (size_t i = 0; i < IM_COUNTOF(faithfulAtDefault); i++) {
        if (sets(faithfulValues, faithfulAtDefault[i])) return false;
        for (size_t j = i + 1; j < IM_COUNTOF(faithfulAtDefault); j++) {
            if (sameKey(faithfulAtDefault[i], faithfulAtDefault[j])) return false;
        }
    }
    return true;
}
// The value a list gives a setting, -1 when it does not set it.
template <size_t N>
constexpr int valueIn(const PresetValue (&list)[N], const char* key) {
    for (size_t i = 0; i < N; i++) {
        if (sameKey(list[i].key, key)) return list[i].value;
    }
    return -1;
}
// Normal, Hard and both Undub presets share the same scene lighting and atmosphere.
constexpr bool enhancedSets(const char* key, int value) {
    return valueIn(enhancedValues, key) == value && !sets(enhancedHard, key) && !sets(enhancedUndub, key);
}
static_assert(enhancedSets("pre_blur_portrait", PRE_BLUR_BILINEAR) &&
                  enhancedSets("pre_blur_menu_portrait", PRE_BLUR_BILINEAR) &&
                  enhancedSets("pre_blur_battle_portrait", PRE_BLUR_BILINEAR),
              "the four Enhanced presets use Bilinear on portraits");
static_assert(enhancedSets("pre_blur_battle_hud", PRE_BLUR_BILINEAR) &&
                  enhancedSets("pre_blur_battle_text", PRE_BLUR_NEAREST) &&
                  enhancedSets("pre_blur_text", PRE_BLUR_NEAREST),
              "the four Enhanced presets use Bilinear on a battle's HUD, and leave its text and other text crisp");
static_assert(enhancedSets("true_blacks", 2), "the Enhanced presets use Deep for True blacks");
static_assert(enhancedSets("depth_of_field_battle", 1) && enhancedSets("reflections", 2),
              "the Enhanced presets enable Battle focus and Medium reflections");
static_assert(enhancedSets("metal_sheen", 0), "the Enhanced presets leave metal sheen off");
static_assert(enhancedSets("menu_comfort", 1), "the Enhanced presets turn Comfort buttons on");
static_assert(enhancedSets("depth_of_field", 3) && enhancedSets("depth_of_field_focus", 0) &&
                  enhancedSets("tilt_shift", 3) && enhancedSets("contrast_keep", 2),
              "the Enhanced presets use Strong depth of field and tilt shift, Narrow focus and Medium contrast");
static_assert(enhancedSets("lamp_halos", 2) && enhancedSets("lamp_shadows", 2),
              "the Enhanced presets use Medium lamp halos and lamp shadows");
static_assert(enhancedSets("leaf_shadows", 2) && enhancedSets("light_shafts", 2),
              "the Enhanced presets use Medium leaf shadows and light shafts");
static_assert(enhancedSets("water_glints", 2), "Medium water glints include moving light near water");
static_assert(enhancedSets("particles", 1) && enhancedSets("particles_place", 1),
              "the Enhanced presets use Subtle particles matched to the location");
// A new built-in preset's list joins the first check.
static_assert(faithfulCovers(enhancedValues) && faithfulCovers(crispValues) && faithfulCovers(enhanced60Values) &&
                  faithfulCovers(phonePerformanceValues) && faithfulCovers(performanceValues) &&
                  faithfulCovers(streamingValues),
              "a built-in preset sets a setting Faithful does not: give Faithful its value as the game shipped "
              "(faithfulValues), or the table's default for a setting of the port's own (faithfulAtDefault)");
static_assert(changesOnly(enhancedHard, enhancedValues) && changesOnly(enhancedUndub, enhancedValues),
              "Hard Mode and Undub change only settings Enhanced sets");
static_assert(faithfulOnce() && once(enhancedSetup) && once(enhancedValues) && once(enhancedHard) && once(enhancedUndub) &&
                  once(crispValues) && once(enhanced60Values) && once(phonePerformanceValues) && once(performanceValues) &&
                  once(streamingValues),
              "a built-in preset names a setting twice");

// ---- the presets as the menu has them

template <size_t N>
std::vector<PresetValue> listOf(const PresetValue (&list)[N]) {
    return std::vector<PresetValue>(list, list + N);
}

// Faithful's values, then the table's default for each of faithfulAtDefault.
std::vector<PresetValue> faithful() {
    std::vector<PresetValue> out = listOf(faithfulValues);
    for (const char* key : faithfulAtDefault) {
        const Spec* s = findSpec(key);
        if (s == nullptr || !s->tracked || s->def != nullptr) {
            // Its default depends on the engine or the device: faithfulValues names its value.
            fprintf(stderr, "ui: preset Faithful: %s has no fixed default in the table; left out\n", key);
            continue;
        }
        out.push_back({key, s->defValue, s->text() ? s->defText : nullptr});
    }
    return out;
}

std::vector<PresetValue> enhanced(bool hard, bool undub) {
    std::vector<PresetValue> out = listOf(enhancedValues);
    auto change = [&out](const PresetValue* changes, size_t n) {
        for (size_t i = 0; i < n; i++) {
            for (PresetValue& v : out) {
                if (strcmp(v.key, changes[i].key) == 0) v = changes[i];
            }
        }
    };
    out.insert(out.end(), enhancedSetup, enhancedSetup + IM_COUNTOF(enhancedSetup));
    if (hard) change(enhancedHard, IM_COUNTOF(enhancedHard));
    if (undub) change(enhancedUndub, IM_COUNTOF(enhancedUndub));
    return out;
}

const std::vector<Preset>& presets() {
    static std::vector<Preset> p;
    if (!p.empty()) return p;
    p.push_back({N_("Faithful"),
                 N_("The game as the PlayStation showed it: the Original engine, 1x resolution, 4:3 TV in its "
                    "original framing, a CRT television's colours, original textures, sprites, HUD, text and "
                    "portraits (no packs or redraws), "
                    "no shader, no HD-2D effects, no motion smoothing, no free camera and no Speedup."),
                 faithful(), false,
                 N_("The PlayStation's picture, with a CRT television's colours. A texture pack no longer shows.")});
    p.push_back({N_("Enhanced (Normal Mode)"),
                 N_("Normal difficulty. 16:9 widescreen with expanded vertical framing, Auto resolution, 4x MSAA, "
                    "CRT colours, original artwork (a pack in use stays), 60 Hz, HD-2D effects, free and battle "
                    "cameras, first-person look, Speedup, bug fixes, battle retry and rewind. Random encounter rate "
                    "is 25%. Random battles give 4x EXP and gold. Story rewards stay the same. Deathblow practice is "
                    "4x in all battles. Enemy HP appears after you beat that type."),
                 enhanced(false, false), false,
                 N_("Normal difficulty, widescreen, 60 Hz and HD-2D. Fewer random battles (25%) with 4x EXP and gold."), true});
    p.push_back({N_("Enhanced (Hard Mode)"),
                 N_("Hard difficulty. 16:9 widescreen with expanded vertical framing, Auto resolution, 4x MSAA, "
                    "CRT colours, original artwork (a pack in use stays), 60 Hz, HD-2D effects, free and battle "
                    "cameras, first-person look, Speedup, bug fixes, battle retry and rewind. Random encounter rate "
                    "is 25%. Random battles give 4x EXP and gold. Story rewards stay the same. Deathblow practice is "
                    "4x in all battles. Enemy HP appears after you beat that type."),
                 enhanced(true, false), false,
                 N_("Hard difficulty, widescreen, 60 Hz and HD-2D. Fewer random battles (25%) with 4x EXP and gold."), true});
    p.push_back({N_("Enhanced (Normal Mode, Undub)"),
                 N_("Enhanced (Normal Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhanced(false, true), true, nullptr, true});
    p.push_back({N_("Enhanced (Hard Mode, Undub)"),
                 N_("Enhanced (Hard Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhanced(true, true), true, nullptr, true});
    p.push_back({N_("Crisp Widescreen"),
                 N_("Clean modern presentation without post-processing: the Enhanced engine, 16:9 widescreen with "
                    "expanded vertical framing, Auto resolution, Nearest filter, 60 Hz modes, Speedup, and all "
                    "HD-2D scene effects off."),
                 listOf(crispValues), false,
                 N_("Widescreen, high resolution and 60 Hz, without the light and depth effects.")});
    p.push_back({N_("Enhanced 60 Hz"),
                 N_("The Enhanced engine with every 60 Hz mode on: fields (with their 20 and 15 fps rooms), the "
                    "world map and battles."),
                 listOf(enhanced60Values)});
    p.push_back({N_("Phone performance"),
                 N_("Enhanced at 1x with widescreen, 60 Hz and free cameras. No HD art packs, HD-2D effects or shaders."),
                 listOf(phonePerformanceValues)});
    p.push_back({N_("Performance"),
                 N_("For integrated GPUs and handhelds: 2x resolution, Smooth edges (MSAA) off, the large surfaces "
                    "at half of it, no high-resolution pause blur (a CPU effect), no shader, HD-2D effects off, "
                    "motion shown at 60 Hz, and the game thread sleeping between frames."),
                 listOf(performanceValues), false,
                 N_("For handhelds and integrated graphics: 2x resolution, Smooth edges (MSAA) and light and depth "
                    "effects off.")});
    p.push_back({N_("Streaming"),
                 N_("More sound queued ahead (100 ms, growing up to 250 ms), so capture and streaming software "
                    "and busy machines do not make it crackle."),
                 listOf(streamingValues)});
    return p;
}

// A preset's text where there is room for a sentence (the setup's drop-down, the question before Apply): the short
// one where it has one. (The one after the built-in ones: My setup.)
const char* presetText(int i) {
    const std::vector<Preset>& p = presets();
    if (i < 0 || i >= (int)p.size()) return N_("Your saved setup: restores the settings as you saved them.");
    return p[i].brief != nullptr ? p[i].brief : p[i].about;
}

// "Save my current setup": every known setting's value, key=value;... in settings.ini.
// A snapshot saved since text values could hold ';' starts with the bare item MINE_ESCAPED (no '=',
// so a build before it skips that item), and in it '\' escapes the next character, so "\;" is a ';'
// inside a value and "\\" a '\'. A snapshot without it is read as before: split at every ';' and
// its backslashes kept as written (its text values never held a ';', as they were left out).
const char* const MINE_KEY = "preset_mine";
const char* const MINE_ESCAPED = "escaped";

std::vector<std::pair<std::string, std::string>> mine() {
    std::vector<std::pair<std::string, std::string>> out;
    const char* v = settingsGet(MINE_KEY);
    if (v == nullptr) return out;
    std::string all = v;
    auto add = [&out](const std::string& key, const std::string& value) {
        out.push_back({key, value});
    };
    const std::string marker = std::string(MINE_ESCAPED) + ";";
    if (all == MINE_ESCAPED || all.compare(0, marker.size(), marker) == 0) {
        // Escaped: walk it, a '\' taking the next character as it is.
        std::string key, value;
        bool inValue = false;
        for (size_t at = all == MINE_ESCAPED ? all.size() : marker.size(); at < all.size(); at++) {
            char c = all[at];
            if (c == '\\' && at + 1 < all.size()) {
                c = all[++at];
            } else if (c == ';') {
                if (inValue) add(key, value);
                key.clear(), value.clear(), inValue = false;
                continue;
            } else if (c == '=' && !inValue) {
                inValue = true;
                continue;
            }
            (inValue ? value : key) += c;
        }
        if (inValue) add(key, value);
        return out;
    }
    size_t at = 0;
    while (at < all.size()) {
        size_t end = all.find(';', at);
        if (end == std::string::npos) end = all.size();
        std::string item = all.substr(at, end - at);
        size_t eq = item.find('=');
        if (eq != std::string::npos) add(item.substr(0, eq), item.substr(eq + 1));
        at = end + 1;
    }
    return out;
}

int saveMine() {
    std::string all = MINE_ESCAPED;
    int n = 0;
    for (const Spec& s : table()) {
        if (!s.mine) continue;
        std::string v;
        if (s.text()) {
            const char* t = s.getText() ? s.getText() : "";
            for (; *t != '\0'; t++) {
                if (*t == ';' || *t == '\\') v += '\\';
                v += *t;
            }
        } else {
            v = std::to_string(s.value());
        }
        all += ";";
        all += s.key + "=" + v;
        n++;
    }
    settingsDescribe(MINE_KEY, "preset_mine: F1 > Presets' My setup: escaped;key=value;... of the settings it sets "
                               "('\\' escapes ';' and '\\' in a value)");
    settingsSet(MINE_KEY, all.c_str());
    settingsSave();
    invalidateSearchIndex(); // (My setup is one of Search's rows)
    return n;
}

// A setting and a value for it: what a preset or Reset all sets, or what Undo puts back.
struct Change {
    const Spec* spec;
    int value;
    std::string text;

    static Change now(const Spec& s) {
        if (!s.text()) return {&s, s.value(), ""};
        const char* v = s.getText();
        return {&s, 0, v ? v : ""};
    }
    bool holds() const {
        const Change c = now(*spec);
        return c.value == value && c.text == text;
    }
    void make() const {
        if (spec->text()) spec->setText(text.c_str());
        else if (spec->set) spec->set(spec->arg, value);
    }
};

// The voices and the subtitles, which the first setup asks for on its first page: a preset applied there does not
// switch them off. Only what one applied before it there switched on (Undub) goes back to what the player had.
const char* const voiceKeys[] = {"japanese_battle_voices", "japanese_cutscene_audio", "cutscene_subtitles",
                                 "cutscene_caption_language", "cutscene_sound_captions", "cutscene_lyrics",
                                 "cutscene_invented_language"};
struct Voice {
    Change given, own; // what a preset set there, and what it replaced
};
std::map<std::string, Voice> setupVoices;
int setupPreset = -1; // applied last in the setup

bool isVoice(const Spec& s) {
    return std::find(std::begin(voiceKeys), std::end(voiceKeys), s.key) != std::end(voiceKeys);
}

Change ownVoice(const Spec& s) {
    const auto v = setupVoices.find(s.key);
    return v != setupVoices.end() && v->second.given.holds() ? v->second.own : Change::now(s);
}

// Faithful goes back to the game's own pictures. The other built-in presets leave a kind of picture alone that a pack
// draws now: they change how the picture looks, not whose art it is.
bool leaves(int preset, const char* key) {
    return strcmp(presets()[preset].name, "Faithful") != 0 && packKeeps(key);
}

// A preset's changes: each setting it sets that differs now. keepVoices: as the first setup applies it.
std::vector<Change> changesOf(int preset, bool keepVoices = false) {
    if (preset >= (int)presets().size()) keepVoices = false; // (My setup's are the player's)
    std::vector<Change> out;
    auto consider = [&](const Spec* s, int value, const char* text) {
        if (s == nullptr || !s->tracked) return;
        Change c = s->text() ? Change{s, 0, text ? text : ""} : Change{s, value, ""};
        const bool off = s->text() ? c.text == s->defText : value == s->fallback();
        if (keepVoices && off && isVoice(*s)) c = ownVoice(*s);
        if (!c.holds()) out.push_back(c);
    };
    if (preset < (int)presets().size()) {
        const Preset& p = presets()[preset];
        for (const PresetValue& v : p.values)
            if (!leaves(preset, v.key)) consider(findSpec(v.key), v.value, v.text);
        const int budget = p.initialGpuLimit(gvkDeviceDiscrete(), settingsGet("upscale_gpu_ms"));
        if (budget) consider(findSpec("upscale_gpu_ms"), budget, nullptr);
    } else {
        const auto saved = mine();
        const auto savedLevel = [&saved](const std::string& key) { // -1: not one of its settings
            for (const auto& item : saved)
                if (item.first == key) return atoi(item.second.c_str());
            return -1;
        };
        // One saved before Battle text had settings: Text's look, as for an older settings.ini (texture_filter.c
        // followBattleText).
        if (savedLevel("pre_blur_text") >= 0 && savedLevel("pre_blur_battle_text") < 0) {
            for (const std::string effect : {"pre_pixelate_", "pre_blur_", "pre_ps1_color_"})
                consider(findSpec((effect + "battle_text").c_str()), std::max(savedLevel(effect + "text"), 0), nullptr);
        }
        // Old My setup snapshots stored one level for the whole picture.
        for (const auto& kv : saved) {
            if (kv.first == "matte" || kv.first == "film_grain") {
                for (const char* suffix : {"_environments", "_characters"}) {
                    const std::string key = kv.first + suffix;
                    if (std::none_of(saved.begin(), saved.end(), [&](const auto& item) { return item.first == key; }))
                        consider(findSpec(key.c_str()), atoi(kv.second.c_str()), nullptr);
                }
                continue;
            }
            const Spec* s = findSpec(kv.first.c_str());
            if (s == nullptr || !s->mine) continue; // (a My setup saved before the setting left it)
            consider(s, atoi(kv.second.c_str()), kv.second.c_str());
        }
    }
    return out;
}

// settings.ini's keys and their values.
using Keys = std::map<std::string, std::string>;

Keys storedKeys() {
    Keys out;
    settingsEach([](void* keys, const char* key, const char* value) { (*(Keys*)keys)[key] = value; }, &out);
    return out;
}

bool sameKey(const Keys& a, const Keys& b, const std::string& key) {
    const auto x = a.find(key), y = b.find(key);
    return x == a.end() || y == b.end() ? (x == a.end()) == (y == b.end()) : x->second == y->second;
}

// Undo: the last preset or Reset all of this run that changed something.
struct Undo {
    struct Step {
        Change before, after;
        std::vector<std::string> keys; // the settings.ini keys it wrote
    };
    const char* name = nullptr; // N_(): the preset's, or the reset's
    std::vector<Step> steps;
    Keys before, after; // settings.ini's keys around it
} undo;

// Makes the changes, kept for Undo by the name of what makes them.
void makeChanges(const char* name, const std::vector<Change>& changes) {
    Undo made;
    made.name = name;
    // (Every value before the first is set: one setting's default may follow another's.)
    for (const Change& c : changes) made.steps.push_back({Change::now(*c.spec), c, {}});
    made.before = made.after = storedKeys();
    for (Undo::Step& s : made.steps) {
        s.after.make();
        Keys keys = storedKeys();
        for (const auto& k : keys)
            if (!sameKey(keys, made.after, k.first)) s.keys.push_back(k.first);
        for (const auto& k : made.after)
            if (keys.count(k.first) == 0) s.keys.push_back(k.first);
        made.after = keys;
    }
    settingsSave();
    // One held by an online session kept its value: nothing to undo.
    made.steps.erase(std::remove_if(made.steps.begin(), made.steps.end(),
                                    [](const Undo::Step& s) { return s.keys.empty() && s.before.holds(); }),
                     made.steps.end());
    if (made.steps.empty()) return;
    for (Undo::Step& s : made.steps) s.after = Change::now(*s.after.spec);
    undo = made;
    invalidateSearchIndex(); // (its button is one of Search's rows)
}

// The settings Undo puts back: those still as it left them.
int undoCount() {
    return (int)std::count_if(undo.steps.begin(), undo.steps.end(), [](const Undo::Step& s) { return s.after.holds(); });
}

// A setting's value in a bug report. A number is as settings.ini has it, where that is a number or one of the game's
// own words ("hard", "cel8x"), else the table's. A text can be a path or hold a name, so it is written out only when
// the table names it; the aspect's is always two numbers.
std::string reportedValue(const Spec& s) {
    const char* now = s.text() ? s.getText() : settingsGet(s.key.c_str());
    std::string v = now != nullptr ? now : "";
    if (s.text()) {
        bool known = s.key == "aspect";
        for (int i = 0; s.texts != nullptr && i < s.count; i++) known |= v == s.texts[i];
        return known ? v : "(custom)";
    }
    bool number = v.find_first_not_of("0123456789.-") == std::string::npos;
    bool word = std::all_of(v.begin(), v.end(), [](char c) { return SDL_isalnum(c) != 0; });
    return !v.empty() && (number || word) ? v : std::to_string(s.value());
}

int asking = -1;   // the preset whose confirmation is open
bool askWanted;
bool missingJapaneseDisc[2];
bool resetAllWanted;
int resetAllShown; // after a reset: the frames until its button, moved down by the lines it added, comes into view again
bool saveWanted; // saving over a My setup that differs: asked first
char presetMessage[400]; // (in Russian the longest is about 280 bytes)
bool presetError;

void askPreset(int i) {
    asking = i;
    askWanted = true;
}

bool checkMissingJapaneseDiscs(int preset, const char* startingImage) {
    const auto& builtIn = presets();
    bool required = preset >= 0 && preset < (int)builtIn.size() && builtIn[preset].requiresJapaneseDiscs;
    for (int disc = 1; disc <= 2; disc++) {
        missingJapaneseDisc[disc - 1] = required && !regionalSourceFoundBeside(disc, startingImage);
    }
    return missingJapaneseDisc[0] || missingJapaneseDisc[1];
}

// A preset's changes made (its confirmation's Apply).
void applyChanges(int preset, const std::vector<Change>& changes) {
    const bool builtIn = preset < (int)presets().size();
    for (const Change& c : changes) {
        fprintf(stderr, "ui: preset %s: %s = %s\n", builtIn ? presets()[preset].name : "mine", c.spec->key.c_str(),
                c.spec->text() ? c.text.c_str() : std::to_string(c.value).c_str());
    }
    makeChanges(builtIn ? presets()[preset].name : N_("My setup"), changes);
}

void applyInSetup(int preset, const std::vector<Change>& changes) {
    const bool builtIn = preset < (int)presets().size();
    if (!builtIn) setupVoices.clear();
    for (const Change& c : changes)
        if (builtIn && isVoice(*c.spec)) setupVoices[c.spec->key] = {c, ownVoice(*c.spec)};
    applyChanges(preset, changes);
    setupPreset = preset;
}

// "Reset all to defaults": every setting the table knows, a device's own too (HDR, MSAA, the
// touch pad: "Save my current setup" leaves those), each row that shows its own Reset. It leaves
// the window (Fullscreen, and its size: not tracked), the settings only their own rows reset
// (rowOnly: the game text's sources and their pictures, the update check, the Beetle PSX pack's
// order, Perfect Works), and the keys the table names without tracking them, whose rows have no
// Reset either (xg-89ft.29): the interface language, the disc, BIOS, text and movie source images,
// the packs' folders, the hotkeys, the version skipped, a shader preset's parameters, and the saves.
// Its row's description names them (resetAllRow).
std::vector<Change> resetAllChanges() {
    std::vector<Change> out;
    for (const Spec& s : table()) {
        if (!s.resetAll || !s.tracked) continue;
        Change c = s.text() ? Change{&s, 0, s.defText} : Change{&s, s.fallback(), ""};
        if (s.key == "geometry_precision") {
            // Its default follows Resolution, which goes back to 1x too: not set, it goes along by itself.
            if (settingsGet(s.key.c_str()) == nullptr) continue;
            c.value = 0;
        }
        if (!c.holds()) out.push_back(c);
    }
    return out;
}

void saveCurrentPreset() {
    int n = saveMine();
    snprintf(presetMessage, sizeof presetMessage, tr("My setup saved: %d settings."), n);
    presetError = false;
    fprintf(stderr, "ui: my setup saved (%d settings)\n", n);
    sfx::play(sfx::CHOOSE);
}

// The preset active now (-1: none): of those whose every setting holds, the one that names the
// most. A preset that names a few of them (Enhanced 60 Hz inside an Enhanced setup) holds too; it
// shows its change count (`diffs`, each preset's), 0, instead of a second Active.
int activeOf(int total, std::vector<int>& diffs, bool keepVoices = false) {
    int count = (int)presets().size();
    diffs.assign(total, 0);
    int active = -1;
    size_t activeNames = 0;
    for (int i = 0; i < total; i++) {
        diffs[i] = (int)changesOf(i, keepVoices).size();
        size_t names = i < count ? presets()[i].values.size() : mine().size();
        // In the setup first the one applied last, then one that holds with its voices and subtitles.
        if (keepVoices && diffs[i] == 0) names += (i == setupPreset ? 2000 : 0) + (changesOf(i).empty() ? 1000 : 0);
        if (diffs[i] == 0 && (active < 0 || names > activeNames)) {
            active = i;
            activeNames = names;
        }
    }
    return active;
}

// A preset or a button is no row(): where Search opens the page at it, scrolled to and the cursor on it.
void takeTarget(const char* label) {
    if (mode != MODE_NORMAL || !jump.scroll || jump.section != pg.section || jump.label != label) return;
    ImGui::SetScrollHereY(0.25f);
    ImGui::SetKeyboardFocusHere();
    jump.scroll = false;
}

// Saving over a My setup that differs from the settings now asks first.
void askSaveCurrentPreset() {
    if (changesOf((int)presets().size()).empty()) saveCurrentPreset();
    else saveWanted = true;
}

// A question's list: each setting with its value now and the one it gets. A long one scrolls, with Up and Down: the
// buttons after it are side by side, and the cursor stays on them. So does one whose lines, wrapped in a large menu,
// would push the buttons off the screen.
void changeLines(const char* id, const std::vector<Change>& changes, bool running) {
    std::vector<std::string> lines;
    float height = 0;
    for (const Change& c : changes) {
        std::string to = c.spec->text() ? c.spec->showText(c.text.c_str()) : c.spec->show(c.value);
        char line[400];
        snprintf(line, sizeof line, "%s: %s -> %s%s", tr(c.spec->title != nullptr ? c.spec->title : c.spec->label),
                 c.spec->showNow().c_str(), to.empty() ? tr("none") : to.c_str(),
                 running && c.spec->key == "engine" && c.value != engineThis() ? tr(" (at the next launch)") : "");
        lines.push_back(line);
        height += ImGui::CalcTextSize(line, nullptr, false, ImGui::GetContentRegionAvail().x).y /
                  ImGui::GetTextLineHeight() * ImGui::GetTextLineHeightWithSpacing();
    }
    // What is left for it between the question and the buttons in a window as tall as the screen allows (nextModal).
    const float screen = ImGui::GetIO().DisplaySize.y;
    const float room = std::max(0.0f, screen - 16 * skin::unit() - ImGui::GetCursorPosY() -
                                          ImGui::GetFrameHeightWithSpacing() - ImGui::GetCurrentWindow()->WindowPadding.y);
    const bool scrolled = lines.size() > 10 || height > room;
    if (scrolled) {
        float maxH = std::min({10.0f * skin::rowHeight(), screen * 0.45f, std::max(room, 2.0f * skin::rowHeight())});
        if (ImGui::IsWindowAppearing()) ImGui::SetNextWindowScroll(ImVec2(0, 0)); // (not where the last one was left)
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::BeginChild(id, ImVec2(0, maxH), ImGuiChildFlags_None);
        const ImGuiDir move = GImGui->NavMoveDir;
        if (move == ImGuiDir_Up || move == ImGuiDir_Down) {
            ImGui::NavMoveRequestCancel();
            ImGui::SetScrollY(ImGui::GetScrollY() +
                              (move == ImGuiDir_Down ? 1 : -1) * ImGui::GetTextLineHeightWithSpacing());
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    for (const std::string& line : lines) textLines(line.c_str());
    ImGui::PopStyleColor();
    if (scrolled) {
        ImGui::EndChild();
        ImGui::PopItemFlag();
    }
}

bool beginModal(const char* name) {
    nextModal();
    bool open = ImGui::BeginPopupModal(name, NULL,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoTitleBar);
    modalStyleEnd();
    if (open) skin::frameWindow(true);
    return open;
}

void handlePresetCancel(int pick) {
    if (pick == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        sfx::play(sfx::BACK);
        ImGui::CloseCurrentPopup();
    }
}

} // namespace

void presetRows(bool compact, const char* startingImage, bool keepVoices) {
    int count = (int)presets().size();
    bool haveMine = settingsGet(MINE_KEY) != nullptr && settingsGet(MINE_KEY)[0] != '\0';
    int total = count + (haveMine ? 1 : 0);
    auto presetName = [count](int i) { return i < count ? presets()[i].name : N_("My setup"); };
    const bool running = startingImage == nullptr; // (else before the game, whose engine changes as it starts)
    std::vector<int> diffs;
    const int active = activeOf(total, diffs, keepVoices);
    if (compact && row("Preset", nullptr, SIMPLE)) {
        int current = active >= 0 ? active : total;
        const char* preview = current < total ? tr(presetName(current)) : tr("Current settings");
        int described = current; // the entry under the cursor (or the mouse), while the list is open
        bool open = skin::beginCombo("##preset", preview), hovered = false;
        if (open) {
            for (int i = 0; i < total; i++) {
                ImGui::PushID(i);
                if (skin::comboItem(tr(presetName(i)), i == current)) askPreset(i);
                if (ImGui::IsItemHovered()) hovered = true, described = i;
                else if (!hovered && ImGui::IsItemFocused()) described = i;
                if (i == current) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        // The help box does not scroll while the list is open: one sentence then.
        const Spec* engine = findSpec("engine");
        if (described < total) {
            hint("%s", tr(presetText(described)));
        } else if (engine != nullptr && engine->value() == ENGINE_ORIGINAL && resetAllChanges().empty()) {
            hint("The Original engine with every extra off.");
        }
        if (!open) hint("Choose a preset to review its changes.");
    }
    for (int i = 0; !compact && i < total; i++) {
        const char* name = presetName(i);
        // The short text, then the whole one where they differ.
        auto describe = [i, count] {
            hint("%s", tr(presetText(i)));
            if (i < count && presets()[i].brief != nullptr) hint("%s", tr(presets()[i].about));
        };
        if (pg.active) {
            if (hiddenBySubmenu()) continue;
            if (mode != MODE_NORMAL) {
                if (!row(name, nullptr, SIMPLE)) continue;
                describe();
                continue;
            }
            emitTail();
            closeTable();
            pendingHeading();
            markBlock();
            takeTarget(name);
        }
        const ImGuiWindow* curWin = GImGui != nullptr ? GImGui->CurrentWindow : nullptr;
        const float startX = curWin != nullptr
                                 ? (curWin->DC.CursorPos.x - curWin->Pos.x + curWin->Scroll.x -
                                    curWin->DC.GroupOffset.x - curWin->DC.ColumnsOffset.x)
                                 : 0.0f;
        const float nameW = ImGui::CalcTextSize(tr(name)).x;
        ImGui::PushID(i);
        skin::pushOptionText(i == active);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
        bool chosen = ImGui::Selectable(tr(name), i == active, 0, ImVec2(0, skin::rowHeight()));
        ImGui::PopStyleColor(3);
        skin::popOptionText();
        ImGui::PopID();
        if (chosen) askPreset(i);
        if (i == active) {
            ImGui::SameLine(startX + nameW, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textGood);
            ImGui::TextUnformatted(tr("Active"));
            ImGui::PopStyleColor();
        } else {
            ImGui::SameLine(startX + nameW, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            ImGui::Text(tr("(%d change%s)"), diffs[i], diffs[i] == 1 ? "" : "s");
            ImGui::PopStyleColor();
        }
        describe();
        hint("Shows every change before applying. Settings a preset does not name stay as they are.");
    }
    if (compact) {
        if (!simpleFilter && row("My setup")) {
            if (actionRow({{tr("Save preset")}}) == 0) askSaveCurrentPreset();
            hint("Save your current settings as a preset.");
        }
    }
    // (The setup's Simple settings have no group to say SIMPLE_GROUP.)
    if (presetMessage[0] != '\0' && (plain() || (compact && simpleFilter && mode == MODE_NORMAL))) {
        ImGui::PushStyleColor(ImGuiCol_Text, presetError ? skin::textError : skin::textGood);
        textLines(presetMessage);
        ImGui::PopStyleColor();
    }
    if (!compact) {
        const char* save = haveMine ? N_("Save my current setup again") : N_("Save my current setup");
        const bool button = !pg.active || (mode == MODE_NORMAL && !hiddenBySubmenu());
        if (button) {
            emitTail();
            closeTable();
            markBlock();
            takeTarget(save);
            // (The cursor stays on it once it says "again".)
            if (ImGui::Button((std::string(tr(save)) + "###savemine").c_str())) askSaveCurrentPreset();
        }
        if (button || row(save, nullptr, SIMPLE)) { // (a row in Search)
            hint("Keeps every setting the presets know as it is now (in settings.ini, preset_mine): the presets' list "
                 "then has My setup, to come back to it.");
        }
    }
    if (rowsOnly()) return;
    emitTail();
    closeTable();
    if (askWanted) {
        checkMissingJapaneseDiscs(asking, startingImage);
        ImGui::OpenPopup("##presetask");
        askWanted = false;
    }
    if (beginModal("##presetask")) {
        std::vector<Change> changes = changesOf(asking, keepVoices);
        const char* name = tr(asking >= 0 && asking < count ? presets()[asking].name : "My setup");
        char title[160];
        if (changes.empty()) {
            snprintf(title, sizeof title, tr("%s: every setting it names is already so."), name);
        } else {
            snprintf(title, sizeof title, tr("Apply %s? It changes:"), name);
        }
        textLines(tr(presetText(asking)));
        textLines(title);
        bool missingDiscs = missingJapaneseDisc[0] || missingJapaneseDisc[1];
        if (missingDiscs) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
            for (int disc = 1; disc <= 2; disc++) {
                if (!missingJapaneseDisc[disc - 1]) continue;
                char warning[160];
                snprintf(warning, sizeof warning, tr("Japanese Disc %d is missing or invalid."), disc);
                textLines(warning);
            }
            textLines(tr(compact ? N_("Put your Japanese discs in the disc folder on the page before.")
                                 : N_("Add the disc images in Audio > Japanese audio to apply this preset.")));
            ImGui::PopStyleColor();
        }
        changeLines("##presetchanges", changes, running);
        bool canApply = !changes.empty() && !missingDiscs;
        const int pick = dialogButtons({{tr("Apply"), !canApply}, {tr("Cancel")}});
        if (pick == 0 && canApply && !checkMissingJapaneseDiscs(asking, startingImage)) {
            if (keepVoices) applyInSetup(asking, changes);
            else applyChanges(asking, changes);
            bool engineChanged = false;
            for (const Change& c : changes) engineChanged |= running && c.spec->key == "engine" && c.value != engineThis();
            if (engineChanged) askEngineRestart(engineSetting(), EngineAsk::PRESET); // (opens once this box has closed)
            if (compact) {
                snprintf(presetMessage, sizeof presetMessage, tr("%s applied."), name);
            } else {
                snprintf(presetMessage, sizeof presetMessage,
                         tr(engineChanged ? "%s applied: %d settings changed. The engine changes at the next launch "
                                            "(System > Engine and updates can restart now)."
                                          : "%s applied: %d settings changed."),
                         name, (int)changes.size());
            }
            presetError = false;
            sfx::play(sfx::CHOOSE);
            ImGui::CloseCurrentPopup();
        }
        handlePresetCancel(pick);
        ImGui::EndPopup();
    }
    if (saveWanted) {
        ImGui::OpenPopup("##savemineask");
        saveWanted = false;
    }
    if (beginModal("##savemineask")) {
        const int n = (int)changesOf(count).size();
        char title[240];
        snprintf(title, sizeof title, tr("Save over My setup? %d setting%s changed since it was saved."), n,
                 n == 1 ? "" : "s");
        textLines(title);
        const int pick = dialogButtons({{tr("Save")}, {tr("Cancel")}});
        if (pick == 0) {
            saveCurrentPreset();
            ImGui::CloseCurrentPopup();
        }
        handlePresetCancel(pick);
        ImGui::EndPopup();
    }
}

int resetAllCount() { return (int)resetAllChanges().size(); }

const char* activePreset() {
    const int count = (int)presets().size();
    const char* saved = settingsGet(MINE_KEY);
    std::vector<int> diffs;
    const int active = activeOf(count + (saved != nullptr && saved[0] != '\0' ? 1 : 0), diffs);
    return active < 0 ? nullptr : active < count ? presets()[active].name : N_("My setup");
}

int resetAllToDefaults() {
    const std::vector<Change> changes = resetAllChanges();
    for (const Change& c : changes) {
        fprintf(stderr, "ui: reset %s (%s -> %s)\n", c.spec->key.c_str(), c.spec->showNow().c_str(),
                (c.spec->text() ? c.spec->showText(c.text.c_str()) : c.spec->show(c.value)).c_str());
    }
    makeChanges(N_("Reset all to defaults"), changes);
    fprintf(stderr, "ui: reset all: %d settings\n", (int)changes.size());
    return (int)changes.size();
}

int undoLast() {
    std::vector<Undo::Step> steps; // not those of a setting changed since
    for (const Undo::Step& s : undo.steps)
        if (s.after.holds()) steps.push_back(s);
    Keys wanted = storedKeys(); // as settings.ini was, but for what changed since
    for (const Undo::Step& s : steps) {
        for (const std::string& key : s.keys) {
            if (!sameKey(wanted, undo.after, key)) continue;
            const auto old = undo.before.find(key);
            if (old != undo.before.end()) wanted[key] = old->second;
            else wanted.erase(key);
        }
    }
    // Through the setters first: a module that keeps a setting's value has the old one then.
    for (const Undo::Step& s : steps) s.before.make();
    // A setting that was not set follows its default again (Subpixel geometry the Resolution, now put back).
    for (const Undo::Step& s : steps) {
        const Spec& spec = *s.before.spec;
        if (spec.def != nullptr && wanted.count(spec.key) == 0) Change{&spec, spec.fallback(), ""}.make();
    }
    // Then settings.ini's keys as they were. (Setting one may remove another: present_shader does.)
    Keys keys = storedKeys();
    for (const auto& k : keys)
        if (wanted.count(k.first) == 0) settingsUnset(k.first.c_str());
    for (const auto& k : wanted) {
        if (sameKey(keys, wanted, k.first)) continue;
        settingsSet(k.first.c_str(), k.second.c_str());
        keys = storedKeys();
    }
    textureAppearanceReload();
    settingsSave();
    if (undo.name != nullptr) fprintf(stderr, "ui: undo %s: %d settings\n", undo.name, (int)steps.size());
    undo = {};
    invalidateSearchIndex();
    return (int)steps.size();
}

void resetAllRow() {
    const std::vector<Change> changes = resetAllChanges();
    const int changedTotal = (int)changes.size();
    const char* label = N_("Reset all to defaults");
    const bool button = plain();
    bool undone = false;
    if (const int n = undoCount()) {
        char text[160];
        snprintf(text, sizeof text, tr("Undo: %s"), tr(undo.name));
        if (button) {
            markBlock();
            takeTarget(text);
            undone = ImGui::Button(text);
        }
        if (button || (mode != MODE_NORMAL && row(text, nullptr, SIMPLE))) {
            hint("Puts back %d setting%s it changed. A setting you changed since keeps your newer choice.", n,
                 n == 1 ? "" : "s");
        }
        if (undone) {
            const char* name = tr(undo.name);
            const int engine = engineSetting();
            const int back = undoLast();
            if (engineSetting() != engine) askEngineRestart(engineSetting(), EngineAsk::PRESET);
            snprintf(presetMessage, sizeof presetMessage, tr("%s undone: %d setting%s put back."), name, back,
                     back == 1 ? "" : "s");
            presetError = false;
            sfx::play(sfx::CHOOSE);
        }
    }
    if (button) {
        markBlock();
        takeTarget(label);
        ImGui::BeginDisabled(changedTotal == 0);
        if (ImGui::Button(tr(label))) {
            resetAllWanted = true;
        }
        if (undone) ImGui::FocusItem(); // the Undo button is gone: the cursor goes to the next one
        if (resetAllShown > 0 && --resetAllShown == 0) ImGui::ScrollToItem();
        ImGui::EndDisabled();
        if (changedTotal > 0) {
            ImGui::SameLine(0, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            ImGui::Text(tr("(%d changed)"), changedTotal);
            ImGui::PopStyleColor();
        }
    }
    if (button || (mode != MODE_NORMAL && row(label, nullptr, SIMPLE))) { // (a row in Search)
        hint("Restores every setting whose description says it is changed from the default, except Fullscreen, the "
             "game text's language and sources, the update check and the Perfect Works settings. Disc and BIOS "
             "images, pack folders and their order, the interface language and saves stay as they are.");
    }
    if (rowsOnly()) return;
    closeTable();
    if (resetAllWanted) {
        ImGui::OpenPopup("##resetallask");
        resetAllWanted = false;
    }
    if (beginModal("##resetallask")) {
        char title[160];
        snprintf(title, sizeof title, tr("Reset %d changed setting%s to defaults?"), changedTotal,
                 changedTotal == 1 ? "" : "s");
        textLines(title);
        changeLines("##resetchanges", changes, false); // (the engine's default is the one that runs)
        const int pick = dialogButtons({{tr("Reset all")}, {tr("Cancel")}});
        if (pick == 0) {
            int n = resetAllToDefaults();
            snprintf(presetMessage, sizeof presetMessage, tr("Reset %d setting%s to defaults."), n, n == 1 ? "" : "s");
            presetError = false;
            resetAllShown = 2; // (the page knows its new length after one)
            sfx::play(sfx::CHOOSE);
            ImGui::CloseCurrentPopup();
        }
        handlePresetCancel(pick);
        ImGui::EndPopup();
    }
}

bool applyPresetNamed(const char* name) {
    int count = (int)presets().size();
    int i = 0;
    while (i < count && strcmp(presets()[i].name, name) != 0) i++;
    bool haveMine = settingsGet(MINE_KEY) != nullptr && settingsGet(MINE_KEY)[0] != '\0';
    if (i == count && !(haveMine && strcmp(name, "My setup") == 0)) {
        fprintf(stderr, "ui: no preset '%s'\n", name);
        return false;
    }
    if (checkMissingJapaneseDiscs(i, nullptr)) {
        fprintf(stderr, "ui: preset %s needs the Japanese discs\n", name);
        return false;
    }
    std::vector<Change> changes = changesOf(i);
    applyChanges(i, changes);
    fprintf(stderr, "ui: preset %s applied: %d settings changed\n", name, (int)changes.size());
    return true;
}

const char* changedList(std::vector<std::string>& out) {
    std::vector<int> diffs;
    const int active = activeOf((int)presets().size(), diffs);
    std::set<std::string> preset;
    if (active >= 0) {
        for (const PresetValue& v : presets()[active].values)
            if (!leaves(active, v.key)) preset.insert(v.key);
    }
    out.clear();
    for (const Spec& s : table()) {
        if (s.isChanged() && preset.count(s.key) == 0) out.push_back(s.key + "=" + reportedValue(s));
    }
    return active >= 0 ? presets()[active].name : "";
}

int saveMySetup() {
    int n = saveMine();
    fprintf(stderr, "ui: my setup saved (%d settings)\n", n);
    return n;
}

} // namespace opt
} // namespace menu
