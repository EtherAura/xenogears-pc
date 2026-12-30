#pragma once

#include "imgui.h"

namespace menu::backlog_close {

struct State {
    bool chordWas = true; // Let go of the opening chord before it can close the viewer.
    bool triangleWas = true;
    bool alternate = false;
};

// Triangle belongs to this opening of the viewer. Ignore a button held
// on entry, including one still down after a live language swap.
inline bool switchLanguage(State& state, bool triangle, bool available) {
    const bool change = available && triangle && !state.triangleWas;
    state.triangleWas = triangle;
    if (change) state.alternate = !state.alternate;
    return change;
}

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
