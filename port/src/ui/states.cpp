// F1 > Save states (port/src/system/savestate.h, rewind.h; xg-htn.34.10,
// xg-dv76): the slots as a scrolling grid of pictures, each chosen to load it,
// save to it or delete it; a save to the next free slot; the undo of the last
// load and of the last save over a slot; the gamepad's buttons; and rewind's
// settings: the Save states group and the Rewind group (options.h rows).

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "imgui.h"
#include "wrapped.h"
#include "imgui_internal.h" // RegisterUserTexture: the slots' pictures
#include "l10n.h"
#include "member_names.h"
#include "menu.h"
#include "options.h"
#include "place_names.h"
#include "sfx.h"
#include "skin.h"
#include "state_slot_actions.h"

extern "C" {
#include "system/engine.h"
#include "system/pad.h"
#include "system/rewind.h"
#include "system/savestate.h"
#include "system/statepad.h"
#ifdef __ANDROID__
#include "system/android.h"
#endif
}

// The extras read chapter titles from the disc. Builds without them still show the party.
extern "C" const char* xgStoryName(int progress) __attribute__((weak));

namespace menu {

#ifdef XG_UI_SEARCH_TEST
auto stateStoryName = xgStoryName;
#else
constexpr auto stateStoryName = xgStoryName;
#endif

const char* statesDeviceKindName(uint32_t kind) {
    static const char* const names[STATE_DEVICE_COUNT] = {
        N_("another device"),
        N_("Android phone"),
        N_("Android tablet"),
        N_("Android TV"),
        N_("Windows PC"),
        N_("Linux PC"),
        N_("Steam Deck"),
        N_("FreeBSD PC"),
    };
    return tr(kind < STATE_DEVICE_COUNT ? names[kind] : names[STATE_DEVICE_OTHER]);
}

namespace {

// The slots, "before the last load" (index 0 in savestate.h) and "before the last save" (the last).
const int SLOT_ROWS = STATE_SLOTS + 2;
const int GRID_COLUMNS = 5;

struct Slot {
    XgStateInfo info{};
    bool known = false;
    ImTextureData* tex = nullptr;
};

struct {
    Slot slot[SLOT_ROWS]; // [0] undo, [1..STATE_SLOTS] the slots, [STATE_REPLACED] the state the last save replaced
    int replacedSlot = 0; // the slot that one was in (0: none kept)
    int others = 0;       // how many only another version loads (savestate.h otherVersionOnly)
    int serial = -1;      // stateSerial when read (-1: to be read, statesOpened)
    int lastFrame = -10;  // ImGui's frame count when last drawn (the page shown again reads the slots again)
    int listed = 1;       // the next slot statesPreview is to read (past the last: all are read)
    int listedSerial = -1; // stateSerial then
    StateDeletePrompt ask = StateDeletePrompt::None;
    int askSlot = 0;      // the slot StateDeletePrompt::Slot asks about (0: none), whatever F9 selects meanwhile
    bool actions = false; // the chosen slot's box (Load, Save, Delete) is to open
    int cursor = 0;       // the slot the cursor or the mouse is on (its details are the description)
    int focus = 0;        // frames left in which the cursor is put on the selected slot (the page just opened)
    char message[256] = "";
    bool messageError = false;
    StateDeviceEntry devices[STATE_DEVICES_MAX]{};
    int deviceCount = 0;
    int devicesCorrupt = 0;
    bool devicesLoaded = false;
} S;

struct {
    bool focusWindow = false;
    bool focusFirst = false;
    uint64_t openedMs = 0;
    bool keyConfirmQuiet = false;
    bool thumbUploaded = false;
    int thumbW = 0;
    int thumbH = 0;
    ImTextureData* thumbTex = nullptr;
} statesPromptUi;

#ifndef __ANDROID__
struct {
    SDL_Mutex* lock = nullptr;
    bool open = false;
    bool ready = false;
    bool tooLong = false;
    int slot = 0; // 0: import, 1..STATE_SLOTS: export
    char path[1100] = "";
} statesDialog;

void SDLCALL statesDialogDone(void* userdata, const char* const* filelist, int filter) {
    (void)filter;
    int slot = (int)(intptr_t)userdata;
    if (statesDialog.lock == nullptr) return;
    SDL_LockMutex(statesDialog.lock);
    statesDialog.open = false;
    if (filelist != nullptr && filelist[0] != nullptr && filelist[0][0] != '\0') {
        if (strlen(filelist[0]) >= sizeof statesDialog.path) {
            statesDialog.path[0] = '\0';
            statesDialog.tooLong = true;
            statesDialog.slot = slot;
            statesDialog.ready = true;
        } else {
            snprintf(statesDialog.path, sizeof statesDialog.path, "%s", filelist[0]);
            statesDialog.tooLong = false;
            statesDialog.slot = slot;
            statesDialog.ready = true;
        }
    }
    SDL_UnlockMutex(statesDialog.lock);
}

bool statesDialogBusy() {
    if (statesDialog.lock == nullptr) return false;
    SDL_LockMutex(statesDialog.lock);
    bool open = statesDialog.open;
    SDL_UnlockMutex(statesDialog.lock);
    return open;
}

void statesOpenDesktopDialog(int slot, const char* suggested) {
    if (statesDialog.lock == nullptr) statesDialog.lock = SDL_CreateMutex();
    if (statesDialog.lock == nullptr) return;
    SDL_LockMutex(statesDialog.lock);
    if (statesDialog.open) {
        SDL_UnlockMutex(statesDialog.lock);
        return;
    }
    statesDialog.open = true;
    statesDialog.ready = false;
    statesDialog.tooLong = false;
    statesDialog.path[0] = '\0';
    SDL_UnlockMutex(statesDialog.lock);
    static const SDL_DialogFileFilter filter[1] = {{"Save state", "xgs"}};
    if (slot > 0) {
        SDL_ShowSaveFileDialog(statesDialogDone, (void*)(intptr_t)slot, window(), filter, 1, suggested);
    } else {
        SDL_ShowOpenFileDialog(statesDialogDone, (void*)(intptr_t)0, window(), filter, 1, nullptr, false);
    }
}
#endif

// Where a state was made (place_names.h). The label of a state that is not trusted is free text from its file and
// never shown: safePlace's words stand in for it.
std::string statesPlace(const XgStateInfo& info, bool withAbout = false) {
    const bool trusted = info.ownMac != 0 || info.deviceAccepted != 0;
    return placeOfState(info.mode, info.room,
                        trusted && info.label[0] != '\0' ? info.label : placeSafeLabel(info.safePlace).c_str(),
                        withAbout ? info.aboutRoom : -1, withAbout ? info.aboutWorld : 0);
}

// Only the description and the slot's box have room for the chapter and party.
// The optional file supplies numbers alone. Check each before using it.
std::string stateDescription(const XgStateInfo& info) {
    std::string text = formatStateText(tr("Disc %d  %s"), info.disc, statesPlace(info, true).c_str());
    if (info.mode < 1 || info.mode > 6 || info.step < 0 || info.step > 65534) return text;
    if (info.mode == 1 ? placeIsTitleScreen(info.room)
                       : info.mode != 3 && !info.aboutWorld && placeIsTitleScreen(info.aboutRoom)) {
        return text;
    }

    const char* chapter = stateStoryName != nullptr ? stateStoryName(info.step) : nullptr;
    std::string about = chapter != nullptr ? chapter : "";
    std::string party;
    for (int i = 0; i < 3; ++i) {
        const int id = info.party[i], level = info.level[i];
        if (id < 0 || id >= (int)std::size(memberNames) || level < 1 || level > 99) continue;
        if (!party.empty()) party += ", ";
        party += formatStateText(tr(NC_("save state", "%s %d")), tr(memberNames[id]), level);
    }
    if (!party.empty()) {
        if (!about.empty()) about += "  ·  ";
        about += party;
    }
    if (!about.empty()) text += "\n" + about;
    return text;
}

void statesUploadPromptThumb(const StatePrompt& prompt) {
    statesPromptUi.thumbW = 0;
    statesPromptUi.thumbH = 0;
    if (prompt.thumb == nullptr || prompt.thumbW <= 0 || prompt.thumbH <= 0 ||
        prompt.thumbW > STATE_THUMB_W || prompt.thumbH > STATE_THUMB_H) {
        return;
    }
    bool created = statesPromptUi.thumbTex == nullptr;
    if (created) {
        statesPromptUi.thumbTex = IM_NEW(ImTextureData)();
        statesPromptUi.thumbTex->Create(ImTextureFormat_RGBA32, STATE_THUMB_W, STATE_THUMB_H);
    }
    unsigned char* px = (unsigned char*)statesPromptUi.thumbTex->GetPixels();
    memset(px, 0, (size_t)STATE_THUMB_W * (size_t)STATE_THUMB_H * 4u);
    for (int y = 0; y < prompt.thumbH; y++) {
        for (int x = 0; x < prompt.thumbW; x++) {
            const unsigned char* src = prompt.thumb + ((size_t)y * (size_t)prompt.thumbW + (size_t)x) * 3u;
            unsigned char* dst = px + ((size_t)y * (size_t)STATE_THUMB_W + (size_t)x) * 4u;
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = 255;
        }
    }
    if (created) {
        statesPromptUi.thumbTex->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(statesPromptUi.thumbTex);
    } else if (statesPromptUi.thumbTex->Status == ImTextureStatus_OK) {
        ImTextureRect all = {0, 0, (unsigned short)STATE_THUMB_W, (unsigned short)STATE_THUMB_H};
        statesPromptUi.thumbTex->Updates.push_back(all);
        statesPromptUi.thumbTex->UpdateRect = all;
        statesPromptUi.thumbTex->SetStatus(ImTextureStatus_WantUpdates);
    }
    statesPromptUi.thumbW = prompt.thumbW;
    statesPromptUi.thumbH = prompt.thumbH;
}

void statesLoadDevices() {
    S.deviceCount = 0;
    S.devicesCorrupt = 0;
    stateDevicesLoad(S.devices, STATE_DEVICES_MAX, &S.deviceCount, &S.devicesCorrupt);
    S.devicesLoaded = true;
}

void statesStartExport(int slot, int androidAction) {
    char suggested[128];
    stateSuggestedFilename(&S.slot[slot].info, suggested, sizeof suggested);
#ifdef __ANDROID__
    char dir[1024];
    if (!androidShareCacheDir(dir, sizeof dir)) {
        snprintf(S.message, sizeof S.message, "%s", tr("Could not prepare a file for sharing."));
        S.messageError = true;
        return;
    }
    char staged[1100];
    snprintf(staged, sizeof staged, "%s/slot%d-%llu.xgs", dir, slot, (unsigned long long)SDL_GetTicks());
    if (!stateSlotExportStart(slot, staged, androidAction, suggested)) {
        snprintf(S.message, sizeof S.message, "%s", tr("Another share is already in progress."));
        S.messageError = true;
    }
#else
    (void)androidAction;
    statesOpenDesktopDialog(slot, suggested);
#endif
}

void statesStartImport() {
#ifdef __ANDROID__
    androidImportState();
#else
    statesOpenDesktopDialog(0, nullptr);
#endif
}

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
    S.others = 0;
    for (int i = 0; i < SLOT_ROWS; i++) {
        Slot& s = S.slot[i];
        stateInfoFree(&s.info);
        s.known = stateSlotInfo(i, &s.info) != 0;
        if (s.known) {
            setPicture(s);
            S.others += s.info.otherVersionOnly != 0;
        }
        stateInfoFree(&s.info); // the picture is in the texture now
    }
    S.replacedSlot = stateReplacedSlot();
    S.serial = S.listedSerial = stateSerial();
    S.listed = STATE_SLOTS + 1;
    S.devicesLoaded = false;
}

void statesPollSharing() {
    char exportMsg[256] = "";
    int exportErr = 0;
    bool busy = stateSlotExportStatus(exportMsg, sizeof exportMsg, &exportErr) != 0;
    if (!busy && exportMsg[0] != '\0') {
        snprintf(S.message, sizeof S.message, "%s", tr(exportMsg));
        S.messageError = exportErr != 0;
        stateSlotExportClear();
    }
#ifdef __ANDROID__
    char staged[1100] = "", msg[256] = "";
    int got = androidStateImportTake(staged, sizeof staged, msg, sizeof msg);
    if (got == 1 && staged[0] != '\0') {
        int outSlot = 0;
        char why[256] = "";
        int ok = stateSlotImport(staged, 0, &outSlot, why, sizeof why);
        SDL_RemovePath(staged);
        if (ok) {
            snprintf(S.message, sizeof S.message, tr("Save state brought into slot %d."), outSlot);
            S.messageError = false;
            readSlots();
        } else {
            snprintf(S.message, sizeof S.message, "%s", tr(why));
            S.messageError = true;
        }
    } else if (got < 0 && msg[0] != '\0') {
        snprintf(S.message, sizeof S.message, "%s", tr(msg));
        S.messageError = true;
    }
#else
    if (statesDialog.lock != nullptr) {
        char path[1100] = "";
        int slot = -1;
        bool tooLong = false;
        SDL_LockMutex(statesDialog.lock);
        if (statesDialog.ready) {
            snprintf(path, sizeof path, "%s", statesDialog.path);
            slot = statesDialog.slot;
            tooLong = statesDialog.tooLong;
            statesDialog.ready = false;
            statesDialog.tooLong = false;
            statesDialog.path[0] = '\0';
        }
        SDL_UnlockMutex(statesDialog.lock);
        if (tooLong) {
            snprintf(S.message, sizeof S.message, "%s", tr("The file's path is too long"));
            S.messageError = true;
        } else if (slot > 0 && path[0] != '\0') {
            if (!stateSlotExportStart(slot, path, 0, nullptr)) {
                snprintf(S.message, sizeof S.message, "%s", tr("Another share is already in progress."));
                S.messageError = true;
            }
        } else if (slot == 0 && path[0] != '\0') {
            int outSlot = 0;
            char why[256] = "";
            if (stateSlotImport(path, 0, &outSlot, why, sizeof why)) {
                snprintf(S.message, sizeof S.message, tr("Save state brought into slot %d."), outSlot);
                S.messageError = false;
                readSlots();
            } else {
                snprintf(S.message, sizeof S.message, "%s", tr(why));
                S.messageError = true;
            }
        }
    }
#endif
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

void picture(const Slot& s, ImVec2 at, float w, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (s.known && s.tex != nullptr && s.info.exists && s.info.signStatus != STATE_SIGN_INVALID) {
        ImTextureRef ref;
        ref._TexData = s.tex;
        ImU32 tint = (s.info.usable || s.info.canSwitchEngine) ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 255);
        dl->AddImage(ref, at, ImVec2(at.x + w, at.y + h), ImVec2(0, 0), ImVec2(1, 1), tint);
    } else {
        dl->AddRectFilled(at, ImVec2(at.x + w, at.y + h), IM_COL32(0, 0, 0, 96));
    }
}

// A slot in words: its name and when it was saved, where, chapter and party, play time and whose it is.
std::string details(int i, bool newest) {
    const Slot& s = S.slot[i];
    char line[256];
    snprintf(line, sizeof line, tr("Slot %d"), i);
    std::string out = line;
    if (!filled(i)) {
        return out + ": " + tr("Empty");
    }
    char date[32];
    stateDateText(s.info.savedAt, date, sizeof date);
    out += std::string(": ") + date;
    if (newest) out += std::string(" (") + tr("Newest") + ")";
    out += "\n" + stateDescription(s.info);
    uint32_t t = s.info.playTime;
    if (t < 36000000u) {
        snprintf(line, sizeof line, tr("Play time %u:%02u:%02u"), t / 3600, t / 60 % 60, t % 60);
    } else {
        snprintf(line, sizeof line, "%s", tr("Play time unknown"));
    }
    out += std::string("\n") + line;
    if (!s.info.ownMac) {
        if (s.info.signStatus == STATE_SIGN_VALID) {
            const char* kind = statesDeviceKindName(s.info.deviceKind);
            if (s.info.deviceAccepted) {
                if (s.info.appVersion[0] != '\0') {
                    snprintf(line, sizeof line, tr("From an accepted device (reported as %s, version %s)"), kind,
                             s.info.appVersion);
                } else {
                    snprintf(line, sizeof line, tr("From an accepted device (reported as %s, unknown version)"), kind);
                }
            } else {
                if (s.info.appVersion[0] != '\0') {
                    snprintf(line, sizeof line, tr("From another device (reported as %s, version %s)"), kind,
                             s.info.appVersion);
                } else {
                    snprintf(line, sizeof line, tr("From another device (reported as %s, unknown version)"), kind);
                }
            }
            out += std::string("\n") + line;
        } else if (s.info.signStatus == STATE_SIGN_NONE) {
            out += std::string("\n") + (s.info.fileAccepted ? tr("Remembered on this device") : tr("Unsigned save state"));
        }
    } else if (s.info.otherBuild && s.info.appVersion[0] != '\0') {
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
    if (s.info.canSwitchEngine) {
        int targetEng = engineThis() == ENGINE_ORIGINAL ? ENGINE_ENHANCED : ENGINE_ORIGINAL;
        snprintf(line, sizeof line, tr("Saved with the %s engine (loading asks to restart)."),
                 tr(engineTitle(targetEng)));
        out += std::string("\n") + line;
    } else if (!s.info.usable) {
        snprintf(line, sizeof line, tr("Slot %d cannot be loaded: %s."), i, tr(s.info.why));
        out += std::string("\n") + line;
    }
    return out;
}

// One slot's cell in the grid: its picture, its number under it. A frame when it is the selected
// slot (F7 and F8's), a brighter one under the cursor; a gold corner on the newest.
bool slotCell(int i, bool selected, bool newest, float w, float h, StateSlotPreview& preview) {
    float u = scale();
    const Slot& s = S.slot[i];
    ImGui::PushID(i);
    bool pressed = ImGui::Selectable("##slot", selected, 0, ImVec2(w, h + 14 * u));
    ImGuiContext& g = *ImGui::GetCurrentContext();
    bool focused = ImGui::IsItemFocused();
    bool hovered = ImGui::IsItemHovered();
    bool mouseMoved = g.IO.MouseDelta.x != 0 || g.IO.MouseDelta.y != 0;
    bool nav = preview.recordCell(i, focused, g.NavCursorVisible, hovered, mouseMoved);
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
    if (filled(i) && s.tex != nullptr && s.info.signStatus != STATE_SIGN_INVALID) {
        ImTextureRef ref;
        ref._TexData = s.tex;
        ImU32 tint = (s.info.usable || s.info.canSwitchEngine) ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 255);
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

// Rewind (port/src/system/rewind.h): on or off, and what it keeps now; then how
// far back, how often, how much memory (greyed while it is off): the options
// table's rows, a group of their own.
void rewindRows(const RewindStats& st) {
    opt::group(N_("Rewind"));
    if (opt::specRow("rewind")) {
        if (st.on) {
            hint("Kept now: %.1f s in %.0f MB; a capture takes %.1f ms of the game's time (at worst %.1f).", st.kept,
                 (double)st.bytes / 1048576.0, st.captureMs, st.worstMs);
        } else {
            hint("Off: nothing is kept and the game runs as without it. On, each capture costs a few milliseconds.");
        }
    }
    opt::dependentRow("rewind_seconds", !st.on);
    // Save states bypass the page-wide Simple filter so the slot grid
    // and device controls stay accessible. Only hide the tuning rows.
    if (simpleSettings()) return;
    opt::dependentRow("rewind_interval", !st.on);
    opt::dependentRow("rewind_budget", !st.on);
    opt::dependentRow("rewind_lanes", !st.on);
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
    N_("In the Debug menu, you can only load a slot"),
    N_("Save states need the game on its own stack (not in this build)"),
    N_("Save states are not available on this platform yet")};
[[maybe_unused]] const char* const restartReasons[] = {
    N_("Not in an online session's window."), N_("Return to your game before starting another extra mode."),
    N_("Please wait for the current save, load or mode change."),
    N_("Not during the slowdown replay or with XG_OVERLAY_CD"),
    N_("Needs the game on its own stack (not in this build)"), N_("Not available on this platform yet")};

} // namespace

bool statesAnyConfirmKeyDown() {
    if (ImGui::GetCurrentContext() != nullptr) {
        if (padHeld("confirm") || padHeld("cross") || padHeld("circle")) return true;
        if (ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter) ||
            ImGui::IsKeyDown(ImGuiKey_Space) || ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown)) {
            return true;
        }
    }
    int num = 0;
    const bool* keys = SDL_GetKeyboardState(&num);
    if (keys == nullptr || num <= 0) return false;
    static const SDL_Scancode confirmKeys[] = {
        SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_SPACE,
        SDL_SCANCODE_Z,      SDL_SCANCODE_X,        SDL_SCANCODE_C,
    };
    for (SDL_Scancode sc : confirmKeys) {
        if ((int)sc < num && keys[sc]) return true;
    }
    for (int btn = 0; btn < PAD_BUTTONS; btn++) {
        const char* bn = padButtonName(btn);
        if (bn == nullptr || (strcmp(bn, "cross") != 0 && strcmp(bn, "circle") != 0)) continue;
        for (int slot = 0; slot < PAD_KEYS; slot++) {
            SDL_Scancode sc = padKey(btn, slot);
            if (sc != SDL_SCANCODE_UNKNOWN && (int)sc < num && keys[sc]) return true;
        }
    }
    return false;
}

