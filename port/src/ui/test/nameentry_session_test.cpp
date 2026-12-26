#include "imgui_internal.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/sfx.h"
#include "ui/skin.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include "system/gametext.h"
}

namespace {

constexpr char discSpelling[] = "DISC";
std::string spelling = "A";
int choice = GT_NAME_DISC;
int spellingWrites = 0;
int choiceWrites = 0;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "ui_nameentry_session_test: %s\n", message);
    std::exit(1);
}

struct Fixture {
    Fixture() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.Fonts->Build();
    }

    ~Fixture() { ImGui::DestroyContext(); }

    bool frame() {
        ImGui::NewFrame();
        const bool open = menu::nameEntryFrame();
        ImGui::EndFrame();
        return open;
    }

    void open() {
        menu::nameEntryOpen(0);
        check(frame() && frame(), "editor closed during setup");
    }

    void press(ImGuiKey key, bool expectedOpen, const char* message) {
        ImGui::GetIO().AddKeyEvent(key, true);
        check(frame() == expectedOpen, message);
        ImGui::GetIO().AddKeyEvent(key, false);
        check(frame() == expectedOpen, "key release changed whether the editor was open");
        if (!expectedOpen) {
            // Allow ImGui to retire the omitted field and its deactivation data
            // during the frames that would draw the parent menu.
            check(!frame() && !frame(), "editor reopened without an open request");
        }
    }

    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        check(frame(), "typing closed the editor");
    }

    void expectText(const char* expected, const char* message) {
        ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field did not get focus");
        if (std::strcmp(input->GetText(), expected) != 0)
            std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", expected, input->GetText());
        check(std::strcmp(input->GetText(), expected) == 0, message);
    }

    bool fieldActive() { return ImGui::GetInputTextState(ImGui::GetActiveID()) != nullptr; }

    void expectCursor(int expected, const char* message) {
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field did not get focus");
        if (input->GetCursorPos() != expected)
            std::fprintf(stderr, "expected the cursor at %d, got %d\n", expected, input->GetCursorPos());
        check(input->GetCursorPos() == expected, message);
    }

    // ANEW saved and opened, the cursor moved between its letters.
    void openAndMoveInside() {
        spelling = "ANEW";
        choice = GT_NAME_CUSTOM;
        open();
        press(ImGuiKey_GamepadL1, true, "the first L1 closed the editor");
        press(ImGuiKey_GamepadL1, true, "the second L1 closed the editor");
        expectCursor(2, "L1 twice did not move the cursor two letters left");
    }
};

} // namespace

extern "C" {
int gtNamesCount() { return 1; }
int gtNameGroup(int) { return GT_NAMES_PEOPLE; }
int gtPartyNameFits(const char*) { return 1; }
const char* gtNameCustom(int) { return spelling.c_str(); }
const char* gtNameSpelling(int, int variant) {
    check(variant == GT_NAME_DISC, "editor requested the wrong fallback spelling");
    return discSpelling;
}
void gtNameLabel(int, char* out, size_t size) { std::snprintf(out, size, "%s", discSpelling); }
void gtNameSetCustom(int name, const char* value) {
    check(name == 0, "custom spelling write targeted the wrong name");
    ++spellingWrites;
    spelling = value;
}
void gtNameSetChoice(int name, int value) {
    check(name == 0, "spelling choice write targeted the wrong name");
    ++choiceWrites;
    choice = value;
}
int gameTextFontSpells(const char* value) {
    return ((value[0] >= 'A' && value[0] <= 'Z') || value[0] == ' ') && value[1] == '\0';
}
const char* l10nText(const char* value) {
    const char* contextEnd = std::strchr(value, '\004');
    return contextEnd ? contextEnd + 1 : value;
}
}

namespace menu {
void showNameEntry() {}
bool menuUsesPad() { return true; }
const char* menuButtonLegend(const char* button) { return button; }
}

namespace sfx {
void play(Sound) {}
}

namespace skin {
ImFont* dialogueFont() { return nullptr; }
void setUnit(float) {}
float unit() { return 1.0f; }
void box(ImDrawList*, ImVec2, ImVec2) {}
void sprite(ImDrawList*, int, ImVec2, ImU32, float) {}
ImVec2 spriteSize(int) { return ImVec2(0, 0); }
void pointer(ImDrawList*, ImVec2) {}
}

// The field keeps its cursor in ImGui while its text stays the same, but each opening starts at the name's end.
void reopenAtEnd(ImGuiKey leave, const char* message) {
    Fixture f;
    f.openAndMoveInside();
    f.press(leave, false, "the editor did not close with the cursor inside the name");
    f.open();
    f.expectText("ANEW", "reopening did not show the saved spelling");
    f.expectCursor(4, message);
    f.type("X");
    f.expectText("ANEWX", "a letter typed after reopening did not go to the end of the name");
    f.press(ImGuiKey_Escape, false, "Escape did not close the reopened editor");
}

