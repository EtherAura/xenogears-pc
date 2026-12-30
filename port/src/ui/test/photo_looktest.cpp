// The Look's list in the real photo panel. The settings and what the photo
// tries are our own: no game, window or graphics device.
#include "ui/all_effects.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/photo_control.h"
#include "ui/photo_frame.h"
#include "ui/photo_panel.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/test/list_text.h"
#include <cfloat>
#include <iterator>
#include <map>
#include <string>

extern "C" {
#include "gpu/gpu.h"
#include "gpu/shaderchain.h"
#include "system/engine.h"
}
namespace game { // only the frame kinds
#include "pc_photo.h"
}

static int checks, failures, sounds, takes;
#include "test/check.h"
#include "test/env.h"

bool skin::native() { return true; }
float skin::unit() { return 1; }
float skin::rowHeight() { return 16; }
void skin::frameWindow(bool) {}
void skin::pushOptionText(bool) {}
void skin::popOptionText() {}
void skin::selection(ImDrawList*, ImVec2, ImVec2) {}
const ImVec4 skin::textHint(.71f, .71f, .71f, 1);
void sfx::play(sfx::Sound) { sounds++; }
unsigned sfx::plays() { return sounds; }
bool menu::menuUsesPad() { return false; }
const char* menu::menuButtonLegend(const char* button) { return button; }

// The frame and the caption have a test of their own.
void photo::frameBegin(int) {}
bool photo::frameScreen() { return false; }
void photo::captionSwitch() {}
float photo::captionTop() { return FLT_MAX; }

static std::map<std::string, int> set, tried; // the effects' levels
static int filter, tvColor, shader;           // tried, or -1
static int engine, unsettled, chain, passes = 2, integer;

extern "C" {
void padCameraMouse(float*, float*) {}
int texturePackDrewLoading() { return 0; }
int photoTake() { return ++takes; }
int photoTaking() { return 0; }
int picturesPending() { return 0; }
int engineThis() { return engine; }
int sceneLevelSetting(const char* key) { return set[key]; }
int sceneTriedLevel(const char* key) { return tried.count(key) ? tried[key] : -1; }
void sceneTryLevel(const char* key, int level) {
    EXPECT(!key || set.count(key));
    if (!key) tried.clear();
    else if (level < 0) tried.erase(key);
    else tried[key] = level;
}
int sceneTrySettling() { return unsettled > 0 && unsettled--; }
int presentFilter() { return PRESENT_FILTER_SHARP; }
int presentPictureInteger() { return integer; }
int presentTvColorOn() { return 0; }
void presentTry(int a, int b, int c) { filter = a, tvColor = b, shader = c; }
void presentTried(int* a, int* b, int* c) { *a = filter, *b = tvColor, *c = shader; }
void shaderChainEdit(int which) { chain = which; }
int shaderChainPasses() { return chain ? 0 : passes; }
int shaderChainPictureActive() { return passes > 0 && shader < 0; }
}

static Uint64 clockNs;
static PhotoStep frame() {
    clockNs += 16 * SDL_NS_PER_MS;
    ImGui::NewFrame();
    PhotoStep step = photo::frame({}, clockNs);
    ImGui::Render();
    return step;
}

static PhotoStep key(ImGuiKey code) {
    ImGui::GetIO().AddKeyEvent(code, true);
    PhotoStep step = frame();
    ImGui::GetIO().AddKeyEvent(code, false);
    EXPECT(frame() == PHOTO_SAME);
    return step;
}

static PhotoStep down() { return key(ImGuiKey_DownArrow); }
static PhotoStep left() { return key(ImGuiKey_LeftArrow); }
static PhotoStep right() { return key(ImGuiKey_RightArrow); }
static PhotoStep confirm() { return key(ImGuiKey_Enter); }

static bool says(const char* text) { return !strcmp(photoLookLine.value(), tr(text)); }
static bool asSet() { return tried.empty() && filter < 0 && tvColor < 0 && shader < 0 && says("As set"); }
static int now(const char* key) { return tried.count(key) ? tried[key] : set[key]; }

static int at; // the selected line of the list, from 0

static const PhotoLine* find(const char* name, int* place) {
    int count, line = 0;
    const PhotoLine* lines = photoLookLine.list(&count);
    for (int i = 0; i < count; i++) {
        if (lines[i].shown && !lines[i].shown()) continue;
        if (!strcmp(l10nPlain(lines[i].name), name)) return *place = line, &lines[i];
        line++;
    }
    return nullptr;
}

// Goes down to the line with this name. False: the list hasn't got it.
static bool to(const char* name) {
    int place;
    if (!find(name, &place)) return false;
    for (; at < place; at++) EXPECT(down() == PHOTO_SAME);
    return at == place;
}

