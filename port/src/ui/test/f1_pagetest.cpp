#include "ui/menu.h"
#include "ui/settings_paging.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "ui_f1_pagetest: %s\n", message);
    std::exit(1);
}

struct Fixture {
    menu::SettingsPaging paging;
    ImGuiWindow* pane = nullptr;
    ImGuiID ids[12] = {};
    ImRect rects[12];
    float height;
    unsigned disabled;
    int count;
    bool grouped;
    unsigned headings = 0; // rows that begin a group (their heading's block)

    Fixture(float height, unsigned disabled = 0, int count = 12, bool grouped = false)
        : height(height), disabled(disabled), count(count), grouped(grouped) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.Fonts->Build();
        ImGui::GetStyle().WindowBorderSize = 0;
        ImGui::GetStyle().WindowPadding = ImVec2(0, 0);
        ImGui::GetStyle().ItemSpacing.y = 0;
        ImGui::GetStyle().CellPadding.y = 0;
        frame();
        frame();
    }

    ~Fixture() { ImGui::DestroyContext(); }

    bool frame(bool cancelGroup = false, bool checkPagePriority = false) {
        menu::setFrameTiming(ImGui::GetIO(), 1.0f / 60.0f);
        paging.reserve(pane);
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(200, height));
        if (!pane) ImGui::SetNextWindowFocus();
        ImGui::Begin("settings", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar);
        pane = ImGui::GetCurrentWindow();
        paging.begin(pane);
        if (checkPagePriority) {
            check(ImGui::IsKeyPressed(ImGuiKey_PageDown, false) && ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false),
                  "PageDown and R2 did not arrive in the same frame");
            check(paging.groupStep() == 0, "PageDown and R2 exposed a category shortcut");
        }
        if (cancelGroup) {
            // The category takes the shortcut before drawing its rows.
            check(paging.groupStep() == 1, "category did not receive the forward group step");
            paging.cancel();
            check(paging.groupStep() == 0, "group step remained available after cancellation");
        }
        if (grouped) {
            drawRow(0, false);
            paging.block(); // shared layout block for the whole table
            if (ImGui::BeginTable("Memory Cards", 2, ImGuiTableFlags_RowBg)) {
                for (int row = 1; row < count - 1; row++) {
                    ImGui::TableNextRow(0, 20);
                    ImGui::TableSetColumnIndex(0);
                    drawRow(row, true);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted("Details");
                }
                ImGui::EndTable();
            }
            drawRow(count - 1, false);
        } else {
            for (int row = 0; row < count; row++) drawRow(row, false);
        }
        const bool moved = paging.finish(true);
        ImGui::End();
        ImGui::EndFrame();
        return moved;
    }

    void drawRow(int row, bool inTable) {
        ImGui::PushID(row);
        if (headings & (1u << row)) paging.heading();
        paging.block(); // paging boundary even when there is no new layout block
        if (row == 8) {
            ImGui::Dummy(ImVec2(50, 20)); // a heading, with no focusable item
        } else {
            ImGui::BeginDisabled((disabled & (1u << row)) != 0);
            if (inTable)
                ImGui::Selectable("Option", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(50, 20));
            else
                ImGui::Button("Option", ImVec2(100, 20));
            ImGui::EndDisabled();
            ids[row] = ImGui::GetItemID();
            rects[row] = GImGui->LastItemData.NavRect;
        }
        ImGui::PopID();
    }

    void select(int row) {
        ImGui::SetNavID(ids[row], ImGuiNavLayer_Main, pane->NavRootFocusScopeId,
                       ImGui::WindowRectAbsToRel(pane, rects[row]));
    }

    void press(ImGuiKey key, int expected, bool moves = true) {
        ImGui::GetIO().AddKeyEvent(key, true);
        const bool moved = frame();
        int at = -1;
        for (int i = 0; i < count; i++)
            if (ids[i] && GImGui->NavId == ids[i]) at = i;
        if (moved != moves || GImGui->NavId != (expected < 0 ? 0 : ids[expected]))
            std::fprintf(stderr, "ui_f1_pagetest: %s: expected row %d (%s), got row %d (%s)\n", ImGui::GetKeyName(key),
                         expected, moves ? "a move" : "no move", at, moved ? "a move" : "no move");
        check(moved == moves, "unexpected page movement");
        check(GImGui->NavId == (expected < 0 ? 0 : ids[expected]), "unexpected landing row");
        ImGui::GetIO().AddKeyEvent(key, false);
        frame();
        if (expected >= 0) {
            check(GImGui->NavId == ids[expected], "a second navigation request changed the landing row");
            check(pane->InnerRect.Contains(rects[expected]), "scroll did not reveal the landing row");
        } else {
            check(pane->Scroll.y == 0, "empty selection scrolled");
        }
    }
};