ImVec2 statesModalButtonSize(float u) {
#ifdef __ANDROID__
    float dpScale = 1.0f;
    if (window() != nullptr) {
        float s = SDL_GetWindowDisplayScale(window());
        if (s > 0.5f) dpScale = s;
    }
    return ImVec2(-FLT_MIN, fmaxf(44.0f * dpScale, 28.0f * u));
#else
    (void)u;
    return ImVec2(0, 0);
#endif
}

#ifdef XG_UI_SEARCH_TEST
struct {
    bool active = false;
    StatePrompt prompt{};
    int* decidedCount = nullptr;
    int* decidedAccept = nullptr;
    int* decidedAlways = nullptr;
} searchTestPrompt;

void searchTestSetStatePrompt(const StatePrompt* prompt, int* decidedCount, int* decidedAccept, int* decidedAlways) {
    if (prompt != nullptr) {
        searchTestPrompt.active = true;
        searchTestPrompt.prompt = *prompt;
        searchTestPrompt.decidedCount = decidedCount;
        searchTestPrompt.decidedAccept = decidedAccept;
        searchTestPrompt.decidedAlways = decidedAlways;
    } else {
        searchTestPrompt = {};
    }
}
#endif

void statePromptOpened() {
    statesPromptUi.focusWindow = true;
    statesPromptUi.focusFirst = true;
    statesPromptUi.openedMs = SDL_GetTicks();
    statesPromptUi.keyConfirmQuiet = statesAnyConfirmKeyDown();
    statesPromptUi.thumbUploaded = false;
    statesPromptUi.thumbW = 0;
    statesPromptUi.thumbH = 0;
}

