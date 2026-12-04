#ifndef PORT_UI_SETTINGS_PAGING_H
#define PORT_UI_SETTINGS_PAGING_H

#include "imgui_internal.h"

#include <cstdio>
#include <string>
#include <vector>

namespace menu {

inline constexpr char settingsPageKeyLabel[] = "PageUp/PageDown";

struct SettingsLegendPart {
    char text[128] = {};
    float offset = 0;
};

struct SettingsLegend {
    SettingsLegendPart variants[5][6];

    SettingsLegend(const char* choose, const char* back, const char* move, const char* section,
                   const char* reset, bool paging, const char* const actions[6]) {
        const char* keys[] = {choose, back, move, section, reset, paging ? settingsPageKeyLabel : ""};
        const bool show[5][6] = {
            {true, true, true, true, true, true},
            {true, true, true, false, true, true},
            {true, true, false, false, true, false},
            {true, true, false, false, false, false},
            {true, false, false, false, false, false},
        };
        for (int v = 0; v < 5; v++) {
            for (int i = 0; i < 6; i++) {
                if (show[v][i] && keys[i][0])
                    std::snprintf(variants[v][i].text, sizeof(variants[v][i].text), "%s: %s", keys[i], actions[i]);
            }
        }
    }

    int fit(float room) {
        const float gap = ImGui::CalcTextSize("  ").x;
        for (int v = 0; v < 5; v++) {
            float width = 0;
            for (SettingsLegendPart& part : variants[v]) {
                if (!part.text[0]) continue;
                if (width > 0) width += gap;
                part.offset = width;
                width += ImGui::CalcTextSize(part.text).x;
            }
            if (width <= room) return v;
        }
        return 4;
    }
};

inline void appendSettingsPagingHelp(std::string& text, bool paging, const char* action) {
    if (paging) {
        text += '\n';
        text += settingsPageKeyLabel;
        text += ": ";
        text += action;
    }
}

inline constexpr char optionHelpPopup[] = "Option help";

inline void openOptionHelp(bool requested) {
    if (requested || ImGui::IsKeyPressed(ImGuiKey_H, false))
        ImGui::OpenPopup(optionHelpPopup);
}

class SettingsPaging {
public:
    // Before NewFrame: reserve just these keys, before ImGui's built-in page
    // navigation can score items or fall back to scrolling an empty pane.
    void reserve(ImGuiWindow* pane) {
        for (ImGuiKey key : keys) {
            ImGuiKeyOwnerData* data = ImGui::GetKeyOwnerData(GImGui, key);
            if (owner && data->OwnerNext == owner)
                ImGui::SetKeyOwner(key, ImGuiKeyOwner_NoOwner);
            // NewFrame uses OwnerNext. OwnerCurr can still name a control
            // that released the key during the preceding frame.
            if (pane && data->OwnerNext == ImGuiKeyOwner_NoOwner && !data->LockUntilRelease)
                ImGui::SetKeyOwner(key, pane->ID);
        }
        owner = pane ? pane->ID : 0;
    }

    void begin(ImGuiWindow* pane) {
        ImGuiContext& g = *GImGui;
        if (pane->ID != owner || g.NavWindow != pane || g.NavLayer != ImGuiNavLayer_Main ||
            g.NavMoveSubmitted || g.NavInitRequest || ImGui::IsAnyItemActive()) return;
        const bool up = pressed(keys[0]), down = pressed(keys[1]);
        if (up == down) return;
        window = pane;
        direction = down ? 1 : -1;
    }

    void block() {
        if (window != ImGui::GetCurrentWindow() || GImGui->NavWindow != window) return;
        collect();
        // Ask ImGui for the first navigable item in this block, including
        // offscreen controls. The probe is canceled at the block boundary.
        ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down,
            ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi, ImGuiScrollFlags_None);
        GImGui->NavTabbingDir = 1;
        GImGui->NavTabbingCounter = 1;
        probing = true;
    }

    bool finish(bool allowed) {
        if (!window) return false;
        ImGuiContext& g = *GImGui;
        collect();
        bool moved = false;
        if (allowed && g.NavWindow == window && !rows.empty()) {
            const float current = window->NavRectRel[g.NavLayer].GetCenter().y;
            int from = -1;
            for (int i = 0; g.NavId && i < (int)rows.size(); i++) {
                if (rows[i].ID == g.NavId) {
                    from = i;
                    break;
                }
                if (rows[i].RectRel.GetCenter().y <= current) from = i;
            }
            int to = from < 0 ? 0 : from;
            if (from >= 0) {
                const float view = window->InnerRect.GetHeight();
                const float limit = current + direction * view;
                for (int i = from + direction; i >= 0 && i < (int)rows.size(); i += direction) {
                    if (to != from && direction * (rows[i].RectRel.GetCenter().y - limit) > 0) break;
                    to = i;
                }
            }
            if (to != from) {
                const ImGuiNavItemData& item = rows[to];
                ImGui::SetNavID(item.ID, g.NavLayer, item.FocusScopeId, item.RectRel);
                ImGui::SetNavCursorVisible(true);
                moved = true;
            }
            ImGui::ScrollToRect(window, ImGui::WindowRectRelToAbs(window, window->NavRectRel[g.NavLayer]),
                ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent);
        }
        rows.clear();
        window = nullptr;
        return moved;
    }

private:
    static constexpr ImGuiKey keys[] = {ImGuiKey_PageUp, ImGuiKey_PageDown};
    ImGuiID owner = 0;
    ImGuiWindow* window = nullptr;
    std::vector<ImGuiNavItemData> rows;
    int direction = 0;
    bool probing = false;

    bool pressed(ImGuiKey key) const {
        return ImGui::GetKeyOwner(key) == owner && ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, owner);
    }

    void collect() {
        if (!probing) return;
        ImGuiContext& g = *GImGui;
        if (g.NavWindow == window) {
            const ImGuiNavItemData& item = g.NavMoveResultLocal;
            if (item.ID && item.Window == window) rows.push_back(item);
            ImGui::NavMoveRequestCancel();
        }
        probing = false;
    }
};

} // namespace menu

#endif
