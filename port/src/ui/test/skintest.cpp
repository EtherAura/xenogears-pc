// Repeated skin::setUnit calls (window resizes, Menu size changes, leaving
// Extras) must scale from a clean ImGuiStyle rather than compounding padding
// and minimum sizes across calls (xg-c7gy).

#include "ui/assets.h"
#include "ui/pointer.h"
#include "ui/shader_preset_action.h"
#include "ui/skin.h"
#include "imgui_internal.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

static bool discReady, packsShown, smooth;
static int cel, glyphs;
static uint64_t generation = 1;
static int foundGlyphs, frames;

extern "C" {
#include "cd/cd.h"
#include "gpu/gpu.h"
#include "gpu/menu_art.h"
#include "system/pad.h"
#include "system/settings.h"

int cdDiscSectorCount(void) { return discReady; }
int textureReplacementsShown(void) { return packsShown; }
int textureCelScale(int) { return cel; }
int textureCelCount(int scale) { return scale == cel ? 1 : 0; }
int textureUseGlyphs(int) { return glyphs; }
int textureGlyphSmooth() { return smooth; }
uint64_t textureCelGeneration() { return generation; }
uint64_t texturePackGeneration() { return generation; }
uint64_t textureGlyphKey(const uint8_t* p, int w, int h, int depth) {
    return w == 8 && h == 13 && depth == 4 && p[0] == 3 ? 123 : 0;
}
int texturePackGlyph(uint64_t, int, int, int, const uint8_t**, int*) { return 0; }
int textureHDGlyph(uint64_t key, int, int, int limit, const uint8_t** art, int* scale) {
    static uint8_t bitmap[8 * 13 * 64];
    if (key != 123 || limit != 4) return 0;
    ++foundGlyphs;
    *scale = 8;
    memset(bitmap, 2, sizeof bitmap); // outline, with one column of ink
    for (int i = 0; i < 13 * 8; i++) bitmap[i * 64] = 3;
    *art = bitmap;
    return 1;
}
int padActionGlyph(const char*) { return PAD_GLYPH_NONE; }
int padInputGlyph(int) { return PAD_GLYPH_NONE; }
}

namespace assets {
bool load(const char*) { return discReady; }
Image vramImage(int, int, int, int, int, int, int, int w, int h, bool, int scale) {
    if (w == 48) ++frames;
    Image im;
    im.w = w;
    im.h = h;
    im.scale = std::max(1, scale);
    im.rgba = (uint32_t*)calloc(w * h * im.scale * im.scale, 4);
    return im;
}
Image sprite(int, bool, int scale) { return vramImage(0, 0, 0, 0, 0, 0, 0, 8, 11, false, scale); }
int facePictureU(int picture) { return 12 * picture; }
int fallbackFontCode(uint32_t) { return -1; }
int fontCode(uint32_t c) { return discReady && c == 'A' ? 1 : -1; }
bool fontGlyph(int, uint8_t px[13][14], int* advance, uint8_t* indices) {
    *advance = 8;
    memset(px, 1, 13 * 14);
    if (indices) memset(indices, 3, 13 * 8);
    return true;
}
void fontColors(uint16_t* body, uint16_t* outline) { *body = 1; *outline = 2; }
uint32_t rgba(uint16_t c, bool) { return c == 1 ? IM_COL32_WHITE : IM_COL32(0, 0, 128, 255); }
} // namespace assets

static int checks, failures;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static bool sameVec2(ImVec2 a, ImVec2 b) {
    return std::fabs(a.x - b.x) < 0.01f && std::fabs(a.y - b.y) < 0.01f;
}

