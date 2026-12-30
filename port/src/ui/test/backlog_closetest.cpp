#include "ui/backlog_close.h"

#undef NDEBUG // Keep these assertions active in Release builds.
#include <cassert>
#include <initializer_list>

int main() {
    using namespace menu::backlog_close;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(320, 240);
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    assert(io.Fonts->Build());

    State state;
    assert(!switchLanguage(state, true, true) && !state.alternate);
    assert(!switchLanguage(state, false, true));
    assert(switchLanguage(state, true, true) && state.alternate);
    for (int i = 0; i < 60; i++) assert(!switchLanguage(state, true, true) && state.alternate);
    assert(!switchLanguage(state, false, true));
    assert(switchLanguage(state, true, true) && !state.alternate);
    assert(!switchLanguage(state, false, true));
    assert(switchLanguage(state, true, true) && state.alternate);
    state = {}; // Close on the alternate, reopen with Triangle held.
    assert(!switchLanguage(state, true, true) && !state.alternate);
    assert(!switchLanguage(state, false, false));
    assert(!switchLanguage(state, true, false) && !state.alternate);

    auto frame = [&](bool chord = false) {
        ImGui::NewFrame();
        const bool close = requested(state, chord);
        ImGui::EndFrame();
        return close;
    };

    assert(!frame(true)); // The opening Select+Square chord is still held.
    assert(!frame(true));
    assert(!frame());
    assert(frame(true));
    assert(!frame(true));
    assert(!frame());

    for (ImGuiKey key : {ImGuiKey_Escape, ImGuiKey_GamepadFaceRight, ImGuiKey_H}) {
        io.AddKeyEvent(key, true);
        assert(frame());

        bool repeated = false;
        for (int i = 0; i < 60; ++i) {
            ImGui::NewFrame();
            repeated |= ImGui::IsKeyPressed(key, true);
            assert(!requested(state, false));
            ImGui::EndFrame();
        }
        assert(repeated); // ImGui emitted a repeat while the close query stayed false.

        io.AddKeyEvent(key, false);
        assert(!frame());
    }

    for (ImGuiKey mod : {ImGuiMod_Ctrl, ImGuiMod_Alt, ImGuiMod_Shift}) {
        io.AddKeyEvent(mod, true);
        io.AddKeyEvent(ImGuiKey_H, true);
        ImGui::NewFrame();
        assert((io.KeyMods & mod) && ImGui::IsKeyPressed(ImGuiKey_H, false));
        assert(!requested(state, false));
        ImGui::EndFrame();

        io.AddKeyEvent(ImGuiKey_H, false);
        io.AddKeyEvent(mod, false);
        assert(!frame());
    }

    ImGui::DestroyContext();
}