// L2/R2 and Ctrl+Up/Down: the next group's first row, or the one before the cursor's group's
// (from inside the first group, its own first row); plain Up and Down still move one row.
void checkGroups() {
    {
        Fixture f(100);
        f.headings = (1u << 0) | (1u << 4) | (1u << 9);
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad; // (else ImGui drops the triggers, as feedButtons says)
        f.select(0);
        f.press(ImGuiKey_GamepadR2, 4);
        f.press(ImGuiKey_GamepadR2, 9);
        f.press(ImGuiKey_GamepadR2, 9, false);
        f.press(ImGuiKey_GamepadL2, 4);
        f.select(6);
        f.press(ImGuiKey_GamepadL2, 0);
        f.select(2);
        f.press(ImGuiKey_GamepadL2, 0);
        f.press(ImGuiKey_GamepadL2, 0, false);
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_LeftCtrl, true);
        f.frame();
        f.press(ImGuiKey_DownArrow, 4);
        f.press(ImGuiKey_DownArrow, 9);
        f.press(ImGuiKey_UpArrow, 4);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        io.AddKeyEvent(ImGuiKey_LeftCtrl, false);
        f.frame();
        f.frame();
        io.AddKeyEvent(ImGuiKey_DownArrow, true);
        check(!f.frame(), "plain Down moved by groups");
        io.AddKeyEvent(ImGuiKey_DownArrow, false);
        f.frame();
        check(GImGui->NavId == f.ids[5], "plain Down did not move one row");
    }
    {
        // A group whose first row is disabled begins at its first row the cursor can take.
        Fixture f(100, 1u << 4);
        f.headings = (1u << 0) | (1u << 4) | (1u << 9);
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
        f.select(0);
        f.press(ImGuiKey_GamepadR2, 5);
        f.press(ImGuiKey_GamepadR2, 9);
        f.press(ImGuiKey_GamepadL2, 5);
    }
    {
        Fixture none(100);
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
        none.select(2);
        none.press(ImGuiKey_GamepadR2, 2, false); // a page without groups: the cursor stays
    }
}

void checkGroupCancellation() {
    Fixture f(100);
    f.headings = (1u << 0) | (1u << 4) | (1u << 9);
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    f.select(0);
    io.AddKeyEvent(ImGuiKey_GamepadR2, true);
    check(!f.frame(true), "cancelled group step reported a row move");
    check(GImGui->NavId == f.ids[0], "cancelled group step changed the selected row");

    io.AddKeyEvent(ImGuiKey_GamepadR2, false);
    check(!f.frame(), "releasing the cancelled shortcut reported a row move");
    check(GImGui->NavId == f.ids[0], "releasing the cancelled shortcut changed the selected row");
    f.press(ImGuiKey_GamepadR2, 4);
}

void checkPageDownPriority() {
    Fixture f(100);
    f.headings = (1u << 0) | (1u << 4) | (1u << 9);
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    f.select(0);
    io.AddKeyEvent(ImGuiKey_PageDown, true);
    io.AddKeyEvent(ImGuiKey_GamepadR2, true);
    check(f.frame(false, true), "PageDown and R2 did not report a row move");
    // PageDown lands on row 5, while the next group starts at row 4.
    check(GImGui->NavId == f.ids[5], "PageDown and R2 did not land on viewport row 5");
    check(!f.paging.movedByGroup(), "PageDown and R2 reported a group move");

    io.AddKeyEvent(ImGuiKey_PageDown, false);
    io.AddKeyEvent(ImGuiKey_GamepadR2, false);
    check(!f.frame(), "releasing PageDown and R2 reported a row move");
    check(GImGui->NavId == f.ids[5], "releasing PageDown and R2 changed the selected row");
}