static void finishTextures() {
    for (ImTextureData* tex : ImGui::GetPlatformIO().Textures) {
        if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates) {
            tex->SetTexID((ImTextureID)1);
            tex->SetStatus(ImTextureStatus_OK);
        } else if (tex->Status == ImTextureStatus_WantDestroy) {
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

static float measureGroupFrame(float unit) {
    skin::setUnit(unit);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(560.0f * unit, 336.0f * unit);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("pane", nullptr, ImGuiWindowFlags_NoDecoration);
    float y0 = ImGui::GetCursorScreenPos().y;
    ImGui::SeparatorText("Buttons");
    ImGui::TextUnformatted("Button convention");
    float span = ImGui::GetCursorScreenPos().y - y0;
    ImGui::End();
    ImGui::Render();
    finishTextures();
    return span;
}

static constexpr const char* slider = "Menu size";

static bool drawTestSlider(int& value) {
    return skin::sliderInt(slider, &value, 0, 10, "%d", ImGuiSliderFlags_None, 3);
}

static void checkSnappedSliders() {
    ImGuiIO& io = ImGui::GetIO();
    auto checkCase = [&](int min, int max, int step, int start, ImGuiKey key, int expected, bool expectEdited) {
        int value = start;
        auto draw = [&](bool focus) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::Begin("snapped slider", nullptr, ImGuiWindowFlags_NoDecoration);
            if (focus) {
                ImGui::SetFocusID(ImGui::GetID("##snap"), ImGui::GetCurrentWindow());
                ImGui::SetNavCursorVisible(true);
            }
            bool edited = skin::sliderInt("##snap", &value, min, max, "%d", ImGuiSliderFlags_AlwaysClamp, step, true);
            ImGui::End();
            ImGui::Render();
            finishTextures();
            return edited;
        };
        EXPECT(!draw(true));
        io.AddKeyEvent(key, true);
        bool edited = draw(false);
        EXPECTF(edited == expectEdited && value == expected,
                "snap [%d..%d] step %d start %d %s: got %d (edited %d), expected %d (edited %d)",
                min, max, step, start, ImGui::GetKeyName(key), value, edited, expected, expectEdited);
        io.AddKeyEvent(key, false);
        EXPECT(!draw(false) && value == expected);
    };

    // Landing on multiples from a non-multiple (103 -> 105/110/125 up, 100 down).
    checkCase(0, 400, 5, 103, ImGuiKey_RightArrow, 105, true);
    checkCase(0, 400, 5, 103, ImGuiKey_LeftArrow, 100, true);
    checkCase(25, 400, 10, 103, ImGuiKey_RightArrow, 110, true);
    checkCase(25, 400, 10, 103, ImGuiKey_LeftArrow, 100, true);
    checkCase(0, 1000, 25, 103, ImGuiKey_RightArrow, 125, true);
    checkCase(0, 1000, 25, 103, ImGuiKey_LeftArrow, 100, true);
    checkCase(0, 1000, 25, 100, ImGuiKey_GamepadDpadRight, 125, true);
    checkCase(0, 1000, 25, 100, ImGuiKey_GamepadDpadLeft, 75, true);

    // Non-multiple range ends stay reachable and clamp cleanly (enemy stats begin at 25).
    checkCase(25, 400, 10, 30, ImGuiKey_LeftArrow, 25, true);
    checkCase(25, 400, 10, 25, ImGuiKey_LeftArrow, 25, false);
    checkCase(25, 400, 10, 25, ImGuiKey_RightArrow, 30, true);
    checkCase(0, 95, 10, 90, ImGuiKey_RightArrow, 95, true);
    checkCase(0, 95, 10, 95, ImGuiKey_RightArrow, 95, false);
    checkCase(0, 95, 10, 95, ImGuiKey_LeftArrow, 90, true);

    // Negative values step toward the next multiple in the direction of travel.
    checkCase(-45, 45, 5, -13, ImGuiKey_RightArrow, -10, true);
    checkCase(-45, 45, 5, -13, ImGuiKey_LeftArrow, -15, true);

    // Choosing (activating) the slider keeps ImGui's finer movement (1 on a 0..100 range).
    {
        int value = 50;
        auto frame = [&](ImGuiKey key, bool down, bool focus = false) {
            if (key != ImGuiKey_None) io.AddKeyEvent(key, down);
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::Begin("snapped grabbed", nullptr, ImGuiWindowFlags_NoDecoration);
            if (focus) {
                ImGui::SetFocusID(ImGui::GetID("##snap"), ImGui::GetCurrentWindow());
                ImGui::SetNavCursorVisible(true);
            }
            bool edited = skin::sliderInt("##snap", &value, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp, 5, true);
            ImGui::End();
            ImGui::Render();
            finishTextures();
            return edited;
        };
        frame(ImGuiKey_None, false, true);
        frame(ImGuiKey_Space, true);
        frame(ImGuiKey_Space, false);
        frame(ImGuiKey_RightArrow, true);
        frame(ImGuiKey_RightArrow, false);
        EXPECTF(value == 51, "activated snapped slider moves by 1 (got %d)", value);
        frame(ImGuiKey_Escape, true);
        frame(ImGuiKey_Escape, false);
    }
}

static void checkGrabbedShaderSlider(bool pad) {
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiKey confirm = pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Space;
    const ImGuiKey back = pad ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape;
    const ImGuiKey left = pad ? ImGuiKey_GamepadDpadLeft : ImGuiKey_LeftArrow;
    const ImGuiKey right = pad ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow;
    SlangParam p{"SHARPEN", "Sharpening", 0.30f, 0.30f, 0.0f, 1.0f, 0.05f};
    auto frame = [&](ImGuiKey key, bool down, float expected, bool grabbed) {
        if (key != ImGuiKey_None) io.AddKeyEvent(key, down);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("shader slider", nullptr, ImGuiWindowFlags_NoDecoration);
        if (key == ImGuiKey_None) {
            ImGui::SetFocusID(ImGui::GetID("##p"), ImGui::GetCurrentWindow());
            ImGui::SetNavCursorVisible(true);
        }
        // Feed the stored step back every frame, just as the shader menu does.
        const float before = p.value;
        float v = before;
        const std::string format = menu::paramFormat(p);
        bool edited = skin::sliderFloat("##p", &v, p.min, p.max, format.c_str(), p.step);
        if (edited) p.value = menu::paramStepped(p, v);
        EXPECT(ImGui::IsItemFocused() && ImGui::IsItemActive() == grabbed);
        // Rounding could hide an extra ImGui tweak on top of the skin's step.
        EXPECTF(edited == (expected != before) && std::fabs(v - expected) < 1e-6f && p.value == expected,
                "%s %s from %.3f gave %.3f, stored %.3f, expected %.3f", ImGui::GetKeyName(key),
                down ? "down" : "up", before, v, p.value, expected);
        ImGui::End();
        ImGui::Render();
        finishTextures();
    };
    auto tap = [&](ImGuiKey key, float expected, bool grabbed) {
        frame(key, true, expected, grabbed);
        frame(key, false, expected, grabbed);
    };

    frame(ImGuiKey_None, false, 0.30f, false);
    tap(right, 0.35f, false);
    tap(confirm, 0.35f, true);
    tap(right, 0.40f, true);
    tap(right, 0.45f, true);
    tap(left, 0.40f, true);
    tap(confirm, 0.40f, false);

    tap(confirm, 0.40f, true);
    for (int i = 7; i >= 0; --i) tap(left, i / 20.0f, true);
    tap(left, 0.0f, true);
    for (int i = 1; i <= 20; ++i) tap(right, i / 20.0f, true);
    tap(right, 1.0f, true);
    tap(left, 0.95f, true);
    tap(back, 0.95f, false);
    tap(right, 1.0f, false);
}

static void checkClippedFloatSlider() {
    ImGuiIO& io = ImGui::GetIO();
    float value = 0.5f;
    enum Position { Hidden, OnePixel, Visible };
    auto frame = [&](Position position, bool focus = false) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("float slider", nullptr, ImGuiWindowFlags_NoDecoration);
        ImGuiWindow* pane = ImGui::GetCurrentWindow();
        if (focus) {
            ImGui::SetFocusID(ImGui::GetID("##float"), pane);
            ImGui::SetNavCursorVisible(true);
        }
        // Touching the bottom edge is hidden. A single pixel inside still counts.
        if (position != Visible) {
            const float y = pane->InnerClipRect.Max.y - (position == OnePixel ? 1.0f : 0.0f);
            ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, y));
        }
        bool edited = skin::sliderFloat("##float", &value, 0.0f, 1.0f, "%.2f", 0.25f);
        EXPECT(ImGui::IsItemVisible() == (position != Hidden));
        if (position == OnePixel) EXPECT(ImGui::GetItemRectMax().y > pane->InnerClipRect.Max.y);
        if (focus) EXPECT(ImGui::IsItemFocused() && !ImGui::IsAnyItemActive());
        ImGui::End();
        ImGui::Render();
        finishTextures();
        return edited;
    };
    const ImGuiKey directions[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight};
    for (ImGuiKey key : directions) {
        const bool left = key == ImGuiKey_LeftArrow || key == ImGuiKey_GamepadDpadLeft;
        auto tap = [&](Position position, float start, float expected) {
            value = start;
            EXPECT(!frame(position, true));
            io.AddKeyEvent(key, true);
            bool edited = frame(position);
            EXPECTF(value == expected && edited == (start != expected), "%s from %.3f gave %.2f, expected %.2f",
                    ImGui::GetKeyName(key), start, value, expected);
            io.AddKeyEvent(key, false);
            EXPECT(!frame(position) && value == expected);
        };
        tap(Hidden, 0.5f, 0.5f);
        tap(OnePixel, 0.5f, left ? 0.25f : 0.75f);
        tap(Visible, left ? 0.125f : 0.875f, left ? 0.0f : 1.0f);
    }

    // Space activates ImGui's own slider editing. Hiding the slider should only pause it.
    value = 0.5f;
    io.AddKeyEvent(ImGuiKey_Space, true);
    EXPECT(!frame(Visible));
    io.AddKeyEvent(ImGuiKey_Space, false);
    EXPECT(!frame(Hidden) && ImGui::IsAnyItemActive());
    for (ImGuiKey key : directions) {
        io.AddKeyEvent(key, true);
        EXPECT(!frame(Hidden) && value == 0.5f && ImGui::IsAnyItemActive());
        io.AddKeyEvent(key, false);
        EXPECT(!frame(Hidden) && value == 0.5f);
    }
    io.AddKeyEvent(ImGuiKey_RightArrow, true);
    EXPECT(frame(Visible) && value == 0.75f);
    io.AddKeyEvent(ImGuiKey_RightArrow, false);
    EXPECT(!frame(Visible));
    io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, true);
    EXPECT(frame(OnePixel) && value == 0.5f && ImGui::IsAnyItemActive());
    io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, false);
    EXPECT(!frame(OnePixel) && value == 0.5f);
}

