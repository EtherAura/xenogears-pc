// Photo mode's Look: ready-made looks, and the picture effects, the filter,
// TV colour and the shader preset one by one, for one photo. Nothing is saved.
#include "all_effects.h"
#include "l10n.h"
#include "photo_panel.h"
#include "sfx.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

extern "C" {
#include "gpu/gpu.h"
#include "gpu/shaderchain.h"
#include "system/engine.h"
}

namespace {
constexpr const char* effects[] = {
    "depth_of_field", "tilt_shift", "bokeh", "lighting", "glow", "lamp_halos", "shadows", "lamp_shadows",
    "cloud_shadows", "leaf_shadows", "light_shafts", "sun_glare", "fog", "color_grade", "vignette", "contrast_keep",
    "true_blacks", "matte_environments", "matte_characters", "film_grain_environments", "film_grain_characters",
    "metal_sheen", "water_glints", "reflections", "particles"};

// Ready-made looks. The effects that one doesn't name are off.
struct Ready {
    const char* name;
    struct {
        const char* key;
        int level;
    } levels[14];
};
constexpr Ready looks[] = {
    {N_("Without effects"), {}},
    {N_("Soft background"),
     {{"depth_of_field", 3}, {"bokeh", 3}, {"lighting", 1}, {"glow", 1}, {"shadows", 1}, {"contrast_keep", 2}}},
    {N_("Miniature"),
     {{"depth_of_field", 3}, {"tilt_shift", 3}, {"bokeh", 1}, {"lighting", 2}, {"shadows", 2}, {"color_grade", 3},
      {"contrast_keep", 2}}},
    {N_("Light and shadow"),
     {{"lighting", 3}, {"glow", 3}, {"lamp_halos", 3}, {"shadows", 3}, {"lamp_shadows", 2}, {"light_shafts", 3},
      {"sun_glare", 3}, {"fog", 2}, {"color_grade", 2}, {"vignette", 1}, {"water_glints", 2}, {"particles", 2}}},
    {N_("Film"),
     {{"matte_environments", 3}, {"matte_characters", 2}, {"film_grain_environments", 3}, {"film_grain_characters", 2},
      {"true_blacks", 1}, {"vignette", 3}, {"color_grade", 2}, {"depth_of_field", 1}}},
};

// One by one: what a photo shows at a glance, in words that need no F1. The
// others of a line go with its first; true_blacks, contrast_keep and the
// matte finish stay as they are.
struct Single {
    const char* name;
    const char* keys[4];
};
constexpr Single singles[] = {
    {N_("Blur"), {"depth_of_field", "bokeh", "tilt_shift"}},
    {NC_("photo", "Lighting"), {"lighting", "metal_sheen"}},
    {NC_("photo", "Glow"), {"glow", "lamp_halos"}},
    {N_("Shadows"), {"shadows", "lamp_shadows", "cloud_shadows", "leaf_shadows"}},
    {NC_("photo", "Light shafts"), {"light_shafts", "sun_glare"}},
    {N_("Fog"), {"fog"}},
    {N_("Colour tone"), {"color_grade"}},
    {N_("Vignette"), {"vignette"}},
    {N_("Film grain"), {"film_grain_environments", "film_grain_characters"}},
    {N_("Reflections"), {"reflections", "water_glints"}},
    {N_("Particles"), {"particles"}},
};
constexpr const char* levels[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong")};
constexpr const char* filters[] = {NC_("filter", "Pixels"), NC_("filter", "Soft"), N_("Sharp"),
                                   NC_("filter", "Smooth"), NC_("filter", "Rounded")};
static_assert(std::size(filters) == PRESENT_FILTER_COUNT);

bool enhanced() { return engineThis() == ENGINE_ENHANCED; }

const char* onOff(bool on) { return tr(on ? N_("On") : N_("Off")); }

// From a mixture (-1) right goes to the first value and left to the last.
int next(int count, int value, int step) {
    if (value < 0) return step > 0 ? 0 : count - 1;
    return (value + step + count) % count;
}

int level(const char* key) {
    const int tried = sceneTriedLevel(key);
    return tried < 0 ? sceneLevelSetting(key) : tried;
}

void tryLevel(const char* key, int wanted) {
    sceneTryLevel(key, wanted == sceneLevelSetting(key) ? -1 : wanted);
    photoPanelRedraw();
    photoPanelSettling([] { return sceneTrySettling() != 0; });
}

int levelIn(const Ready& look, const char* key) {
    for (const auto& given : look.levels)
        if (given.key && !std::strcmp(given.key, key)) return given.level;
    return std::strncmp(key, "film_grain", 10) ? 0 : SCENE_GRAIN_MATTE; // without a matte, none
}

template <class Of> bool is(const Ready& look, Of of) {
    for (const char* key : effects)
        if (of(key) != levelIn(look, key)) return false;
    return true;
}

// One that is the player's own settings has no line.
template <size_t I> bool offered() { return enhanced() && !is(looks[I], sceneLevelSetting); }
bool chosen(const Ready& look) { return is(look, level) && !is(look, sceneLevelSetting); }
template <size_t I> const char* isOn() { return chosen(looks[I]) ? tr("On") : nullptr; }
template <size_t I> void choose() {
    for (const char* key : effects) tryLevel(key, levelIn(looks[I], key));
    sfx::play(sfx::CHOOSE);
}

const char* all() {
    const int common = allEffectsLevel(level);
    return tr(common < 0 ? N_("Custom") : levels[common]);
}

void changeAll(int step) {
    const int wanted = next(std::size(levels), allEffectsLevel(level), step);
    for (const char* key : allEffects) tryLevel(key, allEffectsSets(key, wanted));
}

// Film grain without a level of its own has the matte finish's.
int shown(int at) { return at == SCENE_GRAIN_MATTE ? level("matte_environments") : at; }

template <size_t I> const char* single() { return tr(levels[shown(level(singles[I].keys[0]))]); }

template <size_t I> void changeSingle(int step) {
    const auto& keys = singles[I].keys;
    const int wanted = next(std::size(levels), shown(level(keys[0])), step);
    const bool asSet = wanted == shown(sceneLevelSetting(keys[0]));
    for (const char* key : keys) {
        if (!key) break;
        // Tilt-shift blurs the edges whatever stands there: here it only gets less.
        const int most = std::strcmp(key, "tilt_shift") ? wanted : std::min(wanted, level(key));
        tryLevel(key, asSet ? sceneLevelSetting(key) : most);
    }
}

// These show at once. The game has nothing to draw again for them.
struct Shown {
    int filter, tvColor, shader; // -1: as set

    Shown() { presentTried(&filter, &tvColor, &shader); }
    void show() const { presentTry(filter, tvColor, shader); }
};

int filterNow() {
    const int tried = Shown().filter;
    return tried < 0 ? presentFilter() : tried;
}

const char* filterInactive() {
    if (shaderChainPictureActive()) return tr("Set by TV shader");
    const int filter = filterNow();
    if (filter != PRESENT_FILTER_NEAREST && filter != PRESENT_FILTER_XBR && presentPictureInteger())
        return tr("Not in integer scale");
    return nullptr;
}

void changeFilter(int step) {
    Shown shown;
    const int wanted = next(std::size(filters), filterNow(), step);
    shown.filter = wanted == presentFilter() ? -1 : wanted;
    shown.show();
}

const char* tvColor() {
    const int tried = Shown().tvColor;
    return onOff(tried < 0 ? presentTvColorOn() : tried);
}

void changeTvColor(int) {
    Shown shown;
    shown.tvColor = shown.tvColor < 0 ? !presentTvColorOn() : -1;
    shown.show();
}

bool hasShader() {
    shaderChainEdit(0);
    return shaderChainPasses() > 0;
}

void changeShader(int) {
    Shown shown;
    shown.shader = shown.shader < 0 ? 0 : -1;
    shown.show();
}

bool changed() {
    const Shown shown;
    for (const char* key : effects)
        if (sceneTriedLevel(key) >= 0) return true;
    return shown.filter >= 0 || shown.tvColor >= 0 || shown.shader >= 0;
}

void asSet() {
    sceneTryLevel(nullptr, -1);
    presentTry(-1, -1, -1);
    photoPanelRedraw();
    sfx::play(sfx::CHOOSE);
}

// Confirm on what is on already takes the picture.
template <size_t... L, size_t... I>
std::vector<PhotoLine> makeLines(std::index_sequence<L...>, std::index_sequence<I...>) {
    return {
        {N_("As in your settings"), nullptr, [] { return changed() ? nullptr : tr("On"); }, nullptr,
         changed() ? asSet : nullptr, nullptr},
        {looks[L].name, offered<L>, isOn<L>, nullptr, chosen(looks[L]) ? nullptr : choose<L>, nullptr}...,
        {N_("Effects"), enhanced, all, changeAll, nullptr, nullptr},
        {singles[I].name, enhanced, single<I>, changeSingle<I>, nullptr, nullptr}...,
        {N_("Filter"), nullptr, [] { return tr(filters[filterNow()]); }, changeFilter, nullptr, nullptr, nullptr,
         filterInactive},
        {NC_("photo", "TV colour"), nullptr, tvColor, changeTvColor, nullptr, nullptr},
        {N_("TV shader"), hasShader, [] { return onOff(Shown().shader < 0); }, changeShader, nullptr, nullptr},
    };
}

const PhotoLine* list(int* count) {
    static std::vector<PhotoLine> lines;
    lines = makeLines(std::make_index_sequence<std::size(looks)>(), std::make_index_sequence<std::size(singles)>());
    *count = int(lines.size());
    return lines.data();
}

const char* look() {
    if (!changed()) return tr("As set");
    for (const Ready& ready : looks)
        if (chosen(ready)) return tr(ready.name);
    return tr("Changed");
}
} // namespace

const PhotoLine photoLookLine = {N_("Look"), nullptr, look, nullptr, nullptr, list};