bool drawStatePrompt() {
    StatePrompt prompt{};
#ifdef XG_UI_SEARCH_TEST
    auto decide = [&](int accept, int always) {
        if (searchTestPrompt.active) {
            if (searchTestPrompt.decidedCount != nullptr) (*searchTestPrompt.decidedCount)++;
            if (searchTestPrompt.decidedAccept != nullptr) *searchTestPrompt.decidedAccept = accept;
            if (searchTestPrompt.decidedAlways != nullptr) *searchTestPrompt.decidedAlways = always;
            searchTestPrompt.active = false;
            return;
        }
        if (XG_STATE_HAVE(statePromptDecide)) statePromptDecide(accept, always);
    };
    if (searchTestPrompt.active) {
        prompt = searchTestPrompt.prompt;
    } else
#else
    auto decide = [&](int accept, int always) {
        if (XG_STATE_HAVE(statePromptDecide)) statePromptDecide(accept, always);
    };
#endif
    if (!XG_STATE_HAVE(statePromptPending) || !statePromptPending(&prompt)) {
        return true;
    }
    if (statesPromptUi.keyConfirmQuiet) {
        statesPromptUi.keyConfirmQuiet = statesAnyConfirmKeyDown();
    }
    const bool debounce = (SDL_GetTicks() - statesPromptUi.openedMs) < 300ull || statesPromptUi.keyConfirmQuiet;
    if (!statesPromptUi.thumbUploaded) {
        statesUploadPromptThumb(prompt);
        statesPromptUi.thumbUploaded = true;
    }
    if (statesPromptUi.focusWindow) {
        ImGui::SetNextWindowFocus();
        statesPromptUi.focusWindow = false;
    }
    float u = scale();
    bool done = false;
    nextModal();
    ImGui::Begin("##state-prompt", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    modalStyleEnd();
    skin::frameWindow(true);

    const bool cancelPressed =
        ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    const ImVec2 btnSize = statesModalButtonSize(u);

    if (prompt.kind == STATE_PROMPT_DAMAGED) {
        textLines("This save state is damaged or was changed after it was saved, and cannot be loaded.");
        ImGui::Spacing();
        if (ImGui::Button(tr("Back"), btnSize) || cancelPressed) {
            sfx::play(sfx::BACK);
            decide(0, 0);
            done = true;
        }
        ImGui::SetItemDefaultFocus();
        if (statesPromptUi.focusFirst) {
            ImGui::SetKeyboardFocusHere(-1);
            statesPromptUi.focusFirst = false;
        }
    } else if (prompt.kind == STATE_PROMPT_OTHER_ENGINE) {
        char body[300];
        const char* eng = tr(engineTitle(prompt.targetEngine));
        snprintf(body, sizeof body,
                 tr("This save state was made with the %s engine. Switch to the %s engine, restart, and load it?"), eng,
                 eng);
        textLines(body);
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
        textLines("Restarting clears the undo state: Shift+F8 cannot undo this load.");
        ImGui::PopStyleColor();
        ImGui::Spacing();
        if (ImGui::Button(tr("Cancel"), btnSize) || cancelPressed) {
            sfx::play(sfx::BACK);
            decide(0, 0);
            done = true;
        }
        ImGui::SetItemDefaultFocus();
        if (statesPromptUi.focusFirst) {
            ImGui::SetKeyboardFocusHere(-1);
            statesPromptUi.focusFirst = false;
        }
#ifdef __ANDROID__
        ImGui::Dummy(ImVec2(0, 8 * u));
#else
        ImGui::SameLine();
#endif
        ImGui::BeginDisabled(debounce);
        if (!done && ImGui::Button(tr("Restart and load"), btnSize)) {
            sfx::play(sfx::CHOOSE);
            decide(1, 0);
            done = true;
        }
        ImGui::EndDisabled();
    } else {
        const bool isSigned = prompt.kind == STATE_PROMPT_SIGNED;
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
        textLines(isSigned ? "Save state from another device" : "Unsigned save state");
        ImGui::PopStyleColor();
        ImGui::Spacing();

        // Thumbnail (<= 160x120) beside strictly numeric-derived place and play time.
        float tw = 64 * u, th = 48 * u;
        ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (statesPromptUi.thumbTex != nullptr && statesPromptUi.thumbW > 0 && statesPromptUi.thumbH > 0) {
            ImTextureRef ref;
            ref._TexData = statesPromptUi.thumbTex;
            ImVec2 uv1((float)statesPromptUi.thumbW / (float)STATE_THUMB_W,
                       (float)statesPromptUi.thumbH / (float)STATE_THUMB_H);
            dl->AddImage(ref, at, ImVec2(at.x + tw, at.y + th), ImVec2(0, 0), uv1, IM_COL32_WHITE);
        } else {
            dl->AddRectFilled(at, ImVec2(at.x + tw, at.y + th), IM_COL32(0, 0, 0, 96));
        }
        ImGui::Dummy(ImVec2(tw, th));
        ImGui::SameLine(0, 8 * u);
        ImGui::BeginGroup();
        std::string placeStr = placeOfState(prompt.mode, prompt.room, placeSafeLabel(prompt.safePlace).c_str());
        char timeBuf[32];
        if (prompt.playTime < 36000000u) {
            snprintf(timeBuf, sizeof timeBuf, "%u:%02u:%02u", prompt.playTime / 3600u, (prompt.playTime / 60u) % 60u,
                     prompt.playTime % 60u);
        } else {
            snprintf(timeBuf, sizeof timeBuf, "%s", tr("unknown"));
        }
        char meta[192];
        snprintf(meta, sizeof meta, tr("%s - Play time %s"), placeStr.c_str(), timeBuf);
        textLines(meta);
        ImGui::EndGroup();
        ImGui::Spacing();

        char body[320];
        if (isSigned) {
            const char* kind = statesDeviceKindName(prompt.deviceKind);
            if (prompt.appVersion[0] != '\0') {
                snprintf(body, sizeof body,
                         tr("This save state is from another device (reported as %s, version %s)."), kind,
                         prompt.appVersion);
            } else {
                snprintf(body, sizeof body,
                         tr("This save state is from another device (reported as %s, unknown version)."), kind);
            }
        } else {
            snprintf(body, sizeof body, "%s",
                     tr("This could be an older save from this device. Its origin cannot be verified. "
                        "You can remember this save until it changes."));
        }
        textLines(body);
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
#ifdef __ANDROID__
        textLines(isSigned
                      ? "Load it only if it is yours or from someone you trust. A crafted save state can crash the "
                        "game or harm your data."
                      : "Load it only if you made it yourself or got it from someone you trust. A crafted save state "
                        "can crash the game or harm your data.");
#else
        textLines(isSigned
                      ? "Load it only if it is yours or from someone you trust. A crafted save state can crash the "
                        "game or harm your computer."
                      : "Load it only if you made it yourself or got it from someone you trust. A crafted save state "
                        "can crash the game or harm your computer.");
#endif
        ImGui::PopStyleColor();
        if (isSigned) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
            textLines("You can remove accepted devices later in F1 > Save states > Accepted devices.");
            ImGui::PopStyleColor();
        }
        ImGui::Spacing();

        if (ImGui::Button(tr("Do not load"), btnSize) || cancelPressed) {
            sfx::play(sfx::BACK);
            decide(0, 0);
            done = true;
        }
        ImGui::SetItemDefaultFocus();
        if (statesPromptUi.focusFirst) {
            ImGui::SetKeyboardFocusHere(-1);
            statesPromptUi.focusFirst = false;
        }
#ifdef __ANDROID__
        ImGui::Dummy(ImVec2(0, 8 * u));
#else
        ImGui::SameLine();
#endif
        ImGui::BeginDisabled(debounce);
        if (!done && ImGui::Button(tr("Load once"), btnSize)) {
            sfx::play(sfx::CHOOSE);
            decide(1, 0);
            done = true;
        }
#ifdef __ANDROID__
        ImGui::Dummy(ImVec2(0, 8 * u));
#else
        ImGui::SameLine();
#endif
        if (!done && ImGui::Button(isSigned ? tr("Always accept this device") : tr("Load and remember"), btnSize)) {
            sfx::play(sfx::CHOOSE);
            decide(1, 1);
            done = true;
        }
        ImGui::EndDisabled();
    }

    ImGui::End();
    return done;
}

