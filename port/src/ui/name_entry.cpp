// A name's own spelling (system/gametext.h names, GT_NAME_CUSTOM), entered on a screen drawn as the game's own
// name entry is (the menu_name_entry overlay's: a window of letters over the game's picture, the name being
// written below it with its blinking cursor, the buttons' legend beside it), with the menu stepped aside
// (menu.cpp st.naming). The same sizes in game pixels on the same 320 x 240 screen, at a whole number of window
// pixels a game pixel; the game's font and windows (skin.h). Nothing of the overlay runs: it needs a field and
// writes a name into the save. This screen sets the displayed spelling, at most 16 letters and
// GT_NAME_CUSTOM_MAX bytes. Party names also have to fit their fixed space in the game menus.
//
// A controller as the game's: the directions move the cursor over the letters (round at the edges, over the
// blanks), confirm writes the letter (or on END finishes), cancel takes back the letter before the cursor
// (with none written, leaves without a change), L1 and R1 move the cursor in the name, Start finishes. A
// keyboard types: a hidden text field has the keys (the game buttons' keys are no buttons while it does:
// menu.cpp feedButtons), the letters the game's font has, Backspace and the arrows editing; Enter finishes,
// Esc leaves without a change. A click or a touch on a letter writes it, on END finishes.

#include <algorithm>
#include <string>
#include <vector>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "l10n.h"
#include "menu.h"
#include "name_entry_geometry.h"
#include "name_entry_grid.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "system/gametext.h"
}

