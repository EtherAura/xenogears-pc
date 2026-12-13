#pragma once

#include "imgui.h"

namespace menu::backlog_close {

struct State {
    bool chordWas = true; // Let go of the opening chord before it can close the viewer.
};

inline bool requested(State& state, bool chord) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool close = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
                       ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                       (ImGui::IsKeyPressed(ImGuiKey_H, false) && !io.KeyCtrl && !io.KeyAlt && !io.KeyShift) ||
                       (chord && !state.chordWas);
    state.chordWas = chord;
    return close;
}

} // namespace menu::backlog_close