void statesOpened() {
    S.ask = StateDeletePrompt::None;
    S.askSlot = 0;
    S.actions = false;
    S.message[0] = '\0';
    S.messageError = false;
    S.serial = -1; // the slots are read again: ImGui's frame count may not have moved since the menu closed
    S.listed = 1;
    S.devicesLoaded = false;
    // ImGui keeps a popup open while the menu is closed; not drawn over the commands, it would block them.
    // (The question before the setup too: sections.cpp setupAgainRow.)
    const auto& popups = GImGui->OpenPopupStack;
    for (int i = 0; i < popups.Size; i++) {
        const ImGuiWindow* box = popups[i].Window;
        if (box != nullptr && (strcmp(box->Name, "##stateslot") == 0 || strcmp(box->Name, "##stateask") == 0 ||
                               strcmp(box->Name, "##setup-question") == 0)) {
            ImGui::ClosePopupToLevel(i, true);
            break;
        }
    }
}

bool statesPreview(std::vector<PreviewLine>& lines) {
    if (!stateLoadAvailable(nullptr)) {
        lines.clear();
        return true;
    }
    if (S.listedSerial != stateSerial()) S.listed = 1; // a state was written since
    S.listedSerial = stateSerial();
    // A file each: as many a frame as go into 2 ms, so the list never waits for the disk.
    const Uint64 start = SDL_GetTicksNS();
    while (S.listed <= STATE_SLOTS) {
        Slot& s = S.slot[S.listed];
        s.known = stateSlotInfo(S.listed++, &s.info) != 0;
        stateInfoFree(&s.info); // (its picture: the page reads it again when it opens)
        if (SDL_GetTicksNS() - start > 2000000) break;
    }
    if (S.listed <= STATE_SLOTS) return false;
    const bool none = newestSlot() == 0;
    std::vector<int> newest;
    for (int i = 1; i <= STATE_SLOTS; i++) {
        if (none || filled(i)) newest.push_back(i);
    }
    std::stable_sort(newest.begin(), newest.end(),
                     [](int a, int b) { return S.slot[a].info.savedAt > S.slot[b].info.savedAt; });
    lines.clear();
    for (int i : newest) {
        char slot[32];
        snprintf(slot, sizeof slot, tr("Slot %d"), i);
        if (none) {
            lines.push_back({slot, tr("Empty")});
        } else {
            lines.push_back({slot, statesPlace(S.slot[i].info)});
        }
    }
    return true;
}