static bool value(const char* name, const char* text) {
    int place;
    const PhotoLine* line = find(name, &place);
    const char* is = line && line->value ? line->value() : nullptr;
    return is ? !strcmp(is, text) : !*text;
}

// A new moment, whose last one left nothing tried, with the list open.
static void open(int which) {
    engine = which;
    chain = 1; // F1 was at the movies' preset
    at = takes = 0;
    sceneTryLevel(nullptr, -1);
    presentTry(-1, -1, -1);
    photoWishes(0);
    photoAllow(1, 0, 0);
    photo::begin(game::PC_PHOTO_ROOM, clockNs);
    EXPECT(frame() == PHOTO_SAME && asSet());
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && right() == PHOTO_SAME);
}

static void ready() {
    set["glow"] = 2;
    open(ENGINE_ENHANCED);
    EXPECT(to("Without effects") && confirm() == PHOTO_REDRAW && says("Without effects"));
    EXPECT(tried.size() == 1 && sceneTriedLevel("glow") == 0 && !takes);
    EXPECT(value("Without effects", "On") && value("Film", "") && value("As in your settings", ""));
    EXPECT(confirm() == PHOTO_SAME && takes == 1); // it is on: the picture
    EXPECT(to("Soft background") && confirm() == PHOTO_REDRAW && says("Soft background"));
    EXPECT(now("depth_of_field") == 3 && now("glow") == 1 && !now("fog"));
    EXPECT(to("Miniature") && confirm() == PHOTO_REDRAW && says("Miniature"));
    EXPECT(now("tilt_shift") == 3 && !now("glow"));
    EXPECT(to("Light and shadow") && confirm() == PHOTO_REDRAW && says("Light and shadow"));
    EXPECT(now("shadows") == 3 && !now("tilt_shift"));
    EXPECT(to("Film") && confirm() == PHOTO_REDRAW && says("Film") && takes == 1);
    EXPECT(now("film_grain_environments") == 3 && !now("shadows"));
    // It goes on from there.
    EXPECT(to("Vignette") && right() == PHOTO_REDRAW && says("Changed") && now("matte_environments") == 3);
    EXPECT(left() == PHOTO_REDRAW && says("Film"));
    open(ENGINE_ENHANCED);
    EXPECT(to("Film") && confirm() == PHOTO_REDRAW);
    for (; at; at--) EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME);
    EXPECT(confirm() == PHOTO_REDRAW && asSet() && value("As in your settings", "On") && !takes);
    EXPECT(confirm() == PHOTO_SAME && takes == 1);
    set["glow"] = 0; // now one look is the player's own settings
    open(ENGINE_ENHANCED);
    EXPECT(!to("Without effects") && to("Filter") && right() == PHOTO_SAME && says("Changed"));
}

static void together() {
    open(ENGINE_ENHANCED);
    EXPECT(to("Effects") && value("Effects", "Off"));
    const char* names[] = {"Off", "Subtle", "Medium", "Strong"};
    const int focus[] = {0, 2, 3, 3}, particles[] = {0, 0, 1, 2}, sheen[] = {0, 0, 0, 1};
    for (int level = 1; level < 4; level++) {
        EXPECT(right() == PHOTO_REDRAW && says("Changed"));
        EXPECT(value("Effects", names[level]));
        for (const char* effect : allEffects) {
            int expected = level;
            if (!strcmp(effect, "depth_of_field") || !strcmp(effect, "tilt_shift")) expected = focus[level];
            if (!strcmp(effect, "particles")) expected = particles[level];
            if (!strcmp(effect, "metal_sheen")) expected = sheen[level];
            EXPECT(now(effect) == expected);
            EXPECT(sceneLevelSetting(effect) == 0); // the photo never changes the player's settings
        }
    }
    EXPECT(value("Effects", "Strong") && right() == PHOTO_REDRAW && asSet());
    // An existing Enhanced setup opens on Medium and can return there without saving an override.
    for (const char* effect : allEffects) set[effect] = allEffectsSets(effect, 2);
    open(ENGINE_ENHANCED);
    EXPECT(to("Effects") && value("Effects", "Medium"));
    EXPECT(left() == PHOTO_REDRAW && value("Effects", "Subtle"));
    EXPECT(right() == PHOTO_REDRAW && value("Effects", "Medium") && asSet());
    EXPECT(right() == PHOTO_REDRAW && value("Effects", "Strong"));
    for (const char* effect : allEffects) set[effect] = 0;
    // From levels that differ: off.
    set["glow"] = 2;
    open(ENGINE_ENHANCED);
    EXPECT(value("Effects", "Custom") && to("Effects") && right() == PHOTO_REDRAW);
    EXPECT(tried.size() == 1 && sceneTriedLevel("glow") == 0);
    set["glow"] = 0;
}

