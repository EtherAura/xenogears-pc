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
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "cd/cd.h"
#include "cd/regional.h"
#include "gpu/gpu.h"
#include "gpu/interpolation.h"
#include "gpu/moviepack.h"
#include "gpu/portrait_pack.h"
#include "gpu/shaderchain.h"
#include "pc_wide.h"
#include "spu/output.h"
#include "system/engine.h"
#include "system/gameplay.h"
#include "system/hw.h"
#include "system/mouse.h"
#include "system/ps1time.h"
#include "system/pad.h"
#include "system/rewind.h"
#include "system/statepad.h"
#include "system/rumble.h"
#include "system/settings.h"
#include "system/speedup.h"
#include "system/touch.h"
#include "system/battlespeed.h"
#include "system/fieldspeed.h"
#include "system/backlog.h"
#include "system/gametext.h"
#include "system/perfectworks.h"
#ifdef XG_UPDATER
#include "update/update_check.h"
#endif
int diagnosticsOverlay(void); /* port/src/ui/diagnostics.cpp: the performance overlay (perf_overlay) */
void diagnosticsSetOverlay(int on);
int pcFreeCameraEnabled(void); /* port/src/system/freecam.c */
void pcFreeCameraSet(int on);
int pcFreeCameraWallTransparency(void);
void pcFreeCameraSetWallTransparency(int on);
int pcFirstPersonEnabled(void);
void pcFirstPersonSet(int on);
int pcFirstPersonNavigation(void);
void pcFirstPersonNavigationSet(int on);
int gvkDeviceIntegrated(void); /* port/src/gpu/vk.c: Auto's GPU budget is 8 ms by default there */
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
    std::vector<const char*> about; // N_(): the row's description, a line each (specRow)
    const char* const* hints = nullptr; // N_(): a line more for each value (names' order), after about
    int flags = 0;                // RESTART, ENHANCED: the row's badges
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
    bool tracked = true;  // a setting with a default (else only named: no marker, no reset, no preset)
    bool mine = true; // kept by "Save my current setup" (not a device's own)
    bool resetAll = true; // restored by "Reset all to defaults" (resetAllChanged says what it leaves)
    // Its row shows in Simple settings too: a setting most players change, or one that turns an
    // optional enhancement on or off or picks its strength (not its fine-tuning, the machine's
    // timing, diagnostics, files and folders). xg-wnid; docs/F1_MENU_MAP.md.
    bool simple = false;

    Spec& inSimple() {
        simple = true;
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
    Spec& rowOnly() { // reset by its row alone: not in My setup, nor reset by Reset all (resetAllChanged)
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
        return names != nullptr && indexOf(v) < 0 ? tr("Custom") : show(v);
    }
    std::string showDefault() const { return text() ? showText(defText) : show(fallback()); }
};

const char* const offOn[] = {N_("Off"), N_("On")};
const char* const appearanceNames[] = {N_("Original"), N_("Linear"),        N_("Edge"),   N_("Upscaled 2x"),
                                       N_("Upscaled 4x"), N_("Texture pack"), N_("Enhanced text"), N_("Cel 2x"),
                                       N_("Cel 4x"),   N_("Cel 8x")};