void statesSection() {
    opt::group("Save states");
    const char* why = nullptr;
    if (!stateLoadAvailable(&why)) {
        if (opt::row("Save states")) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
            wrappedText("%s", tr(why));
            ImGui::PopStyleColor();
        }
        return;
    }
    const bool canSave = stateAvailable(nullptr) != 0;
    int frame = ImGui::GetFrameCount();
    // (Not for the Search page's index: it needs no slot, and Search opens without waiting for their files.)
    if (!opt::previewing() && !opt::indexing()) {
        statesPollSharing();
        if ((frame != S.lastFrame && frame != S.lastFrame + 1) || S.serial != stateSerial()) {
            readSlots(); // opened again, or a state was written meanwhile
        }
        if (!S.devicesLoaded) {
            statesLoadDevices();
        }
    }
    const bool exportBusy = stateSlotExportStatus(nullptr, 0, nullptr) != 0;
#ifndef __ANDROID__
    const bool dialogBusy = statesDialogBusy();
#else
    const bool dialogBusy = false;
#endif
    if (enteredSection() && !opt::indexing() && !opt::filtering()) {
        // The page just opened: the cursor on the selected slot, not on the page's first control
        // (this frame's request and the next's, after the pane's own).
        S.focus = 2;
        S.cursor = 0;
    }
    if (!opt::indexing()) S.lastFrame = frame;
    StateSlotActions slotActions(stateSelectedSlot());
    int newest = newestSlot();
    char label[96], date[32];

    const bool pad = (!opt::indexing() || opt::reading()) && menuUsesPad();
    const bool padBtns = stateButtonsOn() != 0;
    const char* const saveStateIntro =
        N_("A save state saves the game at any moment; loading it goes right back there.");
    const char* const newSaveHint =
        N_("F7 saves to the selected slot and F8 loads it; F9 and Shift+F9 choose the slot. Shift+F7 undoes the "
           "last save over a slot, Shift+F8 the last load.");
    if (canSave && opt::row("New save", nullptr, 0, newSaveHint)) {
        const NewStateSave newSave(STATE_SLOTS, filled, [](int slot) { return S.slot[slot].info.savedAt; });
        const int next = newSave.destination();
        snprintf(label, sizeof label, tr("Save to slot %d"), next);
        if (opt::actionRow({{label}}) == 0) {
            sfx::play(sfx::CHOOSE);
            newSave.activate(stateSelectSlot, stateRequestSave);
            closeMenu(); // taken as the game goes on: the picture under the menu
        }
        hint(saveStateIntro);
        if (filled(next)) {
            hint("Every slot is full: this saves over the oldest state, in slot %d. Undo the last save brings that "
                 "one back.", next);
        } else {
            hint("Saves to the first empty slot, slot %d, and makes it the selected slot.", next);
        }
        if (pad) {
            hint(padBtns ? N_("Select+R1 saves to the selected slot and Select+L1 loads it.")
                         : N_("Turn on Save state buttons to save to the selected slot with Select+R1 and load it "
                              "with Select+L1."));
        } else {
            hint(newSaveHint);
        }
    }

    if (opt::plain()) {
        // The slots: five to a row, as wide as the pane allows up to the game's picture at 64 x 48.
        float u = scale(), gap = 6 * u, left = ImGui::GetStyle().CellPadding.x; // (under the rows' labels)
        float room = ImGui::GetContentRegionAvail().x - left - gap * (GRID_COLUMNS - 1);
        float w = floorf(fminf(64 * u, room / GRID_COLUMNS));
        float h = floorf(w * 3 / 4);
        StateSlotPreview preview(S.cursor);
        for (int i = 1; i <= STATE_SLOTS; i++) {
            int column = (i - 1) % GRID_COLUMNS;
            if (column == 0) {
                markBlock();
                // The description: the slot the cursor is on in this row (as it was last frame).
                int row = (i - 1) / GRID_COLUMNS;
                int shown = preview.shownInRow(row, GRID_COLUMNS);
                hint("%s", details(shown, shown == newest).c_str());
                hint(canSave ? saveStateIntro : N_("Loading leaves the Debug menu and cannot be undone."));
                if (canSave) hint(pad ? (padBtns
                                ? N_("Choose a slot to load it, save to it or delete it. The framed slot is the "
                                     "selected one, which Select+R1 saves to and Select+L1 loads; the gold corner "
                                     "marks the newest state.")
                                : N_("Choose a slot to load it, save to it or delete it. The framed slot is the "
                                     "selected one (turn on Save state buttons to save with Select+R1 and load with "
                                     "Select+L1); the gold corner marks the newest state."))
                         : N_("Choose a slot to load it, save to it or delete it. The framed slot is the selected "
                              "one, which F7 saves to and F8 loads; the gold corner marks the newest state."));
                // Portable slots (a build with a state schema, system/stateportable.h): others convert them.
                // A state is the game's memory: only this installation's own load as they are (savestate.c,
                // its key); every other is converted or refused (xg-89ft.5, xg-89ft.7). Where the image moves
                // at every start (stateAddressesMove, xg-89ft.12), only those of this run.
                const bool moves = stateAddressesMove() != 0;
                if (canSave && stateSlotsPortable() && !opt::indexing()) {
                    hint("Converted states may resume earlier. Loading leaves memory cards intact. Use cards for long-term saves.");
                } else if (canSave) hint(stateSlotsPortable()
                         ? (moves ? N_("Loading never changes the memory cards: saves made since stay on them, and "
                                       "the game reads the cards again. A slot saves at once, anywhere. A state saved "
                                       "since the game was started loads exactly as it was. One saved before that, or "
                                       "anywhere else (another computer, another version, a download), is converted "
                                       "and resumes from the last point it can, a little earlier (in a movie or a long "
                                       "scene: from before it), or is refused if it cannot be converted: a state is "
                                       "as trusted as a program. A slot that cannot be loaded says why. Keep "
                                       "long-term progress on memory cards.")
                                  : N_("Loading never changes the memory cards: saves made since stay on them, and "
                                       "the game reads the cards again. A slot saves at once, anywhere. A state this "
                                       "installation saved loads exactly as it was. One from anywhere else (another "
                                       "computer, another version, a download) is converted and resumes from the last "
                                       "point it can, a little earlier (in a movie or a long scene: from before it), "
                                       "or is refused if it cannot be converted: a state is as trusted as a program. "
                                       "A slot that cannot be loaded says why. Keep long-term progress on memory "
                                       "cards."))
                         : (moves ? N_("Loading never changes the memory cards: saves made since stay on them, and "
                                       "the game reads the cards again. States load only until the game is closed: "
                                       "after that they are refused, and so is a state from another computer or a "
                                       "download (a state is as trusted as a program). Keep long-term progress on "
                                       "memory cards.")
                                  : N_("Loading never changes the memory cards: saves made since stay on them, and "
                                       "the game reads the cards again. States load only in the installation and "
                                       "build of the port that saved them: after the port is updated or rebuilt, "
                                       "older states are refused, and so is a state from another computer or a "
                                       "download (a state is as trusted as a program). Keep long-term progress on "
                                       "memory cards.")));
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + left);
            } else {
                ImGui::SameLine(0, gap);
            }
            if (slotCell(i, i == slotActions.selected(), i == newest, w, h, preview)) {
                sfx::play(sfx::CHOOSE);
                slotActions.select(i, stateSelectSlot);
                S.message[0] = '\0';
                S.actions = true;
            }
        }
        S.cursor = preview.nextCursor();
        if (S.focus > 0) S.focus--;
        if (S.message[0] != '\0') {
            if (S.messageError) ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
            textLines(S.message);
            if (S.messageError) ImGui::PopStyleColor();
        }
    }

    const char* const importHint =
        N_("Copies a shared save state file (.xgs) into an empty slot without loading it. You will be asked before "
           "it is loaded.");
    if (opt::row("Import", nullptr, 0, importHint)) {
        if (opt::actionRow({{tr("Bring in a save state..."), exportBusy || dialogBusy}}) == 0) {
            sfx::play(sfx::CHOOSE);
            S.message[0] = '\0';
            S.messageError = false;
            statesStartImport();
        }
        hint(importHint);
    }

    const char* const lastLoadHint =
        N_("Loading a state keeps the game as it was just before; this goes back to it. Shift+F8.");
    if (canSave && opt::row("Last load", nullptr, 0, lastLoadHint)) {
        const Slot& undo = S.slot[STATE_UNDO];
        const UndoLastStateLoad lastLoad(undo.known, undo.info.exists != 0, undo.info.usable != 0);
        const bool canUndo = lastLoad.available();
        if (opt::actionRow({{tr("Undo the last load"), !canUndo}}) == 0) {
            sfx::play(sfx::CHOOSE);
            lastLoad.activate([] { stateRequestLoad(STATE_UNDO); });
            closeMenu();
        }
        if (canUndo) {
            stateDateText(undo.info.savedAt, date, sizeof date);
            hint(pad ? N_("Back to the game as it was when a state was last loaded (%s, %s).")
                     : N_("Back to the game as it was when a state was last loaded (%s, %s). Shift+F8."),
                 date, statesPlace(undo.info).c_str());
        } else if (pad) {
            hint("Loading a state keeps the game as it was just before; this goes back to it.");
        } else {
            hint(lastLoadHint);
        }
    }
    const char* const lastSaveHint =
        N_("A save over a slot keeps the state it replaces, until the next such save. This puts that "
           "state back in its slot. Shift+F7.");
    if (canSave && opt::row("Last save", nullptr, 0, lastSaveHint)) {
        const Slot& kept = S.slot[STATE_REPLACED];
        const UndoLastStateSave undo(S.replacedSlot, kept.known, kept.info.exists != 0);
        const bool canUndo = undo.available();
        if (opt::actionRow({{tr("Undo the last save"), !canUndo}}) == 0) {
            sfx::play(sfx::CHOOSE);
            int slot = undo.activate(stateUndoSave);
            if (slot > 0) {
                snprintf(S.message, sizeof S.message, tr("Slot %d is as it was before the last save over it."), slot);
            } else if (slot < 0) {
                snprintf(S.message, sizeof S.message, tr("Slot %d has its newer state again."), -slot);
            }
            readSlots();
        }
        if (canUndo) {
            stateDateText(kept.info.savedAt, date, sizeof date);
            hint(pad ? N_("Puts back the state that the last save over slot %d replaced (%s, %s). The same again "
                          "brings the newer state back.")
                     : N_("Puts back the state that the last save over slot %d replaced (%s, %s). The same again "
                          "brings the newer state back. Shift+F7."),
                 S.replacedSlot, date, statesPlace(kept.info).c_str());
        } else if (pad) {
            hint("A save over a slot keeps the state it replaces, until the next such save. This puts that "
                 "state back in its slot.");
        } else {
            hint(lastSaveHint);
        }
    }
    opt::specRow("state_buttons");
