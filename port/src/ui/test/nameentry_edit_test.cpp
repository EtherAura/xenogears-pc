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

std::string spelling;
std::string discSpelling = "Test";
int choice;
int buzzes;
int group;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "ui_nameentry_edit_test: %s\n", message);
    std::exit(1);
}

struct Fixture {
    explicit Fixture(const char* initial, int which = GT_NAMES_PEOPLE) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.Fonts->Build();
        spelling = initial;
        group = which;
        choice = GT_NAME_DISC;
        buzzes = 0;
        menu::nameEntryOpen(0);
        check(frame() && frame(), "editor closed during setup");
        check(ImGui::GetInputTextState(ImGui::GetActiveID()), "name text field did not get focus");
    }

    ~Fixture() { ImGui::DestroyContext(); }

    bool frame() {
        ImGui::NewFrame();
        const bool open = menu::nameEntryFrame();
        ImGui::EndFrame();
        return open;
    }

    void press(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        check(frame(), "controller edit closed the editor");
        ImGui::GetIO().AddKeyEvent(key, false);
        check(frame(), "controller release closed the editor");
    }

    // A key of the keyboard pressed with Shift or Ctrl held, then both let go. The held key is down a frame
    // before: ImGui gives a field its shortcuts (Ctrl+V) from the frame after it first asks for them.
    void chord(ImGuiKey held, ImGuiKey key) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(held, true);
        check(frame(), "holding Shift or Ctrl closed the editor");
        io.AddKeyEvent(key, true);
        check(frame(), "keyboard shortcut closed the editor");
        io.AddKeyEvent(key, false);
        io.AddKeyEvent(held, false);
        check(frame(), "keyboard shortcut release closed the editor");
    }

    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        check(frame(), "typing closed the editor");
    }

    void paste(const char* text) {
        ImGui::SetClipboardText(text);
        chord(ImGuiMod_Ctrl, ImGuiKey_V);
    }

    int cursor() {
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field lost focus");
        return input->GetCursorPos();
    }

    void save(const char* expected, const char* message) {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadStart, true);
        check(!frame() && choice == GT_NAME_CUSTOM, "Start did not save the name");
        if (spelling != expected)
            std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", expected, spelling.c_str());
        check(spelling == expected, message);
    }
};

} // namespace

