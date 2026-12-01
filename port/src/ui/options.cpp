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

const char* const sceneMsaaNames[3] = {N_("Off"), "2x", "4x"};
const char* const anisotropyNames[4] = {N_("Off"), "2x", "4x", "8x"};
const int anisotropyLevels[4] = {0, 2, 4, 8};
const char* const sceneScaleNames[13] = {N_("Match Resolution"), "1x", "2x", "3x", "4x", "5x", "6x",
                                         "7x", "8x", "9x", "10x", "11x", "12x"};

namespace {

// ---- the settings the menu knows ------------------------------------------------------

// A setting: how to read it, change it (through its module, so it applies as
// the menu's own control would) and its default; its values' names for the
// presets' confirmation. Integer-valued (get/set/def, an argument for the
// ones that come in families: a texture kind, an enemy stat), or text-valued.
struct Spec {
    std::string key;
    const char* label = nullptr; // N_(): as a preset's confirmation lists it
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
    bool mine = true; // kept by "Save my current setup" (not a device's own)

    bool text() const { return getText != nullptr; }
    int value() const { return get ? get(arg) : 0; }
    int fallback() const { return def ? def(arg) : defValue; }
    bool isChanged() const {
        if (text()) {
            const char* v = getText();
            return strcmp(v ? v : "", defText) != 0;
        }
        return value() != fallback();
    }
    void restore() const {
        if (text()) setText(defText);
        else if (set) set(arg, fallback());
    }
    std::string show(int v) const {
        for (int i = 0; names != nullptr && i < count; i++) {
            if ((values ? values[i] : i) == v) return tr(names[i]);
        }
        char t[48];
        snprintf(t, sizeof t, "%d%s", v, unit);
        return t;
    }
    std::string showNow() const { return text() ? std::string(getText() ? getText() : "") : show(value()); }
    std::string showDefault() const { return text() ? std::string(defText) : show(fallback()); }
};

const char* const offOn[] = {N_("Off"), N_("On")};
const char* const appearanceNames[] = {N_("Original"), N_("Linear"),        N_("Edge"),   N_("Upscaled 2x"),
                                       N_("Upscaled 4x"), N_("Texture pack"), N_("Enhanced text"), N_("Cel 2x"),
                                       N_("Cel 4x"),   N_("Cel 8x")};
const char* const upscaleNames[] = {N_("Auto (from the window)"), N_("1x (PS1 resolution)"), "2x", "3x", "4x", "5x",
                                    "6x", "7x", "8x", "9x", "10x", "11x", "12x"};
const char* const filterNames[] = {N_("Nearest"), N_("Linear"), N_("Sharp"), N_("Bicubic"), N_("xBR (edges)")};
const char* const movieFilterNames[] = {N_("Same as the filter"), N_("Nearest"), N_("Linear"),
                                        N_("Sharp"), N_("Bicubic"), N_("xBR (edges)")};
const char* const colourNames[] = {N_("True colour"), N_("15-bit"), N_("15-bit fine"), N_("Raw 8-bit")};
const char* const rateNames[] = {N_("Native (59.8 Hz)"), N_("60 Hz"), N_("120 Hz"), N_("144 Hz"), N_("240 Hz")};
const int rateValues[] = {0, 60, 120, 144, 240};
const char* const speedNames[] = {NC_("speed", "Original"), "2x", "3x", "4x", "8x", N_("Instant")};
const int speedValues[] = {1, 2, 3, 4, 8, 0};
const char* const autoNames[] = {N_("Off"), "1 s", "2 s", "3 s", "5 s", "8 s"};
const int autoValues[] = {0, 1, 2, 3, 5, 8};
const char* const budgetNames[] = {"128 MB", "256 MB", "512 MB", "1 GB"};
const int budgetValues[] = {128, 256, 512, 1024};
const char* const gpuMbNames[] = {"256 MB", "512 MB", "1 GB", "2 GB", "4 GB"};
const int gpuMbValues[] = {256, 512, 1024, 2048, 4096};

// A yes/no or number key the module reads from settings.ini each time.
int keyInt(const char* key, int def) { return settingsInt(key, def); }
void keySet(const char* key, int v) {
    settingsSetInt(key, v);
    settingsSave();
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
    // Display
    addText("aspect", N_("Aspect"), [] { return presentAspectText(); }, [](const char* v) { presentSetAspectText(v); },
            "4:3tv");
    static const char* const framing[] = {N_("Original"), N_("Expanded")};
    add("expanded_vertical", N_("Vertical framing"), [](int) { return presentExpandedVertical(); },
        [](int, int v) { presentSetExpandedVertical(v); }, 0, framing);
    static const char* const scales[] = {N_("Fit"), N_("Integer"), N_("Stretch")};
    add("scale", N_("Scale"), [](int) { return presentScaleMode(); }, [](int, int v) { presentSetScale(v); }, 0, scales, 3);
    static const char* const fills[] = {N_("Bars"), N_("Zoom"), N_("Blur")};
    add("widefill", N_("Wide fill"), [](int) { return presentFillMode(); }, [](int, int v) { presentSetFill(v); }, 0,
        fills, 3);
    add("fullscreen", N_("Fullscreen"),
        [](int) { return presentWindow() != NULL && (SDL_GetWindowFlags(presentWindow()) & SDL_WINDOW_FULLSCREEN) ? 1 : 0; },
        [](int, int v) { presentSetFullscreen(v); }, PRESENT_FULLSCREEN_DEFAULT).mine = false;
    add("hdr_output", N_("HDR output"), [](int) { return gpuHdrRequested(); },
        [](int, int v) { gpuSetHdrRequested(v); }, 0).mine = false;
    add("hdr_paper_white", N_("HDR paper white"), [](int) { return gpuHdrPaperWhite(); },
        [](int, int v) { gpuSetHdrPaperWhite(v); }, GPU_HDR_PAPER_WHITE_DEFAULT).mine = false;
    add("hdr_highlights", N_("HDR highlight strength"), [](int) { return gpuHdrHighlightStrength(); },
        [](int, int v) { gpuSetHdrHighlightStrength(v); }, GPU_HDR_HIGHLIGHT_DEFAULT).mine = false;
    add("upscale", N_("Resolution"), [](int) { return hiresUpscale(); }, [](int, int v) { hiresSetUpscale(v); }, 1,
        upscaleNames, 13);
    add("scene_render_scale", N_("Scene render scale"), [](int) { return hiresSceneScale(); },
        [](int, int v) { hiresSetSceneScale(v); }, 0, sceneScaleNames, IM_COUNTOF(sceneScaleNames)).mine = false;
    add("scene_msaa", N_("Scene MSAA"), [](int) { return hiresSceneMsaa() / 2; },
        [](int, int v) { hiresSetSceneMsaa(v * 2); }, 0, sceneMsaaNames, IM_COUNTOF(sceneMsaaNames)).mine = false;
    add("texture_anisotropy", N_("Anisotropic filtering"), [](int) {
        auto at = std::find(std::begin(anisotropyLevels), std::end(anisotropyLevels), hiresAnisotropy());
        return (int)(at - std::begin(anisotropyLevels));
    }, [](int, int v) {
        if (v >= 0 && v < IM_COUNTOF(anisotropyLevels)) hiresSetAnisotropy(anisotropyLevels[v]);
    }, 0, anisotropyNames, IM_COUNTOF(anisotropyNames)).mine = false;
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
        [](int, int v) { gpuSetOrderingMode(v); }, GPU_ORDERING_AUTO, orderingNames, 3, orderingValues).mine = false;
    static const char* const waits[] = {N_("Sleep between frames"), N_("Spin (steady clock)")};
    add("vsync_wait", N_("VSync wait"), [](int) { return hwSpinWait(); }, [](int, int v) { hwSetSpinWait(v); }, 0,
        waits);
    add("display_lock", N_("Display lock"), [](int) { return keyInt("display_lock", 0) != 0 ? 1 : 0; },
        [](int, int v) { keySet("display_lock", v); }, 0);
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
        static const char* const names[] = {"0.01 Hz", "0.02 Hz", "0.05 Hz", "0.10 Hz", "0.15 Hz", "0.20 Hz", "0.24 Hz"};
        static const int values[] = {1, 2, 5, 10, 15, 20, 24};
        s.names = names;
        s.values = values;
        s.count = 7;
    }
    add("upscale_color", N_("Colour"), [](int) { return hiresColor(); }, [](int, int v) { hiresSetColor(v); }, 0,
        colourNames, 4);
    static const char* const dofLevels[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong")};
    add("depth_of_field", N_("Depth of field"), [](int) { return sceneDof(); }, [](int, int v) { sceneSetDof(v); }, 0,
        dofLevels, 4);
    static const char* const dofRanges[] = {N_("Narrow"), N_("Normal"), N_("Wide")};
    add("depth_of_field_focus", N_("Focus range"), [](int) { return sceneDofFocus(); },
        [](int, int v) { sceneSetDofFocus(v); }, 1, dofRanges, 3);
    add("depth_of_field_dialogue", N_("Dialogue focus"), [](int) { return sceneDofDialogue(); },
        [](int, int v) { sceneSetDofDialogue(v); }, 1, offOn, 2);
    add("tilt_shift", N_("Tilt-shift"), [](int) { return sceneTiltShift(); }, [](int, int v) { sceneSetTiltShift(v); }, 0,
        dofLevels, 4);
    add("lighting", N_("Lighting"), [](int) { return sceneLighting(); }, [](int, int v) { sceneSetLighting(v); }, 0,
        dofLevels, 4);
    add("lighting_firelight", N_("Firelight flicker"), [](int) { return sceneFirelight(); },
        [](int, int v) { sceneSetFirelight(v); }, 1, offOn, 2);
    add("lighting_characters", N_("Light on characters"), [](int) { return sceneLightCharacters(); },
        [](int, int v) { sceneSetLightCharacters(v); }, 1, offOn, 2);
    add("glow", N_("Glow"), [](int) { return sceneGlow(); }, [](int, int v) { sceneSetGlow(v); }, 0, dofLevels, 4);
    add("shadows", N_("Shadows"), [](int) { return sceneShadows(); }, [](int, int v) { sceneSetShadows(v); }, 0, dofLevels, 4);
    add("fog", N_("Fog"), [](int) { return sceneFog(); }, [](int, int v) { sceneSetFog(v); }, 0, dofLevels, 4);
    add("color_grade", N_("Colour grade"), [](int) { return sceneGrade(); }, [](int, int v) { sceneSetGrade(v); }, 0, dofLevels, 4);
    add("color_grade_area", N_("Adapt to the area"), [](int) { return sceneGradeArea(); },
        [](int, int v) { sceneSetGradeArea(v); }, 1, offOn, 2);
    add("particles", N_("Particles"), [](int) { return sceneParticles(); }, [](int, int v) { sceneSetParticles(v); }, 0,
        dofLevels, 4);
    static const char* const particleSizes[] = {N_("Small"), NC_("size", "Medium"), N_("Large")};
    add("particle_size", N_("Particle size"), [](int) { return sceneParticleSize(); },
        [](int, int v) { sceneSetParticleSize(v); }, 0, particleSizes, 3);
    add("sun_glare", N_("Sun glare"), [](int) { return sceneSunGlare(); }, [](int, int v) { sceneSetSunGlare(v); }, 0,
        dofLevels, 4);
    add("particles_footsteps", N_("Footstep dust"), [](int) { return sceneFootstepDust(); },
        [](int, int v) { sceneSetFootstepDust(v); }, 1, offOn, 2);
    add("vignette", N_("Vignette"), [](int) { return sceneVignette(); }, [](int, int v) { sceneSetVignette(v); }, 0,
        dofLevels, 4);
    add("contrast_keep", N_("Keep contrast"), [](int) { return sceneContrastKeep(); },
        [](int, int v) { sceneSetContrastKeep(v); }, 0, dofLevels, 4);
    add("matte", N_("Matte"), [](int) { return sceneMatte(); }, [](int, int v) { sceneSetMatte(v); }, 0, dofLevels, 4);
    add("film_grain", N_("Film grain"), [](int) { return sceneFilmGrain(); }, [](int, int v) { sceneSetFilmGrain(v); }, 0,
        dofLevels, 4);
    add("bokeh", N_("Bokeh"), [](int) { return sceneBokeh(); }, [](int, int v) { sceneSetBokeh(v); }, 0, dofLevels, 4);
    add("metal_sheen", N_("Metal sheen"), [](int) { return sceneMetalSheen(); }, [](int, int v) { sceneSetMetalSheen(v); }, 0, dofLevels, 4);
    add("water_glints", N_("Water glints"), [](int) { return sceneWaterGlints(); }, [](int, int v) { sceneSetWaterGlints(v); }, 0, dofLevels, 4);
    add("light_shafts", N_("Light shafts"), [](int) { return sceneLightShafts(); },
        [](int, int v) { sceneSetLightShafts(v); }, 0, dofLevels, 4);
    add("cloud_shadows", N_("Cloud shadows"), [](int) { return sceneCloudShadows(); },
        [](int, int v) { sceneSetCloudShadows(v); }, 0, dofLevels, 4);
    add("present_filter", N_("Filter"), [](int) { return presentFilter(); }, [](int, int v) { presentSetFilter(v); }, 0,
        filterNames, 5);
    add("present_movie_filter", N_("Movies"), [](int) { return presentMovieFilter() - PRESENT_FILTER_SAME; },
        [](int, int v) { presentSetMovieFilter(v + PRESENT_FILTER_SAME); }, 0, movieFilterNames, 6);
    add("upscale_cpu_effects", N_("High-resolution pause blur"), [](int) { return hiresCpuEffects(); },
        [](int, int v) { hiresSetCpuEffects(v); }, 0);
    add("upscale_large", N_("Half-resolution large surfaces"), [](int) {
        const char* value = settingsGet("upscale_large");
        return value != nullptr && strcmp(value, "half") == 0 ? 1 : 0;
    },
        [](int, int v) { hiresSetCoarseLarge(v); }, 0);
    add("geometry_precision", N_("Subpixel geometry"), [](int) { return hiresPrecision(); },
        [](int, int v) { hiresSetPrecision(v); }, 0)
        .def = [](int) { return hiresUpscale() != 1 ? 1 : 0; };
    add("perspective_textures", N_("Perspective textures"), [](int) { return hiresPerspective(); },
        [](int, int v) { hiresSetPerspective(v); }, 1);
    add("geometry_slivers", N_("Restore thin surfaces"), [](int) { return hiresSlivers(); },
        [](int, int v) { hiresSetSlivers(v); }, 0);
    add("geometry_seam_guard", N_("Close surface gaps"), [](int) { return hiresSeamGuard(); },
        [](int, int v) { hiresSetSeamGuard(v); }, 1);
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
            .arg = k.kind;
    }
    add("texture_filter_interface", N_("Interface art"), [](int) { return textureInterfaceFilter(); },
        [](int, int v) { textureSetInterfaceFilter(v); }, TEXTURE_FILTER_NEAREST, appearanceNames, TEXTURE_FILTER_COUNT);
    static const struct {
        const char* key;
        const char* label;
        int kind;
    } portraits[] = {{"texture_filter_portrait", N_("Dialogue portraits"), PC_TEX_PORTRAIT},
                     {"texture_filter_menu_portrait", N_("Menu portraits"), PC_TEX_MENU_PORTRAIT},
                     {"texture_filter_battle_portrait", N_("Battle portraits"), PC_TEX_BATTLE_PORTRAIT}};
    for (const auto& k : portraits) {
        add(k.key, k.label, [](int kind) { return textureFilter(kind); }, [](int kind, int v) { textureSetFilter(kind, v); },
            0, appearanceNames, 3)
            .arg = k.kind;
    }
    addText("portrait_set", N_("Dialogue portrait art"), [] { return portraitPackSelected(); },
            [](const char* v) { portraitPackSelect(v); }, "original");
    addText("menu_portrait_set", N_("Menu portrait art"), [] { return portraitMenuPackSelected(); },
            [](const char* v) { portraitMenuPackSelect(v); }, "original");
    addText("battle_portrait_set", N_("Battle portrait art"), [] { return portraitBattlePackSelected(); },
            [](const char* v) { portraitBattlePackSelect(v); }, "original");
    add("text_smooth", N_("Text edges"), [](int) { return textureGlyphSmooth() != 0 ? 1 : 0; },
        [](int, int v) { textureSetGlyphSmooth(v); }, 1);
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
            "");
    addText("present_movie_shader", N_("Movie shader"),
            [] {
                shaderChainEdit(1);
                int mode = shaderChainMovieMode();
                return mode == 2 ? shaderChainPath() : mode == 1 ? "none" : "same";
            },
            [](const char* v) {
                shaderChainEdit(1);
                shaderChainSetPath(v);
            },
            "same");
    // TV colour (gpu/tvcolor.h): Display > TV colour
    add("tv_color", N_("TV colour"), [](int) { return presentTvColorOn(); },
        [](int, int v) { presentSetTvColorOn(v); }, 0);
    add("tv_white", N_("White point"), [](int) { return presentTvWhite(); },
        [](int, int v) { presentSetTvWhite(v); }, 9300, nullptr)
        .unit = " K";
    static const char* const phosphorNames[] = {N_("CRT (SMPTE C)"), N_("The display's")};
    add("tv_phosphors", N_("Phosphors"), [](int) { return presentTvPhosphors(); },
        [](int, int v) { presentSetTvPhosphors(v); }, 0, phosphorNames, 2);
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
        [](int, int v) { skin::setScalePercent(v); }, skin::SCALE_DEFAULT, nullptr)
        .unit = "%";
    add("menu_font_scale", N_("Menu font size"), [](int) { return skin::fontScalePercent(); },
        [](int, int v) { skin::setFontScalePercent(v); }, skin::FONT_SCALE_DEFAULT, nullptr)
        .unit = "%";
    add("menu_dark", N_("Dark mode"), [](int) { return skin::darkWindows() ? 1 : 0; },
        [](int, int v) { skin::setDarkWindows(v != 0); }, 0);
    add("menu_desc_autoscroll", N_("Auto-scroll descriptions"), [](int) { return skin::descAutoScroll() ? 1 : 0; },
        [](int, int v) { skin::setDescAutoScroll(v != 0); }, 1);
    static const char* const reopenNames[] = {N_("On the section list"), N_("Where it was left")};
    add("menu_reopen", N_("Menu opens"), [](int) { return menuReopen() ? 1 : 0; },
        [](int, int v) { setMenuReopen(v != 0); }, 1, reopenNames, 2);
    add("menu_on_startup", N_("Show menu on startup"), [](int) { return settingsBool("menu_on_startup", 0) != 0 ? 1 : 0; },
        [](int, int v) {
            settingsDescribe("menu_on_startup",
                             "menu_on_startup: 1 opens the pre-game menu before the game starts (0, default: launch straight in)");
            keySet("menu_on_startup", v);
        },
        0);
    // Packs
    add("movie_replacements", N_("Pack movies"), [](int) { return moviePackEnabled(); },
        [](int, int v) { moviePackSetEnabled(v); }, 1);
    add("sprite_preload", N_("Sprite preload"),
        [](int) {
            const char* v = settingsGet("sprite_preload");
            return v != NULL && strcmp(v, "0") == 0 ? 0 : 1;
        },
        [](int, int v) {
            keySet("sprite_preload", v);
            texturePackReload(); // read again with the packs
        },
        1);
    add("texture_pack_gpu_mb", N_("Pack GPU memory"), [](int) { return keyInt("texture_pack_gpu_mb", 512); },
        [](int, int v) { keySet("texture_pack_gpu_mb", v); }, 512, gpuMbNames, 5, gpuMbValues)
        .mine = false;
    // Audio
    add("volume", N_("Volume"), [](int) { return keyInt("volume", 100); },
        [](int, int v) {
            settingsSetInt("volume", v);
            spuOutputApplySettings();
            settingsSave();
        },
        100, nullptr)
        .unit = "%";
    add("binaural_headphones", N_("Binaural (headphones)"), [](int) { return spuHeadphonesEnabled(); },
        [](int, int v) { spuHeadphonesSet(v); }, 0);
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
        [](int, int v) { regionalSetBattle(v); }, 0);
    add("japanese_cutscene_audio", N_("Cutscene audio"), [](int) { return regionalMovieEnabled(); },
        [](int, int v) { regionalSetMovie(v); }, 0);
    static const char* const subtitles[] = {N_("Off"), N_("US dialogue"), N_("Japanese translation"), N_("Text pack")};
    add("cutscene_subtitles", N_("Subtitles"), [](int) { return regionalSubtitlesEnabled(); },
        [](int, int v) { regionalSetSubtitles(v); }, 0, subtitles, 4);
    addText("cutscene_caption_language", N_("Caption language"), [] { return regionalCaptionLanguage(); },
            [](const char* v) { regionalSetCaptionLanguage(v); }, "auto");
    static const char* const soundCaptions[] = {N_("Off"), N_("Voices"), N_("All sounds")};
    add("cutscene_sound_captions", N_("Sound captions"), [](int) { return regionalSoundCaptions(); },
        [](int, int v) { regionalSetSoundCaptions(v); }, 0, soundCaptions, 3);
    static const char* const offOn[] = {N_("Off"), N_("On")};
    add("cutscene_lyrics", N_("Song lyrics"), [](int) { return regionalLyrics(); },
        [](int, int v) { regionalSetLyrics(v); }, 0, offOn, 2);
    static const char* const invented[] = {N_("Script spelling"), N_("As spoken")};
    add("cutscene_invented_language", N_("Invented language"), [](int) { return regionalInventedSpoken(); },
        [](int, int v) { regionalSetInventedSpoken(v); }, 0, invented, 2);
    // Controls
    add("jp_controls_us", N_("Japanese controls in the US version"), [](int) { return padRegionalControls(0); },
        [](int, int v) { padSetRegionalControls(0, v); }, 0);
    add("us_controls_jp", N_("US controls in the Japanese version"), [](int) { return padRegionalControls(1); },
        [](int, int v) { padSetRegionalControls(1, v); }, 0);
    add("auto_run", N_("Auto-run"), [](int) { return pcGameplayAutoRunSetting(); },
        [](int, int v) { pcGameplaySetAutoRun(v); }, 0);
    add("pad_background", N_("Controller works when the window is not focused"),
        [](int) { return padBackgroundInput(); }, [](int, int v) { padSetBackgroundInput(v); }, 0);
    add("pad_stick_dpad", N_("Left stick drives the D-pad"), [](int) { return padStickDpad(); },
        [](int, int v) { padSetStickDpad(v); }, 1);
    add("pad_stick_deadzone", N_("Stick dead zone"), [](int) { return padStickDeadzone(); },
        [](int, int v) { padSetStickDeadzone(v); }, 50, nullptr)
        .unit = "%";
    add("mouse_game", N_("Mouse in the game"), [](int) { return mouseGameEnabled(); },
        [](int, int v) { keySet("mouse_game", v); }, 0);
    add("mouse_point", N_("Click menu entries"), [](int) { return mousePointEnabled(); },
        [](int, int v) { keySet("mouse_point", v); }, 0);
    add("mouse_target", N_("Click battle targets"), [](int) { return mouseTargetEnabled(); },
        [](int, int v) { keySet("mouse_target", v); }, 0);
    add("mouse_camera", N_("Drag to turn the camera"), [](int) { return mouseCameraEnabled(); },
        [](int, int v) { keySet("mouse_camera", v); }, 0);
    add("menu_mouse", N_("Mouse in F1 menu"), [](int) { return skin::menuMouse() ? 1 : 0; },
        [](int, int v) { skin::setMenuMouse(v != 0); }, 0);
    add("menu_pointer", N_("Mouse pointer"), [](int) { return static_cast<int>(skin::menuPointer()); },
        [](int, int v) { skin::setMenuPointer(static_cast<skin::MenuPointer>(v)); },
        skin::MENU_POINTER_AUTO, skin::menuPointerNames, skin::MENU_POINTER_COUNT);
    static const char* const touchModes[] = {N_("Off"), N_("On"), N_("Automatic")};
    static const char* const touchLayouts[] = {N_("Buttons"), N_("Buttons and sticks")};
