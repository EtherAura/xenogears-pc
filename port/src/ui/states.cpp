// F1 > Save states (port/src/system/savestate.h, rewind.h; xg-htn.34.10,
// xg-dv76): the ten slots as a grid of their pictures, each chosen to load it,
// save to it or delete it; a save to the next free slot; the undo of the last
// load and of the last save over a slot; the gamepad's buttons; and rewind's
// settings: the Save states group and its Advanced group (options.h rows).

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <string>

#include "imgui.h"
#include "wrapped.h"
#include "imgui_internal.h" // RegisterUserTexture: the slots' pictures
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "system/rewind.h"
#include "system/savestate.h"
#include "system/statepad.h"
}

namespace menu {

namespace {

// The slots, "before the last load" (index 0 in savestate.h) and "before the last save" (the last).
const int SLOT_ROWS = STATE_SLOTS + 2;
const int GRID_COLUMNS = 5; // two rows of five: all ten show at once

struct Slot {
    XgStateInfo info{};
    bool known = false;
    ImTextureData* tex = nullptr;
};

struct {
    Slot slot[SLOT_ROWS]; // [0] undo, [1..10] the slots, [STATE_REPLACED] the state the last save replaced
    int replacedSlot = 0; // the slot that one was in (0: none kept)
    int serial = -1;      // stateSerial when read
    int lastFrame = -10;  // ImGui's frame count when last drawn (a new opening reads the slots again)
    int ask = 0;          // 2 delete, 3 delete other versions' (Android): the question's modal
    bool actions = false; // the chosen slot's box (Load, Save, Delete) is to open
    int cursor = 0;       // the slot the cursor or the mouse is on (its details are the description)
    int focus = 0;        // frames left in which the cursor is put on the selected slot (the page just opened)
    char message[200] = "";
} S;

// The slot's picture as a texture of the menu's (ImGui's own Vulkan backend
// uploads it), made once and updated in place.
void setPicture(Slot& s) {
    const XgStateInfo& in = s.info;
    if (in.thumb == nullptr || in.thumbW <= 0 || in.thumbH <= 0) {
        return;
    }
    if (s.tex != nullptr && (s.tex->Width != in.thumbW || s.tex->Height != in.thumbH)) {
        return; // the thumbnail size is fixed (statefile.h); never resized
    }
    bool created = s.tex == nullptr;
    if (created) {
        s.tex = IM_NEW(ImTextureData)();
        s.tex->Create(ImTextureFormat_RGBA32, in.thumbW, in.thumbH);
    }
    unsigned char* px = (unsigned char*)s.tex->GetPixels();
    for (int i = 0; i < in.thumbW * in.thumbH; i++) {
        px[i * 4 + 0] = in.thumb[i * 3 + 0];
        px[i * 4 + 1] = in.thumb[i * 3 + 1];
        px[i * 4 + 2] = in.thumb[i * 3 + 2];
        px[i * 4 + 3] = 255;
    }
    if (created) {
        s.tex->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(s.tex);
    } else if (s.tex->Status == ImTextureStatus_OK) {
        ImTextureRect all = {0, 0, (unsigned short)in.thumbW, (unsigned short)in.thumbH};
        s.tex->Updates.push_back(all);
        s.tex->UpdateRect = all;
        s.tex->SetStatus(ImTextureStatus_WantUpdates);
    }
}

void readSlots() {
    for (int i = 0; i < SLOT_ROWS; i++) {
        Slot& s = S.slot[i];
        stateInfoFree(&s.info);
        s.known = stateSlotInfo(i, &s.info) != 0;
        if (s.known) {
            setPicture(s);
        }
        stateInfoFree(&s.info); // the picture is in the texture now
    }
    S.replacedSlot = stateReplacedSlot();
    S.serial = stateSerial();
}

bool filled(int i) {
    return S.slot[i].known && S.slot[i].info.exists;
}

// The slot saved last (0: every slot is empty).
int newestSlot() {
    int newest = 0;
    for (int i = 1; i <= STATE_SLOTS; i++) {
        if (filled(i) && (newest == 0 || S.slot[i].info.savedAt > S.slot[newest].info.savedAt)) newest = i;
    }
    return newest;
}

// Where a new save goes: the first empty slot, else the one saved longest ago.
int nextSlot() {
    int oldest = 1;
    for (int i = 1; i <= STATE_SLOTS; i++) {
        if (!filled(i)) return i;
        if (S.slot[i].info.savedAt < S.slot[oldest].info.savedAt) oldest = i;
    }
    return oldest;
}

void picture(const Slot& s, float w, float h) {
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (s.known && s.tex != nullptr && s.info.exists) {
        ImTextureRef ref;
        ref._TexData = s.tex;
        ImU32 tint = s.info.usable ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 255);
        dl->AddImage(ref, at, ImVec2(at.x + w, at.y + h), ImVec2(0, 0), ImVec2(1, 1), tint);
    } else {
        dl->AddRectFilled(at, ImVec2(at.x + w, at.y + h), IM_COL32(0, 0, 0, 96));
    }
    ImGui::Dummy(ImVec2(w, h));
}

void when(int64_t savedAt, char* out, size_t size) {
    time_t t = (time_t)savedAt;
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    strftime(out, size, "%Y-%m-%d %H:%M", &tmv);
}

// A slot in words, a line each: its name and when it was saved, where, the play time and whose it is.
std::string details(int i, bool newest) {
    const Slot& s = S.slot[i];
    char line[256];
    snprintf(line, sizeof line, tr("Slot %d"), i);
    std::string out = line;
    if (!filled(i)) {
        return out + ": " + tr("Empty");
    }
    char date[32];
    when(s.info.savedAt, date, sizeof date);
    out += std::string(": ") + date;
    if (newest) out += std::string(" (") + tr("Newest") + ")";
    snprintf(line, sizeof line, tr("Disc %d  %s"), s.info.disc, s.info.label);
    out += std::string("\n") + line;
    uint32_t t = s.info.playTime;
    snprintf(line, sizeof line, tr("Play time %u:%02u:%02u"), t / 3600, t / 60 % 60, t % 60);
    out += std::string("\n") + line;
    // Label older build-only saves and identify the version that wrote a convertible save.
    if (s.info.otherBuild && s.info.appVersion[0] != '\0') {
        snprintf(line, sizeof line, tr("Version %s's"), s.info.appVersion);
        out += std::string("  ") + line;
    } else if (s.info.otherBuild) {
        out += std::string("  ") + tr("Another build's");
    } else if (!s.info.portable && stateSlotsPortable()) {
        // Without a safe point it loads only where this build's addresses are: in this run when they move.
        out += std::string("  ") + (stateAddressesMove() ? tr("This run only") : tr("This version only"));
    }
    // Saved between safe points (savestate.h): the build that saved it loads that moment, any other the
    // safe point before it.
    if (s.info.earlier > 0 && !s.info.exact && s.info.usable) {
        snprintf(line, sizeof line, tr("Loads from %d s earlier"), s.info.earlier);
        out += std::string("  ") + line;
    }
    if (!s.info.usable) {
        snprintf(line, sizeof line, tr("Slot %d cannot be loaded: %s."), i, s.info.why);
        out += std::string("\n") + line;
    }
    return out;
}

// One slot's cell in the grid: its picture, its number under it. A frame when it is the selected
// slot (F7 and F8's), a brighter one under the cursor; a gold corner on the newest.
bool slotCell(int i, bool selected, bool newest, float w, float h, int* cursor) {
    float u = scale();
    const Slot& s = S.slot[i];
    ImGui::PushID(i);
    bool pressed = ImGui::Selectable("##slot", selected, 0, ImVec2(w, h + 14 * u));
    ImGuiContext& g = *ImGui::GetCurrentContext();
    bool nav = ImGui::IsItemFocused() && g.NavCursorVisible;
    bool hovered = ImGui::IsItemHovered();
    if (hovered && (g.IO.MouseDelta.x != 0 || g.IO.MouseDelta.y != 0)) {
        cursor[1] = i;
    } else if (nav) {
        cursor[0] = i;
    }
    if (S.focus > 0 && selected) {
        ImGui::FocusItem(); // the cursor starts on the selected slot, not on the page's first control
    }
    ImVec2 at = ImGui::GetItemRectMin();
    if (nav) {
        // The pointer in the cell's own corner: left of it, it would lie on the slot before.
        skin::pointerRow(ImGui::GetCurrentWindow(), at.x + 13 * u, at.y, at.y + h + 14 * u);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 end(at.x + w, at.y + h);
    if (filled(i) && s.tex != nullptr) {
        ImTextureRef ref;
        ref._TexData = s.tex;
        ImU32 tint = s.info.usable ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 255);
        dl->AddImage(ref, at, end, ImVec2(0, 0), ImVec2(1, 1), tint);
    } else {
        dl->AddRectFilled(at, end, IM_COL32(0, 0, 0, 96));
    }
    if (newest) {
        dl->AddTriangleFilled(ImVec2(end.x - 10 * u, at.y), ImVec2(end.x, at.y), ImVec2(end.x, at.y + 10 * u),
                              ImGui::GetColorU32(skin::textWarning));
    }
    if (nav || hovered) {
        dl->AddRect(at, end, ImGui::GetColorU32(skin::textWarning), 0.0f, 0, 2 * u);
    } else if (selected) {
        dl->AddRect(at, end, IM_COL32_WHITE, 0.0f, 0, u);
    }
    char name[16];
    snprintf(name, sizeof name, "%d", i);
    ImVec2 size = ImGui::CalcTextSize(name);
    dl->AddText(ImVec2(at.x + floorf((w - size.x) / 2), end.y + u),
                ImGui::GetColorU32(filled(i) ? (selected ? skin::textWarning : ImGui::GetStyleColorVec4(ImGuiCol_Text))
                                             : skin::textDimmed),
                name);
    ImGui::PopID();
    return pressed;
}

// One setting's choices in a drop-down list (the menu's style for a few
// named values); returns the chosen value.
int listRow(const char* id, const int* values, const char* const* names, int count, int value) {
    int now = -1;
    for (int i = 0; i < count; i++) {
        if (values[i] == value) now = i;
    }
    int out = value;
    if (skin::beginCombo(id, now >= 0 ? tr(names[now]) : tr("Custom"))) {
        for (int i = 0; i < count; i++) {
            if (skin::comboItem(tr(names[i]), now == i)) out = values[i];
            if (now == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    return out;
}

// Rewind (port/src/system/rewind.h): on or off (the Save states group), how
// far back, how often, how much memory (its Advanced group).
void rewindRow(const RewindStats& st) {
    if (!opt::row("Rewind", "rewind")) return;
    static const int offOnValues[] = {0, 1};
    static const char* const offOn[] = {"Off", "On"};
    int on = listRow("##rewind", offOnValues, offOn, 2, st.on != 0);
    if (on != (st.on != 0)) {
        sfx::play(sfx::CHOOSE);
        rewindSetOn(on);
    }
    hint("Hold R (F10 when R plays a button) or Select+L2 on a gamepad to go back; let go to play on from there.");
    if (st.on) {
        hint("Kept now: %.1f s in %.0f MB; a capture takes %.1f ms of the game's time (at worst %.1f).", st.kept,
             (double)st.bytes / 1048576.0, st.captureMs, st.worstMs);
    } else {
        hint("Off: nothing is kept and the game runs as without it. On, each capture costs a few milliseconds.");
    }
    overrideNote("rewind");
}

void rewindSettings(const RewindStats& st) {
    opt::group("Advanced", opt::COLLAPSED);
    static const int seconds[] = {10, 30, 60, 120};
    static const char* const secondNames[] = {"10 s", "30 s", "60 s", "120 s"};
    if (opt::row("How far back", "rewind_seconds")) {
        ImGui::BeginDisabled(!st.on);
        int v = listRow("##seconds", seconds, secondNames, 4, st.seconds);
        if (v != st.seconds) rewindSetSeconds(v);
        ImGui::EndDisabled();
        hint("The seconds of play rewind keeps (with Rewind on). 30 s by default.");
        overrideNote("rewind_seconds");
    }
    static const int intervals[] = {1, 2, 4};
    static const char* const intervalNames[] = {"1", "2", "4"};
    if (opt::row("Capture every N frames", "rewind_interval")) {
        ImGui::BeginDisabled(!st.on);
        int v = listRow("##interval", intervals, intervalNames, 3, st.interval);
        if (v != st.interval) rewindSetInterval(v);
        ImGui::EndDisabled();
        hint("A capture every N frames: 1 goes back most smoothly, 4 costs least. 2 by default.");
        overrideNote("rewind_interval");
    }
    static const int budgets[] = {128, 256, 512, 1024};
    static const char* const budgetNames[] = {"128 MB", "256 MB", "512 MB", "1 GB"};
    if (opt::row("Rewind memory", "rewind_budget")) {
        ImGui::BeginDisabled(!st.on);
        int v = listRow("##budget", budgets, budgetNames, 4, st.budget);
        if (v != st.budget) rewindSetBudget(v);
        ImGui::EndDisabled();
        hint("The memory rewind takes at most: when it is full, the oldest captures go first. 256 MB by default.");
        overrideNote("rewind_budget");
    }
    static const int laneCounts[] = {1, 2, 4};
    static const char* const laneNames[] = {"1", "2", "4"};
    if (opt::row("Compare threads", "rewind_lanes")) {
        ImGui::BeginDisabled(!st.on);
        int v = listRow("##lanes", laneCounts, laneNames, 3, st.lanes);
        if (v != st.lanes) rewindSetLanes(v);
        ImGui::EndDisabled();
        hint("Threads comparing the game's memory at a capture (the game's own thread one of them): more make a "
             "capture shorter on a CPU with cores to spare. 4 by default.");
        overrideNote("rewind_lanes");
    }
}

bool beginModal(const char* name) {
    nextModal();
    bool open = ImGui::BeginPopupModal(name, NULL,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoTitleBar);
    modalStyleEnd();
    if (open) {
        skin::frameWindow(true);
    }
    return open;
}

/* savestate.c's reasons, for the catalogs: why save states are off (stateAvailable; statesSection
 * shows it with tr()), and why an extra mode cannot start now (stateRestartAvailable, through
 * gauntlet.c's pcGauntletLaunchAvailable: the boss gauntlet's Start shows it with tr()). */
[[maybe_unused]] const char* const offReasons[] = {
    N_("Save states are off during an online session"),
    N_("Save states are off while your game is suspended for an extra mode"),
    N_("Save states need the game on its own stack (not in this build)"),
    N_("Save states are not available on this platform yet")};
[[maybe_unused]] const char* const restartReasons[] = {
    N_("Not in an online session's window."), N_("Return to your game before starting another extra mode."),
    N_("Please wait for the current save, load or mode change."),
    N_("Not during the slowdown replay or with XG_OVERLAY_CD"),
    N_("Needs the game on its own stack (not in this build)"), N_("Not available on this platform yet")};

} // namespace

void statesSection() {
    opt::group("Save states");
    const char* why = nullptr;
    if (!stateAvailable(&why)) {
        if (opt::row("Save states")) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
            wrappedText("%s", tr(why));
            ImGui::PopStyleColor();
        }
        return;
    }
    int frame = ImGui::GetFrameCount();
    if (frame != S.lastFrame + 1 || S.serial != stateSerial()) {
        readSlots(); // opened again, or a state was written meanwhile
    }
    if (enteredSection() && !opt::indexing() && !opt::filtering()) {
        // The page just opened: the cursor on the selected slot, not on the page's first control
        // (this frame's request and the next's, after the pane's own).
        S.focus = 2;
        S.cursor = 0;
    }
    S.lastFrame = frame;
    int selected = stateSelectedSlot();
    int newest = newestSlot();
    char label[96], date[32];

    if (opt::row("New save")) {
        int next = nextSlot();
        snprintf(label, sizeof label, tr("Save to slot %d"), next);
        if (ImGui::Button(label)) {
            sfx::play(sfx::CHOOSE);
            stateSelectSlot(next);
            stateRequestSave(next);
            closeMenu(); // taken as the game goes on: the picture under the menu
        }
        if (filled(next)) {
            hint("Every slot is full: this saves over the oldest state, in slot %d. Undo the last save brings that "
                 "one back.", next);
        } else {
            hint("Saves to the first empty slot, slot %d, and makes it the selected slot.", next);
        }
        hint("F7 saves to the selected slot and F8 loads it; F9 and Shift+F9 choose the slot. Shift+F7 undoes the "
             "last save over a slot, Shift+F8 the last load.");
    }

    if (opt::plain()) {
        // The slots: five to a row, as wide as the pane allows up to the game's picture at 64 x 48.
        float u = scale(), gap = 6 * u, left = ImGui::GetStyle().CellPadding.x; // (under the rows' labels)
        float room = ImGui::GetContentRegionAvail().x - left - gap * (GRID_COLUMNS - 1);
        float w = floorf(fminf(64 * u, room / GRID_COLUMNS));
        float h = floorf(w * 3 / 4);
        int cursor[2] = {0, 0}; // the slot under the keyboard's or gamepad's cursor, and under a moving mouse
        for (int i = 1; i <= STATE_SLOTS; i++) {
            int column = (i - 1) % GRID_COLUMNS;
            if (column == 0) {
                markBlock();
                // The description: the slot the cursor is on in this row (as it was last frame).
                int row = (i - 1) / GRID_COLUMNS;
                int shown = S.cursor >= 1 && (S.cursor - 1) / GRID_COLUMNS == row ? S.cursor : i;
                hint("%s", details(shown, shown == newest).c_str());
                hint("Choose a slot to load it, save to it or delete it. The framed slot is the selected one, which "
                     "F7 saves to and F8 loads; the gold corner marks the newest state.");
                // Portable slots (a build with a state schema, system/stateportable.h): others convert them.
                // A state is the game's memory: only this installation's own load as they are (savestate.c,
                // its key); every other is converted or refused (xg-89ft.5, xg-89ft.7). Where the image moves
                // at every start (stateAddressesMove, xg-89ft.12), only those of this run.
                const bool moves = stateAddressesMove() != 0;
                hint(stateSlotsPortable()
                         ? (moves ? "A save state is the whole game at a moment: loading it goes back there exactly. "
                                    "Loading never changes the memory cards: saves made since stay on them, and the "
                                    "game reads the cards again. A slot saves at once, anywhere. A state saved since "
                                    "the game was started loads exactly as it was. One saved before that, or anywhere "
                                    "else (another computer, another version, a download), is converted and resumes "
                                    "from the last point it can, a little earlier (in a movie or a long scene: from "
                                    "before it), or is refused if it cannot be converted: a state is as trusted as a "
                                    "program. Saves marked \"This run only\" load only until the game is closed. Keep "
                                    "long-term progress on memory cards."
                                  : "A save state is the whole game at a moment: loading it goes back there exactly. "
                                    "Loading never changes the memory cards: saves made since stay on them, and the "
                                    "game reads the cards again. A slot saves at once, anywhere. A state this "
                                    "installation saved loads exactly as it was. One from anywhere else (another "
                                    "computer, another version, a download) is converted and resumes from the last "
                                    "point it can, a little earlier (in a movie or a long scene: from before it), or "
                                    "is refused if it cannot be converted: a state is as trusted as a program. Older "
                                    "saves marked \"This version only\" load in the build that saved them. Keep "
                                    "long-term progress on memory cards.")
                         : (moves ? "A save state is the whole game at a moment: loading it goes back there exactly. "
                                    "Loading never changes the memory cards: saves made since stay on them, and the "
                                    "game reads the cards again. States load only until the game is closed: after "
                                    "that they are refused, and so is a state from another computer or a download (a "
                                    "state is as trusted as a program). Keep long-term progress on memory cards."
                                  : "A save state is the whole game at a moment: loading it goes back there exactly. "
                                    "Loading never changes the memory cards: saves made since stay on them, and the "
                                    "game reads the cards again. States load only in the installation and build of "
                                    "the port that saved them: after the port is updated or rebuilt, older states are "
                                    "refused, and so is a state from another computer or a download (a state is as "
                                    "trusted as a program). Keep long-term progress on memory cards."));
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + left);
            } else {
                ImGui::SameLine(0, gap);
            }
            if (slotCell(i, i == selected, i == newest, w, h, cursor)) {
                sfx::play(sfx::CHOOSE);
                stateSelectSlot(i);
                selected = i;
                S.message[0] = '\0';
                S.actions = true;
            }
        }
        if (cursor[1] != 0) S.cursor = cursor[1];
        else if (cursor[0] != 0) S.cursor = cursor[0];
        if (S.focus > 0) S.focus--;
        if (S.message[0] != '\0') {
            textLines(S.message);
        }
    }

    if (opt::row("Last load")) {
        const Slot& undo = S.slot[STATE_UNDO];
        bool canUndo = filled(STATE_UNDO) && undo.info.usable;
        ImGui::BeginDisabled(!canUndo);
        if (ImGui::Button(tr("Undo the last load"))) {
            sfx::play(sfx::CHOOSE);
            stateRequestLoad(STATE_UNDO);
            closeMenu();
        }
        ImGui::EndDisabled();
        if (canUndo) {
            when(undo.info.savedAt, date, sizeof date);
            hint("Back to the game as it was when a state was last loaded (%s, %s). Shift+F8.", date,
                 undo.info.label);
        } else {
            hint("Loading a state keeps the game as it was just before; this goes back to it. Shift+F8.");
        }
    }
    if (opt::row("Last save")) {
        const Slot& kept = S.slot[STATE_REPLACED];
        bool canUndo = S.replacedSlot != 0 && filled(STATE_REPLACED);
        ImGui::BeginDisabled(!canUndo);
        if (ImGui::Button(tr("Undo the last save"))) {
            sfx::play(sfx::CHOOSE);
            int slot = stateUndoSave();
            if (slot > 0) {
                snprintf(S.message, sizeof S.message, tr("Slot %d is as it was before the last save over it."), slot);
            } else if (slot < 0) {
                snprintf(S.message, sizeof S.message, tr("Slot %d has its newer state again."), -slot);
            }
            readSlots();
        }
        ImGui::EndDisabled();
        if (canUndo) {
            when(kept.info.savedAt, date, sizeof date);
            hint("Puts back the state that the last save over slot %d replaced (%s, %s). The same again brings "
                 "the newer state back. Shift+F7.", S.replacedSlot, date, kept.info.label);
        } else {
            hint("A save over a slot keeps the state it replaces, until the next such save. This puts that "
                 "state back in its slot. Shift+F7.");
        }
    }
    if (opt::row("Save state buttons", "state_buttons")) {
        static const int offOnValues[] = {0, 1};
        static const char* const offOn[] = {"Off", "On"};
        int on = listRow("##state_buttons", offOnValues, offOn, 2, stateButtonsOn() != 0);
        if (on != (stateButtonsOn() != 0)) {
            sfx::play(sfx::CHOOSE);
            stateButtonsSet(on);
        }
        hint("On a gamepad: Select+R1 saves to the selected slot and Select+L1 loads it. While this is on, Select "
             "alone reaches the game when you let go of it, not when you press it.");
        overrideNote("state_buttons");
    }
#ifdef __ANDROID__
    // An update leaves the earlier version's states: kept (that version loads them), marked,
    // and deleted here on request (system/android.c says so once after the update).
    int others = 0;
    for (int i = 0; i < SLOT_ROWS; i++) {
        others += filled(i) && S.slot[i].info.otherBuild && !S.slot[i].info.usable;
    }
    if (others > 0 && opt::row("Other versions' states")) {
        if (others == 1) snprintf(label, sizeof label, "%s", tr("Delete the state another version made"));
        else snprintf(label, sizeof label, tr("Delete the %d states other versions made"), others);
        if (ImGui::Button(label)) {
            sfx::play(sfx::CHOOSE);
            S.ask = 3;
        }
        hint("States made before an update of the app cannot be loaded by this version: a state holds the "
             "program's own memory, which an update moves. Memory card saves carry over.");
    }
#endif

    RewindStats rs;
    rewindStats(&rs);
    rewindRow(rs);
    rewindSettings(rs);

    if (opt::indexing()) return;
    opt::plain(); // (the table closed: the popups outside it)
    // The chosen slot's box: what to do with it. A save over a state asks nothing: the state it
    // replaces is kept (Undo the last save).
    if (S.actions) {
        ImGui::OpenPopup("##stateslot");
        S.actions = false;
    }
    if (beginModal("##stateslot")) {
        const Slot& cur = S.slot[selected];
        bool exists = filled(selected);
        float u = scale();
        picture(cur, 64 * u, 48 * u);
        ImGui::SameLine(0, 8 * u);
        ImGui::BeginGroup();
        textLines(details(selected, selected == newest).c_str());
        ImGui::EndGroup();
        bool loads = exists && cur.info.usable;
        ImGui::BeginDisabled(!loads);
        if (ImGui::Button(tr("Load"))) {
            sfx::play(sfx::CHOOSE);
            stateRequestLoad(selected);
            closeMenu();
            ImGui::CloseCurrentPopup();
        }
        if (loads) ImGui::SetItemDefaultFocus();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(tr("Save"))) {
            sfx::play(sfx::CHOOSE);
            stateRequestSave(selected);
            closeMenu(); // taken as the game goes on: the picture under the menu
            ImGui::CloseCurrentPopup();
        }
        if (!loads) ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        ImGui::BeginDisabled(!exists);
        if (ImGui::Button(tr("Delete"))) {
            sfx::play(sfx::CHOOSE);
            S.ask = 2;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(tr("Back")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            sfx::play(sfx::BACK);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else if (S.ask != 0) {
        ImGui::OpenPopup("##stateask");
    }
    if (beginModal("##stateask")) {
        char q[160];
        if (S.ask == 3) {
            snprintf(q, sizeof q, "%s", tr("Delete every state other versions of the app made? This version cannot "
                                           "load them."));
        } else {
            snprintf(q, sizeof q, tr("Delete the state in slot %d?"), selected);
        }
        textLines(q);
        if (ImGui::Button(tr("Yes"))) {
            sfx::play(sfx::CHOOSE);
            if (S.ask == 3) {
                int gone = 0;
                for (int i = 0; i < SLOT_ROWS; i++) {
                    const XgStateInfo& in = S.slot[i].info;
                    if (filled(i) && in.otherBuild && !in.usable) gone += stateDeleteSlot(i);
                }
                snprintf(S.message, sizeof S.message, tr("%d states deleted."), gone);
                readSlots();
            } else {
                stateDeleteSlot(selected);
                snprintf(S.message, sizeof S.message, tr("Slot %d deleted."), selected);
                readSlots();
            }
            S.ask = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("No")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            sfx::play(sfx::BACK);
            S.ask = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace menu