// A click beside the letters takes the focus off the field: the cursor is where it was when the field has it back.
void clickKeepsCursor() {
    Fixture f;
    f.openAndMoveInside();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(4, 4);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    check(f.frame(), "a click on an empty place closed the editor");
    check(!f.fieldActive(), "a click on an empty place did not take the focus off the field");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    for (int i = 0; i < 10 && !f.fieldActive(); i++) check(f.frame(), "the click's release closed the editor");
    check(f.fieldActive(), "the field did not take the focus back within ten frames of a click");
    f.expectText("ANEW", "a click on an empty place changed the name");
    f.expectCursor(2, "a click on an empty place moved the cursor");
    f.press(ImGuiKey_Escape, false, "Escape did not close the editor after a click");
}

void sessions() {
    Fixture f;
    f.open();
    f.type("B");
    f.expectText("AB", "typing did not change the draft");
    f.press(ImGuiKey_Escape, false, "Escape did not close the editor");
    check(spelling == "A" && choice == GT_NAME_DISC, "Escape changed the saved spelling or choice");
    check(spellingWrites == 0 && choiceWrites == 0, "Escape wrote to name storage");

    f.open();
    f.expectText("A", "reopening did not use the saved custom spelling");
    f.press(ImGuiKey_GamepadFaceRight, true, "controller backspace closed a nonempty editor");
    f.expectText("", "controller backspace did not empty the name");
    f.press(ImGuiKey_GamepadStart, true, "Start closed the editor with an empty name");
    f.expectText("", "empty confirmation changed the draft");
    check(spellingWrites == 0 && choiceWrites == 0, "empty confirmation wrote to name storage");
    f.press(ImGuiKey_GamepadFaceRight, false, "controller cancel did not close the empty editor");
    check(spellingWrites == 0 && choiceWrites == 0, "empty cancel wrote to name storage");

    f.open();
    f.expectText("A", "reopening after empty cancel did not restore the saved spelling");
    f.press(ImGuiKey_End, true, "moving to the end of the draft closed the editor");
    f.type("NEW");
    f.expectText("ANEW", "typing did not prepare a nonempty draft");
    f.press(ImGuiKey_GamepadStart, false, "Start did not close the editor after confirming a name");
    check(spellingWrites == 1 && spelling == "ANEW", "Start did not commit the draft exactly once");
    check(choiceWrites == 1 && choice == GT_NAME_CUSTOM, "Start did not select the custom spelling exactly once");

    f.open();
    f.expectText("ANEW", "reopening did not show the committed spelling");
    f.press(ImGuiKey_Escape, false, "Escape did not close the reopened editor");
    spelling.clear();
    choice = GT_NAME_DISC;
    f.open();
    f.expectText(discSpelling, "reopening without a custom spelling did not show the disc spelling");
    f.press(ImGuiKey_Escape, false, "Escape did not close the disc-seeded editor");

    // A name of spaces only is no name: neither Start nor Enter finishes it.
    spelling = "A";
    choice = GT_NAME_DISC;
    const int spellingWritesBefore = spellingWrites;
    const int choiceWritesBefore = choiceWrites;
    f.open();
    f.press(ImGuiKey_End, true, "moving to the end of the saved spelling closed the editor");
    f.press(ImGuiKey_GamepadFaceRight, true, "erasing the saved spelling closed the editor");
    f.expectText("", "controller backspace did not empty the saved spelling");
    f.type("  ");
    f.expectText("  ", "typing did not write the spaces");
    f.press(ImGuiKey_GamepadStart, true, "Start closed the editor with a name of spaces only");
    f.expectText("  ", "Start changed a name of spaces only");
    check(spellingWrites == spellingWritesBefore && choiceWrites == choiceWritesBefore,
          "Start wrote a name of spaces only to name storage");
    f.press(ImGuiKey_Enter, true, "Enter closed the editor with a name of spaces only");
    check(spellingWrites == spellingWritesBefore && choiceWrites == choiceWritesBefore,
          "Enter wrote a name of spaces only to name storage");
    check(spelling == "A" && choice == GT_NAME_DISC, "a name of spaces only changed the saved spelling or choice");
    // Enter takes the focus off the field, and letters typed before it is back are dropped.
    check(f.frame() && f.frame(), "editor closed while its field took the focus back");
    f.press(ImGuiKey_End, true, "moving to the end of the spaces closed the editor");
    f.type("B");
    f.expectText("  B", "typing after the spaces did not keep them");
    f.press(ImGuiKey_GamepadStart, false, "Start did not close the editor with a letter after the spaces");
    check(spellingWrites == spellingWritesBefore + 1 && spelling == "  B",
          "Start did not commit the name with spaces exactly once");
    check(choiceWrites == choiceWritesBefore + 1 && choice == GT_NAME_CUSTOM,
          "Start did not select the name with spaces exactly once");
}

int main() {
    sessions();
    clickKeepsCursor();
    reopenAtEnd(ImGuiKey_Escape, "reopening after Escape did not put the cursor at the end of the name");
    reopenAtEnd(ImGuiKey_GamepadStart, "reopening after Start did not put the cursor at the end of the name");
    std::puts("ui_nameentry_session_test: cancel, confirm, spelling and cursor on reopen, cursor after a click and "
              "spaces only passed");
}