static int checkMouseSlider(bool mouseEnabled, skin::MenuPointer pointerMode, bool suppressCursorChange) {
    SDL_Window* window = SDL_CreateWindow("F1 slider test", 560, 336, SDL_WINDOW_HIDDEN);
    CHECK(window != nullptr);
    ImGuiContext* ctx = ImGui::CreateContext();
    CHECK(ImGui_ImplSDL3_InitForOther(window));
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    skin::init();
    skin::setUnit(1.0f);
    skin::setMenuMouse(mouseEnabled);
    skin::setMenuPointer(pointerMode);
    // Start opposite the expected flag to exercise both setting and clearing it.
    if (!suppressCursorChange) io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    constexpr int initialValue = 8;
    int value = initialValue;
    ImVec2 click;
    auto frame = [&]() {
        uiPointer::newFrame(skin::menuMouse());
        EXPECT(bool(io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange) == suppressCursorChange);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("sliderpane", nullptr, ImGuiWindowFlags_NoDecoration);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        click = ImFloor(ImVec2(start.x + ImGui::CalcItemWidth() * 0.25f,
                               start.y + ImGui::GetFrameHeight() * 0.5f));
        const bool edited = drawTestSlider(value);
        ImGui::End();
        ImGui::Render();
        finishTextures();
        return edited;
    };
    EXPECT(!frame() && value == initialValue);

    const SDL_WindowID windowId = SDL_GetWindowID(window);
    constexpr SDL_MouseID physicalMouse = 1;
    const ImVec2 noMouse(-FLT_MAX, -FLT_MAX);
    ImVec2 mouse = noMouse;
    bool emulatedMouse = false;
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = windowId;
    motion.motion.which = physicalMouse;
    motion.motion.x = click.x;
    motion.motion.y = click.y;
    uiPointer::processEvent(motion, 1.0f, mouse, emulatedMouse);
    EXPECT(!frame() && value == initialValue);
    const ImVec2 expectedMouse = mouseEnabled ? ImVec2(motion.motion.x, motion.motion.y) : noMouse;
    EXPECT(sameVec2(mouse, expectedMouse));
    EXPECT(sameVec2(io.MousePos, expectedMouse));

    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = windowId;
    button.button.which = physicalMouse;
    button.button.button = SDL_BUTTON_LEFT;
    button.button.down = true;
    uiPointer::processEvent(button, 1.0f, mouse, emulatedMouse);
    const bool pressedEdit = frame();
    EXPECT(io.MouseDown[0] == mouseEnabled);

    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.down = false;
    uiPointer::processEvent(button, 1.0f, mouse, emulatedMouse);
    const bool releasedEdit = frame();
    EXPECT(!io.MouseDown[0]);
    EXPECTF((pressedEdit || releasedEdit) == mouseEnabled && (value != initialValue) == mouseEnabled,
            "mouse input %s, slider value %d (initial %d)", mouseEnabled ? "on" : "off", value, initialValue);

    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext(ctx);
    SDL_DestroyWindow(window);
    return 0;
}

// The items for a name from the disk, each with the one for a label that it must look like.
struct NameItem {
    const char* what;
    bool (*name)(const char* name, int index, bool selected);
    bool (*label)(const char* label, bool selected);
};

static const NameItem nameItems[] = {
    {"selectableName", skin::selectableName,
     [](const char* label, bool selected) { return skin::selectable(label, selected); }},
    {"comboItemName", skin::comboItemName, skin::comboItem},
};

template <typename Draw>
static void widgetFrame(Draw draw) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("widgets", nullptr, ImGuiWindowFlags_NoDecoration);
    draw();
    ImGui::End();
    ImGui::Render();
    finishTextures();
}

struct DrawnItem {
    ImVec2 min, max;             // its rectangle
    ImVec2 layout, next;         // what a popup's size comes from, and where the next item goes
    std::vector<ImDrawVert> vertices;
};

// An item alone in the window, or beside a button; hovered: with the mouse on it.
template <typename Item>
static DrawnItem drawItem(Item item, bool hovered = false, bool beside = false) {
    DrawnItem drawn;
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    for (int frame = 0; frame < 4; frame++) {
        widgetFrame([&] {
            if (beside) {
                ImGui::Button("Beside");
                ImGui::SameLine();
            }
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            const ImVector<ImDrawVert>& vertices = window->DrawList->VtxBuffer;
            const int before = vertices.Size;
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning); // as Browse's files
            item();
            ImGui::PopStyleColor();
            drawn.min = ImGui::GetItemRectMin();
            drawn.max = ImGui::GetItemRectMax();
            drawn.layout = window->DC.CursorMaxPos;
            drawn.next = window->DC.CursorPos;
            drawn.vertices.assign(vertices.begin() + before, vertices.end());
        });
        if (hovered) io.AddMousePosEvent(drawn.min.x + 8.0f, drawn.min.y + 8.0f);
    }
    return drawn;
}

// Two names alike: each item is pressed alone, by the mouse and by Enter.
static void checkNamesAlike(const NameItem& item) {
    ImGuiIO& io = ImGui::GetIO();
    ImGuiID ids[2] = {};
    ImVec2 middle[2];
    auto frame = [&](bool focusFirst = false) {
        int pressed = 0;
        widgetFrame([&] {
            for (int i = 0; i < 2; i++) {
                if (item.name("My set", i, false)) pressed |= 1 << i;
                if (focusFirst && i == 0) ImGui::FocusItem();
                ids[i] = ImGui::GetItemID();
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                middle[i] = ImFloor(ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f));
            }
        });
        return pressed;
    };
    auto click = [&](int i) {
        io.AddMousePosEvent(middle[i].x, middle[i].y);
        int pressed = frame();
        io.AddMouseButtonEvent(0, true);
        pressed |= frame();
        io.AddMouseButtonEvent(0, false);
        return pressed | frame();
    };
    auto tap = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        int pressed = frame();
        io.AddKeyEvent(key, false);
        return pressed | frame();
    };

    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    EXPECTF(frame() == 0, "%s: pressed by nothing", item.what);
    EXPECTF(ids[0] != 0 && ids[1] != 0 && ids[0] != ids[1], "%s: ids %08x and %08x", item.what, ids[0], ids[1]);
    int pressed = click(1);
    EXPECTF(pressed == 2, "%s: a click on the second pressed %d", item.what, pressed);
    pressed = click(0);
    EXPECTF(pressed == 1, "%s: a click on the first pressed %d", item.what, pressed);

    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    frame(true);
    frame();
    ImGui::SetNavCursorVisible(true);
    EXPECTF(ImGui::GetCurrentContext()->NavId == ids[0], "%s: the first has the focus", item.what);
    pressed = tap(ImGuiKey_Enter);
    EXPECTF(pressed == 1, "%s: Enter on the first pressed %d", item.what, pressed);
    tap(ImGuiKey_DownArrow);
    pressed = tap(ImGuiKey_Enter);
    EXPECTF(pressed == 2, "%s: Enter on the second pressed %d", item.what, pressed);
    ImGui::SetNavCursorVisible(false);
}