#if defined(__ANDROID__) || defined(XG_UI_SEARCH_TEST) // (the page's test has the row everywhere)
    // An update keeps the earlier versions' states, and this version converts them. The few that only the
    // version that made them loads are deleted here on request (system/android.c says so once after the update).
#ifdef __ANDROID__
    if ((S.others > 0 || opt::indexing()) && opt::row("Other versions' states")) { // (the index reads no slot)
#else
    if (S.others > 0 && opt::row("Other versions' states")) {
#endif
        if (S.others == 1) snprintf(label, sizeof label, "%s", tr("Delete 1 that loads only there"));
        else snprintf(label, sizeof label, tr("Delete %d that load only there"), S.others);
        if (opt::actionRow({{label}}) == 0) {
            sfx::play(sfx::CHOOSE);
            S.ask = StateDeletePrompt::OtherVersions;
        }
        hint("These load only in the version that made them: they were saved during a movie, a prompt or a memory card "
             "access, or before states carried over to later versions. States of the other engine, or of a disc that "
             "is not there, are kept.");
    }
#endif

    RewindStats rs;
    rewindStats(&rs);
    rewindRows(rs);

    opt::group("Accepted devices");
    if (opt::row("This device")) {
        uint8_t ownPk[STATE_PK_SIZE];
        if (stateDevicePublicKey(ownPk)) {
            char idHex[9];
            stateDeviceIdHex(ownPk, idHex);
            char devLine[160];
            snprintf(devLine, sizeof devLine, tr("This device: %s - ID %s"),
                     statesDeviceKindName(stateDeviceKind()), idHex);
            textLines(devLine);
        } else {
            textLines("This device does not have a persistent sharing key in this run.");
        }
        hint("Share save states from a slot's menu. Other devices show this device's kind and version when they ask "
             "whether to accept it.");
    }
    if (opt::row("Accepted devices")) {
        if (S.devicesCorrupt) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
            textLines("The accepted devices list could not be verified and has been cleared for safety.");
            ImGui::PopStyleColor();
        }
        if (S.deviceCount == 0) {
            textLines("No other devices accepted yet.");
        } else {
            for (int i = 0; i < S.deviceCount; i++) {
                const StateDeviceEntry& e = S.devices[i];
                char idHex[9], devRow[256];
                stateDeviceIdHex(e.pk, idHex);
                if (e.version[0] != '\0') {
                    snprintf(devRow, sizeof devRow, tr("%s - version %s - accepted %s - ID %s"),
                             statesDeviceKindName(e.kind), e.version, e.acceptedAt, idHex);
                } else {
                    snprintf(devRow, sizeof devRow, tr("%s - accepted %s - ID %s"), statesDeviceKindName(e.kind),
                             e.acceptedAt, idHex);
                }
                ImGui::PushID(i);
                ImGui::TextUnformatted(devRow);
                ImGui::SameLine();
                if (ImGui::Button(tr("Remove"))) {
                    sfx::play(sfx::CHOOSE);
                    stateDevicesRemove(e.pk);
                    stateSlotsInvalidateTrust();
                    S.devicesLoaded = false;
                    readSlots();
                }
                ImGui::PopID();
            }
        }
        hint("Devices you chose Always accept this device for load without asking again. Removing a device makes its "
             "save states ask before loading next time.");
    }

    if (opt::rowsOnly()) return;
    opt::plain(); // (the table closed: the popups outside it)
    // The chosen slot's box: what to do with it. A save over a state asks nothing: the state it
    // replaces is kept (Undo the last save).
    if (S.actions) {
        ImGui::OpenPopup("##stateslot");
        S.actions = false;
    }
    const int selected = slotActions.selected();
    if (beginModal("##stateslot")) {
        const Slot& cur = S.slot[selected];
        const auto availability = slotActions.availability([](int slot) {
            return StateSlotAvailability{filled(slot),
                                         S.slot[slot].info.usable != 0 || S.slot[slot].info.canSwitchEngine != 0};
        });
        auto activate = [&](StateSlotAction action) {
            return slotActions.activate(action, availability, S.ask, S.askSlot, stateRequestLoad, stateRequestSave);
        };
        float u = scale();
        const float w = 64 * u, h = 48 * u;
        ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, h));
        ImGui::SameLine(0, 8 * u);
        ImGui::BeginGroup();
        textLines(details(selected, selected == newest).c_str());
        ImGui::EndGroup();
        // With large text a long place name can make the box higher than the screen, and it opens scrolled to its
        // buttons: the picture stays in view, beside the words that show.
        const float foot = std::max(at.y + h, ImGui::GetItemRectMax().y);
        at.y = std::min(at.y + ImGui::GetScrollY(), foot - h);
        picture(cur, at, w, h);
        bool loads = availability.allows(StateSlotAction::Load);
        const bool canShare = filled(selected) && cur.info.canShare != 0 && !exportBusy && !dialogBusy;
        const int pick = dialogButtons({{tr("Load"), !loads, loads},
                                        {tr("Save"), !canSave, canSave && !loads},
                                        {tr("Delete"), !availability.allows(StateSlotAction::Delete)},
                                        {tr("Back"), false, !loads && !canSave}});