void checkHeldDpadDown() {
    Fixture f(200);
    f.select(1);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    bool wasDown = false;
    auto sample = [&](int age, bool down, bool expectMove) {
        menu::feedNavButton(io, ImGuiKey_GamepadDpadDown, down, wasDown, false, false);
        f.frame();
        const ImGuiContext& g = *GImGui;
        if (g.NavMoveSubmitted != expectMove ||
            (expectMove && (g.NavMoveDir != ImGuiDir_Down || g.NavInputSource != ImGuiInputSource_Gamepad))) {
            std::fprintf(stderr, "ui_f1_pagetest: %s D-pad Down at age %d, expected %s\n",
                         down ? "held" : "released", age, expectMove ? "a Down move request" : "no move request");
            std::exit(1);
        }
    };
    for (int age = 0; age <= 36; ++age) {
        sample(age, true, age == 0 || age == 32 || age == 36);
    }
    for (int age = 37; age <= 40; ++age) {
        sample(age, false, false);
    }
    for (int age = 0; age <= 32; ++age) {
        sample(age, true, age == 0 || age == 32);
    }
}

void checkLegend() {
    Fixture f(100);
    ImGui::NewFrame();
    ImGui::Begin("settings");
    const char* const actions[] = {"choose", "back", "move", "section", "category", "reset", "page up/down"};
    auto end = [](const menu::SettingsLegendPart& part) {
        return part.offset + ImGui::CalcTextSize(part.text).x;
    };
    const float gap = ImGui::CalcTextSize("  ").x;

    // Drop order when room is short: move first, then PageUp/PageDown, then reset,
    // never section or category before those, then category, then section, then back.
    menu::SettingsLegend full("Enter", "Esc", "Arrows", "Q/E", "1/3", "Delete", true, false, actions);
    check(full.fit(0) == 6, "zero-width footer should fall back to the choose-only variant");
    check(full.fit(960) == 0, "wide footer should use the full variant");
    check(full.variants[0][6].text[0] && full.variants[0][6].offset == end(full.variants[0][5]) + gap,
          "wide footer places PageUp/PageDown last after reset");

    // Variant 1 drops move first while keeping section, category, reset and paging.
    check(full.fit(end(full.variants[0][6]) - 1) == 1, "first narrowing drops move");
    const auto& noMove = full.variants[1];
    check(noMove[0].text[0] && noMove[1].text[0] && !noMove[2].text[0] && noMove[3].text[0] &&
          noMove[4].text[0] && noMove[5].text[0] && noMove[6].text[0],
          "variant 1 drops only move");
    check(noMove[3].offset == end(noMove[1]) + gap, "variant 1 closes the gap where move was");

    // Variant 2 drops PageUp/PageDown second while keeping section, category and reset.
    check(full.fit(end(noMove[6]) - 1) == 2, "second narrowing drops PageUp/PageDown");
    const auto& noPaging = full.variants[2];
    check(noPaging[0].text[0] && noPaging[1].text[0] && !noPaging[2].text[0] && noPaging[3].text[0] &&
          noPaging[4].text[0] && noPaging[5].text[0] && !noPaging[6].text[0],
          "variant 2 drops move and PageUp/PageDown");

    // Variant 3 drops reset third while keeping section and category.
    check(full.fit(end(noPaging[5]) - 1) == 3, "third narrowing drops reset");
    const auto& noReset = full.variants[3];
    check(noReset[0].text[0] && noReset[1].text[0] && !noReset[2].text[0] && noReset[3].text[0] &&
          noReset[4].text[0] && !noReset[5].text[0] && !noReset[6].text[0],
          "variant 3 keeps section and category after dropping reset");

    // Variant 4 drops category, variant 5 drops section (choose and back only), variant 6 keeps choose alone.
    check(full.fit(end(noReset[4]) - 1) == 4, "fourth narrowing drops category");
    const auto& sectionOnly = full.variants[4];
    check(sectionOnly[0].text[0] && sectionOnly[1].text[0] && sectionOnly[3].text[0] &&
          !sectionOnly[4].text[0] && !sectionOnly[5].text[0] && !sectionOnly[6].text[0],
          "variant 4 keeps choose, back and section");

    check(full.fit(end(sectionOnly[3]) - 1) == 5, "fifth narrowing keeps choose and back");
    const auto& chooseAndBack = full.variants[5];
    check(chooseAndBack[0].text[0] && chooseAndBack[1].text[0] && !chooseAndBack[2].text[0] &&
          !chooseAndBack[3].text[0] && !chooseAndBack[4].text[0] && !chooseAndBack[5].text[0] &&
          !chooseAndBack[6].text[0],
          "variant 5 keeps choose and back only");
    check(chooseAndBack[1].offset == end(chooseAndBack[0]) + gap, "variant 5 places back one gap after choose");

    check(full.fit(end(chooseAndBack[0])) == 6, "choose-only width selects variant 6");
    const auto& chooseOnly = full.variants[6];
    check(chooseOnly[0].text[0] && !chooseOnly[1].text[0] && !chooseOnly[2].text[0] &&
          !chooseOnly[3].text[0] && !chooseOnly[4].text[0] && !chooseOnly[5].text[0] && !chooseOnly[6].text[0],
          "variant 6 keeps choose only");
    check(chooseOnly[0].offset == 0, "variant 6 places choose at offset zero");

    // Disabled paging and empty keys leave their slots empty in every variant.
    menu::SettingsLegend noPage("Enter", "Esc", "", "Q/E", "1/3", "", false, false, actions);
    check(noPage.fit(640) == 0, "wide footer without paging uses variant 0");
    check(std::strcmp(noPage.variants[0][0].text, "Enter: choose") == 0, "choose text");
    check(std::strcmp(noPage.variants[0][1].text, "Esc: back") == 0, "back text");
    check(std::strcmp(noPage.variants[0][3].text, "Q/E: section") == 0, "section text");
    check(std::strcmp(noPage.variants[0][4].text, "1/3: category") == 0, "category text");
    for (const auto& parts : noPage.variants) {
        check(!parts[2].text[0], "empty move leaves slot 2 empty");
        check(!parts[5].text[0], "empty reset leaves slot 5 empty");
        check(!parts[6].text[0], "disabled paging leaves slot 6 empty");
    }

    // With a controller, the word PageUp never shows even when paging is enabled.
    menu::SettingsLegend pad("Cross", "Circle", "D-pad", "L1/R1", "L2/R2", "Start", true, true, actions);
    check(pad.fit(960) == 0, "wide controller footer uses variant 0");
    check(std::strcmp(pad.variants[0][3].text, "L1/R1: section") == 0, "controller footer has section");
    check(std::strcmp(pad.variants[0][4].text, "L2/R2: category") == 0, "controller footer has category");
    for (const auto& parts : pad.variants) {
        for (const auto& part : parts) {
            check(std::strstr(part.text, "PageUp") == nullptr, "controller footer never shows PageUp");
        }
    }

    ImGui::End();
    ImGui::EndFrame();
}

} // namespace