// Every character is drawn, "##" and what follows it too.
static void checkWholeNames(const NameItem& item) {
    static constexpr const char* names[][2] = {{"##PS1", "hhPS1"}, {"a##b", "ahhb"}, {"x###a", "xhhha"}};
    for (const auto& [name, plain] : names) {
        const size_t drawn = drawItem([&] { item.name(name, 0, false); }).vertices.size();
        const size_t expected = drawItem([&] { item.name(plain, 0, false); }).vertices.size();
        EXPECTF(expected == 4 * std::strlen(plain), "%s: '%s' drew %zu vertices", item.what, plain, expected);
        EXPECTF(drawn == expected, "%s: '%s' drew %zu vertices, '%s' %zu", item.what, name, drawn, plain, expected);
    }
}

// A name that is a label too looks the same in both items, and takes the same place.
static void checkNameLikeLabel(const NameItem& item) {
    const std::string wide(200, 'W'); // wider than the window
    for (const char* name : {"My set", "My\nset", "", wide.c_str()}) {
        for (int state = 0; state < 8; state++) {
            const bool selected = state & 1, hovered = state & 2, beside = state & 4;
            const DrawnItem a = drawItem([&] { item.name(name, 0, selected); }, hovered, beside);
            // (An empty label needs an id of its own.)
            const DrawnItem b = drawItem([&] { item.label(name[0] ? name : "##empty", selected); }, hovered, beside);
            const std::string what = std::string(item.what) + " '" + std::string(name).substr(0, 8) + "'" +
                                     (selected ? " selected" : "") + (hovered ? " hovered" : "") + (beside ? " beside" : "");
            EXPECTF(sameVec2(a.min, b.min) && sameVec2(a.max, b.max), "%s: rectangle to %.2f, %.2f, not %.2f, %.2f",
                    what.c_str(), a.max.x, a.max.y, b.max.x, b.max.y);
            EXPECTF(sameVec2(a.layout, b.layout) && sameVec2(a.next, b.next), "%s: layout to %.2f, %.2f, not %.2f, %.2f",
                    what.c_str(), a.layout.x, a.layout.y, b.layout.x, b.layout.y);
            EXPECTF(a.vertices.size() == b.vertices.size() && (!name[0] || !a.vertices.empty()),
                    "%s: %zu vertices, not %zu", what.c_str(), a.vertices.size(), b.vertices.size());
            EXPECTF(a.vertices.size() == b.vertices.size() &&
                        std::equal(a.vertices.begin(), a.vertices.end(), b.vertices.begin(),
                                   [](const ImDrawVert& p, const ImDrawVert& q) {
                                       return sameVec2(p.pos, q.pos) && p.uv.x == q.uv.x && p.uv.y == q.uv.y && p.col == q.col;
                                   }),
                    "%s: the vertices differ", what.c_str());
        }
    }
}

static ImGuiContext* widgetContext() {
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = ImVec2(560, 336);
    io.DeltaTime = 1.0f / 60.0f;
    skin::setUnit(1.0f);
    return ctx;
}

// Switch in place, including a reload of the same pack and the A/B hotkey.
// Glyphs change in both palettes without resizing rows or controller prompts.
static void checkMenuArt() {
    ImGuiContext* ctx = widgetContext();
    discReady = true;
    EXPECT(skin::init());
    auto draw = []() {
        skin::refreshArt();
        ImGui::NewFrame();
        ImFont* font = skin::dialogueFont();
        ImFontGlyph* g = font->GetFontBaked(13)->FindGlyph('A');
        EXPECT(g && g->AdvanceX == 8);
        EXPECT(font->GetFontBaked(13)->FindGlyph(0xe000)->AdvanceX == 14);
        EXPECT(font->GetFontBaked(13)->FindGlyph(0xe004)->AdvanceX == 14);
        EXPECT(sameVec2(skin::spriteSize(skin::SPRITE_POINTER), ImVec2(8, 11)));
        ImFontAtlasRect rect;
        ImFontAtlas* atlas = ImGui::GetIO().Fonts;
        ImGui::SetNextWindowSize(ImVec2(300, 160));
        ImGui::Begin("Checkbox");
        bool checked = true;
        ImDrawList* list = ImGui::GetWindowDrawList();
        int first = list->VtxBuffer.Size;
        skin::checkbox("##check", &checked);
        EXPECT(list->VtxBuffer.Size >= first + 4);
        if (list->VtxBuffer.Size >= first + 4) {
            const ImDrawVert* box = &list->VtxBuffer[list->VtxBuffer.Size - 4];
            EXPECT(box[2].pos.x - box[0].pos.x == ImGui::GetFrameHeight());
            EXPECT(roundf((box[2].uv.x - box[0].uv.x) * atlas->TexData->Width) ==
                   13 * (packsShown && cel ? cel : 1));
        }
        ImGui::End();
        g = font->GetFontBaked(13)->FindGlyph('A');
        uint32_t color = 0;
        if (atlas->GetCustomRect(g->PackId, &rect))
            memcpy(&color, atlas->TexData->GetPixelsAt(rect.x, rect.y), 4);
        ImGui::Render();
        finishTextures();
        return color;
    };
    const uint32_t original = draw();
    EXPECT(original == IM_COL32_WHITE && frames == 1);
    packsShown = true;
    cel = 8;
    glyphs = 1;
    const uint32_t packed = draw();
    EXPECT(packed == IM_COL32(0, 0, 128, 255) && frames == 2 && foundGlyphs > 0);
    int count = foundGlyphs;
    EXPECT(draw() == packed && foundGlyphs == count && frames == 2);
    ++generation;
    EXPECT(draw() == packed && foundGlyphs > count && frames == 3);
    smooth = true;
    const uint32_t edge = draw();
    EXPECT(edge != original && edge != packed && frames == 3);
    packsShown = false;
    EXPECT(draw() == original && frames == 4);
    packsShown = true;
    cel = 0;
    EXPECT(draw() == edge && frames == 4);
    glyphs = 0;
    cel = 4;
    EXPECT(draw() == original && frames == 5);
    ImGui::DestroyContext(ctx);
}

static void checkNameItems() {
    ImGuiContext* ctx = widgetContext();
    for (const NameItem& item : nameItems) {
        checkWholeNames(item);
        checkNameLikeLabel(item);
        checkNamesAlike(item);
    }
    ImGui::DestroyContext(ctx);
}