#ifdef __ANDROID__
        const int sharePick = dialogButtons({{tr("Share"), !canShare}, {tr("Save as file"), !canShare}});
#else
        const int sharePick = dialogButtons({{tr("Share save state..."), !canShare}});
#endif
        if (pick == 0) {
            sfx::play(sfx::CHOOSE);
            activate(StateSlotAction::Load);
            closeMenu();
            ImGui::CloseCurrentPopup();
        } else if (pick == 1 && canSave) {
            sfx::play(sfx::CHOOSE);
            activate(StateSlotAction::Save);
            closeMenu(); // taken as the game goes on: the picture under the menu
            ImGui::CloseCurrentPopup();
        } else if (pick == 2 && activate(StateSlotAction::Delete)) {
            sfx::play(sfx::CHOOSE);
            ImGui::CloseCurrentPopup();
        } else if (pick == 3 || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                   ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            sfx::play(sfx::BACK);
            ImGui::CloseCurrentPopup();
#ifdef __ANDROID__
        } else if (sharePick == 0 && canShare) {
            sfx::play(sfx::CHOOSE);
            statesStartExport(selected, 1);
            ImGui::CloseCurrentPopup();
        } else if (sharePick == 1 && canShare) {
            sfx::play(sfx::CHOOSE);
            statesStartExport(selected, 2);
            ImGui::CloseCurrentPopup();
#else
        } else if (sharePick == 0 && canShare) {
            sfx::play(sfx::CHOOSE);
            statesStartExport(selected, 0);
            ImGui::CloseCurrentPopup();
#endif
        }
        if (filled(selected) && !cur.info.canShare) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
            if (cur.info.signStatus == STATE_SIGN_INVALID) {
                textLines("This save state is damaged or was changed after it was saved, and cannot be loaded.");
            } else if (!cur.info.ownMac && cur.info.signStatus == STATE_SIGN_VALID) {
                textLines("This save state was saved on another device without sharing it. Share it from that device "
                          "instead.");
            } else if (!cur.info.ownMac) {
                textLines("Unsigned save states cannot be shared.");
            } else {
                textLines("This save state was made by an older version and cannot be shared.");
            }
            ImGui::PopStyleColor();
        }
        ImGui::EndPopup();
    } else if (S.ask != StateDeletePrompt::None) {
        ImGui::OpenPopup("##stateask");
    }
    if (beginModal("##stateask")) {
        textLines(deleteQuestion(S.ask, S.askSlot, tr).c_str());
        auto deleteSlot = [](int slot) {
            S.message[0] = '\0';
            deleteConfirmedSlot(slot, stateDeleteSlot, readSlots, [](int deletedSlot) {
                snprintf(S.message, sizeof S.message, tr("Slot %d deleted."), deletedSlot);
            });
        };
        const int pick = dialogButtons({{tr("Yes")}, {tr("No")}});
        if (pick == 0) {
            sfx::play(sfx::CHOOSE);
            if (S.ask == StateDeletePrompt::OtherVersions) {
                const int gone = stateDeleteOtherVersions();
                if (gone == 1) snprintf(S.message, sizeof S.message, "%s", tr("One state deleted."));
                else snprintf(S.message, sizeof S.message, tr("%d states deleted."), gone);
                readSlots();
                S.ask = StateDeletePrompt::None;
            } else {
                slotActions.resolveDelete(true, S.ask, S.askSlot, deleteSlot);
            }
            ImGui::CloseCurrentPopup();
        } else if (pick == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                   ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            sfx::play(sfx::BACK);
            if (S.ask == StateDeletePrompt::OtherVersions) {
                S.ask = StateDeletePrompt::None;
            } else {
                slotActions.resolveDelete(false, S.ask, S.askSlot, deleteSlot);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace menu