int main() {
    {
        Fixture f(100, (1u << 10) | (1u << 11));
        f.select(0);
        f.press(ImGuiKey_PageDown, 5);
        f.press(ImGuiKey_PageUp, 0);
        f.press(ImGuiKey_PageUp, 0, false);
        ImGui::SetKeyOwner(ImGuiKey_PageDown, f.pane->GetID("another control"), ImGuiInputFlags_LockUntilRelease);
        f.press(ImGuiKey_PageDown, 0, false);
        f.press(ImGuiKey_PageDown, 5);
        f.press(ImGuiKey_PageDown, 9);
        f.press(ImGuiKey_PageDown, 9, false);
    }
    {
        Fixture f(60, 1u << 3);
        f.select(0);
        f.press(ImGuiKey_PageDown, 2);
        f.press(ImGuiKey_PageDown, 5);
        f.press(ImGuiKey_PageDown, 7);
        f.press(ImGuiKey_PageUp, 4);
    }
    {
        Fixture f(60, 1u << 7, 12, true);
        f.select(4);
        ImGui::SetScrollY(f.pane, 60);
        f.frame();
        f.press(ImGuiKey_PageDown, 6);
        f.press(ImGuiKey_PageUp, 3);
        f.select(9);
        ImGui::SetScrollY(f.pane, 160);
        f.frame();
        f.press(ImGuiKey_PageUp, 6);
    }
    {
        Fixture f(60, 0xfff);
        f.press(ImGuiKey_PageDown, -1, false);
        f.press(ImGuiKey_PageUp, -1, false);
    }
    {
        Fixture f(60, 0, 0);
        f.press(ImGuiKey_PageDown, -1, false);
    }
    checkLegend();
    checkGroups();
    checkGroupCancellation();
    checkPageDownPriority();
    checkHeldDpadDown();
    std::puts("ui_f1_pagetest: settings paging, groups, footer, Help and held D-pad Down passed");
}