// A plain dropdown: the selected row, the mouse and the keyboard can all be on different rows.
static void checkComboHighlight() {
    ImGuiContext* ctx = widgetContext();
    ImGuiIO& io = ImGui::GetIO();
    const char* labels[] = {"One", "Two", "Three", "Four"};
    ImVec2 button, rows[IM_COUNTOF(labels)];
    auto frame = [&] {
        std::string colors;
        widgetFrame([&] {
            if (!skin::beginCombo("##numbers", labels[1])) {
                button = GImGui->LastItemData.Rect.GetCenter();
                return;
            }
            const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
            for (int i = 0; i < IM_COUNTOF(labels); ++i) {
                const int start = vertices.Size;
                skin::comboItem(labels[i], i == 1);
                if (i == 1) ImGui::SetItemDefaultFocus();
                rows[i] = GImGui->LastItemData.Rect.GetCenter();
                bool purple = false, white = false;
                for (int j = start; j < vertices.Size; ++j) {
                    const ImU32 col = vertices[j].col;
                    purple |= col == IM_COL32(255, 48, 255, 255);
                    white |= col == ImGui::GetColorU32(ImGuiCol_Text);
                }
                colors += purple == white ? '?' : purple ? 'p' : 'w';
            }
            skin::endCombo();
        });
        return colors;
    };
    auto check = [&](const char* wanted, const char* what) {
        frame(); // Let the popup position and hover settle.
        const std::string seen = frame();
        EXPECTF(seen == wanted, "%s: dropdown colors %s, expected %s", what, seen.c_str(), wanted);
    };
    frame();
    io.AddMousePosEvent(button.x, button.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    check("wpww", "open by mouse");
    io.AddMousePosEvent(rows[3].x, rows[3].y);
    check("wwwp", "hover");
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    frame();
    io.AddKeyEvent(ImGuiKey_DownArrow, false);
    check("wwpw", "Down with the mouse parked");
    io.AddMousePosEvent(rows[0].x, rows[0].y);
    check("pwww", "move the mouse after Down");
    ImGui::DestroyContext(ctx);
}

static void checkDecimalInputs() {
    ImGuiContext* ctx = widgetContext();
    ImGuiIO& io = ImGui::GetIO();
    struct Field {
        const char* id;
        float width;
        int min, max, step, fast, initial, normal;
        int value = initial;
        ImRect rect{};
    } fields[] = {
        {"##ww", 68, 320, 16384, 16, 160, 1280, 1920},
        {"##wh", 68, 240, 16384, 16, 160, 720, 1080},
        {"##cw", 58, 1, 100, 1, 4, 16, 21},
        {"##ch", 58, 1, 100, 1, 4, 9, 11},
        {"##netplay-port", -1, 1024, 65535, 1, 100, 7461, 8000},
        {"##int-limits", -1, INT_MIN, INT_MAX, 16, 160, 1280, 1920},
    };
    // The first two pairs lose focus to Set or Use. Record what the button
    // sees on that frame. The port and the full-range step test use Enter.
    ImVec2 apply[2];
    int applied[4] = {};
    auto frame = [&] {
        widgetFrame([&] {
            for (int i = 0; i < IM_COUNTOF(fields); i++) {
                Field& f = fields[i];
                ImGui::SetNextItemWidth(f.width);
                skin::inputInt(f.id, &f.value, f.min, f.max, f.step, f.fast);
                f.rect = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                if (i < 4) ImGui::SameLine();
                if (i == 1 || i == 3) {
                    if (ImGui::Button(i == 1 ? "Set##size" : "Use##aspect")) {
                        applied[i - 1] = fields[i - 1].value;
                        applied[i] = f.value;
                    }
                    apply[i / 2] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()).GetCenter();
                }
            }
        });
    };
    auto click = [&](ImVec2 at, bool ctrl = false) {
        io.AddMousePosEvent(at.x, at.y);
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        if (ctrl) {
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            frame();
        }
    };
    auto tap = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };

    frame();
    for (int i = 0; i < IM_COUNTOF(fields); i++) {
        Field& f = fields[i];
        const float y = f.rect.GetCenter().y;
        auto edit = [&](const std::string& text, int expected) {
            const int before = f.value;
            click(ImVec2(f.rect.Min.x + 5, y));
            if (text.empty()) tap(ImGuiKey_Backspace);
            for (char c : text) {
                io.AddInputCharacter(c);
                frame();
                EXPECTF(f.value == before, "%s changed while typing %s", f.id, text.c_str());
            }
            ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetActiveID());
            EXPECTF(state && text == state->GetText(), "%s expected text '%s'", f.id, text.c_str());
            if (i < 4) {
                applied[i] = 0;
                click(apply[i / 2]);
                EXPECT(applied[i] == f.value);
                EXPECT(fields[i ^ 1].value == fields[i ^ 1].initial);
            } else {
                tap(ImGuiKey_Enter);
            }
            EXPECTF(f.value == expected, "%s '%s' stored %d, expected %d", f.id, text.c_str(), f.value, expected);
        };
        edit("-4294959296", f.min); // A negative that wrapped to positive 8000.
        for (const char* digits : {"4294968256", "4294967317", "4294975296", "18446744073709551616"}) {
            edit(digits, f.max);
            edit("-" + std::string(digits), f.min);
        }
        edit(std::to_string(f.normal), f.normal);
        edit("", f.normal);

        const float side = f.rect.GetHeight();
        const ImVec2 plus(f.rect.Max.x - side / 2, y);
        const ImVec2 minus(plus.x - side - ImGui::GetStyle().ItemInnerSpacing.x, y);
        for (bool ctrl : {false, true}) {
            click(plus, ctrl);
            EXPECT(f.value == f.normal + (ctrl ? f.fast : f.step));
            click(minus, ctrl);
            EXPECT(f.value == f.normal);
            f.value = f.max;
            click(plus, ctrl);
            EXPECT(f.value == f.max);
            f.value = f.min;
            click(minus, ctrl);
            EXPECT(f.value == f.min);
            f.value = f.normal;
        }
        f.value = f.initial;
    }
    ImGui::DestroyContext(ctx);
}