static void single() {
    open(ENGINE_ENHANCED);
    EXPECT(left() == PHOTO_SAME && asSet() && right() == PHOTO_SAME); // out of the list and in again
    EXPECT(to("Effects"));
    int lines = 0;
    while (down() == PHOTO_SAME && right() == PHOTO_REDRAW) { // each line another effect, and off again
        lines++;
        at++;
        EXPECT(!tried.empty() && says("Changed"));
        for (const auto& [name, level] : tried) EXPECT(level == 1);
        EXPECT(left() == PHOTO_REDRAW && asSet());
    }
    EXPECT(lines == 11 && filter == PRESENT_FILTER_SHARP + 1 && value("Filter", "Smooth"));
    EXPECT(left() == PHOTO_SAME && filter == -1 && left() == PHOTO_SAME && filter == PRESENT_FILTER_LINEAR);
    EXPECT(down() == PHOTO_SAME && right() == PHOTO_SAME && tvColor == 1);
    EXPECT(right() == PHOTO_SAME && tvColor == -1);
    EXPECT(down() == PHOTO_SAME && left() == PHOTO_SAME && shader == 0 && value("TV shader", "Off"));
    EXPECT(down() == PHOTO_SAME && confirm() == PHOTO_REDRAW && asSet() && !takes); // the first again
    EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && key(ImGuiKey_Escape) == PHOTO_END);
}

// The others of a line go with its first, and are as set when it is.
static void follow() {
    set["shadows"] = 2, set["cloud_shadows"] = 1;
    open(ENGINE_ENHANCED);
    EXPECT(value("Shadows", "Medium") && to("Shadows") && right() == PHOTO_REDRAW);
    for (const char* key : {"shadows", "lamp_shadows", "cloud_shadows", "leaf_shadows"}) EXPECT(now(key) == 3);
    EXPECT(tried.size() == 4 && right() == PHOTO_REDRAW && !now("shadows") && !now("cloud_shadows"));
    EXPECT(left() == PHOTO_REDRAW && left() == PHOTO_REDRAW && asSet());
    set["shadows"] = set["cloud_shadows"] = 0;

    // The blur of the edges only gets less.
    open(ENGINE_ENHANCED);
    EXPECT(to("Blur") && left() == PHOTO_REDRAW && now("depth_of_field") == 3 && now("bokeh") == 3 && !now("tilt_shift"));
    open(ENGINE_ENHANCED);
    EXPECT(to("Miniature") && confirm() == PHOTO_REDRAW && to("Blur") && left() == PHOTO_REDRAW);
    EXPECT(now("depth_of_field") == 2 && now("tilt_shift") == 2 && left() == PHOTO_REDRAW && now("tilt_shift") == 1);

    // Film grain has the matte finish's strength, unless it has its own.
    set["matte_environments"] = 2;
    open(ENGINE_ENHANCED);
    EXPECT(value("Film grain", "Medium") && to("Film grain") && right() == PHOTO_REDRAW);
    EXPECT(now("film_grain_environments") == 3 && now("film_grain_characters") == 3 && tried.size() == 2);
    EXPECT(left() == PHOTO_REDRAW && asSet());
    set["matte_environments"] = 0;
    open(ENGINE_ENHANCED);
    EXPECT(to("Film") && confirm() == PHOTO_REDRAW && to("Film grain") && right() == PHOTO_REDRAW);
    EXPECT(value("Film grain", "Off") && !now("film_grain_environments") && !now("film_grain_characters"));
}

static void original() {
    for (int with = 1; with >= 0; with--) {
        passes = with; // with a shader preset, and without
        open(ENGINE_ORIGINAL);
        int count, shown = 0;
        const PhotoLine* lines = photoLookLine.list(&count);
        for (int i = 0; i < count; i++) shown += !lines[i].shown || lines[i].shown();
        EXPECT(shown == 3 + with && !to("Film") && !to("Effects") && !to("Glow") && to("TV shader") == with);
        if (with) EXPECT(right() == PHOTO_SAME && shader == 0 && down() == PHOTO_SAME && confirm() == PHOTO_REDRAW && asSet());
        at = 0;
        EXPECT(to("Filter") && right() == PHOTO_SAME && filter == PRESENT_FILTER_SHARP + 1);
        EXPECT(to("TV colour") && right() == PHOTO_SAME && tvColor == 1 && says("Changed") && !takes);
        EXPECT(filter == PRESENT_FILTER_SHARP + 1); // each keeps the others
        EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && right() == PHOTO_SAME && filter == PRESENT_FILTER_XBR && tvColor == 1);
    }
    passes = 2;
}

// The selected value and its reason are the only grey letters here.
static std::string greyValue() {
    ImDrawList value(ImGui::GetDrawListSharedData());
    const ImU32 grey = ImGui::GetColorU32(skin::textHint);
    for (const ImDrawVert& v : ImGui::FindWindowByName("##photo")->DrawList->VtxBuffer)
        if (v.col == grey) value.VtxBuffer.push_back(v);
    const auto rows = listText(value);
    EXPECT(rows.size() <= 1);
    return rows.empty() ? "" : rows[0].text;
}