namespace menu {

namespace {

constexpr int COLUMNS = 20;  // four blocks of five letters a row, as the game's
constexpr int MAX_LETTERS = 16; // what the name's line holds (bytes: GT_NAME_CUSTOM_MAX)

struct Cell {
    std::string letter; // UTF-8; empty: a blank the cursor passes over
    bool end = false;   // END
};

struct State {
    int name = -1;        // the name being spelt (gtNameKey), -1: the screen is closed
    char text[GT_NAME_CUSTOM_MAX + 1] = "";
    std::vector<std::vector<Cell>> grid;
    int row = 0, col = 0; // the letter the cursor is on
    // For the hidden field: what the controller or a click asks of it this frame (its callback applies them).
    std::string insert;
    int erase = 0, move = 0;
    int cursor = 0;       // where the name's cursor is (bytes)
    bool toEnd = false;   // the screen just opened: the field's callback puts the cursor at the name's end
    int frames = 0;       // since the screen opened (the cursor blinks; a button held then is no press)
    bool finish = false, leave = false;
} ne;

// The letters of the game's screen in its order (its US grid: capitals, digits, small letters, signs), then
// the ones of other alphabets the font in use has (a translation's), on rows of their own. A letter the font
// lacks is a blank; with no game running yet, the plain letters alone.
const char* const plainRows[] = {"ABCDEFGHIJKLMNOPQRST", "UVWXYZ    0123456789", "abcdefghijklmnopqrst",
                                 "uvwxyz    !\"#%&'():?", "[]=+,-./            "};
const char* const otherLetters =
    "\xC3\x80\xC3\x81\xC3\x82\xC3\x84\xC3\x87\xC3\x88\xC3\x89\xC3\x8A\xC3\x8B\xC3\x8C\xC3\x8D\xC3\x8E\xC3\x8F"
    "\xC3\x91\xC3\x92\xC3\x93\xC3\x94\xC3\x96\xC3\x99\xC3\x9A\xC3\x9B\xC3\x9C\xC3\xA0\xC3\xA1\xC3\xA2\xC3\xA4"
    "\xC3\xA7\xC3\xA8\xC3\xA9\xC3\xAA\xC3\xAB\xC3\xAC\xC3\xAD\xC3\xAE\xC3\xAF\xC3\xB1\xC3\xB2\xC3\xB3\xC3\xB4"
    "\xC3\xB6\xC3\xB9\xC3\xBA\xC3\xBB\xC3\xBC\xC3\x9F\xC2\xA1\xC2\xBF"
    "\xD0\x90\xD0\x91\xD0\x92\xD0\x93\xD0\x94\xD0\x95\xD0\x81\xD0\x96\xD0\x97\xD0\x98\xD0\x99\xD0\x9A\xD0\x9B"
    "\xD0\x9C\xD0\x9D\xD0\x9E\xD0\x9F\xD0\xA0\xD0\xA1\xD0\xA2\xD0\xA3\xD0\xA4\xD0\xA5\xD0\xA6\xD0\xA7\xD0\xA8"
    "\xD0\xA9\xD0\xAA\xD0\xAB\xD0\xAC\xD0\xAD\xD0\xAE\xD0\xAF\xD0\xB0\xD0\xB1\xD0\xB2\xD0\xB3\xD0\xB4\xD0\xB5"
    "\xD1\x91\xD0\xB6\xD0\xB7\xD0\xB8\xD0\xB9\xD0\xBA\xD0\xBB\xD0\xBC\xD0\xBD\xD0\xBE\xD0\xBF\xD1\x80\xD1\x81"
    "\xD1\x82\xD1\x83\xD1\x84\xD1\x85\xD1\x86\xD1\x87\xD1\x88\xD1\x89\xD1\x8A\xD1\x8B\xD1\x8C\xD1\x8D\xD1\x8E"
    "\xD1\x8F";

int utf8Length(unsigned char c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }

bool fontHas(const std::string& letter) { return gameTextFontSpells(letter.c_str()) != 0; }

void buildGrid() {
    ne.grid.clear();
    for (const char* r : plainRows) {
        std::vector<Cell> row(COLUMNS);
        for (int c = 0; c < COLUMNS && r[c]; c++) {
            std::string letter(1, r[c]);
            if (r[c] != ' ' && fontHas(letter)) row[c].letter = letter;
        }
        ne.grid.push_back(row);
    }
    if (gameTextFontSpells("A") == 1) { // a running game's font: its other letters
        std::vector<Cell> row(COLUMNS);
        int c = 0;
        for (const char* p = otherLetters; *p; p += utf8Length((unsigned char)*p)) {
            std::string letter(p, (size_t)utf8Length((unsigned char)*p));
            if (gameTextFontSpells(letter.c_str()) != 1) continue;
            row[c++].letter = letter;
            if (c == COLUMNS) {
                ne.grid.push_back(row);
                row.assign(COLUMNS, Cell());
                c = 0;
            }
        }
        if (c > 0) ne.grid.push_back(row);
    }
    // END in the last place of the last row (a row of its own when that one is full).
    if (!ne.grid.back()[COLUMNS - 1].letter.empty()) ne.grid.push_back(std::vector<Cell>(COLUMNS));
    ne.grid.back()[COLUMNS - 1].end = true;
}

bool blank(int row, int col) {
    const Cell& c = ne.grid[row][col];
    return c.letter.empty() && !c.end;
}

// The cursor a step over (the game's: round at the edges, past the blanks).
void step(int dRow, int dCol) {
    const int rows = (int)ne.grid.size();
    stepNameEntryGrid(rows, COLUMNS, ne.row, ne.col, dRow, dCol, blank);
}

int letters(const char* s) {
    int n = 0;
    for (; *s; s += utf8Length((unsigned char)*s)) n++;
    return n;
}

// The field's text from a stored spelling: its valid characters, as many as fit whole. A settings file edited by
// hand can hold any bytes, and utf8Length would step over the closing 0 after a cut character.
void setText(const char* spelling) {
    size_t length = 0;
    while (*spelling) {
        const char* from = spelling;
        if (gtNextUtf8(&spelling) == 0x110000) continue; // not valid UTF-8: one byte passed over
        const size_t bytes = (size_t)(spelling - from);
        if (length + bytes > GT_NAME_CUSTOM_MAX) break;
        memcpy(ne.text + length, from, bytes);
        length += bytes;
    }
    ne.text[length] = 0;
}

bool fits(const std::string& text) {
    return text.size() <= GT_NAME_CUSTOM_MAX && letters(text.c_str()) <= MAX_LETTERS &&
           (gtNameGroup(ne.name) != GT_NAMES_PARTY || gtPartyNameFits(text.c_str()));
}

// The hidden field's callback: what the controller and clicks ask, and the letters a keyboard types filtered.
int fieldCallback(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        char letter[5] = {0};
        ImTextCharToUtf8(letter, d->EventChar);
        // ImGui inserts queued keystrokes between callbacks and copies back to ne.text after editing.
        // Paste filtering happens after the queue is drained and before any pasted letters are inserted.
        // Both replace the selection (its start is after its end when made leftwards): it takes no room.
        const ImGuiInputTextState* field = ImGui::GetInputTextState(d->ID);
        const bool queued = ImGui::GetIO().InputQueueCharacters.Size > 0;
        std::string kept(field->TextA.Data, (size_t)field->TextLen);
        const int from = std::clamp(std::min(d->SelectionStart, d->SelectionEnd), 0, field->TextLen);
        const int to = std::clamp(std::max(d->SelectionStart, d->SelectionEnd), 0, field->TextLen);
        kept.erase((size_t)from, (size_t)(to - from));
        auto& pending = *static_cast<std::string*>(d->UserData);
        if (!queued) kept += pending;
        const bool ok = d->EventChar >= 0x20 && d->EventChar != 0x7F && fontHas(letter) && fits(kept + letter);
        if (ok && !queued) pending += letter;
        if (!ok) sfx::play(sfx::BUZZ);
        return ok ? 0 : 1;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
        const int initialCursor = d->CursorPos;
        // ImGui keeps the cursor of a field activated again with the same text. A click on the letters needs that;
        // a name opened again starts at its end.
        if (ne.toEnd) d->CursorPos = d->BufTextLen;
        ne.toEnd = false;
        for (; ne.erase > 0; ne.erase--) {
            if (d->CursorPos == 0) break;
            int at = d->CursorPos - 1;
            while (at > 0 && ((unsigned char)d->Buf[at] & 0xC0) == 0x80) at--;
            d->DeleteChars(at, d->CursorPos - at);
        }
        ne.erase = 0; // at the start there is nothing to take back
        if (!ne.insert.empty()) {
            if (fits(d->Buf + ne.insert)) {
                d->InsertChars(d->CursorPos, ne.insert.c_str());
                sfx::play(sfx::CHOOSE);
            } else {
                sfx::play(sfx::BUZZ);
            }
            ne.insert.clear();
        }
        for (; ne.move < 0 && d->CursorPos > 0; ne.move++) {
            d->CursorPos--;
            while (d->CursorPos > 0 && ((unsigned char)d->Buf[d->CursorPos] & 0xC0) == 0x80) d->CursorPos--;
        }
        for (; ne.move > 0 && d->CursorPos < d->BufTextLen; ne.move--) {
            d->CursorPos += utf8Length((unsigned char)d->Buf[d->CursorPos]);
        }
        ne.move = 0;
        // Focus selects the entire name in ImGui. Start editing at the caret instead.
        if (d->EventActivated || d->BufDirty || d->CursorPos != initialCursor)
            d->SelectionStart = d->SelectionEnd = d->CursorPos;
        ne.cursor = d->CursorPos;
    }
    return 0;
}

// Pressed this frame, the held repeat as the menu's lists repeat (a button held when the screen opened is not).
bool pressed(ImGuiKey key, bool repeat) {
    return ne.frames > 1 && ImGui::IsKeyPressed(key, repeat ? (ImGuiInputFlags)ImGuiInputFlags_Repeat |
                                                                  (ImGuiInputFlags)ImGuiInputFlags_RepeatRateNavMove
                                                            : (ImGuiInputFlags)ImGuiInputFlags_None,
                                                ImGuiKeyOwner_Any);
}

void choose() {
    const Cell& c = ne.grid[ne.row][ne.col];
    if (c.end) {
        ne.finish = true;
    } else if (!c.letter.empty()) {
        ne.insert = c.letter;
    }
}

} // namespace