extern "C" {
int gtNamesCount() { return 1; }
int gtNameGroup(int) { return group; }
int gtPartyNameFits(const char* value) {
    int width = 0;
    while (*value) width += gtNextUtf8(&value) < 128 ? 8 : 12;
    return width <= 72;
}
const char* gtNameCustom(int) { return spelling.c_str(); }
const char* gtNameSpelling(int, int) { return discSpelling.c_str(); }
void gtNameLabel(int, char* out, size_t size) { std::snprintf(out, size, "Test"); }
void gtNameSetCustom(int, const char* value) { spelling = value; }
void gtNameSetChoice(int, int value) { choice = value; }
int gameTextFontSpells(const char* value) {
    return (value[0] >= 'A' && value[0] <= 'Z' && value[1] == '\0') ||
           std::strcmp(value, "é") == 0 || std::strcmp(value, "ñ") == 0 || std::strcmp(value, "あ") == 0;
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
void play(Sound sound) {
    if (sound == BUZZ) ++buzzes;
}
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

int main() {
    {
        Fixture f("あああああ", GT_NAMES_PARTY);
        f.type("あA");
        f.save("ああああああ", "typing exceeded the party name's six wide characters");
        check(buzzes == 1, "the keystroke past the party name limit did not buzz once");
    }
    {
        Fixture f("ABCDEFG", GT_NAMES_PARTY);
        f.chord(ImGuiMod_Shift, ImGuiKey_LeftArrow);
        f.paste("ああB");
        f.save("ABCDEFああ", "a mixed-width paste did not account for the selection and pending letters");
        check(buzzes == 1, "the pasted letter past the party name limit did not buzz once");
    }
    {
        Fixture f("ABCDEFGH", GT_NAMES_PARTY);
        f.press(ImGuiKey_GamepadFaceDown);
        f.press(ImGuiKey_GamepadFaceDown);
        f.save("ABCDEFGHA", "controller input exceeded the party name's nine narrow characters");
        check(buzzes == 1, "the controller input past the party name limit did not buzz once");
    }
    {
        Fixture f("ABCDEFGHIJ", GT_NAMES_PARTY);
        f.press(ImGuiKey_GamepadStart);
        check(buzzes == 1, "an oversized spelling from settings was accepted");
        f.press(ImGuiKey_GamepadFaceRight);
        f.save("ABCDEFGHI", "the oversized spelling could not be shortened");
    }
    {
        Fixture f("Aé");
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Shift, true);
        io.AddKeyEvent(ImGuiKey_LeftArrow, true);
        check(f.frame(), "Shift+Left closed the editor");
        io.AddKeyEvent(ImGuiKey_LeftArrow, false);
        io.AddKeyEvent(ImGuiMod_Shift, false);
        check(f.frame(), "key release closed the editor");
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field lost focus");
        const int start = input->GetSelectionStart();
        const int end = input->GetSelectionEnd();
        check((start == 1 && end == 3) || (start == 3 && end == 1),
              "keyboard selection did not span UTF-8 bytes 1 through 3 after key release");
        io.AddInputCharactersUTF8("B");
        check(f.frame(), "typing over the selection closed the editor");
        f.save("AB", "typing did not replace the selected character");
    }
    {
        Fixture f("A");
        ImGuiIO& io = ImGui::GetIO();
        io.AddInputCharactersUTF8("Ω");
        check(f.frame(), "typing an unsupported glyph closed the editor");
        check(f.cursor() == 1, "typing an unsupported glyph moved the cursor");
        check(buzzes == 1, "typing an unsupported glyph did not buzz exactly once");
        io.AddInputCharactersUTF8("B");
        check(f.frame(), "typing a supported glyph closed the editor");
        f.save("AB", "the rejected glyph changed the saved name");
        check(buzzes == 1, "typing a supported glyph or saving changed the buzz count");
    }
    {
        Fixture f("ABCDEFGHIJKLMNO");
        ImGui::GetIO().AddInputCharactersUTF8("éñ");
        const bool open = f.frame();
        check(open, "typing closed the editor");
        f.save("ABCDEFGHIJKLMNOé", "queued keyboard input exceeded the 16-character limit");
    }
    {
        Fixture f("ééééééééééééééé"); // 15 characters, 30 bytes.
        ImGui::GetIO().AddInputCharactersUTF8("ñA");
        check(f.frame(), "typing closed the editor");
        f.save("éééééééééééééééA", "a rejected keystroke consumed the remaining character slot");
    }
    {
        // Fewer than 16 characters, so the byte limit alone prevents insertion.
        const char full[] = "Aああああああああああ";
        static_assert(sizeof full - 1 == GT_NAME_CUSTOM_MAX);
        Fixture f(full);
        f.press(ImGuiKey_GamepadFaceDown);
        check(buzzes == 1, "full byte buffer did not reject controller insertion");
        f.save(full, "controller insertion changed the full UTF-8 name");
    }
    {
        Fixture f("Aéñ");
        check(f.cursor() == 5, "initial cursor was not at the end of the name");
        f.press(ImGuiKey_GamepadL1);
        check(f.cursor() == 3, "L1 did not move left across the whole character");
        f.press(ImGuiKey_GamepadR1);
        check(f.cursor() == 5, "R1 did not move right across the whole character");
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadFaceRight);
        check(f.cursor() == 1, "controller backspace did not move across the whole character");
        f.save("Añ", "controller backspace did not remove exactly one multibyte character");
    }
    {
        // Cancel with nothing before the cursor takes back nothing, then or later.
        Fixture f("BC");
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadL1);
        check(f.cursor() == 0, "L1 twice did not reach the start of the name");
        f.press(ImGuiKey_GamepadFaceRight);
        f.press(ImGuiKey_GamepadFaceDown);
        check(f.cursor() == 1, "the letter confirmed after a cancel at the start did not stay");
        f.save("ABC", "a cancel at the start took back the letter confirmed next");
    }
    {
        Fixture f("BC");
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadFaceRight);
        f.press(ImGuiKey_GamepadFaceRight);
        f.type("A");
        f.type("D");
        f.save("ADBC", "cancels at the start took back the letters typed next");
    }
    {
        Fixture f("BC");
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadFaceRight);
        f.press(ImGuiKey_GamepadR1);
        f.save("BC", "a cancel at the start took back the letter R1 passed over");
    }
    {
        // Selected leftwards: the selection's start is after its end.
        Fixture f("ABCDEFGHIJKLMNOP");
        f.chord(ImGuiMod_Shift, ImGuiKey_LeftArrow);
        f.type("Z");
        f.save("ABCDEFGHIJKLMNOZ", "a full name refused a letter typed over the selected one");
        check(buzzes == 0, "typing over the selected letter of a full name buzzed");
    }
    {
        Fixture f("ABCDEFGHIJKLMNOP");
        for (int i = 0; i < 3; i++) f.chord(ImGuiMod_Shift, ImGuiKey_LeftArrow);
        f.paste("XYZ");
        f.save("ABCDEFGHIJKLMXYZ", "a full name refused letters pasted over as many selected ones");
        check(buzzes == 0, "pasting over the selected letters of a full name buzzed");
    }
    {
        const char full[] = "Aああああああああああ"; // 11 characters, 31 bytes.
        static_assert(sizeof full - 1 == GT_NAME_CUSTOM_MAX);
        Fixture f(full);
        f.type("あ");
        f.save(full, "typing changed a name with no byte left");
        check(buzzes == 1, "typing past the byte limit did not buzz exactly once");
    }
    {
        // The selected letter's one byte does not make room for three.
        const char full[] = "Aああああああああああ";
        Fixture f(full);
        f.press(ImGuiKey_Home);
        f.chord(ImGuiMod_Shift, ImGuiKey_RightArrow);
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input && input->GetSelectionStart() == 0 && input->GetSelectionEnd() == 1,
              "Home and Shift+Right did not select the first character");
        f.type("あ");
        f.save(full, "a letter too long for the selected one's place changed the name");
        check(buzzes == 1, "a letter too long for the selected one's place did not buzz exactly once");
    }
    {
        Fixture f("ああああああああああ"); // 10 characters, 30 bytes.
        f.paste("あB");
        f.save("ああああああああああB", "a refused pasted letter took the byte the next one fits in");
        check(buzzes == 1, "pasting past the byte limit did not buzz exactly once");
    }
    {
        Fixture f("ABCDEFGHIJKLMNO");
        f.paste("XY");
        f.save("ABCDEFGHIJKLMNOX", "a paste did not stop at the 16-character limit");
        check(buzzes == 1, "pasting past the 16-character limit did not buzz exactly once");
    }
    // A stored spelling's bytes that are not valid UTF-8 are left out as the field opens.
    {
        Fixture f("AB\x81");
        f.save("AB", "a stray byte at the end of the spelling was kept");
    }
    {
        Fixture f("A" "\xE9" "BC");
        f.save("ABC", "a lead byte before plain letters was kept or took one with it");
    }
    {
        Fixture f("K" "\xE3" "B");
        f.save("KB", "a lead byte before the last letter was kept or took it along");
    }
    const std::string thirty(30, 'A');
    {
        Fixture f((thirty + "\x81").c_str()); // 31 bytes: the field is full.
        f.save(thirty.c_str(), "a stray byte in the field's last place was kept");
    }
    {
        discSpelling = thirty + "\xC3\xA9"; // 32 bytes: the last character does not fit whole.
        Fixture f("");
        f.save(thirty.c_str(), "a disc spelling was cut in the middle of a character");
        discSpelling = "Test";
    }
    {
        Fixture f("\x81");
        f.save("Test", "a custom spelling with nothing valid in it did not open as the disc's");
    }
    std::puts("ui_nameentry_edit_test: keyboard selection, typing and pasting over it, letter and byte limits, "
              "controller UTF-8 editing and opening malformed spellings passed");
}
