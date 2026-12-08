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

// The help line for the jump between a page's groups (keys: L2/R2's glyphs, or Ctrl and the arrows).
inline void appendSettingsGroupHelp(std::string& text, bool paging, const char* keys, const char* action) {
    if (paging) {
        text += '\n';
        text += keys;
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
    // Up and Down too while Ctrl is held (Ctrl+Up/Down: the groups), so that ImGui's own navigation
    // does not move a row as well (Ctrl as of the last frame: NewFrame reads this frame's).
    void reserve(ImGuiWindow* pane) {
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        for (ImGuiKey key : keys) {
            ImGuiKeyOwnerData* data = ImGui::GetKeyOwnerData(GImGui, key);
            if (owner && data->OwnerNext == owner)
                ImGui::SetKeyOwner(key, ImGuiKeyOwner_NoOwner);
            const bool arrow = key == ImGuiKey_UpArrow || key == ImGuiKey_DownArrow;
            // NewFrame uses OwnerNext. OwnerCurr can still name a control
            // that released the key during the preceding frame.
            if (pane && (!arrow || ctrl) && data->OwnerNext == ImGuiKeyOwner_NoOwner && !data->LockUntilRelease)
                ImGui::SetKeyOwner(key, pane->ID);
        }
        owner = pane ? pane->ID : 0;
    }

    void begin(ImGuiWindow* pane) {
        ImGuiContext& g = *GImGui;
        if (pane->ID != owner || g.NavWindow != pane || g.NavLayer != ImGuiNavLayer_Main ||
            g.NavMoveSubmitted || g.NavInitRequest || ImGui::IsAnyItemActive()) return;
        // A page: PageUp/PageDown. A group: L2/R2, or Ctrl+Up/Down.
        const int page = (int)pressed(ImGuiKey_PageDown) - (int)pressed(ImGuiKey_PageUp);
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        const int group = (int)(ImGui::IsKeyPressed(ImGuiKey_GamepadR2, ImGuiInputFlags_Repeat) ||
                                (ctrl && pressed(ImGuiKey_DownArrow))) -
                          (int)(ImGui::IsKeyPressed(ImGuiKey_GamepadL2, ImGuiInputFlags_Repeat) ||
                                (ctrl && pressed(ImGuiKey_UpArrow)));
        if (page == 0 && group == 0) return;
        window = pane;
        groups = page == 0;
        direction = page != 0 ? page : group;
    }

    // The next block() begins a group (its heading's block).
    void heading() { headingNext = true; }

    // The last finish() that moved went to a group (L2/R2, Ctrl+Up/Down), not a page.
    bool movedByGroup() const { return byGroup; }

    // This frame's L2/R2 or Ctrl+Up/Down (begin()): 1 next, -1 previous, 0 none. cancel(): the caller
    // takes it (a category page's next category), so no row moves.
    int groupStep() const { return window && groups ? direction : 0; }
    void cancel() { window = nullptr; }

    void block() {
        const bool head = headingNext;
        headingNext = false;
        if (window != ImGui::GetCurrentWindow() || GImGui->NavWindow != window) return;
        collect();
        // Ask ImGui for the first navigable item in this block, including
        // offscreen controls. The probe is canceled at the block boundary.
        ImGui::NavMoveRequestSubmit(ImGuiDir_None, ImGuiDir_Down,
            ImGuiNavMoveFlags_IsTabbing | ImGuiNavMoveFlags_FocusApi, ImGuiScrollFlags_None);
        GImGui->NavTabbingDir = 1;
        GImGui->NavTabbingCounter = 1;
        probing = true;
        probeHeading = head || headingCarried; // (a heading whose own row the cursor cannot take)
        headingCarried = false;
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
            if (groups) {
                to = groupTarget(from);
            } else if (from >= 0) {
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
            byGroup = moved && groups;
            ImGui::ScrollToRect(window, ImGui::WindowRectRelToAbs(window, window->NavRectRel[g.NavLayer]),
                ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent);
        }
        rows.clear();
        heads.clear();
        headingCarried = false;
        window = nullptr;
        return moved;
    }

private:
    static constexpr ImGuiKey keys[] = {ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    ImGuiID owner = 0;
    ImGuiWindow* window = nullptr;
    std::vector<ImGuiNavItemData> rows;
    std::vector<bool> heads; // rows[i] is the first of a group
    int direction = 0;
    bool groups = false;      // this move goes by groups, not by pages
    bool byGroup = false;
    bool probing = false;
    bool probeHeading = false; // the block being probed begins a group
    bool headingNext = false;
    bool headingCarried = false;

    // The first row of the next group (direction 1), or of the one before the cursor's (-1: from
    // the first group, its own first row). from: the cursor's row, or -1. The cursor's row when none.
    int groupTarget(int from) const {
        const int n = (int)rows.size();
        if (direction > 0) {
            for (int i = from + 1; i < n; i++)
                if (heads[i]) return i;
            return from < 0 ? 0 : from;
        }
        int current = -1;
        for (int i = 0; i <= from && i < n; i++)
            if (heads[i]) current = i;
        for (int i = current - 1; i >= 0; i--)
            if (heads[i]) return i;
        return current >= 0 ? current : (from < 0 ? 0 : from);
    }

    bool pressed(ImGuiKey key) const {
        return ImGui::GetKeyOwner(key) == owner && ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, owner);
    }

    void collect() {
        if (!probing) return;
        ImGuiContext& g = *GImGui;
        if (g.NavWindow == window) {
            const ImGuiNavItemData& item = g.NavMoveResultLocal;
            if (item.ID && item.Window == window) {
                rows.push_back(item);
                heads.push_back(probeHeading);
            } else if (probeHeading) {
                headingCarried = true; // the group begins at its first row the cursor can take
            }
            ImGui::NavMoveRequestCancel();
        }
        probing = false;
    }
};

} // namespace menu

#endif