void nameEntryOpen(int name) {
    if (name < 0 || name >= gtNamesCount()) return;
    ne = State();
    ne.name = name;
    setText(gtNameCustom(name));
    if (ne.text[0] == 0) setText(gtNameSpelling(name, GT_NAME_DISC));
    ne.cursor = (int)strlen(ne.text);
    ne.toEnd = true;
    buildGrid();
    ne.row = 0;
    ne.col = 0;
    if (blank(0, 0)) step(0, 1);
    showNameEntry();
    sfx::play(sfx::OPEN);
}

bool nameEntryFrame() {
    if (ne.name < 0) return false;
    ImGuiIO& io = ImGui::GetIO();
    ne.frames++;
    const NameEntryGeometry geometry(io.DisplaySize.x, io.DisplaySize.y);
    const float u = geometry.unit;
    auto at = [&](float x, float y) {
        const auto p = geometry.at(x, y);
        return ImVec2(p.x, p.y);
    };

    // skin::box and the interface's font at this screen's unit (as menu.cpp drawNotice): both as they were after.
    const float oldUnit = skin::unit();
    const ImGuiStyle oldStyle = ImGui::GetStyle();
    skin::setUnit(u);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##name-entry", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = skin::dialogueFont() != nullptr ? skin::dialogueFont() : ImGui::GetFont();
    const float size = 14 * u;

    // The controller (the menu's buttons: menu.cpp feedButtons gives them to ImGui as a gamepad's).
    if (pressed(ImGuiKey_GamepadDpadUp, true) || pressed(ImGuiKey_UpArrow, true)) step(-1, 0), sfx::play(sfx::MOVE);
    if (pressed(ImGuiKey_GamepadDpadDown, true) || pressed(ImGuiKey_DownArrow, true)) step(1, 0), sfx::play(sfx::MOVE);
    if (pressed(ImGuiKey_GamepadDpadLeft, true)) step(0, -1), sfx::play(sfx::MOVE);
    if (pressed(ImGuiKey_GamepadDpadRight, true)) step(0, 1), sfx::play(sfx::MOVE);
    if (pressed(ImGuiKey_GamepadL1, true)) ne.move--;
    if (pressed(ImGuiKey_GamepadR1, true)) ne.move++;
    if (pressed(ImGuiKey_GamepadFaceDown, false)) choose();
    if (pressed(ImGuiKey_GamepadStart, false)) ne.finish = true;
    if (pressed(ImGuiKey_GamepadFaceRight, false)) {
        if (ne.text[0] == 0) ne.leave = true;
        else ne.erase++, sfx::play(sfx::BACK);
    }
    if (pressed(ImGuiKey_Escape, false)) ne.leave = true;

    // The windows, as the game's: the letters' above, the name's below at the left.
    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (pio.DrawCallback_SetSamplerNearest != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);
    const int rows = (int)ne.grid.size();
    // (the game's windows: letters 56, 38, 208 x 96 for five rows, the letters 8 inside; name 16, 154, 192 x 60)
    const float bottom = geometry.gridTop + rows * geometry.cellHeight + 8;
    skin::box(dl, at(56, 38), at(264, bottom));
    const float nameTop = std::max(154.0f, bottom + 20);
    skin::box(dl, at(16, nameTop), at(208, nameTop + 60));

    // The letters, each in its eight-pixel place (a block of five, then a gap), END as the game draws it.
    auto letterAt = [&](const char* s, ImVec2 cell, ImU32 colour) {
        ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0, s);
        dl->AddText(font, size, ImVec2(floorf(cell.x + (8 * u - sz.x) / 2), cell.y), colour, s);
    };
    auto cellPos = [&](int r, int c) {
        const auto p = geometry.cellPosition(r, c);
        return ImVec2(p.x, p.y);
    };
    const ImU32 white = IM_COL32_WHITE;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < COLUMNS; c++) {
            const Cell& cell = ne.grid[r][c];
            if (cell.end) {
                const char* end = "END"; // the game's own, in its font (the disc's: a translation's letters may lack)
                ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0, end);
                ImVec2 p = cellPos(r, c);
                dl->AddText(font, size, ImVec2(p.x + 8 * u - sz.x, p.y), white, end);
            } else if (!cell.letter.empty()) {
                letterAt(cell.letter.c_str(), cellPos(r, c), white);
            }
        }
    }
    // A click or a touch on a letter (or on END) writes it.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto end = [](int r, int c) { return ne.grid[r][c].end; };
        const NameEntryPoint mouse{io.MousePos.x, io.MousePos.y};
        for (int hit = geometry.hitCell(mouse, rows, COLUMNS, blank, end);
             hit >= 0; hit = geometry.hitCell(mouse, rows, COLUMNS, blank, end, hit + 1)) {
            ne.row = hit / COLUMNS;
            ne.col = hit % COLUMNS;
            choose();
        }
    }
    // The cursor: the game's green lines round the letter, and its hand (the menu's sprite 0x108, placed where
    // the game places it: 4 right of the letter's place, 8 down).
    {
        ImVec2 p = cellPos(ne.row, ne.col);
        float w = ne.grid[ne.row][ne.col].end ? 24 : 8;
        ImVec2 a(ne.grid[ne.row][ne.col].end ? p.x - 16 * u : p.x, p.y), b(a.x + w * u, a.y + 12 * u);
        const ImU32 green = IM_COL32(0, 255, 0, 255);
        dl->AddRect(a, ImVec2(b.x + u, b.y + u), green, 0, 0, u);
        if (skin::spriteSize(0x108).x > 0) skin::sprite(dl, 0x108, ImVec2(a.x + 4 * u, a.y + 8 * u), IM_COL32_WHITE, 0.5f);
        else skin::pointer(dl, ImVec2(a.x + 4 * u, a.y - 8 * u));
    }

    // The name: whose it is (its row's label), then the spelling being written, its cursor blinking as the
    // game's (on 30 frames of 61) under the letter it writes next.
    char whose[96]; // as its row's label: the disc's spelling, the original's before it where it differs
    gtNameLabel(ne.name, whose, sizeof whose);
    dl->AddText(font, size, at(28, nameTop + 7), white, whose);

    // The hidden field holds the keyboard (out of sight under the name's window).
    ImGui::SetCursorScreenPos(at(28, nameTop + 26));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
    ImGui::SetNextItemWidth(160 * u);
    if (!ImGui::IsAnyItemActive() && !ne.finish && !ne.leave) ImGui::SetKeyboardFocusHere();
    std::string pending; // accepted letters of a paste, before ImGui inserts them
    bool enter = ImGui::InputText("##name-entry-text", ne.text, sizeof ne.text,
                                  ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCharFilter |
                                      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_NoUndoRedo,
                                  fieldCallback, &pending);
    ImGui::PopStyleVar();
    if (enter) ne.finish = true;

    // Kana use wider cells than the Latin alphabet in the grid. Follow the font's advances for the caret too.
    dl->AddText(font, size, at(28, nameTop + 28), white, ne.text);
    if (ne.frames % 61 < 30 && (ne.text[ne.cursor] != 0 || letters(ne.text) < MAX_LETTERS)) {
        const float before = font->CalcTextSizeA(size, FLT_MAX, 0, ne.text, ne.text + ne.cursor).x;
        ImVec2 a = at(28 + before / u, nameTop + 44);
        dl->AddRectFilled(a, ImVec2(a.x + 8 * u, a.y + u), IM_COL32(0, 128, 0, 255));
    }

    // The legend beside the name's window, as the game's: confirm writes, cancel takes back; on a keyboard,
    // Enter finishes and Esc leaves.
    const bool pad = menuUsesPad();
    char line1[96], line2[96];
    if (pad) {
        snprintf(line1, sizeof line1, "%s %s", menuButtonLegend("confirm"), tr(NC_("name entry", "Accept")));
        snprintf(line2, sizeof line2, "%s %s", menuButtonLegend("cancel"), tr("Cancel"));
    } else {
        snprintf(line1, sizeof line1, "%s: END", tr(NC_("key", "Enter")));
        snprintf(line2, sizeof line2, "%s: %s", tr(NC_("key", "Esc")), tr("Cancel"));
    }
    ImFont* face = ImGui::GetFont(); // the interface's (its language's letters, the buttons' pictures)
    if (gtNameGroup(ne.name) == GT_NAMES_PARTY) {
        const char* limit = tr("Up to 9 narrow or 6 wide characters.");
        const float width = face->CalcTextSizeA(12 * u, FLT_MAX, 0, limit).x;
        const float scale = std::min(1.0f, 304 * u / width);
        dl->AddText(face, 12 * u * scale, at(160 - width * scale / (2 * u), 16), white, limit);
    }
    dl->AddText(face, 12 * u, at(216, nameTop + 28), white, line1);
    dl->AddText(face, 12 * u, at(216, nameTop + 44), white, line2);
    if (pio.DrawCallback_SetSamplerLinear != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
    ImGui::End();
    skin::setUnit(oldUnit);
    ImGui::GetStyle() = oldStyle;

    if (ne.finish) {
        if (ne.text[strspn(ne.text, " ")] == 0 || (gtNameGroup(ne.name) == GT_NAMES_PARTY && !gtPartyNameFits(ne.text))) {
            ne.finish = false; // empty, spaces only, or an oversized name from a hand-edited settings file
            sfx::play(sfx::BUZZ);
        } else {
            gtNameSetCustom(ne.name, ne.text);
            gtNameSetChoice(ne.name, GT_NAME_CUSTOM);
            sfx::play(sfx::CHOOSE);
            ne.name = -1;
            return false;
        }
    }
    if (ne.leave) {
        sfx::play(sfx::BACK);
        ne.name = -1;
        return false;
    }
    return true;
}

} // namespace menu