const char* const upscaleNames[] = {N_("Auto (GPU limit)"), N_("1x (PS1 resolution)"), N_("2x"), N_("3x"),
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
                           [](const char* v) { presentSetAspectText(v); }, "4:3tv").inSimple().perValue(aspectHints);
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
    add("fullscreen", N_("Fullscreen"),
        [](int) {
            return presentWindow() != NULL && (SDL_GetWindowFlags(presentWindow()) & SDL_WINDOW_FULLSCREEN) ? 1 : 0;
        },
        [](int, int v) { presentSetFullscreen(v); }, PRESENT_FULLSCREEN_DEFAULT).inSimple()
        .describe({N_("F11 or Alt+Enter too.")})
        .rowOnly(); // the window, as its size and position
    // The window's size (its row's own control; kept as the window is resized): not reset.
    known("window_width", N_("Window size")).inSimple();
    known("window_height", N_("Window size"));
    add("hdr_output", N_("HDR output"), [](int) { return gpuHdrRequested(); },
        [](int, int v) { gpuSetHdrRequested(v); }, 0).inSimple().mine = false;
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
        upscaleNames, IM_COUNTOF(upscaleNames)).inSimple();
    add("scene_render_scale", N_("Scene render scale"), [](int) { return hiresSceneScale(); },
        [](int, int v) { hiresSetSceneScale(v); }, 0, sceneScaleNames, IM_COUNTOF(sceneScaleNames)).mine = false;
    add("scene_msaa", N_("Scene MSAA"), [](int) { return hiresSceneMsaa() / 2; },
        [](int, int v) { hiresSetSceneMsaa(v * 2); }, 0, sceneMsaaNames, IM_COUNTOF(sceneMsaaNames)).inSimple().mine = false;
    add("scene_msaa_exact", N_("Exact scene MSAA"), [](int) { return hiresSceneMsaaExact(); },
        [](int, int v) { hiresSetSceneMsaaExact(v); }, 0)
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
        Spec& s = add("upscale_gpu_ms", N_("Auto GPU limit"), [](int) { return hiresGpuBudget(); },
                      [](int, int v) { hiresSetGpuBudget(v); }, 0, nullptr);
        s.def = [](int) { return gvkDeviceIntegrated() > 0 ? 8 : 0; };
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
    add("vsync_wait", N_("VSync wait"), [](int) { return hwSpinWait() != 0 ? 1 : 0; },
        [](int, int v) { hwSetSpinWait(v); }, 0, waits)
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
        .describe({N_("On: when the display refreshes within the tolerance below of the game's 59.83 Hz, the game runs "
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
                      "default, with Lighting or Glow.")})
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
    add("shadows", N_("Shadows"), [](int) { return sceneLevelSetting("shadows"); },
        [](int, int v) { sceneSetShadows(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, the scenery casts shadows from a sun set when each place "
                      "starts, and the characters cast theirs too. Dialogue, portraits and the HUD are not touched. Off by "
                      "default.")})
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
    add("vignette", N_("Vignette"), [](int) { return sceneLevelSetting("vignette"); },
        [](int, int v) { sceneSetVignette(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("In fields, battles and on the world map, the picture's edges a little darker, drawing the eye to "
                      "the middle. Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    // Keep contrast (xg-rgcf.5.32): the finished picture's range brought back toward the game's own.
    add("contrast_keep", N_("Keep contrast"), [](int) { return sceneLevelSetting("contrast_keep"); },
        [](int, int v) { sceneSetContrastKeep(v); }, 0, dofLevels, 4)
        .describe({N_("With the effects above on, the picture can lose some of its range: haze lifts the darkest parts "
                      "and shade lowers the brightest. This measures both ends of each picture and brings them back "
                      "toward the game's own, part of the way or all of it (Strong), easing as the scene changes. It does "
                      "nothing with every effect off. Off by default.")})
        .badges(ENHANCED);
    // Film (xg-rgcf.5.41): a matte finish and a still grain, the scene's last step.
    add("matte", N_("Matte"), [](int) { return sceneLevelSetting("matte"); },
        [](int, int v) { sceneSetMatte(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("A matte finish on the picture in fields, battles and on the world map, characters included: the "
                      "deepest shadows lifted a little and cooled, the highlights rolled off softly, the middle as it is. "
                      "Dialogue, portraits and the HUD are not touched. Off by default.")})
        .badges(ENHANCED);
    add("film_grain", N_("Film grain"), [](int) { return sceneLevelSetting("film_grain"); },
        [](int, int v) { sceneSetFilmGrain(v); }, 0, dofLevels, 4).inSimple()
        .describe({N_("A fine film grain on the picture in fields, battles and on the world map, characters included. The "
                      "grain holds still: one pattern fixed to the screen, so it does not crawl or flicker. Dialogue, "
                      "portraits and the HUD are not touched. Off by default.")})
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
                      "gather on the waves and twinkle. Dialogue, portraits and the HUD are not touched. Off by default.")})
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
    static const char* const filterHints[] = {
        N_("Sharp pixels, as the PS1 drew them."),
        N_("Smoothed pixels (bilinear)."),
        N_("Crisp pixels, all the same size at any scale: only where two meet is a window pixel blended."),
        N_("Smooth (bicubic); made for movies."),
        N_("The pixel art's edges smoothed (xBR): diagonals and curves without steps."),
    };
    add("present_filter", N_("Filter"), [](int) { return presentFilter(); }, [](int, int v) { presentSetFilter(v); }, 0,
        filterNames, 5).inSimple()
        .perValue(filterHints);
    // Display > Movies: the movies' own filter.
    add("present_movie_filter", N_("Filter"), [](int) { return presentMovieFilter() - PRESENT_FILTER_SAME; },
        [](int, int v) { presentSetMovieFilter(v + PRESENT_FILTER_SAME); }, 0, movieFilterNames, 6).inSimple()
        .describe({N_("For the movies: the filter above, or one of their own (bicubic suits them).")});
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
        .describe({N_("Arenas, Gears and screen-covering layers drawn at half the upscale; text, the HUD and small things "
                      "stay at full. Cheaper on handheld GPUs; 2x2 blocks on their edges. Off by default.")})
        .badges(ENHANCED);
    add("geometry_precision", N_("Subpixel geometry"), [](int) { return hiresPrecision(); },
        [](int, int v) { hiresSetPrecision(v); }, 0).inSimple()
        .describe({N_("Smooths projected vertices as the camera moves. Enabled by default with upscaling.")})
        .def = [](int) { return hiresUpscale() != 1 ? 1 : 0; };
    add("perspective_textures", N_("Perspective textures"), [](int) { return hiresPerspective(); },
        [](int, int v) { hiresSetPerspective(v); }, 1).inSimple()
        .describe({N_("Corrects texture swim on 3D surfaces. Screen-space sprites and menus keep their original mapping.")});
    add("geometry_slivers", N_("Restore thin surfaces"), [](int) { return hiresSlivers(); },
        [](int, int v) { hiresSetSlivers(v); }, 0)
        .describe({N_("Keeps thin terrain, shadows and custom surfaces visible when PS1 pixel rounding would remove them. "
                      "Off by default.")});
    add("geometry_seam_guard", N_("Close surface gaps"), [](int) { return hiresSeamGuard(); },
        [](int, int v) { hiresSetSeamGuard(v); }, 1)
        .describe({N_("Slightly overlaps opaque edges that met through PS1 pixel rounding.")});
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
        .describe({N_("Smoothing for textured artwork in the in-game menus. Applies with upscaling or subpixel geometry.")});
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
    addText("present_shader", N_("Shader"),
            [] {
                shaderChainEdit(0);
                return shaderChainPath();
            },
            [](const char* v) {
                shaderChainEdit(0);
                shaderChainSetPath(v);
            },
            "");
    addText("present_shader_dir", N_("Shader folder"),
            [] {
                const char* v = settingsGet("present_shader_dir");
                return v != nullptr ? v : "";
            },
            [](const char* v) {
                settingsSet("present_shader_dir", v);
                settingsSave();
            },
            "").inSimple();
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
    // list (present_shader_native: the paths of those at the PS1's resolution): the row and Reset
    // all change the preset in use's; My setup leaves it, as its value belongs to that preset.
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
        .unit = "%";
    // (The player's own: no built-in preset sets it.)
    add("menu_preview", N_("Preview pane"), [](int) { return menuPreview() ? 1 : 0; },
        [](int, int v) { setMenuPreview(v != 0); }, 1).inSimple()
        .describe({N_("Shows what is in a section beside the list, before you open it.")});
    static const char* const darkHints[] = {N_("This menu's windows in the game's own half-clear grey."),
                                            N_("This menu's windows darker than the game's grey.")};
    add("menu_dark", N_("Dark mode"), [](int) { return skin::darkWindows() ? 1 : 0; },
        [](int, int v) { skin::setDarkWindows(v != 0); }, 0)
        .perValue(darkHints);
    add("menu_desc_autoscroll", N_("Auto-scroll"), [](int) { return skin::descAutoScroll() ? 1 : 0; },
        [](int, int v) { skin::setDescAutoScroll(v != 0); }, 1)
        .titled(N_("Auto-scroll descriptions"))
        .describe({N_("Long descriptions in the message box below scroll gently on their own after a brief pause. The "
                      "right stick and mouse wheel scroll them at any time.")});
    static const char* const reopenNames[] = {N_("On the section list"), N_("Where it was left")};
    add("menu_reopen", N_("Menu opens"), [](int) { return menuReopen() ? 1 : 0; },
        [](int, int v) { setMenuReopen(v != 0); }, 1, reopenNames, 2)
        .describe({N_("Where it was left: F1 opens on the section and the row it was closed on, until the game is quit. "
                      "On the section list: it always opens on the list of sections.")});
    add("menu_on_startup", N_("Startup menu"), [](int) { return settingsBool("menu_on_startup", 0) != 0 ? 1 : 0; },
        [](int, int v) {
            settingsDescribe("menu_on_startup",
                             "menu_on_startup: 1 opens the pre-game menu before the game starts (0, default: launch straight in)");
            keySet("menu_on_startup", v != 0 ? 1 : 0);
        },
        0)
        .titled(N_("Show menu on startup"))
        .describe({N_("On: opens the pre-game menu (Presets, Settings, Discs, BIOS, Start) before booting the game, so "
                      "engine and restart-only settings apply immediately. Off (default): starts straight into the game "
                      "after first-run setup (--menu opens it for one run).")});
    // The interface's language (ui_language): the player's, kept by Reset all and out of My setup.
    known("ui_language", N_("Interface language")).inSimple();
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
    // left by Reset all (resetAllChanged).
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
    add("audio_latency", N_("Latency"), [](int) { return keyInt("audio_latency", 40); },
        [](int, int v) {
            settingsSetInt("audio_latency", v);
            spuOutputApplySettings();
            settingsSave();
        },
        40, nullptr)
        .unit = " ms";
    add("audio_latency_max", N_("Latency ceiling"), [](int) { return keyInt("audio_latency_max", 150); },
        [](int, int v) {
            settingsSetInt("audio_latency_max", v);
            spuOutputApplySettings();
            settingsSave();
        },
        150, nullptr)
        .unit = " ms";
    add("japanese_battle_voices", N_("Battle voices"), [](int) { return settingsBool("japanese_battle_voices", 0); },
        [](int, int v) { regionalSetBattle(v); }, 0).inSimple()
        .describe({N_("Uses your Japanese discs. Restart the game after changing this option.")})
        .badges(RESTART);
    add("japanese_cutscene_audio", N_("Cutscene audio"), [](int) { return regionalMovieEnabled(); },
        [](int, int v) { regionalSetMovie(v); }, 0).inSimple()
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
                             [](const char* v) { regionalSetCaptionLanguage(v); }, "auto").inSimple();
    captions.texts = captionTexts;
    captions.names = captionNames;
    captions.count = 1;
    static const char* const soundCaptions[] = {N_("Off"), N_("Voices"), N_("All sounds")};
    add("cutscene_sound_captions", N_("Sound captions"), [](int) { return regionalSoundCaptions(); },
        [](int, int v) { regionalSetSoundCaptions(v); }, 0, soundCaptions, 3).inSimple()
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
    static const char* const sourceTexts[] = {"disc", "other", "image"};
    static const char* const sourceNamesUs[] = {N_("Disc"), N_("Japanese"), N_("Text image")};
    static const char* const sourceNamesJp[] = {N_("Disc"), N_("English"), N_("Text image")};
    const char* otherRegion = gameTextOtherRegion();
    const bool otherJp = otherRegion == nullptr || strcmp(otherRegion, "JP") == 0;
    auto textSource = [&](const char* key, const char* label, const char* (*get)(), void (*set)(const char*)) {
        Spec& s = addText(key, label, get, set, "disc");
        s.texts = sourceTexts;
        s.names = otherJp ? sourceNamesUs : sourceNamesJp;
        s.count = 3;
        s.rowOnly();
    };
    textSource("text_dialogue", N_("Dialogue"), sourceText<GT_DIALOGUE>, setSourceText<GT_DIALOGUE>);
    textSource("text_battle", N_("Battle text"), sourceText<GT_BATTLE>, setSourceText<GT_BATTLE>);
    textSource("text_menus", N_("Game menus"), sourceText<GT_MENUS>, setSourceText<GT_MENUS>);
    textSource("text_names", N_("Names, items"), sourceText<GT_NAMES>, setSourceText<GT_NAMES>);
    static const char* const pictureKeys[2] = {"text_battle_pictures", "text_menus_pictures"};
    static const int pictureKinds[2] = {GT_BATTLE, GT_MENUS};
    for (int i = 0; i < 2; i++) {
        Spec& s = add(pictureKeys[i], N_("Pictures with text"), [](int c) { return gameTextPictures(c); },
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
        s.rowOnly();
        customKeys.push_back("name_" + std::string(gtNameKey(i)) + "_custom");
        known(customKeys.back().c_str(), N_("Your spelling"));
    }
    nameLabelBuffers = &nameLabels;
    nameValueBuffers = &valueTexts;
    // The text images chosen (files).
    known("text_image1", N_("Text images"));
    known("text_image2", N_("Text images"));
    // Controls
    // Controls: the player's own convention, as the first setup chose it (sections.cpp controlSchemeRow), like the
    // bindings: no preset sets it, My setup does not keep it and Reset all leaves it.
    add("jp_controls_us", N_("JP controls (US)"), [](int) { return padRegionalControls(0); },
        [](int, int v) { padSetRegionalControls(0, v); }, 0).inSimple()
        .titled(N_("Japanese controls in the US version"))
        .describe({N_("Circle confirms, Cross cancels; Triangle and Square follow the Japanese convention too.")})
        .rowOnly();
    // A disc that comes with the Japanese buttons (pad.h padDiscControlsFollowed): their row is JP controls (US)'s
    // on such a disc (sections.cpp controlsSection), whose reset gives them back.
    add("disc_controls", N_("JP controls (US)"), [](int) { return padDiscControlsFollowed(); },
        [](int, int v) { padSetDiscControlsFollowed(v); }, 1)
        .rowOnly();
    add("us_controls_jp", N_("US controls (JP)"), [](int) { return padRegionalControls(1); },
        [](int, int v) { padSetRegionalControls(1, v); }, 0).inSimple()
        .titled(N_("US controls in the Japanese version"))
        .describe({N_("Cross confirms, Circle cancels. Your keyboard and controller bindings stay independent.")})
        .rowOnly();
    add("auto_run", N_("Auto-run"), [](int) { return pcGameplayAutoRunSetting(); },
        [](int, int v) { pcGameplaySetAutoRun(v); }, 0).inSimple()
        .describe({N_("The party runs in fields without a button held, on foot or in a Gear. Hold the run button (Cancel) "
                      "to walk, and to make the shorter jump. Rooms where the game allows no running stay as they are, "
                      "and online play uses the original. Off: the original, hold the button to run.")});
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
        [](int, int v) { skin::setMenuMouse(v != 0); }, 0)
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
        .describe({N_("Buttons and sticks adds a left stick, which moves as the D-pad does. In the Enhanced engine, with "
                      "the free camera or the first-person look turned on (Camera), a right stick turns and tilts the "
                      "camera and, with L2 held, zooms it; the button over the stick returns to the game's view, and the "
                      "eye enters and leaves the first-person view.")})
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
        .titled(N_("Free camera in fields"))
        .describe({N_("Enhanced engine. Turn and tilt the camera around the party with the right stick; hold L2 and move "
                      "the stick up or down to zoom (keyboard: J/L turn, I/K tilt, U/O zoom). R3 or Home returns to the "
                      "game's view. Scenes and rooms with a fixed camera keep the game's.")})
        .badges(ENHANCED);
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
    add("camera_invert_x", N_("Invert horizontal"), [](int) { return padCameraInvertX(); },
        [](int, int v) {
            padSetCameraInvertX(v);
            settingsSave();
        },
        0).inSimple()
        .describe({N_("Invert the right stick's horizontal turning for free camera, world map and first-person look.")})
        .badges(ENHANCED);
    add("camera_invert_y", N_("Invert vertical"), [](int) { return padCameraInvertY(); },
        [](int, int v) {
            padSetCameraInvertY(v);
            settingsSave();
        },
        0).inSimple()
        .describe({N_("Invert the right stick's vertical tilting for free camera, world map and first-person look.")})
        .badges(ENHANCED);
    add("camera_turn_speed", N_("Horizontal speed"), [](int) { return padCameraTurnSpeed(); },
        [](int, int v) {
            padSetCameraTurnSpeed(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .titled(N_("Camera horizontal speed"))
        .badges(ENHANCED)
        .unit = "%";
    add("camera_tilt_speed", N_("Vertical speed"), [](int) { return padCameraTiltSpeed(); },
        [](int, int v) {
            padSetCameraTiltSpeed(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .titled(N_("Camera vertical speed"))
        .badges(ENHANCED)
        .unit = "%";
    add("camera_stick_deadzone", N_("Right stick dead zone"), [](int) { return padCameraDeadzone(); },
        [](int, int v) {
            padSetCameraDeadzone(v);
            settingsSave();
        },
        20, nullptr)
        .badges(ENHANCED)
        .unit = "%";
    static const char* const vibration[] = {N_("Off"), N_("The game's"), NC_("vibration", "Enhanced")};
    static const char* const vibrationHints[] = {
        N_("No controller vibration."),
        N_("As on a DualShock. Xenogears itself vibrates only in the gear battling arena, with the arena's Vibration "
           "option on."),
        N_("The game's own, and the port's: hits taken and dealt, knock-outs, gear impacts, deathblows, and the camera "
           "shakes of battles and fields.")};
    add("vibration", N_("Vibration"), [](int) { return rumbleMode(); },
        [](int, int v) {
            rumbleSetMode(v);
            settingsSave();
        },
        RUMBLE_GAME, vibration, 3).inSimple()
        .perValue(vibrationHints);
    add("vibration_strength", N_("Vibration strength"), [](int) { return rumbleStrength(); },
        [](int, int v) {
            rumbleSetStrength(v);
            settingsSave();
        },
        100, nullptr).inSimple()
        .unit = "%";
    // Gameplay
    add("speedup", N_("Speedup"), [](int) { return speedupEnabled() != 0 ? 1 : 0; },
        [](int, int v) { speedupSetEnabled(v); }, 0).inSimple()
        .describe({N_("Reduces card/loading waits and field/battle stalls, and enables smooth field motion at 60 Hz by "
                      "default. Gameplay, animation events, movies and audio stay at normal speed. Off keeps original "
                      "timing and frame cadence.")});
    add("ps1_frame_rate", N_("PS1 frame rate"), [](int) { return ps1timeFrameRateOn() != 0 ? 1 : 0; },
        [](int, int v) { ps1timeSetFrameRate(v); }, 0)
        .describe({N_("Draws heavy scenes as slowly as the PS1 did: each picture takes the vblanks the console's CPU "
                      "needed for it, from a model of its time (an idle Gear battle shows a new picture every third "
                      "vblank). The game keeps its speed. Original engine only; Speedup, Battle speed, Field speed and "
                      "online play leave it off. Off: every picture the game asks for, as fast as the PC draws it.")});
    static const char* const battleSpeedNames[] = {N_("Off"), "1x", N_("2x"), N_("4x")};
    static const int battleSpeedValues[] = {0, 1, 2, 4};
    add("battle_speed", N_("Battle speed"), [](int) { return battleSpeedChosen(); },
        [](int, int v) { battleSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues).inSimple()
        .describe({N_("Character and Gear battles at 2x or 4x: the game runs that many of its own frames per picture, so "
                      "turns, damage and every random roll come as at 1x, only sooner. Music keeps its tempo; sound "
                      "effects keep their pitch. Menus, target selection, dialogue and the first moments of each attack "
                      "name run at 1x. In a battle, Tab (or Select + R2 together on a gamepad) steps 1x, 2x, 4x. Off: "
                      "the original speed, and the control does nothing."),
                   N_("Space toggles Battle speed and Field speed together. Set speed_key in settings.ini to change the key or use none to disable it.")})
        .alsoKeys("battle_speed_key speed_key");
    add("field_speed", N_("Field speed"), [](int) { return fieldSpeedChosen(); },
        [](int, int v) { fieldSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues).inSimple()
        .describe({N_("The field and the world map at 2x or 4x, their scenes and dialogue included: the game runs that "
                      "many of its own frames per picture. Menus, movies and battles keep their own speed (Battle speed "
                      "above is the battles'). On the field and the world map, Tab (or Select + R2 together on a "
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
        .describe({N_("Opening the main menu from the field or the world map and closing it, going from room to room on "
                      "the field, and the way into a battle (the wait after an encounter, the shatter and the battle's "
                      "loading), at 4x: the fades, the loads and the animations pass in a quarter of the time (with "
                      "Speedup as well, about half a second for the menu each way, a quarter of a second for a room "
                      "change and under a second into a battle). The menu itself, the field, the battle and every "
                      "other screen keep their speed; music keeps its tempo. Off: the original transitions.")});
    add("dialogue_backlog", N_("Dialogue backlog"), [](int) { return backlogChosen() != 0 ? 1 : 0; },
        [](int, int v) { backlogSetChosen(v); }, 0).inSimple()
        .describe({N_("Keeps the text the game shows (the field's and the world map's windows, a battle's story lines and "
                      "a movie's captions), so a line passed too soon can be read again: H, or Select + Square together "
                      "on a gamepad, opens it over the paused game, in the game's own window and letters. Up and Down "
                      "scroll, L1 and R1 a page; the cancel button, H or Select + Square closes it. While it is on, "
                      "Select on the field, the world map and in battles does its own job as you let it go, and nothing "
                      "when pressed with Square or a shoulder button. Off: nothing is kept.")});
    static const char* const hz60[] = {N_("Off: 30 frames per second"), N_("On: 60 frames per second")};
    add("field60", N_("60 Hz fields"), [](int) { return pcGameplayField60(); },
        [](int, int v) { pcGameplaySetField60(v); }, 0, hz60).inSimple()
        .badges(ENHANCED)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("worldmap60", N_("60 Hz world map"), [](int) { return pcGameplayWorldmap60(); },
        [](int, int v) { pcGameplaySetWorldmap60(v); }, 0, hz60).inSimple()
        .badges(ENHANCED)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("battle60", N_("60 Hz battles"),
        [](int) { return storedBool("battle60", engineThis() == ENGINE_ENHANCED ? 1 : 0); }, // as gameplay.c reads it
        [](int, int v) { pcGameplaySetBattle60(v); }, 0, hz60).inSimple()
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
        .describe({N_("The few rooms the game draws at 20 or 15 frames per second (with 60 Hz fields): at 60 Hz too, "
                      "exact against the Original at every native frame (the default), or at their own rate, for a "
                      "comparison.")})
        .badges(ENHANCED | RESTART);
    add("interpolation", N_("Motion smoothing"),
        [](int) { return storedBool("interpolation", 1); }, // as interpolation.c reads it
        [](int, int v) { interpolationSetEnabled(v); }, 1).inSimple()
        .describe({N_("Smooths fields and the world map: models, Gears, terrain, character placement, camera motion, "
                      "particles, clouds and screen effects. Gameplay, animation events and audio keep their original "
                      "timing."),
                   N_("Adds one game frame of display delay (usually 33 ms; up to 67 ms in slower scenes). Animation "
                      "pictures, text and lighting retain their original timing."),
                   N_("Available with Speedup. Supports wide/expanded framing, texture filters, packs and enhanced text. "
                      "Scene cuts and unsafe state changes use the original picture.")});
    add("interpolation_hz", N_("Motion display rate"), [](int) { return presentationRate(); },
        [](int, int v) { presentationSetRate(v); }, 60, rateNames, 5, rateValues)
        .describe({N_("Speedup defaults to 60 Hz in supported fields. Higher rates add display samples. Shader presets "
                      "and unsupported scenes use native presentation. Speedup off keeps authentic frame cadence."),
                   N_("Rates above your monitor's refresh can be discarded. VRR availability depends on your display and "
                      "desktop; submission rate does not measure visible refreshes.")});
    add("original_bug_fixes", N_("Original-game bug fixes"), [](int) { return pcGameplayOriginalBugFixes(); },
        [](int, int v) { pcGameplaySetOriginalBugFixes(v); }, 0).inSimple()
        .describe({N_("Fixes Gear-shop Ether amp, Billy's ammo elements on equipment/status refresh, Billy's item shop "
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
    add("deus_camera_fix", N_("Boss camera fix"), [](int) { return pcGameplayDeusCameraFix(); },
        [](int, int v) { pcGameplaySetDeusCameraFix(v); }, 1)
        .describe({N_("Prevents a camera stall during one late-game boss attack.")});
    add("uninterrupted_combos", N_("Uninterrupted combos"), [](int) { return pcGameplayUninterruptedCombos(); },
        [](int, int v) { pcGameplaySetUninterruptedCombos(v); }, 0).inSimple()
        .describe({N_("A Combo's deathblows follow one another without a break: no charge-up pose before each one after "
                      "the first, and the jump back into the ready stance only where a deathblow needs it (to start on "
                      "the enemy's far side, or well away from where the last one ended). The moves, their damage, AP "
                      "and deathblow learning stay the game's own. Off: the original.")});
    add("disable_battle_flashes", N_("Disable battle flashes"), [](int) { return pcGameplayDisableBattleFlashes(); },
        [](int, int v) { pcGameplaySetDisableBattleFlashes(v); }, 0).inSimple()
        .describe({N_("Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes "
                      "when performing attacks. Fades to and from black stay as they are. Off: the original.")});
    static const char* const difficulty[] = {N_("Normal"), N_("Hard")};
    add("difficulty", N_("Difficulty"), [](int) { return pcGameplayHardMode(); },
        [](int, int v) { pcGameplaySetHardMode(v); }, 0, difficulty).inSimple()
        .describe({N_("Hard usually uses 2x enemy HP and 1.5x attack and ether, with boss, story and support exceptions. "
                      "Character starts and Gear equipment stay original. Battle changes apply when the next fight "
                      "loads. See Enemy stats below for individual multipliers.")});
    static const char* const statNames[] = {N_("Enemy HP"),      N_("Enemy attack"),        N_("Enemy ether"),
                                            N_("Enemy defence"), N_("Enemy ether defence"), N_("Enemy agility")};
    for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT && stat < 6; stat++) {
        Spec& s = add(pcGameplayEnemyKey(stat), statNames[stat], [](int a) { return pcGameplayEnemyMultiplier(a); },
                      [](int a, int v) { pcGameplaySetEnemyMultiplier(a, v); }, 100, nullptr);
        s.arg = stat;
        s.unit = "%";
    }
    add("encounter_rate", N_("Random encounters"), [](int) { return pcGameplayEncounterRate(); },
        [](int, int v) { pcGameplaySetEncounterRate(v); }, 100, nullptr).inSimple()
        .unit = "%";
    static const char* const rewardNames[] = {N_("Random EXP"), N_("Random gold"), N_("Scripted EXP"),
                                              N_("Scripted gold")};
    for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT && reward < 4; reward++) {
        Spec& s = add(pcGameplayRewardKey(reward), rewardNames[reward], [](int a) { return pcGameplayRewardMultiplier(a); },
                      [](int a, int v) { pcGameplaySetRewardMultiplier(a, v); }, 100, nullptr);
        s.arg = reward;
        s.simple = reward == GAMEPLAY_REWARD_EXP || reward == GAMEPLAY_REWARD_GOLD; // (scripted: fine-tuning)
        s.unit = "%";
    }
    add("deathblow_learning", N_("Deathblow learning"), [](int) { return pcGameplayDeathblowLearning(); },
        [](int, int v) { pcGameplaySetDeathblowLearning(v); }, 100, nullptr).inSimple()
        .unit = "%";
    static const char* const enemyInfo[] = {N_("Off"), N_("Always"), N_("HP once beaten")};
    add("enemy_info", N_("Enemy info"), [](int) { return pcGameplayEnemyInfoMode(); },
        [](int, int v) { pcGameplaySetEnemyInfoMode(v); }, 0, enemyInfo, 3).inSimple()
        .describe({N_("Select, pressed and released on its own, opens and closes a window in the lower right of the "
                      "battle with each enemy's name, HP and active statuses, named as the game names them; while you "
                      "choose a target, only the enemy under the cursor. Hidden enemies are not listed; weaknesses stay "
                      "hidden. HP once beaten: an enemy's HP appears only once you have defeated that kind of enemy "
                      "before, as the extras' bestiary records it (kept with your settings, across games: a boss beaten "
                      "in one game shows its HP in the next). Select with L1, R1, L2 or R2 is another control (Select + "
                      "R2: battle speed).")});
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
    // Saves
    add("state_buttons", N_("Save state buttons"), [](int) { return stateButtonsOn() != 0 ? 1 : 0; },
        [](int, int v) { stateButtonsSet(v); }, 0)
        .describe({N_("On a gamepad: Select+R1 saves to the selected slot and Select+L1 loads it. While this is on, "
                      "Select alone reaches the game when you let go of it, not when you press it.")});
    add("rewind", N_("Rewind"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.on != 0 ? 1 : 0;
        },
        [](int, int v) { rewindSetOn(v); }, 0)
        .describe({N_("Hold R (F10 when R plays a button) or Select+L2 on a gamepad to go back; let go to play on "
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
    static const char* const intervalNames[] = {"1", "2", "4"};
    static const int intervalValues[] = {1, 2, 4};
    add("rewind_interval", N_("Capture every N frames"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.interval;
        },
        [](int, int v) { rewindSetInterval(v); }, 2, intervalNames, 3, intervalValues)
        .describe({N_("A capture every N frames: 1 goes back most smoothly, 4 costs least. 2 by default.")});
    add("rewind_budget", N_("Rewind memory"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.budget;
        },
        [](int, int v) { rewindSetBudget(v); }, 256, budgetNames, 4, budgetValues)
        .describe({N_("The memory rewind takes at most: when it is full, the oldest captures go first. 256 MB by "
                      "default.")});
    add("rewind_lanes", N_("Compare threads"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.lanes;
        },
        [](int, int v) { rewindSetLanes(v); }, 4, intervalNames, 3, intervalValues)
        .describe({N_("Threads comparing the game's memory at a capture (the game's own thread one of them): more "
                      "make a capture shorter on a CPU with cores to spare. 4 by default.")})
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
    // The update check (updates.cpp, a build with the updater): the player's choice of contact, which
    // Reset all and My setup leave; and the version skipped.
#ifdef XG_UPDATER
    static const char* const updateNames[] = {N_("Ask at the next start"), N_("Once a day"), N_("Never")};
    add("update_check", N_("Check for updates"), [](int) { return (int)updateSetting(); },
        [](int, int v) {
            updateSetSetting((UpdateSetting)v);
            if (v == UPDATE_ON) updateStart(0); // due at once when never checked (or a day ago)
        },
        UPDATE_ASK, updateNames, 3).inSimple()
        .describe({N_("Once a day at most, the game asks GitHub for the latest release's update file and its signature "
                      "(two small files), or the project's site (exodus.agartha.digital) if GitHub does not answer; "
                      "nothing about you is sent. A new version shows here and in a corner note. Ask: the question "
                      "before the game, at the next start.")})
        .rowOnly();
#else
    known("update_check", N_("Check for updates")).inSimple();
#endif
    known("update_skip", N_("New version")).inSimple();
    // Diagnostics (diagnostics.cpp): the overlay and its hotkeys.
    static const char* const overlayNames[] = {N_("Off"), N_("On: a panel in the corner")};
    add("perf_overlay", N_("Performance overlay"), [](int) { return diagnosticsOverlay(); },
        [](int, int v) { diagnosticsSetOverlay(v); }, 0, overlayNames)
        .alsoKeys("perf_overlay_key");
    known("perf_overlay_key", N_("Performance overlay"));
    known("perf_log_key", N_("Performance log"));
    known("replacements_ab_key", N_("Compare replacements"));
    // My setup's store (System > Presets).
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
    int tables;
    std::string group;
    int groupFlags;
    bool groupOpen;
    bool markPending; // the group's heading began a block: its first row joins it
    bool tail;        // the last row's own description lines (and inline Reset) are still to be written
    int tailFlags;
    const char* tailNote; // a specRow's key: its override note (overrideNote) after the row's lines
    bool rowChanged;
    bool aligned;     // the row's controls are in a group: right-aligned to the pane's edge
    ImGuiID alignId;
    float alignAvail; // full right-column width for this row (invalidates stale rowWidths on resize)
    float alignShift; // x shift applied this frame (0 on an unshifted measurement pass)
    std::string rowLabel;
    std::vector<const Spec*> rowSpecs;
    int changedInGroup;
    std::string submenu;         // submenu currently being traversed (empty at root)
    std::string submenuLabel;
    std::string activeSubmenu;   // submenu open in this section (MODE_NORMAL)
    bool inActiveSubmenu;        // currently inside activeSubmenu's body
    bool activeSubmenuSimple;    // that submenu says SIMPLE (Simple settings draw its plain() blocks)
    bool headingPending;         // Simple settings: the group's heading waits for its first shown row
    int changedInSubmenu;
    std::string lastHeading; // the Search page: the section and group shown last
} pg;

struct RowRecord {
    float y;
    float labelX; // where the label starts: the cursor's pointer goes left of it
    std::vector<const Spec*> specs;
    bool plain = false; // not a row: a plain() block's start (no label to point at)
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
    int section;
    std::string submenu, group, label, text, keys;
};
std::vector<Entry> entries;
bool indexReady;
int indexLanguage = -1;

// The full page of the help (readHelp): the row or the category it is of, and its rows as the page has them.
const HelpRow* wanted;
struct ReadRow {
    std::string label;
    std::vector<const Spec*> specs;
    bool changed;
    skin::RowWords control; // what its first drop-down or slider shows
    std::string text;       // its description, a line each
};
std::vector<ReadRow> readRows;

char query[128];
bool changedOnly, searchFocus;
int matches;
struct Target {
    bool set;
    int section;
    std::string submenu, submenuLabel, group, label;
};
Target firstMatch;
Target firstNameMatch; // the first whose name (or group) has every word: Enter goes there before firstMatch
#ifdef XG_UI_SEARCH_TEST
// rowsNow has no labels and omits clipped results. The fixture clears this before each frame.
std::vector<Target> searchTestMatches;
#endif
struct {
    bool pending, scroll;
    int section;
    std::string submenu, submenuLabel, group, label;
} jump;

std::string groupKey(int section, const std::string& group) {
    char s[16];
    snprintf(s, sizeof s, "%d/", section);
    return s + group;
}

std::string submenuKey(int section, const std::string& id) {
    char s[16];
    snprintf(s, sizeof s, "s%d/", section);
    return s + id;
}

bool hiddenBySubmenu() {
    if (mode != MODE_NORMAL) return false;
    if (pg.categories) return pg.activeCategory.empty() || pg.group != pg.activeCategory;
    return !pg.activeSubmenu.empty() && !pg.inActiveSubmenu;
}

void openTable() {
    if (pg.tableOpen) return;
    char id[32];
    snprintf(id, sizeof id, "##rows%d", pg.tables++);
    // StretchSame (not StretchProp): gives column 1 its full width on frame 1
    // instead of a tiny auto-fit measurement width that would collapse combos.
    pg.tableOpen = ImGui::BeginTable(id, pg.stacked ? 1 : 2, ImGuiTableFlags_SizingStretchSame);
    if (!pg.tableOpen) return;
    if (!pg.stacked) {
        float avail = ImGui::GetContentRegionAvail().x;
        float cellPad = ImGui::GetStyle().CellPadding.x * 4.0f;
        float valueCol = std::min(avail * 0.52f, 224.0f * scale());
        float labelW = avail - valueCol - cellPad;
        float minLabel = std::min(avail * 0.44f, 96.0f * scale());
        if (labelW < minLabel) labelW = minLabel;
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, labelW);
    }
    ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthStretch);
}

void closeTable() {
    if (pg.tableOpen) ImGui::EndTable();
    pg.tableOpen = false;
}

// The end of the row's controls' group, its width kept for the next frame's alignment.
void endAligned() {
    if (!pg.aligned) return;
    pg.aligned = false;
    ImGui::EndGroup();
    skin::setRowAvail(0.0f);
    ImVec2 size = ImGui::GetItemRectSize();
    rowWidths[pg.alignId] = size.x;
    rowColAvail[pg.alignId] = pg.alignAvail;
    // Multi-line or full-width rows stay unshifted (shifting an avail-relative
    // widget like -1 or -buttons would shrink it by the shift every frame).
    if (size.y > skin::rowHeight() * 1.5f || (pg.alignShift == 0.0f && size.x >= pg.alignAvail - 1.5f)) {
        rowNoAlign[pg.alignId] = true;
    }
}

// The last row's own lines, after its controls (Start or Delete resets a changed row: finishPage).
void emitTail() {
    if (!pg.tail) return;
    endAligned();
    skin::setRowChanged(false);
    skin::readRow(nullptr);
    if (mode != MODE_INDEX) {
        if (pg.tailNote != nullptr) overrideNote(pg.tailNote);
        if (pg.tailFlags & RESTART) hint("Takes effect the next time the game starts.");
        if ((pg.tailFlags & ENHANCED) && engineThis() != ENGINE_ENHANCED)
            hint("Only the Enhanced engine has this (System > Engine).");
    }
    pg.tail = false; // (these lines are the row's too: noteHint)
}

void lower(std::string& s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
}

// Every word of the query in the row's words (ASCII case ignored).
// names: the row's name, keys and group alone, not its description.
bool matchesQuery(const Entry* e, const char* label, bool names = false) {
    std::string words = std::string(tr(label)) + "\n" + label;
    if (e != nullptr) words += "\n" + (names ? std::string() : e->text) + "\n" + e->keys + "\n" + tr(e->group.c_str()) + "\n" + e->group;
    lower(words);
    std::string q = query;
    lower(q);
    size_t at = 0;
    while (at < q.size()) {
        while (at < q.size() && q[at] == ' ') at++;
        size_t end = q.find(' ', at);
        if (end == std::string::npos) end = q.size();
        if (end > at && words.find(q.substr(at, end - at)) == std::string::npos) return false;
        at = end;
    }
    return true;
}

const Entry* entryFor(int section, const std::string& submenu, const std::string& group, const char* label) {
    for (const Entry& e : entries) {
        if (e.section == section && e.submenu == submenu && e.label == label && e.group == group) return &e;
    }
    return nullptr;
}

// The Search page: the result's section (and submenu/group) above it, choosing it opens there.
void resultHeading(const char* label) {
    std::string heading = tr(sectionNames[pg.section]);
    if (!pg.submenuLabel.empty()) heading = heading + " > " + tr(pg.submenuLabel.c_str());
    if (!pg.group.empty() && pg.group != pg.submenuLabel) heading = heading + " > " + tr(pg.group.c_str());
    if (heading == pg.lastHeading) return;
    closeTable();
    pg.lastHeading = heading;
    // The spacing belongs to the heading. Keep the first boundary if a result's table is clipped.
    if (!rowsNow.empty() && rowsNow.back().endY == FLT_MAX) rowsNow.back().endY = ImGui::GetCursorScreenPos().y;
    ImGui::Dummy(ImVec2(0, 4 * scale()));
    markBlock();
    ImGui::PushID(heading.c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    if (skin::selectable(heading.c_str(), false)) {
        jump = {};
        jump.pending = true;
        jump.section = pg.section;
        jump.submenu = pg.submenu;
        jump.submenuLabel = pg.submenuLabel;
        jump.group = pg.group;
        jump.label = label;
        sfx::play(sfx::CHOOSE);
    }
    ImGui::PopStyleColor();
    ImGui::PopID();
    hint("Choose to open %s at this setting.", tr(sectionNames[pg.section]));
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

static bool simpleFilter;

void filterSimple(bool simple) { simpleFilter = simple; }

// The submenus that said SIMPLE (submenuKey), as their root rows were drawn: one open when
// Simple settings come on stays open only if it is one of them.
static std::set<std::string> simpleSubmenus;
static std::set<std::string> knownSubmenus; // every beginSubmenu()'s (a category is none of them)

// Simple settings show a row that says SIMPLE, or whose setting (its first key) the table marks.
static bool simpleRow(const char* keys, int flags) {
    if (flags & SIMPLE) return true;
    if (keys == nullptr) return false;
    const char* end = strchr(keys, ' ');
    const Spec* s = findSpec(keys, end ? (size_t)(end - keys) : std::string::npos);
    return s != nullptr && s->simple;
}

// Simple settings: the group's heading (a plain one: no collapsed groups there), drawn with the
// group's first shown row, so a group none of whose rows show leaves no heading behind.
static void pendingHeading() {
    if (!pg.headingPending) return;
    pg.headingPending = false;
    closeTable();
    ImGui::Dummy(ImVec2(0, (pg.tables > 0 || ImGui::GetCursorPosY() > 8 * scale()) ? 6 * scale() : 0));
    markGroupBlock();
    pg.markPending = true; // the heading shows with its first row
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    ImGui::SeparatorText(tr(pg.group.c_str()));
    ImGui::PopStyleColor();
}

void beginPage(const char* id, int section, bool stacked) {
    pg.active = true;
    pg.section = section;
    pg.stackedPage = stacked;
    pg.stacked = stacked || ImGui::GetContentRegionAvail().x < 244.0f * scale();
    pg.tableOpen = false;
    pg.tables = 0;
    pg.group.clear();
    pg.groupFlags = 0;
    pg.groupOpen = true;
    pg.markPending = false;
    pg.tail = false;
    pg.rowChanged = false;
    pg.aligned = false;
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
    pg.inActiveSubmenu = false;
    pg.activeSubmenuSimple = false;
    pg.headingPending = false;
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
    // The menu's submenu of this section is the category open.
    pg.activeCategory = pg.activeSubmenu;
    pg.activeSubmenu.clear();
}

bool inCategory(int section) {
    return categorySections.count(section) && inSubmenu(section);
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
                markRow({pg.section, "", c.id, "", ""});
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
    pg.changedInGroup = 0;
    pg.stacked = pg.stackedPage || (flags & STACKED) || ImGui::GetContentRegionAvail().x < 244.0f * scale();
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

float resetReserve() {
    return 0.0f; // no inline Reset any more (Start or Delete resets the cursor's row)
}

bool beginSubmenu(const char* id, const char* label, const char* summary, const char* about, int flags) {
    emitTail();
    if (!pg.active) return true;
    knownSubmenus.insert(submenuKey(pg.section, id));
    if (flags & SIMPLE) simpleSubmenus.insert(submenuKey(pg.section, id));
    if (simpleFilter && !(flags & SIMPLE)) return false;
    if (mode != MODE_NORMAL) {
        pg.submenu = id;
        pg.submenuLabel = label;
        pg.changedInSubmenu = 0;
        return true;
    }
    if (!pg.activeSubmenu.empty()) {
        if (pg.activeSubmenu != id) return false;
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
    int changedCount = submenuChangedCount[submenuKey(pg.section, id)];
    skin::pushOptionText(focused);
    ImGui::TextUnformatted(tr(label));
    skin::popOptionText();
    if (!pg.stacked) ImGui::TableSetColumnIndex(1);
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
    if (!pg.stacked) {
        float w = ImGui::CalcTextSize(right).x, avail = ImGui::GetContentRegionAvail().x;
        if (w < avail) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(avail - w));
    }
    ImGui::PushID(id);
    skin::pushOptionText(focused);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    if (ImGui::Selectable(right, false, 0, ImGui::CalcTextSize(right))) {
        sectionSubmenu[pg.section] = id;
        sectionSubmenuLabel[pg.section] = label;
        submenuEntered = true;
        sfx::play(sfx::CHOOSE);
    }
    ImGui::PopStyleColor(3);
    skin::popOptionText();
    ImGui::PopID();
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
    it->second.clear();
    sectionSubmenuLabel[section].clear();
    return true;
}

void clearSubmenu(int section) {
    sectionSubmenu.erase(section);
    sectionSubmenuLabel.erase(section);
    returnSubmenu.erase(section);
}

void openCategory(int section, const char* id) {
    sectionSubmenu[section] = id;
    sectionSubmenuLabel[section] = id;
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
           (wanted->label.empty() || (pg.submenu == wanted->submenu && wanted->label == label && wanted->keys == keys));
}

static bool rowWithHint(const char* label, const char* keys, int flags, const char* clippedHint) {
    emitTail();
    if (!pg.active) return true; // outside a page (no table): the caller lays it out
    if (simpleFilter && !simpleRow(keys, flags)) return false;
    if (mode == MODE_PREVIEW) {
        previewRow(keys);
        return false;
    }
    if (pg.categories && mode == MODE_NORMAL && !pg.cats.empty()) {
        Category& c = pg.cats.back();
        if (c.rows++ < 8) c.words += std::string(c.words.empty() ? "" : ", ") + tr(label);
        else if (c.rows == 9) c.words += ", ...";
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
        e.group = pg.group;
        e.label = label;
        e.keys = keyList;
        entries.push_back(e);
        // The table's description of the row's settings (each value's line too), as specRow writes
        // it: searchable even when this pass cannot open the row's table (the menu drawn transparent
        // as it fades in), and read from the table alone, so no row's body runs for it (xg-lnkr).
        for (const Spec* s : specs) {
            for (const char* text : s->about) noteHint(hintText(tr(text)).c_str());
            for (int i = 0; s->hints != nullptr && i < s->count; i++) noteHint(hintText(tr(s->hints[i])).c_str());
        }
        shown = true;
    } else if (mode == MODE_FILTER) {
        shown = (!changedOnly || isChanged) &&
                (query[0] == '\0' || matchesQuery(entryFor(pg.section, pg.submenu, pg.group, label), label));
        if (shown) {
            matches++;
#ifdef XG_UI_SEARCH_TEST
            searchTestMatches.push_back({true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label});
#endif
            if (!firstMatch.set) firstMatch = {true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label};
            if (!firstNameMatch.set && matchesQuery(entryFor(pg.section, pg.submenu, pg.group, label), label, true))
                firstNameMatch = {true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label};
            resultHeading(label);
        }
    } else {
        shown = pg.groupOpen || mode == MODE_READ; // (a Search result's group may be closed)
    }
    if (!shown) return false;
    pendingHeading();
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
    if (!pg.markPending) markBlock();
    pg.markPending = false;
    bool focused = false;
    if (!indexing()) {
        focused = (int)rowsNow.size() == currentRow;
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, specs});
        markRow({pg.section, pg.submenu, pg.group, label, keyList});
    }
    bool target = mode == MODE_NORMAL && jump.scroll && jump.section == pg.section && jump.submenu == pg.submenu &&
                  jump.label == label;
    if (target) {
        ImGui::SetScrollHereY(0.25f);
        jump.scroll = false;
    }
    if (!pg.stacked) ImGui::AlignTextToFramePadding();
    skin::pushOptionText(focused);
    ImGui::TextUnformatted(tr(label));
    skin::popOptionText();
    pg.aligned = false;
    pg.alignShift = 0.0f;
    if (!pg.stacked) {
        ImGui::TableSetColumnIndex(1);
        if (!indexing()) {
            // The value on the right: laid out from last frame's width back from the edge.
            // Pass the full column width to skin::valueWidth() so shifting never shrinks combos.
            pg.alignId = ImGui::GetID(label);
            float avail = ImGui::GetContentRegionAvail().x;
            pg.alignAvail = avail;
            skin::setRowAvail(avail);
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
        }
    }
    if (isChanged && mode != MODE_READ && pg.section >= 0) { // (the setup's pages reset nothing)
        // The description's first line: what it was, and how to get it back.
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
    if (target) ImGui::SetKeyboardFocusHere(); // the row's control gets the cursor
    pg.tail = true;
    pg.tailFlags = flags;
    pg.tailNote = nullptr;
    pg.rowChanged = isChanged;
    skin::setRowChanged(isChanged);
    if (mode == MODE_READ) {
        readRows.push_back({label, specs, isChanged, {}, ""});
        skin::readRow(&readRows.back().control);
    }
    pg.rowLabel = label;
    pg.rowSpecs = std::move(specs);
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

int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled) {
    int chosen = value;
    const char* preview = value >= 0 && value < count ? tr(names[value]) : tr("Custom");
    char hiddenId[128];
    const char* comboId = id;
    if (id != nullptr && id[0] != '#') {
        snprintf(hiddenId, sizeof hiddenId, "##%s", id);
        comboId = hiddenId;
    }
    ImGui::SetNextItemWidth(skin::valueWidth());
    if (skin::beginCombo(comboId, preview)) {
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
    for (const char* text : s->about) line(text);
    if (at >= 0 && s->hints != nullptr && !reading()) line(s->hints[at]); // (readHelp lists every value's)
    if (keyed) pg.tailNote = s->key.c_str();
    return true;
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
    // Simple settings: only inside a submenu that says SIMPLE (Button bindings' table).
    const bool simpleOk = !simpleFilter || (pg.inActiveSubmenu && pg.activeSubmenuSimple) ||
                          (pg.categories && (pg.groupFlags & SIMPLE_GROUP));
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
    if (!pg.active || !pg.tail) return; // (no row shown: the caller lays it out)
    endAligned(); // its lines (the tail's too) still the row's
    closeTable();
}

void noteHint(const char* text) {
    auto add = [text](std::string& words) {
        if (!words.empty()) words += "\n";
        words += text;
    };
    if (mode == MODE_INDEX && !entries.empty() && entries.back().section == pg.section) {
        // (not the table's lines again: noted as the row registered)
        if (entries.back().text.find(text) == std::string::npos) add(entries.back().text);
    } else if (mode == MODE_READ && pg.tail) {
        add(readRows.back().text);
    }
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
    if (currentRow >= 0 && !rowsNow[currentRow].plain) {
        // The cursor's pointer left of the row's label, not of its control.
        float y0 = rowsNow[currentRow].y;
        float y1 = currentRow + 1 < (int)rowsNow.size() ? rowsNow[currentRow + 1].y : y0 + skin::rowHeight();
        skin::pointerRow(ImGui::GetCurrentWindow(), rowsNow[currentRow].labelX, y0, std::min(y1, y0 + skin::rowHeight()));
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

bool takeJump(int* section) {
    if (!jump.pending) return false;
    jump.pending = false;
    jump.scroll = true;
    *section = jump.section;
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

void invalidateSearchIndex() { indexReady = false; }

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
        for (const ReadRow& r : readRows) page.lines.push_back({tr(r.label.c_str()), r.control.value, r.control.changed});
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
    if (s != nullptr) {
        std::string byDefault = s->words(true);
        if (!r.control.format.empty()) {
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
    // The box and the filter: rows of their own, before the results.
    if (searchFocus) {
        ImGui::SetKeyboardFocusHere();
        searchFocus = false;
    }
    markBlock();
    ImGui::SetNextItemWidth(-1);
    bool enter = ImGui::InputTextWithHint("##query", tr("Search the settings"), query, sizeof query,
                                          ImGuiInputTextFlags_EnterReturnsTrue);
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
    if (query[0] == '\0' && !changedOnly) {
        ImGui::Spacing();
        hint("Type in the box (a keyboard), or choose Only changed.");
        return;
    }
    // Build the index invisibly on first use and after a language or row key change.
    if (query[0] != '\0' && (!indexReady || indexLanguage != l10nLanguage())) {
        entries.clear();
        runUnseen(MODE_INDEX, [&] {
            for (int s = 0; s < sections; s++) drawPage(s);
        });
        indexReady = true;
        indexLanguage = l10nLanguage();
        fprintf(stderr, "ui: search index: %d rows\n", (int)entries.size());
    }
    matches = 0;
    firstMatch = {};
    firstNameMatch = {};
    mode = MODE_FILTER;
    for (int s = 0; s < sections; s++) {
        pg.lastHeading.clear();
        drawPage(s);
    }
    mode = MODE_NORMAL;
    pg.active = false;
    if (matches == 0) {
        ImGui::Spacing();
        markBlock();
        textLines(changedOnly && query[0] == '\0' ? "Every setting is at its default." : "No setting matches.");
    }
    if (enter && firstMatch.set) {
        const Target& to = firstNameMatch.set ? firstNameMatch : firstMatch; // a name before a description
        jump = {};
        jump.pending = true;
        jump.section = to.section;
        jump.submenu = to.submenu;
        jump.submenuLabel = to.submenuLabel;
        jump.group = to.group;
        jump.label = to.label;
        sfx::play(sfx::CHOOSE);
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
};

// ---- the built-in presets' values

// Faithful sets every setting another built-in preset sets (checked at compile time below), so
// choosing it after any of them leaves nothing of theirs (xg-89ft.28): what the game does as
// shipped (faithfulValues), and for the port's own settings, where the game as shipped has no
// value, the table's default (faithfulAtDefault).
//
// faithfulValues: each is the table's default too, except where a comment says why not.
constexpr PresetValue faithfulValues[] = {
    {"engine", ENGINE_ORIGINAL, nullptr}, // the default is the engine that runs
    {"aspect", 0, "4:3tv"},
    {"expanded_vertical", 0, nullptr},
    {"upscale", 1, nullptr},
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
    // The disc's movies: on by default, an installed pack's movies play instead (moviepack.c).
    {"movie_replacements", 0, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"matte", 0, nullptr},
    {"film_grain", 0, nullptr},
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
    {"first_person_look", 0, nullptr},
    {"binaural_headphones", 0, nullptr},
    {"japanese_battle_voices", 0, nullptr},
    {"japanese_cutscene_audio", 0, nullptr},
    {"cutscene_subtitles", 0, nullptr},
    {"cutscene_sound_captions", 0, nullptr},
    {"cutscene_lyrics", 0, nullptr},
    {"auto_run", 0, nullptr},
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
    {"enemy_info", 0, nullptr},
    {"battle_retry", 0, nullptr},
    {"cheat_invincible", 0, nullptr},
    {"cheat_infinite_ep", 0, nullptr},
    {"cheat_infinite_fuel", 0, nullptr},
    {"cheat_keep_items", 0, nullptr},
    {"cheat_one_hit_kills", 0, nullptr},
    {"text_speed", 1, nullptr},
    {"text_hold_fast", 0, nullptr},
    {"text_auto_advance", 0, nullptr},
};
// The port's own settings, with nothing of the game as shipped in them (the window, the menu,
// the host's sound and timing, input, the rewind buffer, the disc swap), and parts of what
// Faithful turns off (they act only above 1x or with subpixel vertices, with an effect, the
// Enhanced text, captions, Speedup, the 60 Hz fields or the free camera): the table's default.
constexpr const char* faithfulAtDefault[] = {
    "scale", "widefill", "hdr_paper_white", "vsync_wait", "display_lock", "display_lock_tolerance",
    "upscale_color", "upscale_large", "perspective_textures", "geometry_slivers", "geometry_seam_guard",
    "scene_msaa_exact",
    "depth_of_field_focus", "depth_of_field_dialogue", "lighting_firelight", "lighting_characters",
    "color_grade_area", "particle_size", "particles_footsteps", "text_smooth",
    "menu_scale", "menu_font_scale", "menu_dark", "menu_desc_autoscroll", "sprite_preload",
    "volume", "audio_latency", "audio_latency_max", "cutscene_caption_language", "cutscene_invented_language",
    "pad_background", "pad_stick_dpad", "pad_stick_deadzone",
    "mouse_game", "mouse_point", "mouse_target", "mouse_camera",
    "free_camera_wall_transparency", "first_person_navigation", "camera_invert_x", "camera_invert_y",
    "camera_turn_speed", "camera_tilt_speed", "camera_stick_deadzone", "vibration_strength",
    "field60slow", "interpolation_hz", "deus_camera_fix",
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
    {"upscale", HIRES_UPSCALE_FIT, nullptr},
    {"scene_msaa", 0, nullptr},
    {"texture_anisotropy", 3, nullptr},  // 8x filtering
    {"vsync_wait", 1, nullptr},
    {"display_lock", 1, nullptr},
    {"display_lock_tolerance", 20, nullptr},
    {"upscale_color", 1, nullptr},
    {"depth_of_field", 2, nullptr},
    {"depth_of_field_focus", 0, nullptr},
    {"depth_of_field_dialogue", 1, nullptr},
    {"tilt_shift", 2, nullptr},
    {"lighting", 2, nullptr},
    {"lighting_firelight", 1, nullptr},
    {"lighting_characters", 1, nullptr},
    {"glow", 2, nullptr},
    {"shadows", 2, nullptr},
    {"fog", 2, nullptr},
    {"color_grade", 2, nullptr},
    {"color_grade_area", 1, nullptr},
    {"particles", 1, nullptr},
    {"particle_size", 0, nullptr},
    {"sun_glare", 2, nullptr},
    {"particles_footsteps", 1, nullptr},
    {"vignette", 2, nullptr},
    {"contrast_keep", 3, nullptr},
    {"bokeh", 2, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 1, nullptr},
    {"light_shafts", 2, nullptr},
    {"cloud_shadows", 2, nullptr},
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
    {"present_movie_filter", 4, nullptr},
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
    {"pad_background", 0, nullptr},
    {"pad_stick_dpad", 1, nullptr},
    {"pad_stick_deadzone", 50, nullptr},
    {"mouse_game", 0, nullptr},
    {"mouse_point", 0, nullptr},
    {"mouse_target", 0, nullptr},
    {"mouse_camera", 0, nullptr},
    {"free_camera", 1, nullptr},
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
    {"dialogue_backlog", 0, nullptr},
    {"field60", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"interpolation", 1, nullptr},
    {"interpolation_hz", 60, nullptr},
    {"original_bug_fixes", 1, nullptr},
    {"deus_camera_fix", 1, nullptr},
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
    {"enemy_info", 1, nullptr},
    {"battle_retry", 1, nullptr},
    {"cheat_invincible", 0, nullptr},
    {"cheat_infinite_ep", 0, nullptr},
    {"cheat_infinite_fuel", 0, nullptr},
    {"cheat_keep_items", 0, nullptr},
    {"cheat_one_hit_kills", 0, nullptr},
    {"text_speed", 1, nullptr},
    {"text_hold_fast", 0, nullptr},
    {"text_auto_advance", 0, nullptr},
    {"rewind", 0, nullptr},  // off: capturing costs frame time
    {"rewind_seconds", 120, nullptr},
    {"rewind_interval", 2, nullptr},
    {"rewind_budget", 1024, nullptr},
    {"disc_swap", 1, nullptr},
    {"pause_minimized", 0, nullptr},
};
// Hard Mode: Hard difficulty, 26% encounter rate and 300% EXP, gold and deathblow learning.
constexpr PresetValue enhancedHard[] = {
    {"difficulty", 1, nullptr},        {"encounter_rate", 26, nullptr},
    {"exp_multiplier", 300, nullptr},  {"gold_multiplier", 300, nullptr},
    {"scripted_exp_multiplier", 300, nullptr}, {"scripted_gold_multiplier", 300, nullptr},
    {"deathblow_learning", 300, nullptr},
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
    {"field60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
    {"speedup", 1, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"matte", 0, nullptr},
    {"film_grain", 0, nullptr},
    {"particles", 0, nullptr},
};
constexpr PresetValue enhanced60Values[] = {
    {"engine", ENGINE_ENHANCED, nullptr},
    {"field60", 1, nullptr},
    {"field60slow", 1, nullptr},
    {"worldmap60", 1, nullptr},
    {"battle60", 1, nullptr},
};
constexpr PresetValue performanceValues[] = {
    {"upscale", 2, nullptr},
    {"upscale_large", 1, nullptr},
    {"upscale_cpu_effects", 0, nullptr},
    {"present_shader", 0, ""},
    {"interpolation_hz", 60, nullptr},
    {"vsync_wait", 0, nullptr},
    {"depth_of_field", 0, nullptr},
    {"tilt_shift", 0, nullptr},
    {"lighting", 0, nullptr},
    {"glow", 0, nullptr},
    {"shadows", 0, nullptr},
    {"cloud_shadows", 0, nullptr},
    {"light_shafts", 0, nullptr},
    {"sun_glare", 0, nullptr},
    {"fog", 0, nullptr},
    {"color_grade", 0, nullptr},
    {"vignette", 0, nullptr},
    {"contrast_keep", 0, nullptr},
    {"bokeh", 0, nullptr},
    {"metal_sheen", 0, nullptr},
    {"water_glints", 0, nullptr},
    {"matte", 0, nullptr},
    {"film_grain", 0, nullptr},
    {"particles", 0, nullptr},
};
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
// Metal sheen is the player's to turn on (its row in the menu): Enhanced sets it off, and no variant sets it.
static_assert(valueIn(enhancedValues, "metal_sheen") == 0 && !sets(enhancedHard, "metal_sheen") &&
                  !sets(enhancedUndub, "metal_sheen"),
              "the Enhanced presets leave metal sheen off");
// A new built-in preset's list joins the first check.
static_assert(faithfulCovers(enhancedValues) && faithfulCovers(crispValues) && faithfulCovers(enhanced60Values) &&
                  faithfulCovers(performanceValues) && faithfulCovers(streamingValues),
              "a built-in preset sets a setting Faithful does not: give Faithful its value as the game shipped "
              "(faithfulValues), or the table's default for a setting of the port's own (faithfulAtDefault)");
static_assert(changesOnly(enhancedHard, enhancedValues) && changesOnly(enhancedUndub, enhancedValues),
              "Hard Mode and Undub change only settings Enhanced sets");
static_assert(faithfulOnce() && once(enhancedValues) && once(enhancedHard) && once(enhancedUndub) &&
                  once(crispValues) && once(enhanced60Values) && once(performanceValues) && once(streamingValues),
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
                 faithful()});
    p.push_back({N_("Enhanced (Normal Mode)"),
                 N_("The Enhanced setup on Normal difficulty: 16:9 widescreen with expanded vertical framing, "
                    "resolution matched to the display, a CRT television's colours, original artwork, 60 Hz modes, "
                    "full HD-2D scene effects, free and first-person camera, Speedup, bug fixes, enemy info and battle retry, with "
                    "vanilla 100% encounter rate and rewards."),
                 enhanced(false, false)});
    p.push_back({N_("Enhanced (Hard Mode)"),
                 N_("The Enhanced setup on Hard difficulty: 16:9 widescreen with expanded vertical framing, "
                    "resolution matched to the display, a CRT television's colours, original artwork, 60 Hz modes, "
                    "full HD-2D scene effects, free and first-person camera, Speedup, bug fixes, enemy info and battle retry, with "
                    "Hard difficulty, 26% encounter rate and 300% EXP, gold and deathblow learning."),
                 enhanced(true, false)});
    p.push_back({N_("Enhanced (Normal Mode, Undub)"),
                 N_("Enhanced (Normal Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhanced(false, true), true});
    p.push_back({N_("Enhanced (Hard Mode, Undub)"),
                 N_("Enhanced (Hard Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhanced(true, true), true});
    p.push_back({N_("Crisp Widescreen"),
                 N_("Clean modern presentation without post-processing: the Enhanced engine, 16:9 widescreen with "
                    "expanded vertical framing, Auto resolution, Nearest filter, 60 Hz modes, Speedup, and all "
                    "HD-2D scene effects off."),
                 listOf(crispValues)});
    p.push_back({N_("Enhanced 60 Hz"),
                 N_("The Enhanced engine with every 60 Hz mode on: fields (with their 20 and 15 fps rooms), the "
                    "world map and battles."),
                 listOf(enhanced60Values)});
    p.push_back({N_("Performance"),
                 N_("For integrated GPUs and handhelds: 2x resolution, the large surfaces at half of it, no "
                    "high-resolution pause blur (a CPU effect), no shader, HD-2D effects off, motion shown at 60 Hz, "
                    "and the game thread sleeping between frames."),
                 listOf(performanceValues)});
    p.push_back({N_("Streaming"),
                 N_("More sound queued ahead (100 ms, growing up to 250 ms), so capture and streaming software "
                    "and busy machines do not make it crackle."),
                 listOf(streamingValues)});
    return p;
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
    return n;
}

// A preset's changes: each setting it sets that differs now.
struct Change {
    const Spec* spec;
    int value;
    std::string text;
};

std::vector<Change> changesOf(int preset) {
    std::vector<Change> out;
    auto consider = [&](const Spec* s, int value, const char* text) {
        if (s == nullptr || !s->tracked) return;
        if (s->text()) {
            const char* now = s->getText();
            if (strcmp(now ? now : "", text ? text : "") != 0) out.push_back({s, 0, text ? text : ""});
        } else if (s->value() != value) {
            out.push_back({s, value, ""});
        }
    };
    if (preset < (int)presets().size()) {
        for (const PresetValue& v : presets()[preset].values) consider(findSpec(v.key), v.value, v.text);
    } else {
        for (const auto& kv : mine()) {
            const Spec* s = findSpec(kv.first.c_str());
            if (s == nullptr || !s->mine) continue; // (a My setup saved before the setting left it)
            consider(s, atoi(kv.second.c_str()), kv.second.c_str());
        }
    }
    return out;
}

int asking = -1;   // the preset whose confirmation is open
bool askWanted;
bool missingJapaneseDisc[2];
bool resetAllWanted;
char presetMessage[200];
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
    const char* name = preset < (int)presets().size() ? presets()[preset].name : "mine";
    for (const Change& c : changes) {
        if (c.spec->text()) c.spec->setText(c.text.c_str());
        else c.spec->set(c.spec->arg, c.value);
        fprintf(stderr, "ui: preset %s: %s = %s\n", name, c.spec->key.c_str(),
                c.spec->text() ? c.text.c_str() : std::to_string(c.value).c_str());
    }
    settingsSave();
}

// "Reset all to defaults": every setting the table knows, a device's own too (HDR, MSAA, the
// touch pad: "Save my current setup" leaves those), each row that shows its own Reset. It leaves
// the window (Fullscreen, and its size: not tracked), the settings only their own rows reset
// (rowOnly: the game text's sources and their pictures, the update check, the Beetle PSX pack's
// order, Perfect Works), and the keys the table names without tracking them, whose rows have no
// Reset either (xg-89ft.29): the interface language, the disc, BIOS, text and movie source images,
// the packs' folders, the hotkeys, the version skipped, a shader preset's parameters, and the saves.
// Its row's description names them (resetAllRow).
int resetAllChanged() {
    int n = 0;
    for (const Spec& s : table()) {
        if (s.resetAll && s.isChanged()) n++;
    }
    return n;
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
int activeOf(int total, std::vector<int>& diffs) {
    int count = (int)presets().size();
    diffs.assign(total, 0);
    int active = -1;
    size_t activeNames = 0;
    for (int i = 0; i < total; i++) {
        diffs[i] = (int)changesOf(i).size();
        size_t names = i < count ? presets()[i].values.size() : mine().size();
        if (diffs[i] == 0 && (active < 0 || names > activeNames)) {
            active = i;
            activeNames = names;
        }
    }
    return active;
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

} // namespace

void presetRows(bool compact, const char* startingImage) {
    int count = (int)presets().size();
    bool haveMine = settingsGet(MINE_KEY) != nullptr && settingsGet(MINE_KEY)[0] != '\0';
    int total = count + (haveMine ? 1 : 0);
    auto presetName = [count](int i) { return i < count ? presets()[i].name : N_("My setup"); };
    std::vector<int> diffs;
    const int active = activeOf(total, diffs);
    if (compact && row("Preset", nullptr, SIMPLE)) {
        int current = active >= 0 ? active : total;
        const char* preview = current < total ? tr(presetName(current)) : tr("Current settings");
        if (skin::beginCombo("##preset", preview)) {
            for (int i = 0; i < total; i++) {
                ImGui::PushID(i);
                if (skin::comboItem(tr(presetName(i)), i == current)) askPreset(i);
                if (i == current) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        hint("Choose a preset to review its changes.");
    }
    for (int i = 0; !compact && i < total; i++) {
        const char* name = presetName(i);
        const char* about = i < count ? presets()[i].about
                                      : "Your saved setup (preset_mine): restores every setting as saved.";
        if (pg.active) {
            if (hiddenBySubmenu()) continue;
            if (mode == MODE_INDEX || mode == MODE_FILTER) {
                if (!row(name)) continue;
                hint("%s", tr(about));
                continue;
            }
            emitTail();
            closeTable();
            markBlock();
        }
        ImGui::PushID(i);
        bool chosen = ImGui::Selectable(tr(name), i == active, 0, ImGui::CalcTextSize(tr(name)));
        ImGui::PopID();
        if (chosen) askPreset(i);
        if (i == active) {
            ImGui::SameLine(0, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textGood);
            ImGui::TextUnformatted(tr("Active"));
            ImGui::PopStyleColor();
        } else {
            ImGui::SameLine(0, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            ImGui::Text(tr("(%d change%s)"), diffs[i], diffs[i] == 1 ? "" : "s");
            ImGui::PopStyleColor();
        }
        hint("%s", tr(about));
        hint("Shows every change before applying. Settings a preset does not name stay as they are.");
    }
    if (compact) {
        if (!simpleFilter && row("My setup")) {
            if (ImGui::Button(tr("Save preset"))) saveCurrentPreset();
            hint("Save your current settings as a preset.");
        }
    }
    if (presetMessage[0] != '\0' && (simpleFilter ? mode == MODE_NORMAL : plain())) {
        ImGui::PushStyleColor(ImGuiCol_Text, presetError ? skin::textError : skin::textGood);
        textLines(presetMessage);
        ImGui::PopStyleColor();
    }
    if (!compact && pg.active) {
        if (!hiddenBySubmenu() && mode == MODE_NORMAL) {
            emitTail();
            closeTable();
            markBlock();
            if (ImGui::Button(tr(haveMine ? "Save my current setup again" : "Save my current setup"))) saveCurrentPreset();
            hint("Keeps every setting the presets know as it is now (in settings.ini, preset_mine): the presets' list "
                 "then has My setup, to come back to it.");
        }
    } else if (!compact && row("My setup", MINE_KEY)) {
        if (ImGui::Button(tr(haveMine ? "Save my current setup again" : "Save my current setup"))) saveCurrentPreset();
        hint("Keeps every setting the presets know as it is now (in settings.ini, preset_mine): the presets' list "
             "then has My setup, to come back to it.");
    }
    if (indexing()) return;
    emitTail();
    closeTable();
    if (askWanted) {
        checkMissingJapaneseDiscs(asking, startingImage);
        ImGui::OpenPopup("##presetask");
        askWanted = false;
    }
    if (beginModal("##presetask")) {
        std::vector<Change> changes = changesOf(asking);
        const char* name = tr(asking >= 0 && asking < count ? presets()[asking].name : "My setup");
        char title[160];
        if (changes.empty()) {
            snprintf(title, sizeof title, tr("%s: every setting it names is already so."), name);
        } else {
            snprintf(title, sizeof title, tr("Apply %s? It changes:"), name);
        }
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
            textLines(tr("Add the disc images in Audio > Japanese audio to apply this preset."));
            ImGui::PopStyleColor();
        }
        bool scrolled = changes.size() > 10;
        if (scrolled) {
            float maxH = std::min(10.0f * skin::rowHeight(), ImGui::GetIO().DisplaySize.y * 0.45f);
            ImGui::BeginChild("##presetchanges", ImVec2(0, maxH), ImGuiChildFlags_None);
        }
        for (const Change& c : changes) {
            std::string to = c.spec->text() ? c.spec->showText(c.text.c_str()) : c.spec->show(c.value);
            char line[400];
            snprintf(line, sizeof line, "%s: %s -> %s%s", tr(c.spec->title != nullptr ? c.spec->title : c.spec->label),
                     c.spec->showNow().c_str(),
                     to.empty() ? tr("none") : to.c_str(), c.spec->key == "engine" ? tr(" (at the next launch)") : "");
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            textLines(line);
            ImGui::PopStyleColor();
        }
        if (scrolled) ImGui::EndChild();
        bool canApply = !changes.empty() && !missingDiscs;
        ImGui::BeginDisabled(!canApply);
        if (ImGui::Button(tr("Apply")) && canApply && !checkMissingJapaneseDiscs(asking, startingImage)) {
            applyChanges(asking, changes);
            bool engineChanged = false;
            for (const Change& c : changes) engineChanged |= c.spec->key == "engine";
            if (compact) {
                snprintf(presetMessage, sizeof presetMessage, tr("%s applied."), name);
            } else {
                snprintf(presetMessage, sizeof presetMessage,
                         tr(engineChanged ? "%s applied: %d settings changed. The engine changes at the next launch "
                                            "(System > Engine can restart now)."
                                          : "%s applied: %d settings changed."),
                         name, (int)changes.size());
            }
            presetError = false;
            sfx::play(sfx::CHOOSE);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            sfx::play(sfx::BACK);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

int resetAllCount() { return resetAllChanged(); }

const char* activePreset() {
    const int count = (int)presets().size();
    const char* saved = settingsGet(MINE_KEY);
    std::vector<int> diffs;
    const int active = activeOf(count + (saved != nullptr && saved[0] != '\0' ? 1 : 0), diffs);
    return active < 0 ? nullptr : active < count ? presets()[active].name : N_("My setup");
}

int resetAllToDefaults() {
    int n = 0;
    for (const Spec& s : table()) {
        if (s.resetAll && s.isChanged()) {
            fprintf(stderr, "ui: reset %s (%s -> %s)\n", s.key.c_str(), s.showNow().c_str(), s.showDefault().c_str());
            s.restore();
            n++;
        }
    }
    settingsSave();
    fprintf(stderr, "ui: reset all: %d settings\n", n);
    return n;
}

void resetAllRow() {
    int changedTotal = resetAllChanged();
    if (plain()) {
        markBlock();
        ImGui::BeginDisabled(changedTotal == 0);
        if (ImGui::Button(tr("Reset all to defaults"))) {
            resetAllWanted = true;
        }
        ImGui::EndDisabled();
        if (changedTotal > 0) {
            ImGui::SameLine(0, 10 * scale());
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            ImGui::Text(tr("(%d changed)"), changedTotal);
            ImGui::PopStyleColor();
        }
        hint("Restores every setting whose description says it is changed from the default, except Fullscreen, the "
             "game text's language and sources, the update check and the Perfect Works settings. Disc and BIOS "
             "images, pack folders and their order, the interface language and saves stay as they are.");
    }
    if (indexing()) return;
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
        if (ImGui::Button(tr("Reset all"))) {
            int n = resetAllToDefaults();
            snprintf(presetMessage, sizeof presetMessage, tr("Reset %d setting%s to defaults."), n, n == 1 ? "" : "s");
            presetError = false;
            sfx::play(sfx::CHOOSE);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            sfx::play(sfx::BACK);
            ImGui::CloseCurrentPopup();
        }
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

int saveMySetup() {
    int n = saveMine();
    fprintf(stderr, "ui: my setup saved (%d settings)\n", n);
    return n;
}

} // namespace opt
} // namespace menu