#ifdef __ANDROID__
    const int touchDefault = 2;
#else
    const int touchDefault = 0;
#endif
    // The touch pad is the device's: a setup saved on one is not another's.
    add("touch_pad", N_("Touch pad"), [](int) { return touchMode(); }, [](int, int v) { touchSetMode(v); },
        touchDefault, touchModes, 3)
        .mine = false;
    add("touch_pad_layout", N_("Touch pad layout"), [](int) { return touchLayout(); },
        [](int, int v) { touchSetLayout(v); }, 0, touchLayouts, 2)
        .mine = false;
    {
        Spec& s = add("touch_pad_opacity", N_("Touch pad opacity"), [](int) { return touchOpacityPercent(); },
                      [](int, int v) { touchSetOpacityPercent(v); }, 50, nullptr);
        s.unit = "%";
        s.mine = false;
    }
    {
        Spec& s = add("touch_pad_size", N_("Touch pad size"), [](int) { return touchSizePercent(); },
                      [](int, int v) { touchSetSizePercent(v); }, 100, nullptr);
        s.unit = "%";
        s.mine = false;
    }
    add("free_camera", N_("Free camera in fields"), [](int) { return pcFreeCameraEnabled(); },
        [](int, int v) { pcFreeCameraSet(v); }, 0);
    add("free_camera_wall_transparency", N_("Wall transparency"), [](int) { return pcFreeCameraWallTransparency(); },
        [](int, int v) { pcFreeCameraSetWallTransparency(v); }, 0);
    add("first_person_look", N_("First-person look"), [](int) { return pcFirstPersonEnabled(); },
        [](int, int v) { pcFirstPersonSet(v); }, 0);
    add("first_person_navigation", N_("First-person navigation"), [](int) { return pcFirstPersonNavigation(); },
        [](int, int v) { pcFirstPersonNavigationSet(v); }, 0);
    add("camera_invert_x", N_("Invert horizontal"), [](int) { return padCameraInvertX(); },
        [](int, int v) {
            padSetCameraInvertX(v);
            settingsSave();
        },
        0);
    add("camera_invert_y", N_("Invert vertical"), [](int) { return padCameraInvertY(); },
        [](int, int v) {
            padSetCameraInvertY(v);
            settingsSave();
        },
        0);
    add("camera_turn_speed", N_("Camera horizontal speed"), [](int) { return padCameraTurnSpeed(); },
        [](int, int v) {
            padSetCameraTurnSpeed(v);
            settingsSave();
        },
        100, nullptr)
        .unit = "%";
    add("camera_tilt_speed", N_("Camera vertical speed"), [](int) { return padCameraTiltSpeed(); },
        [](int, int v) {
            padSetCameraTiltSpeed(v);
            settingsSave();
        },
        100, nullptr)
        .unit = "%";
    add("camera_stick_deadzone", N_("Right stick dead zone"), [](int) { return padCameraDeadzone(); },
        [](int, int v) {
            padSetCameraDeadzone(v);
            settingsSave();
        },
        20, nullptr)
        .unit = "%";
    static const char* const vibration[] = {N_("Off"), N_("The game's"), NC_("vibration", "Enhanced")};
    add("vibration", N_("Vibration"), [](int) { return rumbleMode(); },
        [](int, int v) {
            rumbleSetMode(v);
            settingsSave();
        },
        RUMBLE_GAME, vibration, 3);
    add("vibration_strength", N_("Vibration strength"), [](int) { return rumbleStrength(); },
        [](int, int v) {
            rumbleSetStrength(v);
            settingsSave();
        },
        100, nullptr)
        .unit = "%";
    // Gameplay
    add("speedup", N_("Speedup"), [](int) { return speedupEnabled() != 0 ? 1 : 0; },
        [](int, int v) { speedupSetEnabled(v); }, 0);
    add("ps1_frame_rate", N_("PS1 frame rate"), [](int) { return ps1timeFrameRateOn() != 0 ? 1 : 0; },
        [](int, int v) { ps1timeSetFrameRate(v); }, 0);
    static const char* const battleSpeedNames[] = {N_("Off"), "1x", "2x", "4x"};
    static const int battleSpeedValues[] = {0, 1, 2, 4};
    add("battle_speed", N_("Battle speed"), [](int) { return battleSpeedChosen(); },
        [](int, int v) { battleSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues);
    add("field_speed", N_("Field speed"), [](int) { return fieldSpeedChosen(); },
        [](int, int v) { fieldSpeedSetChosen(v); }, 0, battleSpeedNames, 4, battleSpeedValues);
    add("speedup_transitions", N_("Speedup transitions"), [](int) { return transitionSpeedChosen() != 0 ? 1 : 0; },
        [](int, int v) { transitionSpeedSetChosen(v); }, 0);
    add("dialogue_backlog", N_("Dialogue backlog"), [](int) { return backlogChosen() != 0 ? 1 : 0; },
        [](int, int v) { backlogSetChosen(v); }, 0);
    add("field60", N_("60 Hz fields"), [](int) { return pcGameplayField60(); },
        [](int, int v) { pcGameplaySetField60(v); }, 0)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("worldmap60", N_("60 Hz world map"), [](int) { return pcGameplayWorldmap60(); },
        [](int, int v) { pcGameplaySetWorldmap60(v); }, 0)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("battle60", N_("60 Hz battles"), [](int) { return pcGameplayBattle60(); },
        [](int, int v) { pcGameplaySetBattle60(v); }, 0)
        .def = [](int) { return engineThis() == ENGINE_ENHANCED ? 1 : 0; };
    add("field60slow", N_("20 and 15 fps rooms"),
        [](int) { return pcGameplayField60SlowSetting(); },
        [](int, int v) { keySet("field60slow", v); }, 1);
    add("interpolation", N_("Motion smoothing"), [](int) { return interpolationSetting(); },
        [](int, int v) { interpolationSetEnabled(v); }, 1);
    add("interpolation_hz", N_("Motion display rate"), [](int) { return presentationRate(); },
        [](int, int v) { presentationSetRate(v); }, 60, rateNames, 5, rateValues);
    add("original_bug_fixes", N_("Original-game bug fixes"), [](int) { return pcGameplayOriginalBugFixes(); },
        [](int, int v) { pcGameplaySetOriginalBugFixes(v); }, 0);
    add("deus_camera_fix", N_("Boss camera fix"), [](int) { return pcGameplayDeusCameraFix(); },
        [](int, int v) { pcGameplaySetDeusCameraFix(v); }, 1);
    add("uninterrupted_combos", N_("Uninterrupted combos"), [](int) { return pcGameplayUninterruptedCombos(); },
        [](int, int v) { pcGameplaySetUninterruptedCombos(v); }, 0);
    add("disable_battle_flashes", N_("Disable battle flashes"), [](int) { return pcGameplayDisableBattleFlashes(); },
        [](int, int v) { pcGameplaySetDisableBattleFlashes(v); }, 0);
    static const char* const difficulty[] = {N_("Normal"), N_("Hard")};
    add("difficulty", N_("Difficulty"), [](int) { return pcGameplayHardMode(); },
        [](int, int v) { pcGameplaySetHardMode(v); }, 0, difficulty);
    static const char* const statNames[] = {N_("Enemy HP"),      N_("Enemy attack"),        N_("Enemy ether"),
                                            N_("Enemy defence"), N_("Enemy ether defence"), N_("Enemy agility")};
    for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT && stat < 6; stat++) {
        Spec& s = add(pcGameplayEnemyKey(stat), statNames[stat], [](int a) { return pcGameplayEnemyMultiplier(a); },
                      [](int a, int v) { pcGameplaySetEnemyMultiplier(a, v); }, 100, nullptr);
        s.arg = stat;
        s.unit = "%";
    }
    add("encounter_rate", N_("Random encounters"), [](int) { return pcGameplayEncounterRate(); },
        [](int, int v) { pcGameplaySetEncounterRate(v); }, 100, nullptr)
        .unit = "%";
    static const char* const rewardNames[] = {N_("Random EXP"), N_("Random gold"), N_("Scripted EXP"),
                                              N_("Scripted gold")};
    for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT && reward < 4; reward++) {
        Spec& s = add(pcGameplayRewardKey(reward), rewardNames[reward], [](int a) { return pcGameplayRewardMultiplier(a); },
                      [](int a, int v) { pcGameplaySetRewardMultiplier(a, v); }, 100, nullptr);
        s.arg = reward;
        s.unit = "%";
    }
    add("deathblow_learning", N_("Deathblow learning"), [](int) { return pcGameplayDeathblowLearning(); },
        [](int, int v) { pcGameplaySetDeathblowLearning(v); }, 100, nullptr)
        .unit = "%";
    static const char* const enemyInfo[] = {N_("Off"), N_("Always"), N_("HP once beaten")};
    add("enemy_info", N_("Enemy info"), [](int) { return pcGameplayEnemyInfoMode(); },
        [](int, int v) { pcGameplaySetEnemyInfoMode(v); }, 0, enemyInfo, 3);
    add("battle_retry", N_("Retry lost battles"), [](int) { return pcGameplayBattleRetry(); },
        [](int, int v) { pcGameplaySetBattleRetry(v); }, 0);
    add("text_speed", N_("Text speed"), [](int) { return pcGameplayTextSpeed(); },
        [](int, int v) { pcGameplaySetTextSpeed(v); }, 1, speedNames, 6, speedValues);
    add("text_hold_fast", N_("Hold to show text"), [](int) { return pcGameplayTextHold(); },
        [](int, int v) { pcGameplaySetTextHold(v); }, 0);
    add("text_auto_advance", N_("Auto-advance text"), [](int) { return pcGameplayTextAutoAdvance(); },
        [](int, int v) { pcGameplaySetTextAutoAdvance(v); }, 0, autoNames, 6, autoValues);
    // Saves
    add("state_buttons", N_("Save state buttons"), [](int) { return stateButtonsOn() != 0 ? 1 : 0; },
        [](int, int v) { stateButtonsSet(v); }, 0);
    add("rewind", N_("Rewind"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.on != 0 ? 1 : 0;
        },
        [](int, int v) { rewindSetOn(v); }, 0);
    static const char* const secondNames[] = {"10 s", "30 s", "60 s", "120 s"};
    static const int secondValues[] = {10, 30, 60, 120};
    add("rewind_seconds", N_("How far back"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.seconds;
        },
        [](int, int v) { rewindSetSeconds(v); }, 30, secondNames, 4, secondValues);
    static const char* const intervalNames[] = {"1", "2", "4"};
    static const int intervalValues[] = {1, 2, 4};
    add("rewind_interval", N_("Capture every N frames"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.interval;
        },
        [](int, int v) { rewindSetInterval(v); }, 2, intervalNames, 3, intervalValues);
    add("rewind_budget", N_("Rewind memory"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.budget;
        },
        [](int, int v) { rewindSetBudget(v); }, 256, budgetNames, 4, budgetValues);
    add("rewind_lanes", N_("Compare threads"),
        [](int) {
            RewindStats s;
            rewindStats(&s);
            return s.lanes;
        },
        [](int, int v) { rewindSetLanes(v); }, 4, intervalNames, 3, intervalValues)
        .mine = false;
    add("disc_swap", N_("Automatic disc swap"), [](int) { return cdSwapAutomatic(); },
        [](int, int v) { cdSwapSetAutomatic(v); }, 1);
    // System
    static const char* const engines[] = {N_("Original"), N_("Enhanced")};
    add("engine", N_("Engine"), [](int) { return engineSetting() >= 0 ? engineSetting() : engineThis(); },
        [](int, int v) { engineSetSetting(v); }, 0, engines)
        .def = [](int) { return engineThis(); };
    add("pause_minimized", N_("Pause when minimised"), [](int) { return settingsBool("pause_minimized", 0); },
        [](int, int v) { keySet("pause_minimized", v); }, 0);
    return t;
}