static int checkMenuUnit() {
    skin::setScalePercent(200);
    CHECK(skin::scalePercent() == 200);

    const float width = 320.0f * skin::menuUnitFor(639, 600);
    EXPECTF(width <= 639.0f, "menu width %.3f exceeds 639 pixels", width);
    const float height = 216.0f * skin::menuUnitFor(960, 431);
    EXPECTF(height <= 431.0f, "menu height %.3f exceeds 431 pixels", height);
    EXPECT(skin::menuUnitFor(640, 432) == 2.0f);
    EXPECT(skin::menuUnitFor(300, 200) == 1.0f);

    checkDecimalInputs();

    std::printf("skintest unit: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}

struct ScaleSettingsCase {
    const char* name;
    const char* ini;
    int scale;
    int font;
    bool overrides = false;
};

static constexpr ScaleSettingsCase scaleSettingsCases[] = {
    {"missing keys", "# Empty settings fixture\n", 100, 85},
    {"malformed values", "menu_scale=large\nmenu_font_scale=90px\n", 100, 85},
    {"below minimum", "menu_scale=-1\nmenu_font_scale=74\n", 50, 75},
    {"above maximum", "menu_scale=201\nmenu_font_scale=151\n", 200, 150},
    {"saved values", "menu_scale=120\nmenu_font_scale=95\n", 120, 95},
    {"overrides and setters", "menu_scale=120\nmenu_font_scale=95\n", 130, 110, true},
    {"reload saved values", nullptr, 200, 75},
};

static void expectScaleSettings(const char* step, int scale, int font) {
    const int actualScale = skin::scalePercent();
    const int actualFont = skin::fontScalePercent();
    EXPECTF(actualScale == scale, "%s: menu_scale was %d, expected %d", step, actualScale, scale);
    EXPECTF(actualFont == font, "%s: menu_font_scale was %d, expected %d", step, actualFont, font);
}

static void expectSavedSettings(const char* path, const char* step, const char* expected) {
    size_t size = 0;
    char* contents = static_cast<char*>(SDL_LoadFile(path, &size));
    EXPECTF(contents != nullptr && size == std::strlen(expected) && std::memcmp(contents, expected, size) == 0,
            "%s: expected settings.ini to contain\n%sactual contents:\n%s",
            step, expected, contents ? contents : "(could not read settings.ini)");
    SDL_free(contents);
}

static int checkScaleSettingsCase(const char* path, const ScaleSettingsCase& test) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_SCALE", test.overrides ? "130" : "", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_FONT_SCALE", test.overrides ? "110" : "", 1) == 0);
    const char* loadedPath = settingsPath();
    CHECK(loadedPath != nullptr && std::strcmp(loadedPath, path) == 0);
    expectScaleSettings(test.name, test.scale, test.font);

    if (test.overrides) {
        skin::setScalePercent(-1);
        expectSavedSettings(path, "set menu scale below minimum", "menu_scale=50\nmenu_font_scale=95\n");
        expectScaleSettings("set menu scale below minimum", 50, 110);
        EXPECT(settingsOverride("menu_scale") == nullptr);
        EXPECT(settingsOverride("menu_font_scale") != nullptr);

        skin::setFontScalePercent(151);
        expectSavedSettings(path, "set font scale above maximum", "menu_scale=50\nmenu_font_scale=150\n");
        expectScaleSettings("set font scale above maximum", 50, 150);
        EXPECT(settingsOverride("menu_font_scale") == nullptr);

        skin::setScalePercent(201);
        expectSavedSettings(path, "set menu scale above maximum", "menu_scale=200\nmenu_font_scale=150\n");
        expectScaleSettings("set menu scale above maximum", 200, 150);

        skin::setFontScalePercent(74);
        expectSavedSettings(path, "set font scale below minimum", "menu_scale=200\nmenu_font_scale=75\n");
        expectScaleSettings("set font scale below minimum", 200, 75);
    }
    return failures != 0;
}

static int checkScaleSettings(const char* exe, const char* scratch) {
    CHECK(scratch[0] != '\0');
    const std::string path = std::string(scratch) + "/settings.ini";
    // Settings loads once per process. The final child reloads the previous child's save.
    for (const auto& test : scaleSettingsCases) {
        std::fprintf(stderr, "skintest scale-settings: %s\n", test.name);
        if (test.ini) {
            CHECK(SDL_SaveFile(path.c_str(), test.ini, std::strlen(test.ini)));
        }
        const char* args[] = {exe, "scale-settings-case", path.c_str(), test.name, nullptr};
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != nullptr);
        int code = 1;
        const bool exited = SDL_WaitProcess(child, true, &code);
        SDL_DestroyProcess(child);
        EXPECTF(exited && code == 0, "%s failed (exit %d)", test.name, code);
    }
    return failures != 0;
}

static int checkToggleSettingsCase(const char* path, bool defaults) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_DARK", "", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_DESC_AUTOSCROLL", "", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_MOUSE", "", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_POINTER", "", 1) == 0);
    const char* loadedPath = settingsPath();
    CHECK(loadedPath != nullptr && std::strcmp(loadedPath, path) == 0);

    if (defaults) {
        EXPECT(!skin::darkWindows());
        EXPECT(skin::descAutoScroll());
        EXPECT(!skin::menuMouse());
        EXPECT(skin::menuPointer() == skin::MENU_POINTER_AUTO);
        EXPECT(!skin::menuPointerVisible(false));
        EXPECT(skin::menuPointerVisible(true));
        return failures != 0;
    }

    EXPECT(skin::darkWindows());
    EXPECT(!skin::descAutoScroll());
    EXPECT(skin::menuMouse());
    EXPECT(skin::menuPointer() == skin::MENU_POINTER_SHOW);
    EXPECT(skin::menuPointerVisible(false));
    EXPECT(skin::menuPointerVisible(true));

    CHECK(SDL_setenv_unsafe("XG_MENU_DARK", "0", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_DESC_AUTOSCROLL", "1", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_MENU_MOUSE", "0", 1) == 0);
    for (const int invalid : {-1, static_cast<int>(skin::MENU_POINTER_COUNT), 1000000}) {
        const std::string value = std::to_string(invalid);
        CHECK(SDL_setenv_unsafe("XG_MENU_POINTER", value.c_str(), 1) == 0);
        EXPECTF(skin::menuPointer() == skin::MENU_POINTER_AUTO,
                "menu_pointer=%d should fall back to AUTO", invalid);
    }
    CHECK(SDL_setenv_unsafe("XG_MENU_POINTER", "2", 1) == 0);
    EXPECT(!skin::darkWindows());
    EXPECT(skin::descAutoScroll());
    EXPECT(!skin::menuMouse());
    EXPECT(skin::menuPointer() == skin::MENU_POINTER_HIDE);
    EXPECT(!skin::menuPointerVisible(false));
    EXPECT(!skin::menuPointerVisible(true));

    // Save numeric values over the textual booleans so each write changes the file.
    skin::setDarkWindows(true);
    expectSavedSettings(path, "set dark windows",
                        "menu_dark=1\nmenu_desc_autoscroll=off\nmenu_mouse=on\nmenu_pointer=1\n");
    EXPECT(settingsOverride("menu_dark") == nullptr);
    EXPECT(skin::darkWindows());

    EXPECT(settingsOverride("menu_desc_autoscroll") != nullptr);
    skin::setDescAutoScroll(false);
    expectSavedSettings(path, "set description auto-scroll",
                        "menu_dark=1\nmenu_desc_autoscroll=0\nmenu_mouse=on\nmenu_pointer=1\n");
    EXPECT(settingsOverride("menu_desc_autoscroll") == nullptr);
    EXPECT(!skin::descAutoScroll());

    EXPECT(settingsOverride("menu_mouse") != nullptr);
    skin::setMenuMouse(true);
    expectSavedSettings(path, "set menu mouse",
                        "menu_dark=1\nmenu_desc_autoscroll=0\nmenu_mouse=1\nmenu_pointer=1\n");
    EXPECT(settingsOverride("menu_mouse") == nullptr);
    EXPECT(skin::menuMouse());

    EXPECT(settingsOverride("menu_pointer") != nullptr);
    skin::setMenuPointer(skin::MENU_POINTER_AUTO);
    expectSavedSettings(path, "set menu pointer",
                        "menu_dark=1\nmenu_desc_autoscroll=0\nmenu_mouse=1\nmenu_pointer=0\n");
    EXPECT(settingsOverride("menu_pointer") == nullptr);
    EXPECT(skin::menuPointer() == skin::MENU_POINTER_AUTO);
    EXPECT(!skin::menuPointerVisible(false));
    EXPECT(skin::menuPointerVisible(true));
    return failures != 0;
}