static void filters(int which) {
    auto cycle = [](bool scaled, bool preset) {
        const char* names[] = {"Pixels", "Soft", "Sharp", "Smooth", "Rounded"};
        for (int step = 0; step < PRESENT_FILTER_COUNT; step++) {
            const int index = (presentFilter() + step) % PRESENT_FILTER_COUNT;
            EXPECT(value("Filter", names[index]) && filter == (step ? index : -1));
            std::string expected;
            if (preset) expected = std::string(names[index]) + " (Set by TV shader)";
            else if (scaled && index != PRESENT_FILTER_NEAREST && index != PRESENT_FILTER_XBR)
                expected = std::string(names[index]) + " (Not in integer scale)";
            const std::string drawn = greyValue();
            EXPECTF(drawn == expected, "%s: grey '%s', expected '%s'", names[index], drawn.c_str(), expected.c_str());
            EXPECT(right() == PHOTO_SAME);
        }
        EXPECT(filter == -1);
    };

    passes = 0;
    open(which);
    EXPECT(to("Filter"));
    cycle(false, false);
    integer = 1;
    frame();
    cycle(true, false);
    passes = 2;
    open(which);
    EXPECT(to("Filter"));
    cycle(true, true); // the shader decides even at integer scale
    integer = 0;
    frame();
    cycle(false, true);
    EXPECT(left() == PHOTO_SAME && filter == PRESENT_FILTER_LINEAR);
    EXPECT(to("TV shader") && right() == PHOTO_SAME && shader == 0);
    EXPECT(filter == PRESENT_FILTER_LINEAR && value("Filter", "Soft") && greyValue().empty());
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_UpArrow) == PHOTO_SAME);
    EXPECT(right() == PHOTO_SAME && filter == -1);
    cycle(false, false);
}

// At large text sizes the whole explanation still fits on the same row.
static void translatedFilter() {
    ImGuiStyle& style = ImGui::GetStyle();
    const float usual = style.FontSizeBase;
    style.FontSizeBase = 19;
    passes = 0;
    for (int lang = 0; lang < l10nLanguageCount(); lang++) {
        l10nSetLanguage(lang);
        open(ENGINE_ENHANCED);
        EXPECT(to("Filter"));
        const ImGuiWindow* panel = ImGui::FindWindowByName("##photo");
        const float height = panel->Size.y;
        integer = 1;
        frame();
        const std::string full = std::string(tr("Sharp")) + " (" + tr("Not in integer scale") + ")";
        // The test font uses a fallback glyph for some letters. Count them either way.
        const std::string drawn = greyValue();
        EXPECTF(panel->Size.y == height &&
                    ImTextCountCharsFromUtf8(drawn.c_str(), nullptr) == ImTextCountCharsFromUtf8(full.c_str(), nullptr),
                "%s: '%s' for '%s'", l10nLanguageCode(lang), drawn.c_str(), full.c_str());
        integer = 0;
    }
    l10nSetLanguage(0);
    passes = 2;
    style.FontSizeBase = usual;
}

static bool oneMoment() {
    const ImGuiWindow* window = ImGui::FindWindowByName("##taking");
    return window && window->Active;
}

static void waits() {
    open(ENGINE_ENHANCED);
    EXPECT(to("Glow") && right() == PHOTO_REDRAW);
    unsettled = 3;
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    for (int i = 0; i < 3; i++) EXPECT(frame() == PHOTO_REDRAW && !takes && !oneMoment());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    EXPECT(frame() == PHOTO_SAME && takes == 1 && frame() == PHOTO_SAME);
    // An effect that has to be made first: after a quarter of a second the wait says so.
    unsettled = 40;
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    for (int i = 0; i < 40; i++) EXPECT(frame() == PHOTO_REDRAW && takes == 1 && oneMoment() == (i >= 15));
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    EXPECT(frame() == PHOTO_SAME && takes == 2 && !oneMoment());
}

int main() {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_LANG_DIR", "none");
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(640, 480);
    io.Fonts->Build();
    for (const char* key : allEffects) set[key] = 0; // as after a fresh start
    set["reflections"] = set["true_blacks"] = set["matte_environments"] = set["matte_characters"] = 0;
    set["film_grain_environments"] = set["film_grain_characters"] = SCENE_GRAIN_MATTE;
    ready();
    together();
    single();
    follow();
    original();
    filters(ENGINE_ORIGINAL);
    filters(ENGINE_ENHANCED);
    translatedFilter();
    waits();
    ImGui::DestroyContext();
    printf("ui_photo_looktest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