const Spec* findSpec(const char* key, size_t n = std::string::npos) {
    std::string k = n == std::string::npos ? std::string(key) : std::string(key, n);
    for (const Spec& s : table()) {
        if (s.key == k) return &s;
    }
    return nullptr;
}

// The known settings among a row's keys (separated by spaces).
std::vector<const Spec*> specsOf(const char* keys) {
    std::vector<const Spec*> out;
    for (const char* p = keys; p != nullptr && *p != '\0';) {
        while (*p == ' ') p++;
        const char* end = p;
        while (*end != '\0' && *end != ' ') end++;
        if (end > p) {
            const Spec* s = findSpec(p, (size_t)(end - p));
            if (s != nullptr) out.push_back(s);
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

enum Mode { MODE_NORMAL, MODE_FILTER, MODE_INDEX };
Mode mode = MODE_NORMAL;

struct Page {
    bool active;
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
    int changedInSubmenu;
    std::string lastHeading; // the Search page: the section and group shown last
} pg;

struct RowRecord {
    float y;
    float labelX; // where the label starts: the cursor's pointer goes left of it
    std::vector<const Spec*> specs;
    bool plain = false; // not a row: a plain() block's start (no label to point at)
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

char query[128];
bool changedOnly, searchFocus;
int matches;
struct Target {
    bool set;
    int section;
    std::string submenu, submenuLabel, group, label;
};
Target firstMatch;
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
    return mode == MODE_NORMAL && !pg.activeSubmenu.empty() && !pg.inActiveSubmenu;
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

// The last row's own lines, after its controls (Square or Delete resets a changed row: finishPage).
void emitTail() {
    if (!pg.tail) return;
    pg.tail = false;
    if (pg.aligned) {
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
    if (mode == MODE_INDEX) return;
    if (pg.tailFlags & RESTART) hint("Takes effect the next time the game starts.");
    if ((pg.tailFlags & ENHANCED) && engineThis() != ENGINE_ENHANCED)
        hint("Only the Enhanced engine has this (System > Engine).");
}

bool lower(std::string& s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return true;
}

// Every word of the query in the row's words (ASCII case ignored).
bool matchesQuery(const Entry* e, const char* label) {
    std::string words = std::string(tr(label)) + "\n" + label;
    if (e != nullptr) words += "\n" + e->text + "\n" + e->keys + "\n" + tr(e->group.c_str()) + "\n" + e->group;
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

} // namespace

// ---- options.h -------------------------------------------------------------------------

bool indexing() { return mode == MODE_INDEX; }
bool filtering() { return mode == MODE_FILTER; }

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
    pg.activeSubmenu = mode == MODE_NORMAL ? sectionSubmenu[section] : std::string();
    pg.inActiveSubmenu = false;
    pg.changedInSubmenu = 0;
    ImGui::PushID(id);
}

void endPage() {
    emitTail();
    closeTable();
    if (!pg.group.empty() && !hiddenBySubmenu()) groupChangedCount[groupKey(pg.section, pg.group)] = pg.changedInGroup;
    pg.active = false;
    ImGui::PopID();
}

void group(const char* heading, int flags) {
    emitTail();
    closeTable();
    if (!pg.group.empty() && !hiddenBySubmenu()) groupChangedCount[groupKey(pg.section, pg.group)] = pg.changedInGroup;
    pg.group = heading;
    pg.groupFlags = flags;
    pg.changedInGroup = 0;
    pg.stacked = pg.stackedPage || (flags & STACKED) || ImGui::GetContentRegionAvail().x < 244.0f * scale();
    std::string key = groupKey(pg.section, heading);
    if ((flags & COLLAPSED) && jump.scroll && jump.section == pg.section && jump.group == heading) {
        groupOpenState[key] = true; // a search result in it
    }
    pg.groupOpen = !(flags & COLLAPSED) || groupOpenState[key];
    pg.markPending = false;
    if (mode != MODE_NORMAL || heading[0] == '\0' || hiddenBySubmenu()) return;
    ImGui::Dummy(ImVec2(0, (pg.tables > 0 || ImGui::GetCursorPosY() > 8 * scale()) ? 6 * scale() : 0));
    if (flags & COLLAPSED) {
        // A line the cursor can choose: "+ Advanced (2 changed)".
        markBlock();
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
        markBlock();
        pg.markPending = true; // the heading shows with its first row
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        ImGui::SeparatorText(tr(heading));
        ImGui::PopStyleColor();
    }
}

float resetReserve() {
    return 0.0f; // no inline Reset any more (Square or Delete resets the cursor's row)
}

bool beginSubmenu(const char* id, const char* label, const char* summary, const char* about) {
    emitTail();
    if (!pg.active) return true;
    if (mode == MODE_INDEX || mode == MODE_FILTER) {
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
        pg.changedInSubmenu = 0;
        return true;
    }
    // Root view: a single 1-line clickable submenu row in the table.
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

bool takeSubmenuEnter() {
    if (!submenuEntered) return false;
    submenuEntered = false;
    return true;
}

bool row(const char* label, const char* keys, int flags) {
    emitTail();
    if (!pg.active) return true; // outside a page (no table): the caller lays it out
    if (hiddenBySubmenu()) return false;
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
        e.keys = keys != nullptr ? keys : "";
        entries.push_back(e);
        shown = true;
    } else if (mode == MODE_FILTER) {
        shown = (!changedOnly || isChanged) &&
                (query[0] == '\0' || matchesQuery(entryFor(pg.section, pg.submenu, pg.group, label), label));
        if (shown) {
            matches++;
            if (!firstMatch.set) firstMatch = {true, pg.section, pg.submenu, pg.submenuLabel, pg.group, label};
            resultHeading(label);
        }
    } else {
        shown = pg.groupOpen;
    }
    if (!shown) return false;
    openTable();
    if (!pg.tableOpen) return false;
    // One clean line per option (scaled to menu_font_scale).
    if (ImGui::TableGetRowIndex() >= 0) ImGui::Dummy(ImVec2(0, 0));
    ImGui::TableNextRow(0, skin::rowHeight());
    ImGui::TableSetColumnIndex(0);
    if (!pg.markPending) markBlock();
    pg.markPending = false;
    bool focused = false;
    if (mode != MODE_INDEX) {
        focused = (int)rowsNow.size() == currentRow;
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, specs});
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
        if (mode != MODE_INDEX) {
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
    if (isChanged) {
        // The description's first line: what it was, and how to get it back.
        std::string defaults;
        for (const Spec* s : specs) {
            if (!s->isChanged()) continue;
            if (!defaults.empty()) defaults += ", ";
            std::string d = s->showDefault();
            defaults += d.empty() ? std::string(tr("none")) : d;
        }
        hint("Changed from the default (%s): %s resets it.", defaults.c_str(), resetKeysText());
    }
    if (target) ImGui::SetKeyboardFocusHere(); // the row's control gets the cursor
    pg.tail = true;
    pg.tailFlags = flags;
    pg.rowChanged = isChanged;
    pg.rowLabel = label;
    pg.rowSpecs = std::move(specs);
    return true;
}

bool plain() {
    emitTail();
    closeTable();
    bool shown = mode == MODE_NORMAL && !hiddenBySubmenu() && pg.groupOpen;
    if (shown) {
        // The cursor in it is on no setting's row: the row above is not the one it highlights or resets.
        rowsNow.push_back({ImGui::GetCursorScreenPos().y, ImGui::GetCursorScreenPos().x, {}, true});
    }
    return shown;
}

void noteHint(const char* text) {
    if (mode == MODE_INDEX && !entries.empty() && entries.back().section == pg.section) {
        if (!entries.back().text.empty()) entries.back().text += "\n";
        entries.back().text += text;
    }
}

bool cursorRowChanged() {
    return currentChanged;
}

bool finishPage(float cursorY, bool resetWanted) {
    bool done = false;
    currentRow = -1;
    for (int i = 0; cursorY != -FLT_MAX && i < (int)rowsNow.size() && rowsNow[i].y <= cursorY; i++) currentRow = i;
    currentChanged = currentRow >= 0 && anyChanged(rowsNow[currentRow].specs);
    if (currentRow >= 0 && !rowsNow[currentRow].plain) {
        // The cursor's pointer left of the row's label, not of its control.
        float y0 = rowsNow[currentRow].y;
        float y1 = currentRow + 1 < (int)rowsNow.size() ? rowsNow[currentRow + 1].y : y0 + skin::rowHeight();
        skin::pointerRow(ImGui::GetCurrentWindow(), rowsNow[currentRow].labelX, y0, std::min(y1, y0 + skin::rowHeight()));
    }
    if (resetWanted && cursorY != -FLT_MAX) {
        const RowRecord* on = nullptr;
        for (const RowRecord& r : rowsNow) {
            if (r.y > cursorY) break;
            on = &r;
        }
        if (on != nullptr && anyChanged(on->specs)) {
            restoreAll(on->specs);
            sfx::play(sfx::CHOOSE);
            done = true;
        } else if (on != nullptr) {
            sfx::play(sfx::BUZZ); // nothing to reset there
        }
    }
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
    } else {
        sectionSubmenu.erase(jump.section);
        sectionSubmenuLabel.erase(jump.section);
    }
    return true;
}

void focusSearch() { searchFocus = true; }

void opened(bool keepSubmenus) {
    indexReady = false;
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
    // The index of every row's words, made invisibly (once per opening, and
    // again when the language changes).
    if (query[0] != '\0' && (!indexReady || indexLanguage != l10nLanguage())) {
        float width = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextWindowPos(ImVec2(-30000.0f, -30000.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(width, 60000.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
        ImGui::Begin("##settings index", nullptr,
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
        entries.clear();
        mode = MODE_INDEX;
        for (int s = 0; s < sections; s++) drawPage(s);
        mode = MODE_NORMAL;
        pg.active = false;
        ImGui::End();
        ImGui::PopStyleVar();
        indexReady = true;
        indexLanguage = l10nLanguage();
        fprintf(stderr, "ui: search index: %d rows\n", (int)entries.size());
    }
    matches = 0;
    firstMatch = {};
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
        jump = {};
        jump.pending = true;
        jump.section = firstMatch.section;
        jump.submenu = firstMatch.submenu;
        jump.submenuLabel = firstMatch.submenuLabel;
        jump.group = firstMatch.group;
        jump.label = firstMatch.label;
        sfx::play(sfx::CHOOSE);
    }
}

// ---- presets ---------------------------------------------------------------------------

namespace {

struct PresetValue {
    const char* key;
    int value;
    const char* text; // text-valued settings
};

struct Preset {
    const char* name;  // N_()
    const char* about; // N_()
    std::vector<PresetValue> values;
    bool requiresJapaneseDiscs = false;
};

const std::vector<Preset>& presets() {
    static std::vector<Preset> p;
    if (!p.empty()) return p;
    p.push_back({N_("Faithful"),
                 N_("The game as the PlayStation showed it: the Original engine, 1x resolution, 4:3 TV in its "
                    "original framing, a CRT television's colours, original textures, sprites, HUD, text and "
                    "portraits (no packs or redraws), "
                    "no shader, no HD-2D effects, no motion smoothing, no free camera and no Speedup."),
                 {{"engine", ENGINE_ORIGINAL, nullptr},
                  {"aspect", 0, "4:3tv"},
                  {"expanded_vertical", 0, nullptr},
                  {"upscale", 1, nullptr},
                  {"present_filter", 0, nullptr},
                  {"texture_style_3d", 0, nullptr},
                  {"texture_style_sprite", 0, nullptr},
                  {"texture_style_hud", 0, nullptr},
                  {"texture_style_battle_hud", 0, nullptr},
                  {"texture_style_text", 0, nullptr},
                  {"texture_style_icon", 0, nullptr},
                  {"texture_filter_portrait", 0, nullptr},
                  {"texture_filter_menu_portrait", 0, nullptr},
                  {"texture_filter_battle_portrait", 0, nullptr},
                  {"portrait_set", 0, "original"},
                  {"menu_portrait_set", 0, "original"},
                  {"battle_portrait_set", 0, "original"},
                  {"movie_replacements", 0, nullptr},
                  {"present_shader", 0, ""},
                  {"tv_color", 1, nullptr}, // a CRT set's colours: Japanese television's 9300 K white
                  {"tv_white", 9300, nullptr},
                  {"tv_phosphors", 0, nullptr},
                  {"tv_tint", 0, nullptr},
                  {"tv_saturation", 100, nullptr},
                  {"tv_red", 100, nullptr},
                  {"tv_green", 100, nullptr},
                  {"tv_blue", 100, nullptr},
                  {"interpolation", 0, nullptr},
                  {"speedup", 0, nullptr},
                  {"free_camera", 0, nullptr},
                  {"first_person_look", 0, nullptr},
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
                  {"particles", 0, nullptr}}});
    auto enhancedValues = [](bool hard, bool undub) -> std::vector<PresetValue> {
        int reward = hard ? 300 : 100;
        return {{"engine", ENGINE_ENHANCED, nullptr},
                {"aspect", 0, "16:9"},
                {"expanded_vertical", 1, nullptr},
                {"scale", 0, nullptr},
                {"widefill", 1, nullptr},
                {"hdr_output", 1, nullptr},
                {"hdr_paper_white", 168, nullptr},
                {"upscale", 9, nullptr},
                {"scene_msaa", 2, nullptr},          // 4x samples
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
                {"tv_color", 0, nullptr},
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
                {"japanese_battle_voices", undub ? 1 : 0, nullptr},
                {"japanese_cutscene_audio", undub ? 1 : 0, nullptr},
                {"cutscene_subtitles", undub ? 2 : 0, nullptr},
                {"cutscene_caption_language", 0, "auto"}, // the Japanese translation track in the interface's language
                {"cutscene_sound_captions", 0, nullptr},
                {"cutscene_lyrics", 0, nullptr},
                {"cutscene_invented_language", 0, nullptr},
                {"jp_controls_us", 1, nullptr},
                {"us_controls_jp", 0, nullptr},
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
                {"difficulty", hard ? 1 : 0, nullptr},
                {"enemy_hp", 100, nullptr},
                {"enemy_attack", 100, nullptr},
                {"enemy_ether", 100, nullptr},
                {"enemy_defence", 100, nullptr},
                {"enemy_ether_defence", 100, nullptr},
                {"enemy_agility", 100, nullptr},
                {"encounter_rate", hard ? 26 : 100, nullptr},
                {"exp_multiplier", reward, nullptr},
                {"gold_multiplier", reward, nullptr},
                {"scripted_exp_multiplier", reward, nullptr},
                {"scripted_gold_multiplier", reward, nullptr},
                {"deathblow_learning", reward, nullptr},
                {"enemy_info", 1, nullptr},
                {"battle_retry", 1, nullptr},
                {"text_speed", 1, nullptr},
                {"text_hold_fast", 0, nullptr},
                {"text_auto_advance", 0, nullptr},
                {"rewind", 0, nullptr},  // off: capturing costs frame time
                {"rewind_seconds", 120, nullptr},
                {"rewind_interval", 2, nullptr},
                {"rewind_budget", 1024, nullptr},
                {"disc_swap", 1, nullptr},
                {"pause_minimized", 0, nullptr}};
    };
    p.push_back({N_("Enhanced (Normal Mode)"),
                 N_("The Enhanced setup on Normal difficulty: 16:9 widescreen with expanded vertical framing, "
                    "9x resolution, original artwork, 60 Hz modes, full HD-2D scene "
                    "effects, free and first-person camera, Speedup, bug fixes, enemy info and battle retry, with "
                    "vanilla 100% encounter rate and rewards."),
                 enhancedValues(false, false)});
    p.push_back({N_("Enhanced (Hard Mode)"),
                 N_("The Enhanced setup on Hard difficulty: 16:9 widescreen with expanded vertical framing, "
                    "9x resolution, original artwork, 60 Hz modes, full HD-2D scene "
                    "effects, free and first-person camera, Speedup, bug fixes, enemy info and battle retry, with "
                    "Hard difficulty, 26% encounter rate and 300% EXP, gold and deathblow learning."),
                 enhancedValues(true, false)});
    p.push_back({N_("Enhanced (Normal Mode, Undub)"),
                 N_("Enhanced (Normal Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhancedValues(false, true), true});
    p.push_back({N_("Enhanced (Hard Mode, Undub)"),
                 N_("Enhanced (Hard Mode) with Japanese battle voices, Japanese cutscene audio and "
                    "Japanese-translation subtitles."),
                 enhancedValues(true, true), true});
    p.push_back({N_("Crisp Widescreen"),
                 N_("Clean modern presentation without post-processing: the Enhanced engine, 16:9 widescreen with "
                    "expanded vertical framing, Auto resolution, Nearest filter, 60 Hz modes, Speedup, and all "
                    "HD-2D scene effects off."),
                 {{"engine", ENGINE_ENHANCED, nullptr},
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
                  {"particles", 0, nullptr}}});
    p.push_back({N_("Enhanced 60 Hz"),
                 N_("The Enhanced engine with every 60 Hz mode on: fields (with their 20 and 15 fps rooms), the "
                    "world map and battles."),
                 {{"engine", ENGINE_ENHANCED, nullptr},
                  {"field60", 1, nullptr},
                  {"field60slow", 1, nullptr},
                  {"worldmap60", 1, nullptr},
                  {"battle60", 1, nullptr}}});
    p.push_back({N_("Performance"),
                 N_("For integrated GPUs and handhelds: 2x resolution, the large surfaces at half of it, no "
                    "high-resolution pause blur (a CPU effect), no shader, HD-2D effects off, motion shown at 60 Hz, "
                    "and the game thread sleeping between frames."),
                 {{"upscale", 2, nullptr},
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
                  {"particles", 0, nullptr}}});
    p.push_back({N_("Streaming"),
                 N_("More sound queued ahead (100 ms, growing up to 250 ms), so capture and streaming software "
                    "and busy machines do not make it crackle."),
                 {{"audio_latency", 100, nullptr}, {"audio_latency_max", 250, nullptr}}});
    return p;
}

// "Save my current setup": every known setting's value, key=value;... in settings.ini.
const char* const MINE_KEY = "preset_mine";

std::vector<std::pair<std::string, std::string>> mine() {
    std::vector<std::pair<std::string, std::string>> out;
    const char* v = settingsGet(MINE_KEY);
    if (v == nullptr) return out;
    std::string all = v;
    size_t at = 0;
    while (at < all.size()) {
        size_t end = all.find(';', at);
        if (end == std::string::npos) end = all.size();
        std::string item = all.substr(at, end - at);
        size_t eq = item.find('=');
        if (eq != std::string::npos) out.push_back({item.substr(0, eq), item.substr(eq + 1)});
        at = end + 1;
    }
    return out;
}

int saveMine() {
    std::string all;
    int n = 0;
    for (const Spec& s : table()) {
        if (!s.mine) continue;
        std::string v;
        if (s.text()) {
            v = s.getText() ? s.getText() : "";
            if (v.find(';') != std::string::npos) continue;
        } else {
            v = std::to_string(s.value());
        }
        if (!all.empty()) all += ";";
        all += s.key + "=" + v;
        n++;
    }
    settingsDescribe(MINE_KEY, "preset_mine: F1 > Presets' My setup: key=value;... of the settings it sets");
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
        if (s == nullptr) return;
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
            if (s == nullptr) continue;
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

bool checkMissingJapaneseDiscs(const char* startingImage) {
    const auto& builtIn = presets();
    bool required = asking >= 0 && asking < (int)builtIn.size() && builtIn[asking].requiresJapaneseDiscs;
    for (int disc = 1; disc <= 2; disc++) {
        missingJapaneseDisc[disc - 1] = required && !regionalSourceFoundBeside(disc, startingImage);
    }
    return missingJapaneseDisc[0] || missingJapaneseDisc[1];
}

void saveCurrentPreset() {
    int n = saveMine();
    snprintf(presetMessage, sizeof presetMessage, tr("My setup saved: %d settings."), n);
    presetError = false;
    fprintf(stderr, "ui: my setup saved (%d settings)\n", n);
    sfx::play(sfx::CHOOSE);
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
    // One preset is the active one: of those whose every setting holds now, the one that names
    // the most. A preset that names a few of them (Enhanced 60 Hz inside an Enhanced setup)
    // holds too; it shows its change count, 0, instead of a second Active.
    std::vector<int> diffs(total);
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
    if (compact && row("Preset")) {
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
        if (row("My setup")) {
            if (ImGui::Button(tr("Save preset"))) saveCurrentPreset();
            hint("Save your current settings as a preset.");
        }
    }
    if (presetMessage[0] != '\0' && plain()) {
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
        checkMissingJapaneseDiscs(startingImage);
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
            std::string to = c.spec->text() ? c.text : c.spec->show(c.value);
            char line[400];
            snprintf(line, sizeof line, "%s: %s -> %s%s", tr(c.spec->label), c.spec->showNow().c_str(),
                     to.empty() ? tr("none") : to.c_str(), c.spec->key == "engine" ? tr(" (at the next launch)") : "");
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
            textLines(line);
            ImGui::PopStyleColor();
        }
        if (scrolled) ImGui::EndChild();
        bool canApply = !changes.empty() && !missingDiscs;
        ImGui::BeginDisabled(!canApply);
        if (ImGui::Button(tr("Apply")) && canApply && !checkMissingJapaneseDiscs(startingImage)) {
            for (const Change& c : changes) {
                if (c.spec->text()) c.spec->setText(c.text.c_str());
                else c.spec->set(c.spec->arg, c.value);
                fprintf(stderr, "ui: preset %s: %s = %s\n", asking < count ? presets()[asking].name : "mine",
                        c.spec->key.c_str(), c.spec->text() ? c.text.c_str() : std::to_string(c.value).c_str());
            }
            settingsSave();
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

void resetAllRow() {
    int changedTotal = 0;
    for (const Spec& s : table()) {
        if (s.mine && s.isChanged()) changedTotal++;
    }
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
        hint("Restores every port setting to its default value (disc paths, BIOS and saves stay untouched).");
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
            int n = 0;
            for (const Spec& s : table()) {
                if (s.mine && s.isChanged()) {
                    s.restore();
                    n++;
                }
            }
            settingsSave();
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

} // namespace opt
} // namespace menu