static int checkToggleSettings(const char* exe, const char* scratch) {
    CHECK(scratch[0] != '\0');
    const std::string path = std::string(scratch) + "/settings.ini";
    // Each child loads its own fixture before any accessor reads settings.
    for (const bool defaults : {true, false}) {
        const char* ini = defaults ? "# Empty settings fixture\n"
                                   : "menu_dark=on\nmenu_desc_autoscroll=off\nmenu_mouse=on\nmenu_pointer=1\n";
        CHECK(SDL_SaveFile(path.c_str(), ini, std::strlen(ini)));
        const char* name = defaults ? "defaults" : "reads and setters";
        const char* args[] = {exe, "toggle-settings-case", path.c_str(), name, nullptr};
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != nullptr);
        int code = 1;
        const bool exited = SDL_WaitProcess(child, true, &code);
        SDL_DestroyProcess(child);
        EXPECTF(exited && code == 0, "toggle-settings %s failed (exit %d)", name, code);
    }
    return failures != 0;
}

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "toggle-settings") == 0) {
        CHECK(argc == 3);
        return checkToggleSettings(argv[0], argv[2]);
    }
    if (argc >= 2 && std::strcmp(argv[1], "toggle-settings-case") == 0) {
        CHECK(argc == 4);
        return checkToggleSettingsCase(argv[2], std::strcmp(argv[3], "defaults") == 0);
    }
    if (argc >= 2 && std::strcmp(argv[1], "scale-settings") == 0) {
        CHECK(argc == 3);
        return checkScaleSettings(argv[0], argv[2]);
    }
    if (argc >= 2 && std::strcmp(argv[1], "scale-settings-case") == 0) {
        CHECK(argc == 4);
        for (const auto& test : scaleSettingsCases) {
            if (std::strcmp(argv[3], test.name) == 0) return checkScaleSettingsCase(argv[2], test);
        }
        std::fprintf(stderr, "unknown scale settings case: %s\n", argv[3]);
        return 1;
    }
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0);
    if (argc == 2 && std::strcmp(argv[1], "unit") == 0) return checkMenuUnit();

    // Keep the event pump's mouse motion and filter adjacent backend mouse events.
    {
        ImVector<ImGuiInputEvent> queue;
        const ImVec2 pumpPosition(12.0f, 34.0f);
        ImGuiInputEvent mouse;
        mouse.Type = ImGuiInputEventType_MousePos;
        mouse.Source = ImGuiInputSource_Mouse;
        mouse.MousePos.PosX = pumpPosition.x;
        mouse.MousePos.PosY = pumpPosition.y;
        queue.push_back(mouse);

        const int first = queue.Size;
        mouse.MousePos.PosX = 56.0f;
        queue.push_back(mouse);
        mouse.MousePos.PosX = 78.0f;
        queue.push_back(mouse);
        ImGuiInputEvent key;
        key.Type = ImGuiInputEventType_Key;
        key.Source = ImGuiInputSource_Keyboard;
        key.Key.Key = ImGuiKey_Escape;
        key.Key.Down = true;
        queue.push_back(key);

        uiPointer::discardQueuedMouse(queue, first);
        CHECK(queue.Size == 2);
        EXPECT(queue[0].Source == ImGuiInputSource_Mouse && queue[0].Type == ImGuiInputEventType_MousePos &&
               sameVec2(ImVec2(queue[0].MousePos.PosX, queue[0].MousePos.PosY), pumpPosition));
        EXPECT(queue[1].Source == ImGuiInputSource_Keyboard && queue[1].Type == ImGuiInputEventType_Key &&
               queue[1].Key.Key == ImGuiKey_Escape);
    }

    for (float target : {1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 7.0f}) {
        ImGuiContext* freshCtx = ImGui::CreateContext();
        ImGui::SetCurrentContext(freshCtx);
        skin::setUnit(target);
        const ImGuiStyle fresh = ImGui::GetStyle();
        ImGui::DestroyContext(freshCtx);

        ImGuiContext* cycledCtx = ImGui::CreateContext();
        ImGui::SetCurrentContext(cycledCtx);
        for (float step : {2.0f, 7.0f, 4.0f, 1.5f, 10.0f, 3.0f, target}) {
            skin::setUnit(step);
        }
        const ImGuiStyle& s = ImGui::GetStyle();
        EXPECT(skin::unit() == target);
        EXPECT(sameVec2(s.SeparatorTextPadding, fresh.SeparatorTextPadding));
        EXPECT(s.SeparatorTextBorderSize == fresh.SeparatorTextBorderSize);
        EXPECT(sameVec2(s.WindowPadding, fresh.WindowPadding));
        EXPECT(sameVec2(s.WindowMinSize, fresh.WindowMinSize));
        EXPECT(sameVec2(s.FramePadding, fresh.FramePadding));
        EXPECT(sameVec2(s.CellPadding, fresh.CellPadding));
        EXPECT(sameVec2(s.ItemSpacing, fresh.ItemSpacing));
        EXPECT(sameVec2(s.ItemInnerSpacing, fresh.ItemInnerSpacing));
        EXPECT(s.IndentSpacing == fresh.IndentSpacing);
        EXPECT(s.ColumnsMinSpacing == fresh.ColumnsMinSpacing);
        EXPECT(s.ScrollbarSize == fresh.ScrollbarSize);
        EXPECT(s.ScrollbarPadding == fresh.ScrollbarPadding);
        EXPECT(s.GrabMinSize == fresh.GrabMinSize);
        EXPECT(s.TabMinWidthShrink == fresh.TabMinWidthShrink);
        EXPECT(s.SeparatorSize == fresh.SeparatorSize);
        EXPECT(s.InputTextCursorSize == fresh.InputTextCursorSize);
        EXPECT(s.FontSizeBase == fresh.FontSizeBase);
        ImGui::DestroyContext(cycledCtx);
    }

    // Actual SeparatorText layout height across repeated scale switches.
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    skin::init();

    float firstAt4 = measureGroupFrame(4.0f);
    for (float step : {2.0f, 7.0f, 3.0f, 10.0f, 1.5f, 7.0f}) {
        measureGroupFrame(step);
    }
    float afterCycledAt4 = measureGroupFrame(4.0f);
    EXPECTF(std::fabs(afterCycledAt4 - firstAt4) < 0.01f, "got %.2f vs %.2f", afterCycledAt4, firstAt4);
    EXPECTF(afterCycledAt4 <= 44.0f * 4.0f, "span %.2f exceeded compact group height", afterCycledAt4);

    // Menu font size scales FontSizeBase independently and clamps to [75, 150].
    skin::setFontScalePercent(125);
    EXPECT(skin::fontScalePercent() == 125);
    skin::setUnit(4.0f);
    EXPECTF(std::fabs(ImGui::GetStyle().FontSizeBase - 13.0f * 4.0f * 1.25f) < 0.01f,
            "got %.2f", ImGui::GetStyle().FontSizeBase);
    skin::setFontScalePercent(50);
    EXPECT(skin::fontScalePercent() == skin::FONT_SCALE_MIN);
    skin::setFontScalePercent(250);
    EXPECT(skin::fontScalePercent() == skin::FONT_SCALE_MAX);
    skin::setFontScalePercent(skin::FONT_SCALE_DEFAULT);
    EXPECT(skin::fontScalePercent() == 85);
    skin::setUnit(4.0f);
    EXPECTF(std::fabs(ImGui::GetStyle().FontSizeBase - 13.0f * 4.0f * 0.85f) < 0.01f,
            "got %.2f", ImGui::GetStyle().FontSizeBase);
    skin::setFontScalePercent(100);
    skin::setUnit(4.0f);
    EXPECTF(std::fabs(ImGui::GetStyle().FontSizeBase - 13.0f * 4.0f) < 0.01f,
            "got %.2f", ImGui::GetStyle().FontSizeBase);

    // skin::checkbox bakes bevel+red sprites into the current font atlas and toggles on click.
    {
        bool off = false, on = true;
        ImGuiIO& curIo = ImGui::GetIO();
        curIo.DisplaySize = ImVec2(560.0f * 4.0f, 336.0f * 4.0f);
        curIo.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(curIo.DisplaySize);
        ImGui::Begin("checkpane", nullptr, ImGuiWindowFlags_NoDecoration);
        ImVec2 startPos = ImGui::GetCursorScreenPos();
        EXPECT(!skin::checkbox("Every Gear", &off));
        ImVec2 boxEnd = ImGui::GetItemRectMax();
        EXPECTF(std::fabs((boxEnd.y - startPos.y) - ImGui::GetFrameHeight()) < 0.5f,
                "height %.2f vs %.2f", boxEnd.y - startPos.y, ImGui::GetFrameHeight());
        EXPECT(!skin::checkbox("Party in its Gears", &on));
        ImGui::End();
        ImGui::Render();
        finishTextures();

        // Hover first so ImGui tracks the window/item, then press and release to toggle.
        curIo.AddMousePosEvent(startPos.x + 8.0f, startPos.y + 8.0f);
        auto runCheckboxFrame = [&]() {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(curIo.DisplaySize);
            ImGui::Begin("checkpane", nullptr, ImGuiWindowFlags_NoDecoration);
            bool toggled = skin::checkbox("Every Gear", &off);
            ImGui::End();
            ImGui::Render();
            finishTextures();
            return toggled;
        };
        EXPECT(!runCheckboxFrame());
        curIo.AddMouseButtonEvent(0, true);
        runCheckboxFrame();
        curIo.AddMouseButtonEvent(0, false);
        bool changed = runCheckboxFrame();
        EXPECT(changed && off);

        // Verify the baked 13x13 bevel+red sprite was actually added to the font atlas.
        ImTextureData* tex = curIo.Fonts->TexData;
        EXPECT(tex != nullptr && tex->Format == ImTextureFormat_RGBA32);
        bool foundBevel = false, foundRed = false;
        if (tex != nullptr && tex->Pixels != nullptr) {
            const uint32_t bevel = IM_COL32(204, 204, 218, 255);
            const uint32_t red = IM_COL32(248, 56, 56, 255);
            const uint32_t redHot = IM_COL32(255, 76, 76, 255);
            for (int y = 0; y < tex->Height; y++) {
                const uint32_t* row = (const uint32_t*)tex->GetPixelsAt(0, y);
                for (int x = 0; x < tex->Width; x++) {
                    if (row[x] == bevel) foundBevel = true;
                    if (row[x] == red || row[x] == redHot) foundRed = true;
                }
            }
        }
        EXPECT(foundBevel && foundRed);
    }

    // Arrows and D-pad directions edit a focused slider without activating it.
    {
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        const char* button = "Reset";
        int value = 8;
        auto frame = [&](const char* focused = nullptr) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::Begin("sliderpane", nullptr, ImGuiWindowFlags_NoDecoration);
            if (focused) {
                const ImGuiContext& g = *ImGui::GetCurrentContext();
                EXPECTF(g.NavCursorVisible && g.NavWindow == g.CurrentWindow &&
                            g.NavId == ImGui::GetID(focused), "expected focus on %s", focused);
                EXPECT(g.ActiveId == 0);
            }
            bool edited = drawTestSlider(value);
            ImGui::Button(button);
            ImGui::End();
            ImGui::Render();
            finishTextures();
            return edited;
        };
        auto tap = [&](ImGuiKey key, const char* focused, int expectedValue, bool expectedEdit) {
            io.AddKeyEvent(key, true);
            bool edited = frame(focused);
            EXPECTF(edited == expectedEdit && value == expectedValue,
                    "%s: value %d (expected %d), edited %d (expected %d)",
                    ImGui::GetKeyName(key), value, expectedValue, edited, expectedEdit);
            io.AddKeyEvent(key, false);
            EXPECT(!frame() && value == expectedValue);
        };

        // Let ImGui assign default focus to the first row and show the nav cursor.
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        EXPECT(!frame());
        EXPECT(!frame());
        ImGui::SetNavCursorVisible(true);
        tap(ImGuiKey_LeftArrow, slider, 5, true);
        tap(ImGuiKey_RightArrow, slider, 8, true);
        tap(ImGuiKey_GamepadDpadLeft, slider, 5, true);
        tap(ImGuiKey_GamepadDpadRight, slider, 8, true);
        tap(ImGuiKey_GamepadDpadRight, slider, 10, true);
        tap(ImGuiKey_GamepadDpadRight, slider, 10, false);

        // Move off the bound so an accidental edit on the button would change the value.
        tap(ImGuiKey_LeftArrow, slider, 7, true);
        tap(ImGuiKey_DownArrow, slider, 7, false);
        tap(ImGuiKey_RightArrow, button, 7, false);
        checkGrabbedShaderSlider(false);
        checkGrabbedShaderSlider(true);
        checkClippedFloatSlider();
        checkSnappedSliders();
    }

    ImGui::DestroyContext(ctx);

    checkNameItems();
    checkComboHighlight();

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    CHECK(SDL_InitSubSystem(SDL_INIT_VIDEO));
    const int showResult = checkMouseSlider(false, skin::MENU_POINTER_SHOW, false);
    const int hideResult = checkMouseSlider(true, skin::MENU_POINTER_HIDE, true);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    checkMenuArt();
    std::printf("skintest: %d checks, %d failed\n", checks, failures);
    return showResult || hideResult || failures != 0;
}
