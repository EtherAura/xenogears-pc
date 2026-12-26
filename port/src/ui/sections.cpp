// The settings menu's sections (menu.h): each control reads the setting it
// shows from its module, and a change goes through that module, which
// writes settings.ini at once and applies it where it can.

// gamedata_noticetest.c includes just the disc text below.
#ifdef __cplusplus
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
extern "C" int pcFreeCameraEnabled(void); /* port/src/system/freecam.c */
extern "C" void pcFreeCameraSet(int on);
extern "C" int pcFreeCameraWallTransparency(void);
extern "C" void pcFreeCameraSetWallTransparency(int on);
extern "C" int pcFirstPersonEnabled(void);
extern "C" void pcFirstPersonSet(int on);
extern "C" int pcFirstPersonNavigation(void);
extern "C" void pcFirstPersonNavigationSet(int on);

#include <SDL3/SDL.h>
#include <algorithm>
#include <map>
#include <math.h>
#include <string>
#include <vector>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "wrapped.h"
#include "imgui_internal.h" // FocusItem: the browser's cursor on its first entry
#include "browse_path.h"
#include "diagnostics.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"
#include "l10n.h"
#include "ui_buildinfo.h"

// port/src/ui/diagnostics.cpp's (diagnostics.h): weak, so the menu links
// while it is not in the build (sections.cpp calls each only when linked).
void diagnosticsPerfRows() __attribute__((weak));
void diagnosticsPacksPage() __attribute__((weak));

extern "C" {
#include "card/card.h"
#include "cd/cd.h"
#include "cd/verify.h"
#include "cd/setup.h"
#include "cd/regional.h"
#include "gpu/gpu.h"
#include "gpu/interpolation.h"
#include "gpu/portrait_pack.h"
#include "pc_wide.h"
#include "spu/output.h"
#include "system/engine.h"
#include "system/env.h"
#include "system/gamedata.h"
#include "system/perfectworks.h"
#include "system/perfectworks_internal.h"
#include "system/pad.h"
#include "system/release.h"
#include "system/settings.h"
#include "system/system.h"
#include "system/gameplay.h"
#include "system/gametext.h"
#include "system/hw.h"
#include "system/speedup.h"
#include "system/ps1time.h"
#include "system/battlespeed.h"
#include "system/fieldspeed.h"
#include "system/backlog.h"
#include "system/mouse.h"
#include "system/rumble.h"
#include "system/android.h"
#include "system/backup.h"
#include "system/touch.h"
}

#define CAPTURE_TIMEOUT_NS 8000000000ull // a capture gives up after 8 s

namespace menu {
#endif

// The edition names the disc. Other discs can carry any of the same features.
typedef struct {
    const char* title;
    const char* current;
    const char* hint;
    const char* online;
    const char* parts[PWP_PARTS];
    int count;
} DiscMenuText;

static DiscMenuText discMenuText(void) {
    const PortDataReport* disc = portDataReport();
    DiscMenuText text = {};
    if (!disc->changes) return text;

    text.title = disc->mod[0] ? N_("Modified disc: %s.") : N_("Modified disc.");
    if (!disc->modPlays) {
        text.online = N_("Your disc is modified: if its mod changes the game, the other player needs the same disc "
                         "image.");
    } else if (disc->mod[0]) {
        text.online = N_("Your disc is %s: the other player needs the same disc image.");
    } else {
        text.online = N_("Your disc is modified. The other player needs the same disc image.");
    }

    text.count = perfectWorksPartNames(disc->perfectWorks, text.parts);
    if (text.count) {
        text.hint = disc->perfectWorks
            ? N_("Plays this Perfect Works Build disc as Perfect Works, its features as the port's own code. On "
                 "this disc: %s. Off: the disc's data on the original game's rules.")
            : N_("Enables the features detected on this disc (%s) using the port's own code. Off keeps the disc's "
                 "data and uses the original game's rules.");
    }
    if ((disc->perfectWorks || text.count) && perfectWorksSetting()) {
        text.current = disc->perfectWorks
            ? N_("It plays as Perfect Works: its data, and its features as the port's own code.")
            : N_("The port uses the disc's data and implements the detected features (%s) in its own code. "
                 "It does not run the disc's modified program code.");
    } else {
        int code = 0;
        for (int i = 0; i < disc->changes; i++) code |= disc->change[i].code != 0 || disc->change[i].grown != 0;
        text.current = code
            ? N_("Its data plays as the mod made it; its changes to the game's program code do not apply here.")
            : N_("Its changes are data and play as the mod made them.");
    }
    return text;
}

#ifdef __cplusplus
const char* onlineDiscText() {
    return discMenuText().online;
}

namespace {

std::string discParts(const DiscMenuText& text) {
    std::string parts;
    for (int i = 0; i < text.count; i++) {
        if (i) parts += ", ";
        parts += tr(text.parts[i]);
    }
    return parts;
}

// ---- layout helpers ---------------------------------------------------------------------

// A setting's row (options.h): the label on the left, the control after
// (sizes in the game's pixels: menu.h scale()); where the pane is narrow (a
// small window), each label is a line of its own above its controls. False
// when the row is not shown (a collapsed group, the Search page's filter):
// its controls are skipped. keys: the settings it shows (changed markers,
// reset, search); flags: opt::RESTART, opt::ENHANCED. A setting's row takes
// its label, badges, values and description from the options table instead
// (opt::specRow, opt::settingRow): row() here is for rows of no setting.
using opt::row;

// Compact width for a drop-down combo: wide enough for its longest choice plus
// padding and the arrow button, without stretching across the whole pane.
float comboWidth(const char* const* names, int count, const char* preview = nullptr) {
    float maxText = preview != nullptr ? ImGui::CalcTextSize(preview).x : 0.0f;
    for (int i = 0; i < count; i++) {
        float w = ImGui::CalcTextSize(tr(names[i])).x;
        if (w > maxText) maxText = w;
    }
    (void)maxText; // every drop-down the same width now (skin::beginCombo sets it)
    return skin::valueWidth();
}

float sliderWidth(float extraRight = 0.0f) {
    // As wide as the drop-downs, with what follows it (extraRight) inside that width.
    float w = skin::valueWidth() - extraRight;
    return w > 32.0f * scale() ? w : 32.0f * scale();
}

// A setting's choices: a drop-down (every setting's the same width), the chosen one shown at its
// right (options.h listChoice). A setting the table knows takes its names from there
// (opt::specRow, opt::valueChoice, opt::namesOf): these are for the rows of no setting.
using opt::listChoice;
int choice(const char* id, const char* const* names, int count, int value) {
    return listChoice(id, names, count, value);
}

// The next button on this line if it fits, else on the next.
void sameLineFor(const char* label, float extra = 0) {
    float w = ImGui::CalcTextSize(tr(label), NULL, true).x + ImGui::GetStyle().FramePadding.x * 2 + extra;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < w) {
        ImGui::NewLine();
    }
}

// Buttons that are one choice (N_() labels): true when they all fit side by side on the line
// left; else each goes on a line of its own (no row of two with the third alone below it).
bool buttonsFitOneRow(std::initializer_list<const char*> labels) {
    const ImGuiStyle& style = ImGui::GetStyle();
    float w = 0;
    for (const char* label : labels) {
        w += ImGui::CalcTextSize(tr(label), NULL, true).x + style.FramePadding.x * 2 + style.ItemSpacing.x;
    }
    return w - style.ItemSpacing.x <= ImGui::GetContentRegionAvail().x;
}

// A wrapped line in the game's gold.
void warning(const char* fmt, ...) IM_FMTARGS(1);
void warning(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
    ImGui::TextWrappedV(tr(fmt), ap);
    ImGui::PopStyleColor();
    va_end(ap);
}

// A popup in the game's window, placed and opened as the game's message box
// (menu.h nextModal); its text wraps in it (the width is set).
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

// A table's header row as plain text: TableHeadersRow's cells take the
// cursor (they sort), which only gets in the way here.
void headers(const char* const* names, int count) {
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, ROW * scale());
    for (int i = 0; i < count; i++) {
        ImGui::TableSetColumnIndex(i);
        ImGui::TextDisabled("%s", tr(names[i]));
    }
}

// A line saying how an action went: green, or red for a failure.
struct Message {
    char text[1200];
    bool error;
    void set(bool failed, const char* fmt, ...) IM_FMTARGS(3) {
        va_list ap;
        va_start(ap, fmt);
        char log[sizeof(text)];
        va_list again;
        va_copy(again, ap);
        vsnprintf(log, sizeof(log), fmt, again); // the log in English (scripts read it)
        va_end(again);
        vsnprintf(text, sizeof(text), tr(fmt), ap); // the screen in the menu's language
        va_end(ap);
        error = failed;
        fprintf(stderr, "ui: %s\n", log);
        if (failed) {
            sfx::play(sfx::BUZZ); // the game's sound for a choice it refuses
        }
    }
    void draw() const {
        if (text[0] != '\0') {
            ImGui::PushStyleColor(ImGuiCol_Text, error ? skin::textError : skin::textGood);
            wrappedText("%s", text);
            ImGui::PopStyleColor();
        }
    }
};

// A path as the menu shows it: on Android a disc the activity opened by its name, not its
// descriptor's /proc/self/fd/N.
const char* shownPath(const char* path) {
#ifdef __ANDROID__
    return androidPathName(path);
#else
    return path;
#endif
}

void pathText(const char* path, const char* none) {
    path = shownPath(path);
    if (path != NULL && path[0] != '\0') {
        wrappedText("%s", path);
    } else {
        ImGui::TextDisabled("%s", tr(none));
    }
}

// ---- file dialogs (SDL3): their answer may come on another thread ---------------------------

struct Dialog {
    SDL_Mutex* lock;
    bool pending;
    int tag; // the one pending picker
    struct Answer { char path[1024]; };
    std::map<int, Answer> ready; // a row can be hidden by Search when its answer arrives
    int failedTag;               // the picker whose desktop dialog failed last,
    std::string failure;         // and SDL's reason ("": none since the last picker started)
};
Dialog dialog;

bool beginDialog(int tag) {
    // Only the menu starts a picker, before SDL can call back. The lock then stays put.
    if (dialog.lock == nullptr) {
        dialog.lock = SDL_CreateMutex();
        if (dialog.lock == nullptr) return false;
    }
    SDL_LockMutex(dialog.lock);
    bool start = !dialog.pending && !dialog.ready.count(tag);
    if (start) {
        dialog.pending = true;
        dialog.tag = tag;
        dialog.failure.clear();
    }
    SDL_UnlockMutex(dialog.lock);
    return start;
}

// Include the terminator or refuse the whole path. A prefix can name a different file.
size_t dialogPathBytes(const char* path, size_t capacity) {
    const size_t length = strlen(path);
    if (length < capacity) return length + 1;
    fprintf(stderr, "ui: file dialog: path too long\n");
    return 0;
}

// Called with dialog.lock held. Cancellation or refusal releases the picker without queuing an answer.
void finishDialog(const char* path) {
    if (path != nullptr) {
        const size_t bytes = dialogPathBytes(path, sizeof(Dialog::Answer::path));
        if (bytes) memcpy(dialog.ready[dialog.tag].path, path, bytes);
    }
    dialog.pending = false;
}

void SDLCALL dialogDone(void* user, const char* const* list, int filter) {
    (void)user;
    (void)filter;
    std::string failure;
    if (list == nullptr) {
        failure = SDL_GetError(); // this thread's: the menu's thread cannot ask for it later
        fprintf(stderr, "ui: file dialog: %s\n", failure.c_str());
    }
    SDL_LockMutex(dialog.lock);
    if (list == nullptr) {
        dialog.failedTag = dialog.tag;
        dialog.failure = failure;
    }
    finishDialog(list ? list[0] : nullptr);
    SDL_UnlockMutex(dialog.lock);
}

// Why the desktop's dialog for `tag` failed, until a picker starts again; else "".
std::string dialogFailure(int tag) {
    std::string text;
    if (dialog.lock == nullptr) return text;
    SDL_LockMutex(dialog.lock);
    if (dialog.failedTag == tag) text = dialog.failure;
    SDL_UnlockMutex(dialog.lock);
    return text;
}

// The same as a red line at the row of `tag`, below its buttons (SDL's own words: not translated).
void dialogFailureLine(int tag) {
    const std::string text = dialogFailure(tag);
    if (text.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
    wrappedText("%s", text.c_str());
    ImGui::PopStyleColor();
}

// ---- the folder browser: the menu's own, so a controller can use it too -----------------

// A modal in the game's window listing a folder (its folders, then its files
// of the asked kinds), opened by Browse: choosing a folder goes into it,
// ".." up (on Windows up from a drive: the drives), choosing a file (file
// mode) or "Use this folder" (folder mode; above the list, so a keyboard or a
// controller reaches it from the list's first entry) hands the path over through
// `dialog` (browsed()), Cancel closes it. "System dialog..." opens the
// desktop's own file dialog instead (its answer comes the same way).
struct Browser {
    bool want, open, files, refocus;
    int tag;
    std::string dir;          // "" on Windows: the drives
    std::vector<std::string> folders, matches;
    std::vector<std::string> exts; // the files shown ("*": all), lower case
    const SDL_DialogFileFilter* filters;
    int filterCount;
    std::string error;
};
Browser browser;

bool separator(char c) {
    return c == '/' || c == '\\';
}

std::string joinDir(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    return separator(dir.back()) ? dir + name : dir + "/" + name;
}

SDL_EnumerationResult SDLCALL listedOne(void* user, const char* dirname, const char* fname) {
    Browser* b = (Browser*)user;
    if (fname[0] == '.') return SDL_ENUM_CONTINUE; // hidden ones
    std::string path = joinDir(dirname, fname);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        b->folders.push_back(fname);
    } else if (info.type == SDL_PATHTYPE_FILE) {
        const char* dot = strrchr(fname, '.');
        for (const std::string& e : b->exts) {
            if (e == "*" || (dot != nullptr && SDL_strcasecmp(dot + 1, e.c_str()) == 0)) {
                b->matches.push_back(fname);
                break;
            }
        }
    }
    return SDL_ENUM_CONTINUE;
}

void browserList(const std::string& dir) {
    browser.dir = dir;
    browser.folders.clear();
    browser.matches.clear();
    browser.error.clear();
    browser.refocus = true;
#ifdef _WIN32
    if (dir.empty()) {
        for (char d = 'A'; d <= 'Z'; d++) {
            char root[4] = {d, ':', '\\', 0};
            SDL_PathInfo info;
            if (SDL_GetPathInfo(root, &info)) browser.folders.push_back(root);
        }
        return;
    }
#endif
    if (!SDL_EnumerateDirectory(dir.c_str(), listedOne, &browser)) {
        browser.error = SDL_GetError();
    }
    auto byName = [](const std::string& a, const std::string& b) { return SDL_strcasecmp(a.c_str(), b.c_str()) < 0; };
    std::sort(browser.folders.begin(), browser.folders.end(), byName);
    std::sort(browser.matches.begin(), browser.matches.end(), byName);
}

// The folder above `dir` ("" for the drives on Windows; "/" stays).
std::string parentDir(std::string dir) {
    while (dir.size() > 1 && separator(dir.back())) dir.pop_back();
#ifdef _WIN32
    if (dir.size() <= 2 && dir.size() >= 1 && (dir.size() < 2 || dir[1] == ':')) return "";
#endif
    size_t cut = dir.find_last_of("/\\");
    if (cut == std::string::npos) return dir;
    if (cut == 0) return "/";
#ifdef _WIN32
    if (cut == 2 && dir[1] == ':') return dir.substr(0, 3);
#endif
    return dir.substr(0, cut);
}

// A field's text as the whole path it names, so that ".." leads up to the root; as it is where
// cdSetupPath refuses it.
std::string wholePath(const char* text) {
#ifdef _WIN32
    if (text[0] == '/' && separator(text[1])) return withoutDotParts(text); // cdSetupPath knows \\server only
#endif
    char whole[4096];
    return cdSetupPath(text, whole, sizeof whole) ? withoutDotParts(whole) : text;
}

// Where to start: the field's folder (or the field, a folder), else home.
std::string startDir(const char* start) {
    SDL_PathInfo info;
    if (start != nullptr && start[0] != '\0') {
        std::string p = wholePath(start);
        for (int up = 0; up < 8 && !p.empty(); up++) {
            if (SDL_GetPathInfo(p.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) return p;
            std::string q = parentDir(p);
            if (q == p) break;
            p = q;
        }
    }
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    return home != nullptr ? home : "/";
}

void openBrowser(int tag, bool files, const SDL_DialogFileFilter* filters, int count, const char* start) {
    browser.want = true;
    browser.files = files;
    browser.tag = tag;
    browser.filters = filters;
    browser.filterCount = count;
    browser.exts.clear();
    for (int i = 0; files && i < count; i++) {
        std::string pattern = filters[i].pattern;
        size_t at = 0;
        while (at <= pattern.size()) {
            size_t end = pattern.find(';', at);
            std::string e = pattern.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!e.empty() && e != "*") browser.exts.push_back(e); // ("*": the list keeps to the kinds asked for)
            if (end == std::string::npos) break;
            at = end + 1;
        }
    }
    browserList(startDir(start));
}

void browserDone(const char* path) {
    SDL_LockMutex(dialog.lock);
    if (dialog.pending && dialog.tag == browser.tag) finishDialog(path);
    SDL_UnlockMutex(dialog.lock);
}

// Ask for a file for the field `tag`; browsed() hands it over when chosen.
// Open: the menu's browser; save (a name to give): the desktop's dialog.
// False when none began: another is open, or this field's answer still waits.
bool browse(int tag, bool save, const SDL_DialogFileFilter* filters, int count, const char* start) {
    if (!beginDialog(tag)) return false;
    if (save) {
#ifndef XG_UI_SEARCH_TEST // (there searchTestDialogAnswers ends it: no desktop dialog opens)
        SDL_ShowSaveFileDialog(dialogDone, NULL, window(), filters, count, start);
#endif
    } else {
        openBrowser(tag, true, filters, count, start);
    }
    return true;
}

void browseFolder(int tag, const char* start) {
    if (beginDialog(tag)) openBrowser(tag, false, nullptr, 0, start);
}

// Each frame, in the pane (sections.cpp's drawSection and the setup's).
void drawBrowser() {
    if (browser.want) {
        ImGui::OpenPopup("Browse");
        browser.want = false;
        browser.open = true;
    }
    if (!browser.open) return;
    float u = scale();
    ImVec2 display = ImGui::GetIO().DisplaySize;
    ImVec2 size(std::min(480 * u, display.x - 32 * u), std::min(300 * u, display.y - 32 * u));
    ImVec2 at(floorf((display.x - size.x) / 2), floorf((display.y - size.y) / 2));
    ImGui::SetNextWindowPos(at, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10 * u, 10 * u));
    bool open = ImGui::BeginPopupModal("Browse", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    if (!open) {
        browser.open = false;
        browserDone(nullptr); // closed some other way
        return;
    }
    skin::frameWindow(true);
    std::string go; // a folder to list next (with goSet: "" is the drives on Windows)
    bool goSet = false;
    const char* done = nullptr;
    bool cancel = false;
    textLines(browser.dir.empty() ? tr("Drives") : browser.dir.c_str());
    std::string here = browser.dir;
    if (!browser.files) {
        // Above the list, beside the folder it uses: up from the list's first entry reaches it
        // (keyboard and gamepad; the list shares this window's navigation).
        ImGui::Indent(16 * u); // as the list's entries (room for the pointer)
        ImGui::BeginDisabled(browser.dir.empty());
        if (ImGui::Button(tr("Use this folder"))) done = here.c_str();
        ImGui::EndDisabled();
        ImGui::Unindent(16 * u);
    }
    float buttons = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2 + 16 * u;
    ImGui::BeginChild("entries", ImVec2(0, std::max(32 * u, ImGui::GetContentRegionAvail().y - buttons)),
                      ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    ImGui::Indent(16 * u); // room for the list pointer on the left
    int index = 0;
    auto entry = [&](const char* label) {
        bool chosen = skin::selectableName(label, index, false);
        if (browser.refocus && index == 0) {
            ImGui::SetItemDefaultFocus();
            ImGui::FocusItem();
        }
        index++;
        return chosen;
    };
    std::string up = parentDir(browser.dir);
    if (!browser.dir.empty() && up != browser.dir && entry("..")) go = up, goSet = true;
    for (const std::string& f : browser.folders) {
        std::string label = f;
        if (!separator(label.back())) label += "/";
        if (entry(label.c_str())) go = joinDir(browser.dir, f), goSet = true;
    }
    std::string picked;
    for (const std::string& f : browser.matches) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning); // files in the game's yellow
        if (entry(f.c_str())) picked = joinDir(browser.dir, f);
        ImGui::PopStyleColor();
    }
    if (index == 0 || (browser.folders.empty() && browser.matches.empty())) {
        hint("%s", browser.error.empty() ? (browser.files ? tr("No folders or files of this kind here.") : tr("No folders here."))
                                         : browser.error.c_str());
    }
    browser.refocus = false;
    ImGui::Unindent(16 * u);
    // Backspace: up a folder.
    if (ImGui::IsWindowFocused() && !browser.dir.empty() && up != browser.dir &&
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        go = up;
        goSet = true;
    }
    ImGui::EndChild();
    if (!picked.empty()) done = picked.c_str();
    if (ImGui::Button(tr("System dialog..."))) {
        // The desktop's own (its answer comes through dialogDone).
        ImGui::CloseCurrentPopup();
        browser.open = false;
        if (browser.files) {
            SDL_ShowOpenFileDialog(dialogDone, NULL, window(), browser.filters, browser.filterCount,
                                   here.empty() ? NULL : here.c_str(), false);
        } else {
            SDL_ShowOpenFolderDialog(dialogDone, NULL, window(), here.empty() ? NULL : here.c_str(), false);
        }
        ImGui::EndPopup();
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel = true;
    if (done != nullptr || cancel) {
        browserDone(done);
        ImGui::CloseCurrentPopup();
        browser.open = false;
    } else if (goSet) {
        browserList(go);
    }
    ImGui::EndPopup();
}

bool browsed(int tag, char* out, size_t size) {
    if (dialog.lock == NULL) {
        return false;
    }
    SDL_LockMutex(dialog.lock);
    auto answer = dialog.ready.find(tag);
    size_t bytes = 0;
    if (answer != dialog.ready.end()) {
        bytes = dialogPathBytes(answer->second.path, size);
        if (bytes) memcpy(out, answer->second.path, bytes);
        dialog.ready.erase(answer); // A refused answer must not block the next pick.
    }
    SDL_UnlockMutex(dialog.lock);
    return bytes != 0;
}

bool dialogOpen() {
    if (dialog.lock == nullptr) return false;
    SDL_LockMutex(dialog.lock);
    bool pending = dialog.pending;
    SDL_UnlockMutex(dialog.lock);
    return pending;
}

struct PathScroll {
    std::string value;
    double idleSince = 0.0;
    float width = 0.0f;
    int lastFrame = -1;
};

bool scrollingFolderInput(char* path, size_t size, PathScroll& scroll) {
    const char* label = "##folder";
    const ImVec2 padding = ImGui::GetStyle().FramePadding;
    const float width = ImGui::CalcItemWidth() - 2.0f * padding.x;
    const bool editing = ImGui::GetActiveID() == ImGui::GetID(label);
    const float overflow = width > 0.0f && !editing ? ImGui::CalcTextSize(path).x - width : 0.0f;
    const bool scrolling = overflow > 0.0f;

    // Let InputText handle focus and editing. Draw the idle text ourselves
    // only when it needs to move.
    if (scrolling) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
    bool go = ImGui::InputText(label, path, size,
                               ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (scrolling) ImGui::PopStyleColor();

    const double now = ImGui::GetTime();
    const int frame = ImGui::GetFrameCount();
    const bool active = ImGui::IsItemActive();
    if (editing || active || scroll.lastFrame != frame - 1 || scroll.width != width || scroll.value != path) {
        scroll.value = path;
        scroll.idleSince = now;
        scroll.width = width;
    }
    scroll.lastFrame = frame;
    if (scrolling && ImGui::IsItemVisible()) {
        // Travel in both directions, slowly enough to read, pausing two
        // seconds at each end. Round the position to a screen pixel so the
        // moving glyphs stay sharp.
        const double speed = 20.0 * scale(), pause = 2.0;
        const double period = 2.0 * (overflow / speed + pause);
        const double phase = fmod(now - scroll.idleSince, period);
        const double travel = std::min(phase, period - phase) - pause / 2.0;
        const float offset = floorf(std::clamp(static_cast<float>(travel * speed), 0.0f, overflow));
        ImVec2 start = ImGui::GetItemRectMin();
        ImVec2 end = ImGui::GetItemRectMax();
        start.x += padding.x;
        start.y += padding.y;
        end.x -= padding.x;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(start, end, true);
        draw->AddText(ImVec2(start.x - offset, start.y), ImGui::GetColorU32(ImGuiCol_Text), path);
        draw->PopClipRect();
    }
    return go;
}

// A folder picked with Browse or entered with Return takes effect immediately.
// `use` adds a button that runs the same action on the typed path.
bool folderField(const char* id, char* buf, size_t size, int tag, const char* use, bool wide = false,
                 PathScroll* scroll = nullptr) {
    if (opt::indexing()) return false;
    ImGui::PushID(id);
    float padding = ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    float buttons = ImGui::CalcTextSize(tr("Browse...")).x + padding;
    if (use != nullptr) buttons += ImGui::CalcTextSize(tr(use)).x + padding;
    ImGui::SetNextItemWidth(wide ? -1.0f : -buttons);
    skin::pushFieldText("##folder");
    bool go = scroll ? scrollingFolderInput(buf, size, *scroll)
                     : ImGui::InputText("##folder", buf, size, ImGuiInputTextFlags_EnterReturnsTrue);
    skin::popOptionText();
    if (!wide) ImGui::SameLine();
    ImGui::BeginDisabled(dialogOpen());
    if (ImGui::Button(tr("Browse..."))) browseFolder(tag, buf[0] ? buf : NULL);
    ImGui::EndDisabled();
    if (use != nullptr) {
        ImGui::SameLine();
        go |= ImGui::Button(tr(use));
    }
    go |= browsed(tag, buf, size);
    dialogFailureLine(tag);
    ImGui::PopID();
    return go;
}

// A path field's text as the player edits it, taken again from the module whenever the module's
// path changes by another way (F1 > Diagnostics' pack libraries, a Disable or None button): the
// field never shows, and its Use never applies again, a path that is no longer set (xg-89ft.37).
template <size_t N>
struct PathText {
    char text[N] = "";
    std::string taken; // the module's path when text was last taken from it
    bool loaded = false;
    char* sync(const char* now) {
        if (now == nullptr) now = "";
        if (!loaded || taken != now) {
            snprintf(text, sizeof text, "%s", now);
            taken = now;
            loaded = true;
        }
        return text;
    }
};
using FolderText = PathText<3072>;

#ifdef XG_UI_SEARCH_TEST
struct FieldFilters {
    const SDL_DialogFileFilter* filters;
    int count;
};
std::map<int, FieldFilters> searchTestFilters; // by tag: what each path field last drawn gives its Browse
#endif

} // namespace

// A field's path made whole, so that it is found again from another start folder. "none", a path
// cdSetupPath refuses and one too long for the field stay as typed.
void makeWhole(char* buf, size_t size) {
    if (strcmp(buf, "none") == 0) return;
#ifdef _WIN32
    if (buf[0] == '/' && separator(buf[1])) return; // (as wholePath)
#endif
    char whole[4096];
    if (cdSetupPath(buf, whole, sizeof whole) && strlen(whole) < size) memcpy(buf, whole, strlen(whole) + 1);
}

namespace {

// A path to type (keyboard) or pick (Browse: SDL's file dialog), and a button
// that uses it. True when it is to be used: the button, a pick, or (enterUses)
// Enter in the field. A typed one is then whole.
bool pathField(const char* id, char* buf, size_t size, int tag, bool save, const SDL_DialogFileFilter* filters,
               int count, const char* use, bool enterUses = true, bool wide = false) {
    if (opt::indexing()) return false;
#ifdef XG_UI_SEARCH_TEST
    searchTestFilters[tag] = {filters, count};
#endif
    ImGui::PushID(id);
    float buttons = ImGui::CalcTextSize(tr("Browse...")).x + ImGui::CalcTextSize(tr(use)).x +
                    ImGui::GetStyle().FramePadding.x * 4 + ImGui::GetStyle().ItemSpacing.x * 2;
    ImGui::SetNextItemWidth(wide ? -1.0f : -buttons);
    bool go = ImGui::InputText("##path", buf, size, ImGuiInputTextFlags_EnterReturnsTrue) && enterUses;
    if (!wide) ImGui::SameLine();
    ImGui::BeginDisabled(dialogOpen());
    if (ImGui::Button(tr("Browse..."))) {
        browse(tag, save, filters, count, buf[0] != '\0' ? buf : NULL);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    go |= ImGui::Button(tr(use));
    if (go) makeWhole(buf, size);
    go |= browsed(tag, buf, size); // (whole already)
    dialogFailureLine(tag);
    ImGui::PopID();
    return go && buf[0] != '\0';
}

// ---- Display ----------------------------------------------------------------------------

#define ASPECT_COUNT (int)IM_COUNTOF(opt::aspectNames)

int customW = 2, customH = 1;
bool customOpen;
Message aspectMsg;
int windowW, windowH; // the size fields, from the window when the menu opens

void readWindowSize() {
    SDL_Window* w = window();
    windowW = settingsInt("window_width", 960);
    windowH = settingsInt("window_height", 720);
    if (w != NULL && !(SDL_GetWindowFlags(w) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED))) {
        SDL_GetWindowSize(w, &windowW, &windowH);
    }
}

// Off and On: inline choices when they fit, compact drop-down otherwise; true when changed.
bool offOnList(const char* id, bool* value, const char* off = N_("Off"), const char* on = N_("On")) {
    const char* names[] = {off, on};
    int v = choice(id, names, 2, *value ? 1 : 0);
    if (v == (*value ? 1 : 0) || v < 0) return false;
    *value = v == 1;
    return true;
}

bool customWindowOpen;

bool fullscreenRow(SDL_Window* win, bool wizard = false) {
    bool full = win != nullptr && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN);
    if (!wizard) {
        opt::specRow("fullscreen");
    } else if (row("Fullscreen")) { // the setup's: no marker, no reset
        if (offOnList("fullscreen", &full)) presentSetFullscreen(full);
        hint("Use the whole screen.");
        overrideNote("fullscreen");
    }
    return win != nullptr && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN);
}

void resolutionRow(bool wizard = false) {
    if (!(wizard ? row("Render scale") : opt::settingRow("upscale"))) return;

    // The table uses the setting values as indices. Show the size-based modes together.
    constexpr int choices[] = {1, HIRES_UPSCALE_FIT, HIRES_UPSCALE_AUTO, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const char* const* table = opt::namesOf("upscale", nullptr);
    int up = hiresUpscale();
    const char* preview = wizard && up == 1 ? "1x" : tr(table[up]);
    if (skin::beginCombo("##upscale", preview)) {
        for (int choice : choices) {
            if (skin::comboItem(tr(table[choice]), up == choice)) hiresSetUpscale(choice);
            if (up == choice) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    if (wizard) {
        hint("1x uses the PS1 resolution. Fit to display adapts to the window size.");
    } else if (up == 1) {
        hint(hiresPrecision() ? "PS1 resolution, with subpixel geometry in the displayed picture."
                             : "The PS1's picture pixel for pixel, as it always was.");
    } else {
        hint("Drawn at %dx the PS1's resolution in a copy of the picture the game never reads. Movies stay "
             "as they are.", hiresScaleNow());
        if (up == HIRES_UPSCALE_AUTO) hint("Fits the window and can reduce the scale to meet the Auto GPU limit.");
        if (up == HIRES_UPSCALE_FIT) hint("Fits the window within the GPU's resolution limits.");
    }
    overrideNote("upscale");
}

// Display > TV colour (gpu/tvcolor.h, xg-bdf9): a CRT set's white, phosphors
// and knobs on the picture, before any shader preset.
struct TvLook {
    const char* name;  // N_()
    const char* about; // N_()
    int white, phosphors, tint, saturation, drive[3];
};
const TvLook tvLooks[] = {
    {N_("Consumer TV"),
     N_("9300 K and a CRT's phosphors, the knobs in the middle: Japanese television's white and the cool setting "
        "most sets came with."),
     9300, 0, 0, 100, {100, 100, 100}},
    {N_("Studio monitor"), N_("6500 K (D65) and a CRT's phosphors: a broadcast monitor's colours."), 6500, 0, 0, 100,
     {100, 100, 100}},
    {N_("Worn TV"),
     N_("9300 K with the red beam faded and the green at half: an old set as photographs of one show it. Shevat's "
        "lavender barrier turns blue."),
     9300, 0, 0, 100, {30, 50, 100}},
};

void tvColorRows() {
    if (opt::specRow("tv_color"))
        hint("The picture's colours as a CRT television showed them, with or without a shader.");
    bool on = presentTvColorOn() != 0;
    int white = presentTvWhite(), phosphors = presentTvPhosphors(), tint = presentTvTint();
    int saturation = presentTvSaturation(), drive[3] = {presentTvDrive(0), presentTvDrive(1), presentTvDrive(2)};
    if (row("Television", nullptr, opt::SIMPLE)) {
        const char* names[IM_COUNTOF(tvLooks)];
        int now = -1;
        for (int i = 0; i < (int)IM_COUNTOF(tvLooks); i++) {
            const TvLook& l = tvLooks[i];
            names[i] = l.name;
            if (on && l.white == white && l.phosphors == phosphors && l.tint == tint && l.saturation == saturation &&
                l.drive[0] == drive[0] && l.drive[1] == drive[1] && l.drive[2] == drive[2]) {
                now = i;
            }
        }
        int picked = listChoice("##tv_look", names, (int)IM_COUNTOF(tvLooks), now);
        if (picked >= 0 && picked != now) {
            const TvLook& l = tvLooks[picked];
            presentSetTvWhite(l.white);
            presentSetTvPhosphors(l.phosphors);
            presentSetTvTint(l.tint);
            presentSetTvSaturation(l.saturation);
            for (int b = 0; b < 3; b++) presentSetTvDrive(b, l.drive[b]);
            presentSetTvColorOn(1);
        }
        if (now >= 0) hint("%s", tr(tvLooks[now].about));
        else hint("Sets the settings below at once (and turns TV colour on).");
    }
    ImGui::BeginDisabled(!on);
    if (opt::settingRow("tv_white")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_white", &white, 5000, 12000, "%d K", ImGuiSliderFlags_AlwaysClamp, 100))
            presentSetTvWhite(white);
        hint("The set's white. 9300 K was Japanese television's and the cool setting of most sets, bluer than a "
             "studio monitor's 6500 K (D65).");
        overrideNote("tv_white");
    }
    opt::specRow("tv_phosphors");
    if (opt::settingRow("tv_tint")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_tint", &tint, -45, 45, "%+d", ImGuiSliderFlags_AlwaysClamp)) presentSetTvTint(tint);
        hint("The set's hue knob, in degrees: + greener, - redder.");
        overrideNote("tv_tint");
    }
    if (opt::settingRow("tv_saturation")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_saturation", &saturation, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp, 5))
            presentSetTvSaturation(saturation);
        hint("The set's colour knob: 100%% as the console sent it, 0%% grey.");
        overrideNote("tv_saturation");
    }
    static const char* const driveKeys[3] = {"tv_red", "tv_green", "tv_blue"};
    static const char* const driveIds[3] = {"##tv_red", "##tv_green", "##tv_blue"};
    for (int b = 0; b < 3; b++) {
        if (!opt::settingRow(driveKeys[b])) continue;
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt(driveIds[b], &drive[b], 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp, 5))
            presentSetTvDrive(b, drive[b]);
        hint("Each beam's strength against the others: the set's white balance. A worn set's red fades first.");
        overrideNote(driveKeys[b]);
    }
    ImGui::EndDisabled();
}

void displaySection() {
    opt::beginPage("display", DISPLAY);
    opt::categories(); // its groups listed, one opened at a time

    // ---- what the picture is: its shape, scale, the window
    opt::group(NC_("display", "Picture"));
    const char* now = presentAspectText();
    int current = ASPECT_COUNT; // custom
    for (int i = 0; i < ASPECT_COUNT; i++) {
        if (strcmp(now, opt::aspectShapes[i]) == 0) {
            current = i;
        }
    }
    if (opt::previewing()) {
        char shape[48];
        snprintf(shape, sizeof(shape), tr("Custom %s"), now);
        opt::mainValue(current < ASPECT_COUNT ? tr(opt::aspectNames[current]) : shape, "aspect");
    }
    if (opt::settingRow("aspect")) {
        char customName[48];
        snprintf(customName, sizeof(customName), current == ASPECT_COUNT ? tr("Custom %s") : tr("Custom w:h"), now);
        const char* preview = current < ASPECT_COUNT ? tr(opt::aspectNames[current]) : customName;
        const char* names[ASPECT_COUNT + 1];
        for (int i = 0; i < ASPECT_COUNT; i++) names[i] = opt::aspectNames[i];
        names[ASPECT_COUNT] = customName;
        ImGui::SetNextItemWidth(comboWidth(names, ASPECT_COUNT + 1, preview));
        if (skin::beginCombo("##aspect", preview)) {
            for (int i = 0; i < ASPECT_COUNT; i++) {
                if (skin::comboItem(tr(opt::aspectNames[i]), current == i)) {
                    presentSetAspectText(opt::aspectShapes[i]);
                    customOpen = false;
                    aspectMsg.text[0] = '\0';
                }
                if (current == i) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            if (skin::comboItem(customName, current == ASPECT_COUNT)) {
                customOpen = true;
            }
            skin::endCombo();
        }
        if (current < ASPECT_COUNT) {
            if (!opt::reading()) hint("%s", tr(opt::aspectHints[current]));
        } else {
            hint("Widescreen at %s: more of the scene at the sides. Movies stay 4:3.", now);
        }
        if (presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE) {
            hint("The paused picture stays as it was drawn; the game draws the wide picture when it goes on.");
        }
        overrideNote("aspect");
    }
    if ((customOpen || current == ASPECT_COUNT) && row("Custom aspect", nullptr, opt::SIMPLE)) {
        if (current == ASPECT_COUNT && !customOpen) {
            sscanf(now, "%d:%d", &customW, &customH);
            customOpen = true;
        }
        ImGui::SetNextItemWidth(58.0f * scale());
        ImGui::InputInt("##cw", &customW, 1, 4);
        ImGui::SameLine();
        ImGui::TextUnformatted(":");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(58.0f * scale());
        ImGui::InputInt("##ch", &customH, 1, 4);
        customW = customW < 1 ? 1 : customW > 100 ? 100 : customW;
        customH = customH < 1 ? 1 : customH > 100 ? 100 : customH;
        ImGui::SameLine();
        if (ImGui::Button(tr("Use##aspect"))) {
            char text[32];
            snprintf(text, sizeof(text), "%d:%d", customW, customH);
            if (presentSetAspectText(text)) {
                aspectMsg.text[0] = '\0';
            } else {
                aspectMsg.set(true, "%s is narrower than 4:3: wide shapes only (or 1:1)", text);
            }
        }
        if (aspectMsg.text[0] != '\0') hint("%s", aspectMsg.text);
    }

    opt::specRow("expanded_vertical");
    opt::specRow("scale");
    int scaleMode = presentScaleMode();
    opt::specRow("widefill");
    opt::specRow("field_compass");

    SDL_Window* win = window();
    bool full = fullscreenRow(win);


#ifndef __ANDROID__ // the window fills the screen there, with or without the system bars
    if (opt::settingRow("window_width", "window_height")) {
        static const int winPresets[][2] = {{960, 720}, {1280, 960}, {1440, 1080}, {1280, 720}, {1920, 1080}};
        static const char* const winNames[] = {"960x720", "1280x960", "1440x1080", "1280x720", "1920x1080", N_("Custom...")};
        int cur = -1;
        for (int i = 0; i < (int)IM_COUNTOF(winPresets); i++) {
            if (windowW == winPresets[i][0] && windowH == winPresets[i][1]) cur = i;
        }
        char curText[32];
        snprintf(curText, sizeof curText, "%dx%d", windowW, windowH);
        ImGui::BeginDisabled(full);
        ImGui::SetNextItemWidth(comboWidth(winNames, (int)IM_COUNTOF(winNames), curText));
        if (skin::beginCombo("##winsize", curText)) {
            for (int i = 0; i < (int)IM_COUNTOF(winPresets); i++) {
                if (skin::comboItem(winNames[i], cur == i)) {
                    windowW = winPresets[i][0];
                    windowH = winPresets[i][1];
                    presentSetWindowSize(windowW, windowH);
                    customWindowOpen = false;
                }
                if (cur == i) ImGui::SetItemDefaultFocus();
            }
            if (skin::comboItem(tr("Custom..."), customWindowOpen)) {
                customWindowOpen = true;
            }
            skin::endCombo();
        }
        ImGui::EndDisabled();
        int pw = 0, ph = 0, lw = 0, lh = 0;
        if (win != NULL) {
            SDL_GetWindowSizeInPixels(win, &pw, &ph);
            SDL_GetWindowSize(win, &lw, &lh);
        }
        if (pw != lw) {
            hint("Now %dx%d (%dx%d pixels). A tiling desktop may size the window itself.", lw, lh, pw, ph);
        } else {
            hint("Now %dx%d. A tiling desktop may size the window itself.", lw, lh);
        }
        overrideNote("window_width");
        overrideNote("window_height");
    }
    if (customWindowOpen && row("Custom size", nullptr, opt::SIMPLE)) {
        ImGui::BeginDisabled(full);
        ImGui::SetNextItemWidth(68.0f * scale());
        ImGui::InputInt("##ww", &windowW, 16, 160);
        ImGui::SameLine();
        ImGui::TextUnformatted(tr("x"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(68.0f * scale());
        ImGui::InputInt("##wh", &windowH, 16, 160);
        windowW = windowW < 320 ? 320 : windowW > 16384 ? 16384 : windowW;
        windowH = windowH < 240 ? 240 : windowH > 16384 ? 16384 : windowH;
        ImGui::SameLine();
        if (ImGui::Button(tr(NC_("button", "Set##size")))) {
            presentSetWindowSize(windowW, windowH);
        }
        ImGui::EndDisabled();
        hint("Enter width and height in window coordinates, then choose Set.");
    }
#endif

    // ---- HDR output and its brightness
    opt::group(N_("HDR"));
    if (opt::specRow("hdr_output")) {
        if (gpuHdrActive()) hint("HDR output is active.");
        else if (gpuHdrAvailable()) hint("HDR is available on this display.");
        else hint("SDR output. HDR requires support from the display, operating system and graphics driver.");
    }
    if (opt::settingRow("hdr_paper_white")) {
        int nits = gpuHdrPaperWhite();
        ImGui::BeginDisabled(!gpuHdrRequested());
        ImGui::SetNextItemWidth(78.0f * scale());
        if (skin::sliderInt("##hdr_paper_white", &nits, GPU_HDR_PAPER_WHITE_MIN, GPU_HDR_PAPER_WHITE_MAX,
                            tr("%d nits"), ImGuiSliderFlags_AlwaysClamp, 5))
            gpuSetHdrPaperWhite(nits);
        ImGui::EndDisabled();
        hint("Brightness for ordinary artwork, menus and movies in HDR.");
        overrideNote("hdr_paper_white");
    }
    if (opt::settingRow("hdr_highlights")) {
        int strength = gpuHdrHighlightStrength();
        ImGui::BeginDisabled(!gpuHdrRequested());
        ImGui::SetNextItemWidth(78.0f * scale());
        if (skin::sliderInt("##hdr_highlights", &strength, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp))
            gpuSetHdrHighlightStrength(strength);
        ImGui::EndDisabled();
        hint("Extra brightness for effects. At zero, all content stays at or below paper white.");
        overrideNote("hdr_highlights");
    }

    // ---- how sharp: the resolution, colour and the filters
    opt::group(N_("Quality"));
    resolutionRow();

    if (opt::specRow("scene_render_scale")) {
        int sw, sh, ow = 0, oh = 0;
        hiresSceneSize(&sw, &sh);
        if (win) SDL_GetWindowSizeInPixels(win, &ow, &oh);
        if (sw > 0 && sh > 0 && ow > 0 && oh > 0) hint("Scene %dx%d (%dx), output %dx%d.", sw, sh, hiresSceneScaleNow(), ow, oh);
        hint("Display copy %dx. Auto and its GPU budget still set its resolution.", hiresScaleNow());
        if (hiresSceneScale() && hiresSceneScaleNow() == hiresScaleNow()) {
            if (const char* status = hiresSceneScaleStatus()) hint("%s", tr(status));
        }
    }

    if (opt::settingRow("scene_msaa")) {
        int selected = hiresSceneMsaa() / 2;
        unsigned disabled = 0;
        for (int i = 1; i < IM_COUNTOF(opt::sceneMsaaNames); i++) {
            if (!hiresSceneMsaaSupported(i * 2)) disabled |= 1u << i;
        }
        int value = listChoice("##scene_msaa", opt::sceneMsaaNames, IM_COUNTOF(opt::sceneMsaaNames), selected, disabled);
        if (value != selected) hiresSetSceneMsaa(value * 2);
        if (const char* status = hiresSceneMsaaStatus()) hint("%s", tr(status));
        else if (disabled == 6) hint("Scene MSAA is unavailable on this renderer.");
        else if (hiresSceneEdgesNow()) hint("This GPU smooths scene edges from the geometry. Advanced has Exact scene MSAA.");
        overrideNote("scene_msaa");
    }

    if (opt::specRow("texture_anisotropy")) {
        if (const char* status = hiresAnisotropyStatus()) hint("%s", tr(status));
    }

    if (opt::settingRow("upscale_color")) {
        static const char* const about[] = {
            "No dither: smooth shading, as bright as the PS1's dither pattern; blending in 8 bits a colour.",
            "The PS1's 15-bit colour and its dither, each dot as large as a PS1 pixel.",
            "The PS1's 15-bit colour, dithered at the sharper resolution: finer, harder to see.",
            "No dither, all colours in 8 bits: dim glow layers add up, making dark areas brighter than the PS1.",
        };
        int c = hiresColor();
        int nc = opt::valueChoice("upscale_color", c);
        if (nc != c) {
            hiresSetColor(nc);
        }
        if (nc < 0 || nc >= (int)IM_COUNTOF(about)) nc = 0;
        hint("%s%s", tr(about[nc]), hiresUpscale() == 1 && !hiresPrecision() ? tr(" (when the resolution is above 1x)") : "");
        overrideNote("upscale_color");
    }

    if (opt::specRow("present_filter")) {
        int v = presentFilter();
        if (scaleMode == 1 && (v == PRESENT_FILTER_LINEAR || v == PRESENT_FILTER_BICUBIC)) {
            hint("Integer scale keeps it sharp (nearest).");
        }
    }
    // The PS1's wobbling geometry and warped textures, made steady (Perspective textures needs Subpixel geometry).
    opt::specRow("geometry_precision");
    const bool precise = hiresPrecision();
    opt::specRow("perspective_textures", !precise);

    // ---- each kind of picture's appearance: filtered, upscaled, redrawn
    opt::group(N_("Textures and art"));
    {
        /* One appearance control per category: native, filter, upscale or art. */
        // The appearances' names: the table's (texture_style_*: every appearance; the portraits name
        // the first three of them, then their art sets).
        int appearanceCount = 0;
        const char* const* names = opt::namesOf("texture_style_3d", &appearanceCount);
        auto appearanceRow = [&](const char* key, const char* more, int kind, int portrait) {
            if (!opt::settingRow(key, more) || appearanceCount < 10) return;
            ImGui::PushID(kind);
            auto selectedSet=[&]() {return portrait==1?portraitBattlePackSelected():portrait==2?portraitMenuPackSelected():portraitPackSelected();};
            auto selectSet=[&](const char* id) {if(portrait==1)portraitBattlePackSelect(id);else if(portrait==2)portraitMenuPackSelect(id);else portraitPackSelect(id);};
            int mode=portrait<0?textureAppearance(kind):textureFilter(kind);
            const char* currentName=mode>=0 && mode<10?tr(names[mode]):tr("Original");
            bool artwork=portrait>=0 && strcmp(selectedSet(),"original");
            if(artwork) {
                currentName=selectedSet();
                for(int i=1;i<portraitPackCount();i++)if(!strcmp(portraitPackSet(i)->id,selectedSet()))currentName=portraitPackSet(i)->name;
                if(!strcmp(selectedSet(),PORTRAIT_TEXTURE_PACK))currentName=tr("Texture pack");
            }
            ImGui::SetNextItemWidth(comboWidth(names, 10, currentName));
            if(skin::beginCombo("##appearance",currentName)) {
                auto option=[&](int value) {
                    bool selected=!artwork && mode==value;
                    if(skin::comboItem(tr(names[value]),selected)) {
                        if(portrait>=0) {selectSet("original");textureSetFilter(kind,value);}
                        else textureSetAppearance(kind,value);
                    }
                    if(selected)ImGui::SetItemDefaultFocus();
                };
                for(int i=0;i<3;i++)option(i);
                if(portrait<0) {
                    if(kind==PC_TEX_HUD || kind==PC_TEX_BATTLE_HUD || kind==PC_TEX_TEXT || kind==PC_TEX_ICON) {option(3);option(4);}
                    option(5);if(kind==PC_TEX_TEXT)option(6);
                    if(kind==PC_TEX_HUD || kind==PC_TEX_BATTLE_HUD || kind==PC_TEX_ICON){option(7);option(8);option(9);}
                    if(kind==PC_TEX_SPRITE || kind==PC_TEX_3D)option(9);
                } else {
                    for(int i=1;i<portraitPackCount();i++) {
                        const PortraitSet* set=portraitPackSet(i);
                        bool selected=artwork && !strcmp(set->id,selectedSet());
                        if(skin::comboItemName(set->name,i,selected)) {selectSet(set->id);textureSetFilter(kind,0);}
                        if(selected)ImGui::SetItemDefaultFocus();
                    }
                    /* the texture pack's pictures of the faces (a Beetle PSX HW pack's, or the user's pack) */
                    bool packSelected=artwork && !strcmp(selectedSet(),PORTRAIT_TEXTURE_PACK);
                    if(skin::comboItem(tr("Texture pack"),packSelected)) {selectSet(PORTRAIT_TEXTURE_PACK);textureSetFilter(kind,0);}
                    if(packSelected)ImGui::SetItemDefaultFocus();
                }
                skin::endCombo();
            }
            ImGui::PopID();
            overrideNote(textureFilterKey(kind));
            hint("Each category uses its selected filter, faithful native upscale or artwork pack. Text controls labels and numbers. Battle portraits also cover results; menu portraits reuse the dialogue artwork.");
            hint("Applies with upscaling or subpixel geometry. Missing pack images use the originals.");
            hint("Cel 2x/4x/8x uses faithful cel redraws of the original HUD and icons. Upscaled 2x/4x retains the original pixel artwork. Sprites -> Cel 8x uses the field sprite cel library (Packs > Sprite packs): redrawn sprites through the game\'s own palettes. 3D textures -> Cel 8x uses the field texture library (Packs > Texture pack): repainted scenery at 8x.");
            if (more != nullptr) overrideNote(more);
            if (kind == PC_TEX_TEXT) overrideNote("text_glyphs");
        };
        appearanceRow("texture_style_3d",nullptr,PC_TEX_3D,-1);
        appearanceRow("texture_style_sprite",nullptr,PC_TEX_SPRITE,-1);
        appearanceRow("texture_style_hud",nullptr,PC_TEX_HUD,-1);
        appearanceRow("texture_style_battle_hud",nullptr,PC_TEX_BATTLE_HUD,-1);
        opt::specRow("texture_filter_interface");
        appearanceRow("texture_style_text",nullptr,PC_TEX_TEXT,-1);
        appearanceRow("texture_style_icon",nullptr,PC_TEX_ICON,-1);
        appearanceRow("texture_filter_portrait","portrait_set",PC_TEX_PORTRAIT,0);
        appearanceRow("texture_filter_menu_portrait","menu_portrait_set",PC_TEX_MENU_PORTRAIT,2);
        appearanceRow("texture_filter_battle_portrait","battle_portrait_set",PC_TEX_BATTLE_PORTRAIT,1);

        opt::specRow("text_smooth", textureAppearance(PC_TEX_TEXT) != 6);
    }

    // ---- a shader over the picture
    opt::group(N_("Shaders"));
    if (opt::previewing()) opt::mainValue(shaderInUseName(), "present_shader");
    shaderPresetRows(); // shaders.cpp: the shader folder, Recommended, the presets, Shader and its parameters

    // ---- the movies: their own filter and shader
    opt::group(N_("Movies"));
    opt::specRow("present_movie_filter");
    movieShaderRows(); // shaders.cpp

    opt::group(N_("TV colour"));
    tvColorRows();

    // ---- what most players never change: the GPU's budget and ordering, the display's timing, geometry
    opt::group(N_("Advanced"), opt::NO_MAIN);
    if (opt::settingRow("upscale_gpu_ms")) {
        ImGui::BeginDisabled(hiresUpscale() != HIRES_UPSCALE_AUTO);
        int gpuBudget = hiresGpuBudget();
        bool limitGpu = gpuBudget > 0;
        if (offOnList("##gpu_limit_on", &limitGpu)) {
            gpuBudget = limitGpu ? 12 : 0;
            hiresSetGpuBudget(gpuBudget);
        }
        ImGui::EndDisabled();
        hint("Auto lowers resolution after sustained GPU load and restores it when there is headroom. Off by default on a "
             "discrete GPU; 8 ms on an integrated one (handhelds, laptops), where 12x battles cannot hold the frame rate.");
        overrideNote("upscale_gpu_ms");
    }
    if (hiresGpuBudget() > 0 && row("GPU frame budget")) { // (Auto GPU limit's: it resets it)
        ImGui::BeginDisabled(hiresUpscale() != HIRES_UPSCALE_AUTO);
        int gpuBudget = hiresGpuBudget();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##gpu_budget", &gpuBudget, 1, 50, "%d ms", ImGuiSliderFlags_AlwaysClamp))
            hiresSetGpuBudget(gpuBudget);
        ImGui::EndDisabled();
        hint("The budget covers GPU work per video frame. CPU or display waits can still limit speed.");
    }
    if (opt::specRow("upscale_large", hiresSceneScale() != 0) && hiresSceneScale()) {
        hint("Available when Scene render scale is set to Match Resolution.");
    }
    // ===== INTEGRATION POINT: port/src/ui/diagnostics.cpp (diagnostics.h) =====
    // (rows of settings: the section list counts them, the full page of the help reads them)
    if (diagnosticsPerfRows && (opt::plain() || opt::previewing() || opt::reading())) {
        diagnosticsPerfRows();
    }
    // ===== end of the integration point =====

    if (opt::specRow("gpu_ordered_batches")) {
        static const char* const statuses[] = {
            N_("Renderer inactive."),
            N_("Hardware ordered rendering is active."),
            N_("Accelerated tile reads are active."),
            N_("Tile reads and ordered compute are active."),
            N_("Ordered compute is active."),
            N_("Exact split batches are active."),
            N_("Using exact split batches because ordered rendering is unavailable."),
        };
        hint("%s", tr(statuses[gpuOrderingStatus()]));
    }

    opt::specRow("vsync_wait");
    opt::specRow("display_lock");
    opt::specRow("display_lock_tolerance", settingsInt("display_lock", 0) == 0);
    opt::specRow("upscale_cpu_effects");

    opt::specRow("geometry_slivers", !precise);
    opt::specRow("geometry_seam_guard", !precise);
    opt::specRow("scene_msaa_exact", hiresSceneMsaa() == 0);

    opt::endPage();
}

// ---- Effects (HD-2D scene lighting, depth of field and atmosphere: gpu/scene.c) --------

// All effects' level: that of every effect with an Off/Subtle/Medium/Strong level, the vignette set one
// step lighter at Medium and Strong (-1: they differ).
int vignetteFor(int level) { return level == 0 ? 0 : level == 3 ? 2 : 1; }

int allEffectsLevel() {
    static const char* const core[] = {"depth_of_field", "tilt_shift", "lighting", "glow", "shadows",
                                       "cloud_shadows", "light_shafts", "sun_glare", "fog", "color_grade",
                                       "contrast_keep", "bokeh", "metal_sheen", "water_glints", "particles"};
    int matched = sceneLevelSetting(core[0]);
    for (const char* key : core) {
        if (sceneLevelSetting(key) != matched) return -1;
    }
    return sceneLevelSetting("vignette") == vignetteFor(matched) ? matched : -1;
}

void effectsSection() {
    opt::beginPage("effects", EFFECTS);
    opt::categories(); // its groups listed, one opened at a time

    // The reasons the scene effects give when they show nothing (port/src/gpu/scene.c),
    // named here for the catalogs (tools/l10n.py reads the UI's sources); hint() shows
    // them through tr().
    static const char* const sceneReasons[] = {
        N_("no focus point in this view"), N_("a movie-backed scene"), N_("no frame"), N_("no display copy yet"),
        N_("not available on this device, or without memory for it"),
        N_("the game gave no view for this scene"), N_("being prepared (shaders compiling)")};
    (void)sceneReasons;
    static const char* const levels[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong")};
    // The rows, All effects and the categories' summaries show each level as set
    // (sceneLevelSetting), not as drawn: the Original engine draws none, and its disabled rows
    // show what the Enhanced engine will draw (xg-89ft.67).

    // Quick preset row at the top of Effects so players can switch the whole HD-2D stack in one click.
    opt::group(N_("HD-2D preset"));
    const int matched = allEffectsLevel();
    if (opt::previewing())
        opt::mainValue(tr(matched >= 0 && matched < IM_COUNTOF(levels) ? levels[matched] : N_("Custom")),
                       "depth_of_field tilt_shift lighting glow shadows cloud_shadows light_shafts sun_glare fog "
                       "color_grade vignette contrast_keep bokeh metal_sheen water_glints particles");
    if (row("All effects", nullptr, opt::ENHANCED | opt::SIMPLE)) {
        skin::setRowChanged(matched != 0); // (no setting of its own to mark: they are Off by default)
        ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
        int chosen = choice("##all_effects", levels, IM_COUNTOF(levels), matched);
        ImGui::EndDisabled();
        if (chosen >= 0 && chosen != matched) {
            sceneSetDof(chosen);
            sceneSetTiltShift(chosen);
            sceneSetLighting(chosen);
            sceneSetGlow(chosen);
            sceneSetShadows(chosen);
            sceneSetCloudShadows(chosen);
            sceneSetLightShafts(chosen);
            sceneSetSunGlare(chosen);
            sceneSetFog(chosen);
            sceneSetGrade(chosen);
            sceneSetVignette(vignetteFor(chosen));
            sceneSetContrastKeep(chosen);
            sceneSetBokeh(chosen);
            sceneSetMetalSheen(chosen);
            sceneSetWaterGlints(chosen);
            sceneSetParticles(chosen);
            settingsSave();
        }
        hint("Sets every HD-2D effect together (depth of field, tilt-shift, lighting, glow, shadows, cloud shadows, "
             "light shafts, sun glare, fog, colour grade, vignette, keep contrast, bokeh, metal sheen, water glints "
             "and particles). Each effect has its own row below.");
    }

    opt::group(N_("Depth of field"));
    if (opt::specRow("depth_of_field", engineThis() != ENGINE_ENHANCED) && sceneDofStatus() != nullptr)
        hint("Not shown now: %s.", tr(sceneDofStatus()));
    opt::specRow("depth_of_field_focus", sceneDof() == 0);
    opt::specRow("depth_of_field_dialogue", sceneDof() == 0);
    opt::specRow("tilt_shift", engineThis() != ENGINE_ENHANCED);

    opt::group(N_("Lighting and shadows"));
    if (opt::specRow("lighting", engineThis() != ENGINE_ENHANCED) && (sceneLighting() || sceneGlow()) &&
        sceneLightingStatus() != nullptr)
        hint("Not shown now: %s.", tr(sceneLightingStatus()));
    opt::specRow("lighting_firelight", sceneLighting() == 0 && sceneGlow() == 0);
    opt::specRow("lighting_characters", sceneLighting() == 0);
    opt::specRow("glow", engineThis() != ENGINE_ENHANCED);
    if (opt::specRow("shadows", engineThis() != ENGINE_ENHANCED) && !sceneLighting() && !sceneGlow() &&
        sceneLightingStatus() != nullptr)
        hint("Not shown now: %s.", tr(sceneLightingStatus()));
    opt::specRow("cloud_shadows", engineThis() != ENGINE_ENHANCED);
    opt::specRow("light_shafts", engineThis() != ENGINE_ENHANCED);
    opt::specRow("sun_glare", engineThis() != ENGINE_ENHANCED);

    opt::group(N_("Atmosphere and colour"));
    opt::mainValue(tr("Off")); // (each is, unless some changed)
    if (opt::specRow("fog", engineThis() != ENGINE_ENHANCED) && !sceneLighting() && !sceneGlow() && !sceneShadows() &&
        sceneLightingStatus() != nullptr)
        hint("Not shown now: %s.", tr(sceneLightingStatus()));
    if (opt::specRow("color_grade", engineThis() != ENGINE_ENHANCED) && !sceneLighting() && !sceneGlow() &&
        !sceneShadows() && !sceneFog() && sceneLightingStatus() != nullptr)
        hint("Not shown now: %s.", tr(sceneLightingStatus()));
    opt::specRow("color_grade_area", sceneGrade() == 0);
    opt::specRow("vignette", engineThis() != ENGINE_ENHANCED);
    opt::specRow("contrast_keep", engineThis() != ENGINE_ENHANCED);
    opt::specRow("matte", engineThis() != ENGINE_ENHANCED);
    opt::specRow("film_grain", engineThis() != ENGINE_ENHANCED);
    opt::specRow("bokeh", engineThis() != ENGINE_ENHANCED);
    opt::specRow("metal_sheen", engineThis() != ENGINE_ENHANCED);
    opt::specRow("water_glints", engineThis() != ENGINE_ENHANCED);
    opt::specRow("particles", engineThis() != ENGINE_ENHANCED);
    opt::specRow("particle_size", engineThis() != ENGINE_ENHANCED || sceneParticles() == 0);
    opt::specRow("particles_footsteps", sceneParticles() == 0);

    opt::endPage();
}

// ---- Packs ------------------------------------------------------------------------------

// A pack library's folder kept in settings.ini as it is given ("none": no
// library; unset: the default folder beside the executable), read again with
// the packs (texturePackReload). defaultName and about: N_() text.
void packLibraryRow(const char* key, int tag, const char* defaultName, const char* about) {
    if (!opt::settingRow(key)) return;
    static FolderText texts[8];
    FolderText& text = texts[tag % 8];
    char* buf = text.sync(settingsGet(key));
    ImGui::PushID(key);
    if (folderField(key, buf, sizeof text.text, tag, "Use") && buf[0] != '\0') {
        settingsSet(key, buf);
        settingsSave();
        texturePackReload();
    }
    if (ImGui::Button(tr("None"))) {
        settingsSet(key, "none");
        settingsSave();
        texturePackReload();
    }
    ImGui::PopID();
    const char* v = settingsGet(key);
    if (v == NULL) hint("Now: %s (the default).", tr(defaultName));
    else if (SDL_strcasecmp(v, "none") == 0) hint("Now: none, the game's own.");
    else hint("Now: %s", v);
    hint("%s", tr(about));
    overrideNote(key);
}

#ifdef __ANDROID__
// ---- Android (port/android: the activity's folders; system/backup.c) -----------------------------

// System > Discs and BIOS: the folder the activity reads the images from.
void androidDiscRow() {
    if (!row("Disc folder", nullptr, opt::SIMPLE)) return;
    char shown[1024];
    pathText(androidActivityText("discFolder", shown, sizeof shown), "None chosen");
    if (ImGui::Button(tr("Choose the disc folder"))) androidActivityAction("chooseDiscFolder");
    hint("The folder that holds your disc images (and a BIOS image), read where it is: nothing is copied. "
         "A new folder applies at the next start.");
}

// The packs list's Remove, asked in a modal after the rows (androidPacksModal).
AndroidPack* packList;
int packListCount, packRemoveAt = -1, packRemoveDone = -1;
bool packRemoveAsk;
char packRemoveName[160];

// Packs > Pack folders: a pack copied into the app's packs folder from a folder the player
// picks (XgActivity copyPack: the system's folder picker, then PackCopy; it asks before
// replacing a pack that is there and checks the free space first).
void androidPacksRow() {
    if (!row("Copy in a pack", nullptr, opt::SIMPLE)) return;
    static const char* const kinds[] = {N_("Texture pack"), N_("HUD artwork"), N_("Portrait set"),
                                        N_("Field sprites"), N_("Glyphs")};
    static const char* const ids[] = {"texture", "ui", "portrait", "sprite", "glyph"};
    static int kind;
    kind = choice("copy_pack_kind", kinds, 5, kind);
    // the copy's state: "running|done|total|failed|message" (PackCopy.status)
    char status[1400];
    androidActivityText("packCopyStatus", status, sizeof status);
    int running = 0, failed = 0;
    long long done = 0, total = 0;
    int used = 0;
    if (sscanf(status, "%d|%lld|%lld|%d|%n", &running, &done, &total, &failed, &used) < 4) used = 0;
    const char* message = used > 0 ? status + used : "";
    ImGui::BeginDisabled(running != 0);
    if (ImGui::Button(tr("Choose its folder"))) androidActivityActionText("copyPack", ids[kind]);
    ImGui::EndDisabled();
    if (running) {
        sameLineFor("Cancel##copy");
        if (ImGui::Button(tr("Cancel##copy"))) androidActivityAction("cancelPackCopy");
        char label[64];
        snprintf(label, sizeof label, "%lld / %lld MB", done >> 20, total >> 20);
        ImGui::ProgressBar(total > 0 ? (float)((double)done / (double)total) : 0.0f, ImVec2(-1, 0), label);
    }
    if (message[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, failed ? skin::textError : skin::textGood);
        wrappedText("%s", message);
        ImGui::PopStyleColor();
    }
    hint("Copies the pack into %s: a texture pack's, sprite pack's or glyph pack's folder holds SLUS-00664 or "
         "SLPS-01160, HUD artwork's cel-2x, cel-4x or cel-8x, a portrait set's portrait.ini. A computer can put "
         "packs there over USB too. Packs copied in are used from the next start.", androidPacksRoot());

    // The packs there, each with Remove (asked first, below); read again when a copy ends.
    static AndroidPack packs[64];
    static int packCount = -1, wasRunning;
    static Message removeMsg;
    if (packCount < 0 || (wasRunning && !running)) packCount = androidListPacks(packs, 64);
    wasRunning = running;
    if (!row("Packs in the app", nullptr, opt::SIMPLE)) return;
    if (packCount == 0) ImGui::TextDisabled("%s", tr("None yet"));
    for (int i = 0; i < packCount; i++) {
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s/%s  %.1f MB", packs[i].library, packs[i].name, packs[i].bytes / 1048576.0);
        sameLineFor("Remove");
        ImGui::BeginDisabled(running != 0);
        if (ImGui::Button(tr("Remove"))) {
            packRemoveAt = i;
            packRemoveAsk = true;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (packRemoveDone >= 0) {
        removeMsg.set(packRemoveDone == 0, packRemoveDone ? "Removed %s: used until the next start"
                                                        : "%s could not be removed whole", packRemoveName);
        packRemoveDone = -1;
        packCount = androidListPacks(packs, 64);
    }
    removeMsg.draw();
    hint("Removes a pack from the app's packs folder (nothing elsewhere). The game keeps what it already read "
         "until the next start.");
    packList = packs;
    packListCount = packCount;
}

// The Remove's question (outside the rows' table: opt::plain first).
void androidPacksModal() {
    if (packRemoveAsk) {
        ImGui::OpenPopup("Remove pack");
        packRemoveAsk = false;
    }
    if (!beginModal("Remove pack")) return;
    bool there = packRemoveAt >= 0 && packRemoveAt < packListCount;
    if (there) {
        wrappedText(tr("Remove %s/%s from the app's packs folder? Its files are deleted; a copy elsewhere is "
                              "not touched."), packList[packRemoveAt].library, packList[packRemoveAt].name);
    }
    ImGui::BeginDisabled(!there);
    if (ImGui::Button(tr("Remove the pack"))) {
        snprintf(packRemoveName, sizeof packRemoveName, "%s/%s", packList[packRemoveAt].library,
                 packList[packRemoveAt].name);
        packRemoveDone = androidRemovePack(packList[packRemoveAt].library, packList[packRemoveAt].name);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    sameLineFor("Cancel");
    if (ImGui::Button(tr("Cancel"))) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// Saves > Backup: the save folder as one .zip file, and back.
void androidBackupRows() {
    opt::group(N_("Backup"));
    if (!row("Saves backup")) return;
    char text[1200];
    int error = 0;
    bool busy = backupStatus(text, sizeof text, &error) != 0;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(tr("Back up to a file"))) backupExport(window());
    sameLineFor("Restore from a file");
    if (ImGui::Button(tr("Restore from a file"))) backupImport(window());
    ImGui::EndDisabled();
    if (text[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, error ? skin::textError : skin::textGood);
        wrappedText("%s", text);
        ImGui::PopStyleColor();
    }
    hint("The memory cards, their earlier versions, the save states and the settings, as one .zip file where you "
         "choose. Uninstalling the app deletes its own copies; a backup stays.");
}
#endif

// A library is in use though the player chose no folder: one beside the executable.
bool defaultPacksFound() {
    return texturePackActive() || textureSpritePackRoot()[0] != '\0' || textureGlyphPackDir()[0] != '\0' ||
           portraitPackCount() > 1 || atoi(textureCelStatus()) > 0; // ("%d cel sprite variants ready")
}

void packsSection() {
    opt::beginPage("packs", PACKS);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Pack folders"), opt::COUNT_FILES);
    if (opt::previewing()) opt::mainValue(tr(defaultPacksFound() ? NC_("value", "Defaults") : N_("None")));
#ifdef __ANDROID__
    androidPacksRow();
#endif
    if (opt::settingRow("texture_pack")) {
        static FolderText packFolder;
#ifdef XG_UI_SEARCH_TEST
        char* packPath=packFolder.sync("");
#else
        char* packPath=packFolder.sync(texturePackRoot());
#endif
        if (folderField("texture_pack",packPath,sizeof(packFolder.text),901,"Use")) {textureFreezeAppearances();texturePackSetRoot(packPath);}
        if (ImGui::Button(tr("Reload pack"))) texturePackReload();
        ImGui::SameLine();
        if (ImGui::Button(tr("Disable pack"))) texturePackSetRoot("");
#ifdef XG_UI_SEARCH_TEST
        TexturePackStats pack{};
        pack.enabled = true;
#else
        TexturePackStats pack;
        texturePackStats(&pack);
#endif
        if (pack.name[0]) wrappedText("%s%s%s",pack.name,pack.author[0]?tr(" by "):"",pack.author);
        hint("%s: %s",texturePackVersion(),pack.message);
        if (pack.enabled) hint("%llu PNG loads, %llu replacement draws, %llu missing keys, %llu invalid files; %.1f MiB cached",
            (unsigned long long)pack.loads,(unsigned long long)pack.draws,(unsigned long long)pack.misses,
            (unsigned long long)pack.invalid,(double)pack.bytes/(1024*1024));
        hint("Choose the folder containing %s. Packs apply with upscaling or subpixel geometry. Reload after editing PNGs. Edge keeps authored detail above 1x. Display > Textures and art chooses where each kind of picture uses it.",texturePackVersion());
        overrideNote("texture_pack");
    }

    /* A Beetle PSX HW replacement folder (the community's HD packs), beside the texture pack. */
    if (opt::settingRow("beetle_pack", "beetle_pack_order")) {
        static FolderText beetleFolder;
        char* beetlePath=beetleFolder.sync(texturePackBeetleRoot());
        if (folderField("beetle_pack",beetlePath,sizeof(beetleFolder.text),908,"Use")) {textureFreezeAppearances();texturePackBeetleSetRoot(beetlePath);}
        if (ImGui::Button(tr("Reload##beetle"))) texturePackReload();
        ImGui::SameLine();
        if (ImGui::Button(tr("Disable##beetle"))) texturePackBeetleSetRoot("");
        int first=texturePackBeetleFirst();
        int v=opt::valueChoice("beetle_pack_order",first);
        if (v!=first) texturePackBeetleSetFirst(v);
        BeetlePackStats beetle;
        texturePackBeetleStats(&beetle);
        hint("%s",beetle.message);
        if (beetle.enabled) hint("%llu PNG loads, %llu missing, %llu invalid files since the last reload",
            (unsigned long long)beetle.loads,(unsigned long long)beetle.misses,(unsigned long long)beetle.invalid);
        hint("A Beetle PSX HW replacement folder (<game>-texture-replacements, its <upload>-<palette>.png files). It applies where Display > Textures and art uses the texture pack (portraits: their Texture pack choice). Textures already in VRAM when it is chosen show it once the game loads them again.");
        overrideNote("beetle_pack");
        overrideNote("beetle_pack_order");
    }

    if (opt::settingRow("ui_packs")) {
        static FolderText celFolder;
        char* celPath=celFolder.sync(textureCelRoot());
        if(folderField("ui_packs",celPath,sizeof(celFolder.text),905,"Use"))textureCelSetRoot(celPath);
        if(ImGui::Button(tr("Reload HUD artwork")))textureCelReload();
        hint("%s",textureCelStatus());overrideNote("ui_packs");
    }

    if (opt::settingRow("portrait_packs")) {
        static FolderText portraitFolder;
        char* portraitPath=portraitFolder.sync(portraitPackRoot());
        if (folderField("portrait_packs",portraitPath,sizeof(portraitFolder.text),904,"Use")) portraitPackSetRoot(portraitPath);
        if(ImGui::Button(tr("Reload portrait sets"))) portraitPackReload();
        PortraitPackStats portraits; portraitPackStats(&portraits);
        hint("%s",tr(portraits.message));
        hint("Display > Textures and art selects dialogue, menu and battle artwork independently. Original is the default for each.");
        hint("Menu portraits: %s",tr(portraits.menuMessage));
        hint("Battle portraits: %s",tr(portraits.battleMessage));
        if (portraits.enabled || portraits.menuEnabled || portraits.battleEnabled)
            hint("Since the last reload, replacements drawn / pictures missing: dialogue %llu / %llu, menu %llu / %llu, menu 24 px faces %llu / %llu, battle %llu / %llu",
                 (unsigned long long)portraits.kindDraws[PORTRAIT_DIALOGUE],(unsigned long long)portraits.kindMisses[PORTRAIT_DIALOGUE],
                 (unsigned long long)portraits.kindDraws[PORTRAIT_MENU],(unsigned long long)portraits.kindMisses[PORTRAIT_MENU],
                 (unsigned long long)portraits.kindDraws[PORTRAIT_MENU_THUMB],(unsigned long long)portraits.kindMisses[PORTRAIT_MENU_THUMB],
                 (unsigned long long)portraits.kindDraws[PORTRAIT_BATTLE],(unsigned long long)portraits.kindMisses[PORTRAIT_BATTLE]);
        overrideNote("portrait_packs"); overrideNote("portrait_set"); overrideNote("battle_portrait_set");
    }

    packLibraryRow("sprite_packs", 906, N_("sprite-packs beside the executable"),
                   N_("The field sprite cel library (Display > Textures and art > Sprites -> Cel 8x): a folder holding a "
                      "version folder (SLUS-00664 or SLPS-01160). None keeps the game's sprites. Read again at once."));
    packLibraryRow("glyph_packs", 907, N_("glyph-packs beside the executable"),
                   N_("The HD lettering library (Display > Textures and art > Text -> Enhanced text): a folder holding a "
                      "version folder. None keeps the game's own letters. Read again at once."));

    moviePackRows(); // movies.cpp: Pack movies

    opt::group(N_("Advanced"), opt::NO_MAIN);
    opt::specRow("sprite_preload");
    opt::specRow("texture_pack_gpu_mb");
    if (opt::settingRow("texture_dump")) {
        static FolderText dumpFolder;
        char* dumpPath=dumpFolder.sync(textureDumpRoot());
        if (folderField("texture_dump",dumpPath,sizeof(dumpFolder.text),902,"Start")) textureDumpSetRoot(dumpPath);
        ImGui::BeginDisabled(!textureDumpEnabled());
        if (ImGui::Button(tr("Stop discovery"))) textureDumpSetRoot("");
        ImGui::EndDisabled();
        hint("%s",textureDumpStatus());
        hint("Writes original textures and stable filenames into a version folder for pack editing. RGBA images match one palette; index maps follow the game's live palette.");
        overrideNote("texture_dump");
    }

#ifdef __ANDROID__
    if (!opt::indexing()) {
        opt::plain(); // the modal outside the rows' table
        androidPacksModal();
    }
#endif
    // ===== INTEGRATION POINT: port/src/ui/diagnostics.cpp (diagnostics.h) =====
    // The diagnostics' packs page: every library, what it holds, on and off,
    // reload. A weak symbol, so the menu links without diagnostics.cpp.
    if (diagnosticsPacksPage) {
        opt::group(N_("Diagnostics"));
        if (opt::plain()) diagnosticsPacksPage();
    }
    // ===== end of the integration point =====
    opt::endPage();
}

// ---- Audio ------------------------------------------------------------------------------------

PathText<4096> japanesePaths[2];
Message regionalMsg[2]; // each disc's, in its own row
const SDL_DialogFileFilter japaneseFilters[] = {{"Japanese Xenogears discs", "cue;bin;iso;img;chd;pbp"},
                                                {"All files", "*"}};

// A slider of milliseconds kept in settings.ini (the output reads it at once).
void audioSlider(const char* id, const char* key, int def, int lo, int hi) {
    int ms = settingsInt(key, def);
    ImGui::SetNextItemWidth(sliderWidth());
    if (skin::sliderInt(id, &ms, lo, hi, "%d ms", ImGuiSliderFlags_AlwaysClamp)) {
        settingsSetInt(key, ms);
        spuOutputApplySettings();
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        settingsSave();
    }
}

// Both Japanese audio options read the player's Japanese discs (cd/regional.c):
// with neither image the US audio plays, so they cannot be turned on; on, a
// missing disc is named (that disc keeps the US audio).
void japaneseDiscsNote(bool on, bool disc1, bool disc2) {
    if (!disc1 && !disc2 && !on) {
        warning("Needs your Japanese disc images: choose them under Japanese Disc 1 and 2.");
    } else if (!disc1 && !disc2) {
        warning("No Japanese disc image found: the US audio plays. Choose them under Japanese Disc 1 and 2.");
    } else if (on && !disc1) {
        warning("No Japanese Disc 1 image: Disc 1 keeps the US audio.");
    } else if (on && !disc2) {
        warning("No Japanese Disc 2 image: Disc 2 keeps the US audio.");
    }
}

void audioSection() {
    opt::beginPage("audio", AUDIO);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Sound"));
    if (opt::settingRow("volume")) {
        int volume = settingsInt("volume", 100);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##volume", &volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            settingsSetInt("volume", volume);
            spuOutputApplySettings();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            settingsSave();
        }
        hint("The game's sound is paused while this menu is open: a change is heard when it goes on.");
        hint("Sliders: choose one, then ← and →; choose or back again when done.");
        overrideNote("volume");
    }

    opt::specRow("binaural_headphones");

    if (opt::settingRow("audio_latency")) {
        audioSlider("##latency", "audio_latency", 40, 10, 250);
        hint("How far ahead the sound is queued for the device: lower answers sooner, higher is safer if the sound "
             "crackles. 40 ms by default.");
        overrideNote("audio_latency");
    }

    if (opt::settingRow("audio_latency_max")) {
        audioSlider("##latency_max", "audio_latency_max", 150, 40, 500);
        hint("How far the queue may grow by itself after the sound ran dry (an underrun): it grows a little each "
             "time, up to this, then shrinks back to Latency. 150 ms by default; higher for a busy machine or "
             "streaming software.");
        overrideNote("audio_latency_max");
    }
    if (row("Output")) {
        const char* driver = SDL_GetCurrentAudioDriver();
        ImGui::AlignTextToFramePadding();
        wrappedText(tr("SDL audio driver: %s"), driver != NULL ? driver : tr("none"));
        hint("The system's sound driver the game plays through (SDL_AUDIO_DRIVER chooses another).");
    }

    bool battle = settingsBool("japanese_battle_voices", 0);
    bool movies = regionalMovieEnabled();
    const bool look = !opt::previewing(); // (not for the section list: the discs' images are opened)
    bool japanese1 = look && regionalSourceFound(1) != 0, japanese2 = look && regionalSourceFound(2) != 0;
    bool japanese = japanese1 || japanese2;
    opt::group(N_("Japanese audio"));
    // On already, either can still be turned off.
    if (opt::specRow("japanese_battle_voices", !japanese && !battle)) {
        battle = settingsBool("japanese_battle_voices", 0);
        japaneseDiscsNote(battle, japanese1, japanese2);
        if (battle != (regionalBattleEnabled() != 0)) warning("Saved for the next launch.");
    }
    if (opt::specRow("japanese_cutscene_audio", !japanese && !movies)) {
        movies = regionalMovieEnabled();
        japaneseDiscsNote(movies, japanese1, japanese2);
    }
    for (int disc = 1; disc <= 2; ++disc) {
        if (!opt::settingRow(disc == 1 ? "japanese_disc1" : "japanese_disc2")) continue;
        ImGui::PushID(disc);
        char* path = japanesePaths[disc-1].sync(regionalSourcePath(disc));
        if (pathField("japanese-image", path, sizeof japanesePaths[0].text, 60+disc,
                      false, japaneseFilters, 2, "Use")) {
            char why[1200] = ""; // a path cdSetupPath refuses leaves it as it is
            bool ok = regionalSetSource(disc, path, why, sizeof why);
            regionalMsg[disc-1].set(!ok, "%s", why);
            if (ok) gameTextOtherDiscs(); // the names and Japanese text look for the discs again
        }
        if (battle || movies) hint("%s", regionalSourceStatus(disc));
        hint("Your Japanese disc's image, for its battle voices and cutscene audio.");
        regionalMsg[disc-1].draw();
        ImGui::PopID();
    }
    opt::endPage();
}

// ---- Controls ---------------------------------------------------------------------------------

struct Capture {
    bool active;
    bool open;    // the popup is still to be opened (outside the table's ID scope)
    bool gamepad; // a gamepad input, else a key
    int button;
    int slot;
    int profile;
    SDL_JoystickID device;
    uint64_t since;
    char note[256]; // (in the menu's language: room for a translated key name and sentence)
};
Capture cap;

// A key's name in the menu's language: SDL's English name in the sense "key"
// (keyLabels below).
const char* keyLabel(SDL_Scancode key) {
    if (key == SDL_SCANCODE_UNKNOWN) {
        return "-";
    }
    const char* name = SDL_GetScancodeName(key);
    return name != NULL && name[0] != '\0' ? trc("key", name) : "?";
}

/* SDL's names of the keys that are words (SDL_GetScancodeName), for the
 * catalogs: shown with trc("key", ...) here (keyLabel) and in menu.cpp's
 * legend (buttonKeyName). A one-character name ("A", "1", "/") and F1..F24
 * have no entry. Again, Cancel, Clear and Stop are here because the catalogs
 * have each as a plain word too (trc would show that word for the key). */
[[maybe_unused]] const char* const keyLabels[] = {
    NC_("key", "Return"),       NC_("key", "Escape"),       NC_("key", "Backspace"),    NC_("key", "Tab"),
    NC_("key", "Space"),        NC_("key", "CapsLock"),     NC_("key", "PrintScreen"),  NC_("key", "ScrollLock"),
    NC_("key", "Pause"),        NC_("key", "Insert"),       NC_("key", "Home"),         NC_("key", "PageUp"),
    NC_("key", "Delete"),       NC_("key", "End"),          NC_("key", "PageDown"),     NC_("key", "Right"),
    NC_("key", "Left"),         NC_("key", "Down"),         NC_("key", "Up"),           NC_("key", "Numlock"),
    NC_("key", "Keypad /"),     NC_("key", "Keypad *"),     NC_("key", "Keypad -"),     NC_("key", "Keypad +"),
    NC_("key", "Keypad Enter"), NC_("key", "Keypad 1"),     NC_("key", "Keypad 2"),     NC_("key", "Keypad 3"),
    NC_("key", "Keypad 4"),     NC_("key", "Keypad 5"),     NC_("key", "Keypad 6"),     NC_("key", "Keypad 7"),
    NC_("key", "Keypad 8"),     NC_("key", "Keypad 9"),     NC_("key", "Keypad 0"),     NC_("key", "Keypad ."),
    NC_("key", "Application"),  NC_("key", "Menu"),         NC_("key", "Left Ctrl"),    NC_("key", "Left Shift"),
    NC_("key", "Left Alt"),     NC_("key", "Left GUI"),     NC_("key", "Right Ctrl"),   NC_("key", "Right Shift"),
    NC_("key", "Right Alt"),    NC_("key", "Right GUI"),    NC_("key", "Again"),        NC_("key", "Cancel"),
    NC_("key", "Clear"),        NC_("key", "Stop")};

/* pad.c's labels, for the catalogs: the pad's buttons (padButtonLabel) and a
 * gamepad's inputs as its kind names them (padInputLabel), shown with
 * trc("pad", ...). A label that is only letters of the pad (L1, LB, ZR, A) has
 * no entry. */
[[maybe_unused]] const char* const padLabels[] = {
    NC_("pad", "Up"),           NC_("pad", "Down"),          NC_("pad", "Left"),            NC_("pad", "Right"),
    NC_("pad", "Cross"),        NC_("pad", "Circle"),        NC_("pad", "Square"),          NC_("pad", "Triangle"),
    NC_("pad", "Start"),        NC_("pad", "Select"),        NC_("pad", "Left trigger"),    NC_("pad", "Right trigger"),
    NC_("pad", "Left shoulder"), NC_("pad", "Right shoulder"), NC_("pad", "Left stick click"), NC_("pad", "Right stick click"),
    NC_("pad", "Back"),         NC_("pad", "View"),          NC_("pad", "Menu"),            NC_("pad", "Options"),
    NC_("pad", "Create"),       NC_("pad", "Share"),         NC_("pad", "Capture"),         NC_("pad", "Microphone"),
    NC_("pad", "Minus"),        NC_("pad", "Plus"),          NC_("pad", "Guide"),           NC_("pad", "Touchpad"),
    NC_("pad", "Misc 1"),       NC_("pad", "D-pad up"),      NC_("pad", "D-pad down"),      NC_("pad", "D-pad left"),
    NC_("pad", "D-pad right"),  NC_("pad", "South"),         NC_("pad", "East"),            NC_("pad", "West"),
    NC_("pad", "North")};

// A pad input's name in the menu's language (pad.c's English labels, in the
// sense "pad": padLabels above).
const char* inputLabel(int input) {
    static char label[128];
    if (!skin::native()) return trc("pad", padInputLabel(input));
    snprintf(label,sizeof(label),"%s %s",skin::inputGlyph(input),trc("pad", padInputLabel(input)));
    return label;
}

void startCapture(bool gamepad, int button, int slot) {
    cap.active = true;
    cap.gamepad = gamepad;
    cap.button = button;
    cap.slot = slot;
    cap.profile = padProfilePort();
    cap.device = padProfileDevice(cap.profile);
    cap.since = SDL_GetTicksNS();
    cap.note[0] = '\0';
    cap.open = true;
}

void checkCaptureTimeout() {
    if (SDL_GetTicksNS() - cap.since > CAPTURE_TIMEOUT_NS) {
        cap.active = false;
    }
}

void capturePopup() {
    if (cap.open) {
        ImGui::OpenPopup("Bind");
        cap.open = false;
    }
    if (!beginModal("Bind")) {
        return;
    }
    if (!cap.active) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    if (cap.gamepad) {
        if (cap.device != 0 && padProfileDevice(cap.profile) != cap.device) {
            cap.active = false;
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        wrappedText(tr("Press a gamepad button or pull a trigger for %s."), trc("pad", padButtonLabel(cap.button)));
        int count = 0;
        SDL_free(SDL_GetGamepads(&count));
        if (count == 0) {
            warning("No gamepad is connected.");
        }
        hint("Esc cancels (or wait %d s). Guide opens the menu: it cannot be bound.",
             (int)(CAPTURE_TIMEOUT_NS / 1000000000ull));
    } else {
        wrappedText(tr("Press a key for %s (%s)."), trc("pad", padButtonLabel(cap.button)), cap.slot == 0 ? tr("first key") : tr("second key"));
        hint("Esc or any gamepad button cancels (or wait %d s), Delete clears. F1 to F12 are the hotkeys: they "
             "cannot be bound.",
             (int)(CAPTURE_TIMEOUT_NS / 1000000000ull));
    }
    checkCaptureTimeout();
    if (cap.note[0] != '\0') {
        warning("%s", cap.note);
    }
    if (ImGui::Button(tr("Clear")) && cap.active) {
        if (cap.gamepad) {
            padSetGamepadInput(cap.button, PAD_INPUT_NONE);
        } else {
            padSetKey(cap.button, cap.slot, SDL_SCANCODE_UNKNOWN);
        }
        cap.active = false;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel"))) {
        cap.active = false;
    }
    ImGui::EndPopup();
}

// The bindings as a grid: a row for each PS1 button, a box for each of its keys and (or) its gamepad input. The boxes
// of a column have one width and every box is as high as its row but for an even gap; the names in them start under
// their heading, so that a gamepad's symbols stand in a column of their own.
struct BindingGrid {
    float first = 0, key = 0, pad = 0; // the widths: the buttons' names, a key's box, the gamepad's box
    float between = 0;                 // from one column to the next
    bool fits = false;                 // no name is cut
    float left() const { return first + between; } // the first box's left edge
};

const char* buttonLabel(int button) {
    static char label[128];
    snprintf(label, sizeof(label), "%s %s", skin::psButtonGlyph(padButtonName(button)), trc("pad", padButtonLabel(button)));
    return label;
}

float boxWidth(const char* name) {
    return ceilf(ImGui::CalcTextSize(name).x) + ImGui::GetStyle().FramePadding.x * 2;
}

// The button that puts the gamepad's column back: the profile of the controller that the page shows, or every one's.
const char* resetPadName() {
    return padProfilePort() < 0 ? tr("Default gamepad") : tr("Reset controller profile");
}

// The grid's columns in `width`: the boxes share it equally, the gamepad's takes more where its names need it, or where
// the name of the button under it does and the keys have room.
BindingGrid bindingGrid(float width, bool keys, bool gamepad) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float inset = style.FramePadding.x * 2;
    auto widest = [](float& most, const char* text) { most = std::max(most, ImGui::CalcTextSize(text).x); };
    float first = 0, key = 0, pad = 0;
    widest(first, tr("PS1 button"));
    for (int b = 0; b < PAD_BUTTONS; b++) {
        widest(first, buttonLabel(b));
        for (int k = 0; keys && k < PAD_KEYS; k++) widest(key, keyLabel(padKey(b, k)));
        if (gamepad) widest(pad, inputLabel(padGamepadInput(b)));
    }
    if (keys) {
        widest(key, tr("Key"));
        widest(key, tr("Second"));
        key += inset;
    }
    if (gamepad) {
        widest(pad, tr("Gamepad"));
        pad += inset;
    }
    BindingGrid grid;
    const int boxes = (keys ? PAD_KEYS : 0) + (gamepad ? 1 : 0);
    grid.first = std::max(ceilf(first), 80.0f * scale());
    grid.between = style.CellPadding.x * 2;
    const float room = floorf(width - grid.first - grid.between * (float)boxes), each = floorf(room / (float)boxes);
    key = ceilf(key);
    pad = ceilf(pad);
    grid.fits = key * PAD_KEYS + pad <= room;
    if (keys && gamepad) {
        const float under = boxWidth(resetPadName());
        if (key * PAD_KEYS + under <= room) pad = std::max(pad, under);
        grid.key = std::max(key, std::min(each, floorf((room - pad) / PAD_KEYS)));
        grid.pad = room - grid.key * PAD_KEYS;
    } else {
        (keys ? grid.key : grid.pad) = each;
    }
    return grid;
}

// In place of a button's number: the headings, the two buttons below.
[[maybe_unused]] constexpr int BINDING_HEADINGS = -1, BINDING_RESETS = -2;
#ifdef XG_UI_SEARCH_TEST
// Where each name of the page was drawn last and in which colour (by button and column), for checkBindingBoxes.
struct DrawnName {
    float left, right, name; // its box, and where its first letter starts
    ImU32 color;
    int frame;
};
std::map<std::pair<int, int>, DrawnName> drawnNames;
int drawnLayout; // 0 one table, 1 two, 2 the list
#endif

bool gridButton(const char* label, float width, [[maybe_unused]] int button, [[maybe_unused]] int column) {
#ifdef XG_UI_SEARCH_TEST
    const ImDrawList* list = ImGui::GetWindowDrawList();
    const int before = list->VtxBuffer.Size;
#endif
    const bool pressed = ImGui::Button(label, ImVec2(width, 0));
#ifdef XG_UI_SEARCH_TEST
    DrawnName at = {ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().x, FLT_MAX, 0, ImGui::GetFrameCount()};
    for (int i = before; i < list->VtxBuffer.Size; i++) {
        if (list->VtxBuffer[i].col != ImGui::GetColorU32(ImGuiCol_Text)) continue; // (the box's own)
        at.name = std::min(at.name, list->VtxBuffer[i].pos.x);
        at.color = list->VtxBuffer[i].col;
    }
    if (at.color != 0) drawnNames[{button, column}] = at; // (0: scrolled out of sight)
#endif
    return pressed;
}

// A box of the grid, its name in the purple of a changed value where it is not the default. Its id is its place, so that
// the cursor stays on it when the name changes (the space: a key is called "#").
bool bindingBox(const char* name, bool changed, float width, int button, int column) {
    char label[160];
    snprintf(label, sizeof(label), "%s ###box", name);
    skin::pushOptionText(changed);
    const bool pressed = gridButton(label, width, button, column);
    skin::popOptionText();
    return pressed;
}

void keyBox(int button, int slot, float width) {
    const SDL_Scancode key = padKey(button, slot), standard = padDefaultKey(button, slot);
    ImGui::PushID(slot);
    if (bindingBox(keyLabel(key), key != standard, width, button, slot)) startCapture(false, button, slot);
    if (opt::ownBox(key != standard, standard == SDL_SCANCODE_UNKNOWN ? "" : keyLabel(standard))) {
        padResetKey(button, slot);
        bindingsReset();
    }
    ImGui::PopID();
}

void inputBox(int button, float width) {
    const int input = padGamepadInput(button), standard = padDefaultGamepadInput(button);
    if (bindingBox(inputLabel(input), input != standard, width, button, PAD_KEYS)) startCapture(true, button, 0);
    if (opt::ownBox(input != standard, standard == PAD_INPUT_NONE ? "" : inputLabel(standard))) {
        padSetGamepadInput(button, standard);
        bindingsReset();
    }
}

void bindingHint() {
    hint("Choose a key or button to rebind it. %s and %s restore all bindings.", tr("Default keys"), resetPadName());
}

void bindingTable(const char* id, const BindingGrid& grid, bool keys, bool gamepad) {
    const int columns = 1 + (keys ? PAD_KEYS : 0) + (gamepad ? 1 : 0);
    if (!ImGui::BeginTable(id, columns, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX)) return;
    ImGui::TableSetupColumn("PS1 button", ImGuiTableColumnFlags_WidthFixed, grid.first);
    const char* names[4] = {N_("PS1 button")};
    int n = 1;
    if (keys) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, grid.key);
        ImGui::TableSetupColumn("Second key", ImGuiTableColumnFlags_WidthFixed, grid.key);
        names[n++] = N_("Key");
        names[n++] = N_("Second");
    }
    if (gamepad) {
        ImGui::TableSetupColumn("Gamepad", ImGuiTableColumnFlags_WidthFixed, grid.pad);
        names[n++] = N_("Gamepad");
    }
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, ROW * scale());
    for (int i = 0; i < n; i++) {
        ImGui::TableSetColumnIndex(i);
        if (i > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetStyle().FramePadding.x); // over the boxes' names
        ImGui::TextDisabled("%s", tr(names[i]));
#ifdef XG_UI_SEARCH_TEST
        const float at = ImGui::GetItemRectMin().x;
        drawnNames[{BINDING_HEADINGS, gamepad && i == n - 1 ? PAD_KEYS : i - 1}] = {at, at, at, 0, ImGui::GetFrameCount()};
#endif
    }
    for (int b = 0; b < PAD_BUTTONS; b++) {
        ImGui::PushID(b);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        markBlock();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(buttonLabel(b));
        for (int k = 0; keys && k < PAD_KEYS; k++) {
            ImGui::TableSetColumnIndex(1 + k);
            keyBox(b, k, grid.key);
        }
        if (gamepad) {
            ImGui::TableSetColumnIndex(columns - 1);
            inputBox(b, grid.pad);
        }
        bindingHint();
        ImGui::PopID();
    }
    ImGui::EndTable();
}

// The same where a table's names would be cut: each button's name over its boxes.
void bindingList(const char* id) {
    const float width = ImGui::GetContentRegionAvail().x, between = ImGui::GetStyle().CellPadding.x * 2;
    const float half = floorf((width - between) / PAD_KEYS), inset = ImGui::GetStyle().FramePadding.x * 2;
    bool pair = true; // the two keys side by side
    for (int b = 0; b < PAD_BUTTONS; b++)
        for (int k = 0; k < PAD_KEYS; k++) pair = pair && ImGui::CalcTextSize(keyLabel(padKey(b, k))).x + inset <= half;
    ImGui::PushID(id);
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (b) ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y)); // (a button's boxes closer to its name than to the next)
        ImGui::PushID(b);
        markBlock();
        ImGui::TextUnformatted(buttonLabel(b));
        for (int k = 0; k < PAD_KEYS; k++) {
            if (k && pair) ImGui::SameLine(0, between);
            keyBox(b, k, pair && k == 0 ? half : width - (pair ? half + between : 0));
        }
        inputBox(b, width);
        bindingHint();
        ImGui::PopID();
    }
    ImGui::PopID();
}

void bindingsEditor() {
    const float u = scale(), gap = 2 * u, width = ImGui::GetContentRegionAvail().x;
    // A row is ROW high as everywhere, more where the letters are larger: a box, and half the gap above and below it.
    const float text = ImGui::GetFontSize(), box = std::max(ROW * u - gap, text + gap);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, gap / 2));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, floorf((box - text) / 2)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0, 0.5f));
    const BindingGrid grid = bindingGrid(width, true, true);
    float left = 0;
    int layout = 0;
    if (grid.fits) {
        bindingTable("keys", grid, true, true);
        left = grid.left();
    } else {
        const BindingGrid keys = bindingGrid(width, true, false), pad = bindingGrid(width, false, true);
        if (keys.fits && pad.fits) {
            ImGui::TextUnformatted(tr("Keyboard"));
            bindingTable("keys", keys, true, false);
            ImGui::Spacing();
            ImGui::TextUnformatted(tr("Gamepad"));
            bindingTable("pad", pad, false, true);
            left = keys.left();
            layout = 1;
        } else {
            bindingList("keys");
            layout = 2;
        }
    }
    // A longer name just bound, or its reset, can change the layout: then to the cursor's box, wherever it is now (the
    // frame after too, when the page's new height is known).
    static int drawn = 0, follow = 0;
    if (layout != drawn) follow = 2;
    drawn = layout;
#ifdef XG_UI_SEARCH_TEST
    drawnLayout = layout;
#endif
    if (follow > 0) {
        follow--;
        followCursor();
    }
    // The way back, under the boxes it is for where both names fit there.
    ImGui::Dummy(ImVec2(0, gap));
    markBlock();
    const char *resetKeys = tr("Default keys"), *resetPad = resetPadName();
    const float keysWidth = grid.key * PAD_KEYS + grid.between, widest = std::max(boxWidth(resetKeys), boxWidth(resetPad));
    const bool under = grid.fits && boxWidth(resetKeys) <= keysWidth && boxWidth(resetPad) <= grid.pad;
    if (!under && widest > width - left) left = 0; // (a long name takes the whole line)
    const float x = ImGui::GetCursorPosX() + left;
    ImGui::SetCursorPosX(x);
    bool reset = gridButton(resetKeys, under ? keysWidth : width - left, BINDING_RESETS, 0);
    if (reset) padResetKeys();
    if (under) ImGui::SameLine(0, grid.between);
    else ImGui::SetCursorPosX(x);
    if (gridButton(resetPad, under ? grid.pad : width - left, BINDING_RESETS, PAD_KEYS)) {
        padResetGamepad();
        reset = true;
    }
    if (reset) bindingsReset();
    bindingHint();
    ImGui::PopStyleVar(4);
}

// Whether Controls has the touch pad's rows: on Android, and elsewhere with a
// touchscreen or with the pad turned on (settings.ini touch_pad).
bool touchRowsWanted() {
#ifdef __ANDROID__
    return true;
#else
    if (touchMode() != 0) return true;
    int count = 0;
    SDL_TouchID* ids = SDL_GetTouchDevices(&count);
    bool screen = false;
    for (int i = 0; ids != nullptr && i < count; i++) screen |= SDL_GetTouchDeviceType(ids[i]) == SDL_TOUCH_DEVICE_DIRECT;
    SDL_free(ids);
    return screen;
#endif
}

// Controls > Touch pad (system/touch.h): when it shows, its controls, how
// strong and how large. Placed at the bottom of Controls (collapsed while Off);
// Layout and Look are disabled while Off, and the preview over the menu draws
// only while Touch pad is enabled and one of those rows is actively being changed.
bool touchKeptOpen;

void touchRows() {
    static int previewUntil;
    bool preview = false;
    bool off = touchMode() == 0;
    if (!off) touchKeptOpen = true;
    opt::group(N_("Touch pad"));
    int mode = touchMode();
    if (opt::specRow("touch_pad") && touchMode() != mode) {
        touchKeptOpen = true;
        off = touchMode() == 0;
    }
    int layout = touchLayout();
    if (opt::specRow("touch_pad_layout", off) && touchLayout() != layout) preview = true;
    if (opt::settingRow("touch_pad_opacity")) {
        int opacity = touchOpacityPercent();
        ImGui::BeginDisabled(off);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##touch_opacity", &opacity, 10, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            touchSetOpacityPercent(opacity);
            preview = !off;
        }
        preview |= !off && ImGui::IsItemActive();
        ImGui::EndDisabled();
        hint("The pad shows over the menu while you change it.");
    }
    if (opt::settingRow("touch_pad_size")) {
        int size = touchSizePercent();
        ImGui::BeginDisabled(off);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##touch_size", &size, 60, 140, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            touchSetSizePercent(size);
            preview = !off;
        }
        preview |= !off && ImGui::IsItemActive();
        ImGui::EndDisabled();
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        int fitted = touchFittedSizePercent(screen.x, screen.y);
        if (fitted < touchSizePercent()) {
            hint("Drawn at %d%%: the largest this layout fits the screen at.", fitted);
        }
        hint("The pad shows over the menu while you change it.");
    }
    if (opt::indexing()) return;
    int frame = ImGui::GetFrameCount();
    if (off) {
        previewUntil = 0;
    } else if (preview) {
        previewUntil = frame + 75; // and a little over a second after
    }
    if (!off && frame < previewUntil && !touchShown()) { // shown, menu.cpp frame() draws it
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        touchpadDraw(ImGui::GetForegroundDrawList(), screen.x, screen.y);
    }
}

void controlsSection() {
    opt::beginPage("controls", CONTROLS);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Controller"), opt::NO_MAIN);
    if (padDiscJapaneseControls() && (!opt::indexing() || opt::previewing() || opt::reading())) {
        // A disc that comes with the Japanese buttons (pad.h padDiscJapaneseControls): the buttons in use; Off
        // plays it with the US ones (disc_controls 0), On with its own. Its reset gives the disc's back.
        if (opt::settingRow("jp_controls_us", "disc_controls")) {
            int count = 0;
            const char* const* names = opt::namesOf("jp_controls_us", &count);
            const int now = padJapaneseControls() ? 1 : 0;
            const int chosen = opt::listChoice("##jp_controls_us", names, count, now);
            if (chosen >= 0 && chosen != now) {
                padSetDiscControlsFollowed(chosen == 1);
                if (chosen == 0) padSetRegionalControls(0, 0);
            }
            hint("This disc comes with the Japanese buttons: Circle confirms, Cross cancels. The US ones can be "
                 "chosen instead; button pictures in the disc's own text may still show the Japanese ones.");
        }
    } else {
        opt::specRow("jp_controls_us");
    }
    opt::specRow("us_controls_jp");
    opt::specRow("auto_run");
    if (row("Controller profile")) {
        int profile = padProfilePort();
        const char* preview = profile < 0 ? tr(padProfileName(profile)) : padProfileName(profile);
        ImGui::SetNextItemWidth(comboWidth(nullptr, 0, preview));
        if (skin::beginCombo("##profile", preview)) {
            if (skin::comboItem(tr("Default mapping"), profile < 0)) {
                padSelectProfile(-1);
            }
            for (int p = 0; p < 2; p++) {
                if (padProfileDevice(p) != 0) {
                    ImGui::PushID(p);
                    char label[256];
                    snprintf(label, sizeof(label), tr("Pad %d: %s"), p + 1, padProfileName(p));
                    if (skin::comboItem(label, profile == p)) {
                        padSelectProfile(p);
                    }
                    ImGui::PopID();
                }
            }
            skin::endCombo();
        }
        hint("Profiles follow your controller. Some identical controllers share a profile. Keyboard settings apply "
             "to all profiles.");
        // The pads as the game reads them: pad 1 follows the controller played last (system/pad.c, xg-zag0g).
        int pads = 0;
        for (int p = 0; p < 2; p++) {
            if (padProfileDevice(p) != 0) {
                const char* name = padProfileName(p);
                hint("Pad %d: %s", p + 1, name != NULL ? name : tr("gamepad"));
                pads++;
            }
        }
        if (pads == 0) {
            hint("No gamepad connected. The first one is pad 1 (with the keyboard), the second pad 2.");
        } else if (pads == 2) {
            hint("The controller you last pressed a button on is pad 1 (with the keyboard). While player 2 plays "
                 "(Battling, versus battles), each pad keeps its controller.");
        }
    }
    opt::specRow("button_symbols");

    opt::specRow("pad_background");
    opt::specRow("pad_stick_dpad");
    bool stick = padStickDpad();
    const char* const stickHint = N_("The stick must move past this threshold to press a direction. Default: 50%%.");
    if (opt::settingRow("pad_stick_deadzone", nullptr, true, stickHint)) {
        int deadzone = padStickDeadzone();
        ImGui::BeginDisabled(!stick);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##deadzone", &deadzone, 0, 95, "%d%%")) {
            padSetStickDeadzone(deadzone);
        }
        ImGui::EndDisabled();
        hint(stickHint);
        overrideNote("pad_stick_deadzone");
    }

    opt::group(N_("Button bindings"), opt::STACKED | opt::SIMPLE_GROUP); // the editor: Simple too
    if (opt::plain()) {
        bindingsEditor();
    }

    opt::group(N_("Vibration"));
    opt::specRow("vibration");
    int rumbleNow = rumbleMode();
    if (opt::settingRow("vibration_strength")) {
        SDL_Gamepad* pad = SDL_GetGamepadFromID(padProfileDevice(0));
        bool motors = rumblePadHasMotors(pad) != 0;
        int strength = rumbleStrength();
        ImGui::BeginDisabled(rumbleNow == RUMBLE_OFF);
        float testW = ImGui::CalcTextSize(tr("Test")).x + ImGui::GetStyle().FramePadding.x * 2 +
                      ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetNextItemWidth(sliderWidth(testW));
        if (skin::sliderInt("##vibration_strength", &strength, 0, 100, "%d%%")) {
            rumbleSetStrength(strength);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            settingsSave();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!motors);
        if (ImGui::Button(tr("Test"))) {
            rumbleTest(pad);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (pad == NULL) {
            hint("No controller on pad 1. Vibration needs a controller with motors.");
        } else if (!motors) {
            hint("%s has no vibration motors (or the system does not give access to them).", padProfileName(0));
        } else {
            hint("Both modes. Test plays a short pulse at this strength. Vibration stops while the game is paused.");
        }
        overrideNote("vibration_strength");
    }

    opt::group(N_("Mouse"));
    opt::mainRow("mouse_game");
    if (opt::specRow("menu_mouse")) {
        hint("Use the mouse for menus, battle targets, camera rotation and the F1 menu.");
    }
    opt::specRow("menu_pointer");
    opt::specRow("mouse_game");
    bool mouse = mouseGameEnabled() != 0;
    opt::specRow("mouse_point", !mouse);
    opt::specRow("mouse_target", !mouse);
    opt::specRow("mouse_camera", !mouse);


    if (touchRowsWanted()) touchRows(); // (its own Touch pad group)
    opt::endPage();
    if (!opt::indexing()) capturePopup();
}

// ---- Camera -----------------------------------------------------------------------------------

void cameraSection() {
    opt::beginPage("camera", CAMERA);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(NC_("camera", "View"));
    if (opt::previewing())
        opt::mainValue(tr(pcFreeCameraEnabled() ? N_("Free camera") : pcFirstPersonEnabled() ? N_("First-person look")
                                                                                             : N_("Off")),
                       "free_camera first_person_look");
    if (opt::specRow("free_camera") && touchRowsWanted())
        hint("By touch: the touch pad's Buttons and sticks layout (Controls > Touch pad); its right stick is the camera's.");
    opt::specRow("free_camera_wall_transparency");
    if (opt::specRow("first_person_look") && touchRowsWanted())
        hint("By touch: the eye beside the touch pad's right stick (the Buttons and sticks layout).");
    opt::specRow("first_person_navigation");

    opt::group(N_("Camera stick"));
    opt::mainValue(""); // (none of them speaks for the others: Defaults, or how many changed)
    opt::specRow("camera_invert_x");
    opt::specRow("camera_invert_y");
    const char* const turnHint =
        N_("Camera horizontal sensitivity for the right stick, camera keys and first-person mouse look. Default: 100%%.");
    if (opt::settingRow("camera_turn_speed", nullptr, true, turnHint)) {
        int turn = padCameraTurnSpeed();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##camera_turn_speed", &turn, 25, 300, "%d%%")) padSetCameraTurnSpeed(turn);
        if (ImGui::IsItemDeactivatedAfterEdit()) settingsSave();
        hint(turnHint);
        overrideNote("camera_turn_speed");
    }
    const char* const tiltHint =
        N_("Camera vertical sensitivity for the right stick, camera keys and first-person mouse look. Default: 100%%.");
    if (opt::settingRow("camera_tilt_speed", nullptr, true, tiltHint)) {
        int tilt = padCameraTiltSpeed();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##camera_tilt_speed", &tilt, 25, 300, "%d%%")) padSetCameraTiltSpeed(tilt);
        if (ImGui::IsItemDeactivatedAfterEdit()) settingsSave();
        hint(tiltHint);
        overrideNote("camera_tilt_speed");
    }
    if (opt::settingRow("camera_stick_deadzone")) {
        int dead = padCameraDeadzone();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##camera_stick_deadzone", &dead, 0, 60, "%d%%")) padSetCameraDeadzone(dead);
        if (ImGui::IsItemDeactivatedAfterEdit()) settingsSave();
        hint("How far the right stick must move before the camera does (the left stick's dead zone, under Controls, "
             "is the D-pad's). Default: 20%%.");
        overrideNote("camera_stick_deadzone");
    }
    opt::endPage();
}

// ---- Hotkeys ----------------------------------------------------------------------------------

void hotkeysSection() {
    opt::beginPage("hotkeys", HOTKEYS, true);
    opt::categories(); // its groups listed, one opened at a time
    auto padLabel = [](const char* button) {
        if (skin::native()) return skin::actionGlyph(button);
        const char* label = padActionLabel(button);
        return label != nullptr && discSetupNoDisc() ? trc("pad", label) : label;
    };
    const char* choose = padLabel(padConfirmButton());
    const char* back = padLabel(padCancelButton());
    const char* start = padLabel("start");
    const char* select = padLabel("select");
    char chooseKeys[96], backKeys[96], helpKeys[96], resetKeys[96];
    snprintf(chooseKeys, sizeof(chooseKeys), "%s%sEnter", choose != NULL ? choose : "", choose != NULL ? "/" : "");
    snprintf(backKeys, sizeof(backKeys), "%s%sEsc", back != NULL ? back : "", back != NULL ? "/" : "");
    snprintf(helpKeys, sizeof(helpKeys), "%s%sH", select != NULL ? select : "", select != NULL ? "/" : "");
    snprintf(resetKeys, sizeof(resetKeys), "%s%s%s", start != NULL ? start : "", start != NULL ? "/" : "",
             tr(NC_("key", "Delete")));
    auto drawHotkeyTable = [](const char* id, const char* const rows[][2], int count) {
        if (ImGui::BeginTable(id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (int i = 0; i < count; i++) {
                ImGui::TableNextRow(0, ROW * scale());
                ImGui::TableSetColumnIndex(0);
                wrappedText("%s", tr(rows[i][0])); // (wrapped: a narrow pane cuts nothing)
                ImGui::TableSetColumnIndex(1);
                wrappedText("%s", tr(rows[i][1]));
            }
            ImGui::EndTable();
        }
    };
    opt::group(N_("This menu"));
    if (row("Menu controls", nullptr, opt::SIMPLE)) {
        const char* const menuKeys[][2] = {
            {"F1", N_("this menu (the game pauses)")},
            {N_("Guide / both stick clicks"), N_("this menu")},
            {backKeys, N_("back; from the list, leave this menu")},
            {chooseKeys, N_("choose")},
            {N_("← at an option's start"), N_("back to the section list")},
            {"L1/R1", N_("the previous and next section")},
            {helpKeys, N_("the whole description of what the cursor is on")},
            {resetKeys, N_("reset the setting the cursor is on (purple: changed)")},
            {start != NULL ? start : trc("pad", "Start"), N_("from the section list, leave this menu")},
            {"Ctrl+F", N_("search the settings")},
        };
        drawHotkeyTable("menu_hotkeys", menuKeys, IM_COUNTOF(menuKeys));
        hint("The keys and buttons that navigate this menu.");
    }
    opt::group(N_("In the game"));
    if (row("Shortcuts", nullptr, opt::SIMPLE)) {
        const char* const gameKeys[][2] = {
            {"F2", N_("swap discs (when the game asks for one)")},
            {"F3", N_("aspect: 4:3 TV, 4:3 fill, 1:1, 16:9, 16:10, 21:9, 32:9")},
            {"F4", N_("scale: fit, integer, stretch")},
            {"Shift+F4", N_("resolution: exact 1x, or back to the upscaled choice (auto at first)")},
            {"F5", N_("filter: nearest, linear, sharp, bicubic, xbr")},
            {"Shift+F5, Ctrl+F5", N_("the next and the previous shader preset in the shader folder (present_shader_next_key, present_shader_prev_key)")},
            {"F6", N_("wide fill: bars, zoom, blur")},
            {"F7", N_("save a state to the selected slot")},
            {"Shift+F7", N_("undo the last save over a slot")},
            {"F8", N_("load the selected slot's state")},
            {"Shift+F8", N_("undo the last load")},
            {"F9, Shift+F9", N_("the next and the previous save state slot")},
            {"Select+R1, Select+L1", N_("save a state to the selected slot, and load it (Save states > Save state buttons on)")},
            {"R, Select+L2", N_("held: rewind (Save states > Rewind on)")},
            {"F10", N_("performance overlay (perf_overlay_key)")},
            {"Shift+F10", N_("start or stop the performance log (perf_log_key)")},
            {"F12", N_("replacements A/B: the original art shown in place (replacements_ab_key)")},
            {"F11, Alt+Enter", "fullscreen"},
            {"Start+Select+L1+R1", N_("the game's own soft reset")},
            {"Tab, Select+R2", N_("in a battle: battle speed 1x, 2x, 4x (Gameplay > Battle speed on)")},
            {"Tab, Select+R2", N_("on the field and the world map: field speed 1x, 2x, 4x (Gameplay > Field speed on)")},
            {"H, Select+Square", N_("the dialogue backlog: the text shown so far (Language & text > Dialogue backlog on)")},
        };
        drawHotkeyTable("game_hotkeys", gameKeys, IM_COUNTOF(gameKeys));
        hint("Hotkeys and button chords that work while the game runs.");
    }
    opt::endPage();
}

// ---- Saves: memory cards (the save states: states.cpp) ------------------------------------

const SDL_DialogFileFilter cardFilters[] = {{"Memory card images", "mcd;mcr;mc;srm"}, {"All files", "*"}};
const SDL_DialogFileFilter saveFilters[] = {{"Single saves", "mcs"}, {"All files", "*"}};
constexpr int saveFilterCount = 1; // Export to...: .mcs alone, as cardExportSave refuses the rest
// Import also reads a save with a 54-byte header (Xploder, Action Replay), usually named .psx.
const SDL_DialogFileFilter importFilters[] = {{"Single saves", "mcs;psx"}};

int cardSlot;
char cardPick[2][CARD_NAME_MAX + 1]; // each slot's chosen save by its name ("": none), as the list's rows move
char imagePath[2][1024];
char savePaths[2][1024];
// The save Export to... last asked a file for: only the menu's thread reads or writes it.
int exportSlot;
char exportName[CARD_NAME_MAX + 1], exportImage[1024];
Message cardMsg;
Message imageMsg; // the Image row's own, drawn in it: Search can show that row alone
char replaceFrom[1024]; // an import waiting for "replace?"
bool replaceAsk;        // ... its popup is still to be opened (outside the table)
CardBackup backups[CARD_BACKUPS];
int backupCount, backupPick = -1, backupSlot = -1;
char backupImage[1024], restoreName[32], restoreImage[1024];
int restoreSlot;
bool restoreAsk;

#ifdef XG_UI_SEARCH_TEST
int searchTestImports;
#endif

void importSave(int slot, const char* path, bool replace) {
#ifdef XG_UI_SEARCH_TEST
    if (strcmp(path, "ui-search-fixture.mcs") == 0) {
        ++searchTestImports;
        return;
    }
#endif
    static Card previous;
    char msg[1200];
    if (cardBusy(slot)) {
        cardMsg.set(true, "The game is using this card; try again in a moment.");
        return;
    }
    previous = cards[slot];
    int r = cardImportSave(cards[slot].data, path, replace, msg, sizeof(msg));
    if (r < 0) {
        snprintf(replaceFrom, sizeof(replaceFrom), "%s", path);
        replaceAsk = true;
        cardMsg.text[0] = '\0';
        return;
    }
    if (r > 0) {
        if (!cardChangedByMenu(slot)) {
            cards[slot] = previous;
            cardMsg.set(true, "Cannot write this card or its backup; nothing imported.");
            return;
        }
        backupSlot = -1;
        cardMsg.set(false, "Slot %d: %s", slot + 1, msg);
    } else {
        cardMsg.set(true, "Slot %d: %s", slot + 1, msg);
    }
}

// A slot's save to the file in its Single save field.
void exportSave(int slot, const char* name) {
    char msg[1200];
    const int ok = cardExportSave(cards[slot].data, name, savePaths[slot], msg, sizeof(msg));
    cardMsg.set(!ok, "%s", msg);
}

// The image at `path` ("": the default one) into `slot`, whichever slot is shown, and the Image row's message.
bool insertImage(int slot, const char* path) {
    char msg[1200];
    const bool inserted = cardSetSlot(slot, path, msg, sizeof(msg)) != 0;
    cardMsg.text[0] = '\0'; // older than this result
    if (inserted) {
        imageMsg.set(false, "Inserted: %s", msg);
        cardPick[slot][0] = '\0';
    } else {
        imageMsg.set(true, "%s", msg);
    }
    return inserted;
}

void cardsSection() {
    cardImagesInit(); // read by now unless the game has not reached its card code yet
    static const char* const slots[] = {"Slot 1", "Slot 2"};
    opt::group(N_("Memory cards"));
    if (row("Card in")) {
        int s = choice("slot", slots, 2, cardSlot);
        if (s != cardSlot) {
            cardSlot = s;
            opt::invalidateSearchIndex(); // Image keeps its label but now names the other slot's key.
            cardMsg.text[0] = imageMsg.text[0] = '\0';
        }
        hint("The memory card slot the rows below show.");
    }
    if (cardMsg.text[0] != '\0') imageMsg.text[0] = '\0'; // set after it (insertImage): one result is shown at a time
    Card* c = &cards[cardSlot];
    auto& savePath = savePaths[cardSlot];
    bool busy = cardBusy(cardSlot);
    char msg[1200];

    if (opt::settingRow(cardSlot == 0 ? "card1" : "card2")) {
    pathText(c->present ? c->path : NULL, "No card in this slot");
    if (imagePath[cardSlot][0] == '\0' && c->present) {
        snprintf(imagePath[cardSlot], sizeof(imagePath[cardSlot]), "%s", c->path);
    }
    // A file chosen for the other slot goes into that slot now, not when Card in next shows it: the game may
    // save on the old card in between.
    const int other = 1 - cardSlot;
    if (!opt::indexing() && browsed(10 + other, imagePath[other], sizeof(imagePath[other]))) {
        insertImage(other, imagePath[other]);
    }
    ImGui::BeginDisabled(busy);
    if (pathField("image", imagePath[cardSlot], sizeof(imagePath[cardSlot]), 10 + cardSlot, false, cardFilters, 2,
                  "Insert")) {
        insertImage(cardSlot, imagePath[cardSlot]);
    }
    if (ImGui::Button(tr("Default image")) && insertImage(cardSlot, "")) {
        snprintf(imagePath[cardSlot], sizeof(imagePath[cardSlot]), "%s", cards[cardSlot].path);
    }
    sameLineFor("No card");
    if (ImGui::Button(tr("No card"))) {
        cardMsg.text[0] = '\0'; // as insertImage
        if (cardSetSlot(cardSlot, "none", msg, sizeof(msg))) {
            imageMsg.set(false, "Slot %d is empty", cardSlot + 1);
        } else {
            imageMsg.set(true, "%s", msg);
        }
    }
    ImGui::EndDisabled();
    if (!opt::indexing()) imageMsg.draw();
    hint("A missing file becomes a new formatted card, written when something is saved on it. The game sees "
         "the change as a card taken out and put in.");
    overrideNote(cardSlot == 0 ? "card1" : "card2");
    } // Image

    const bool backupsShown = row("Backups");
    if (backupsShown) {
    if (backupSlot != cardSlot || strcmp(backupImage, c->path) != 0) {
        backupSlot = cardSlot;
        snprintf(backupImage, sizeof(backupImage), "%s", c->path);
        backupCount = cardListBackups(cardSlot, backups, CARD_BACKUPS);
        backupPick = -1;
    }
    if (backupCount < 0) {
        warning("Cannot read this card's backup history.");
    } else if (backupCount == 0) {
        ImGui::TextDisabled(tr("No previous versions yet"));
    } else if (ImGui::BeginTable("backups", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, 76 * scale());
        ImGui::TableSetupColumn("Saved");
        for (int i = 0; i < backupCount; i++) {
            ImGui::TableNextRow(0, ROW * scale());
            ImGui::TableSetColumnIndex(0);
            ImGui::PushID(i);
            char label[32];
            snprintf(label, sizeof(label), i == 0 ? tr("Latest") : tr("%d earlier"), i);
            markPagingRow();
            if (skin::selectable(label, backupPick == i, ImGuiSelectableFlags_SpanAllColumns)) {
                backupPick = i;
            }
            ImGui::PopID();
            ImGui::TableSetColumnIndex(1);
            SDL_DateTime date;
            if (SDL_TimeToDateTime(backups[i].modified, &date, true)) {
                ImGui::Text("%04d-%02d-%02d %02d:%02d:%02d", date.year, date.month, date.day,
                            date.hour, date.minute, date.second);
            } else {
                ImGui::TextUnformatted(backups[i].name);
            }
        }
        ImGui::EndTable();
    }
    markPagingRow();
    ImGui::BeginDisabled(busy || !c->present || backupPick < 0);
    if (ImGui::Button(tr("Restore selected backup"))) {
        restoreSlot = cardSlot;
        snprintf(restoreName, sizeof(restoreName), "%s", backups[backupPick].name);
        snprintf(restoreImage, sizeof(restoreImage), "%s", c->path);
        restoreAsk = true;
    }
    ImGui::EndDisabled();
    sameLineFor("Refresh backups");
    if (ImGui::Button(tr("Refresh backups"))) {
        backupSlot = -1;
    }
    hint("Keeps the last ten previous card versions beside its image. Restore replaces the whole card and keeps "
         "the current contents as another backup.");
    } // Backups

    CardSave saves[CARD_BLOCKS];
    int n = c->present ? cardListSaves(c->data, saves, CARD_BLOCKS) : -2;
    auto& pick = cardPick[cardSlot];
    int picked = -1; // its row now
    for (int i = 0; i < n && picked < 0 && pick[0] != '\0'; i++) {
        if (strcmp(saves[i].name, pick) == 0) picked = i;
    }
    if (picked < 0) {
        pick[0] = '\0'; // no longer on the card
    }
    if (row("Saves")) {
    if (n == -2) {
        ImGui::TextDisabled("-");
    } else if (n < 0) {
        ImGui::TextDisabled(tr("Not formatted (the game formats it when it saves)"));
    } else {
        ImGui::Text(tr("%d save%s, %d free block%s"), n, n == 1 ? "" : "s", cardFreeBlocks(c->data),
                    cardFreeBlocks(c->data) == 1 ? "" : "s");
        if (n > 0 && ImGui::BeginTable("saves", 3,
                                       ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                           ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("File");
            ImGui::TableSetupColumn("Blocks", ImGuiTableColumnFlags_WidthFixed,
                                    ImGui::CalcTextSize(tr("Blocks")).x + ImGui::GetStyle().CellPadding.x * 2);
            ImGui::TableSetupColumn("Title");
            static const char* const names[] = {"File", "Blocks", "Title"};
            headers(names, 3);
            for (int i = 0; i < n; i++) {
                ImGui::TableNextRow(0, ROW * scale());
                ImGui::TableSetColumnIndex(0);
                ImGui::PushID(i);
                markPagingRow();
                if (skin::selectable(saves[i].name, picked == i, ImGuiSelectableFlags_SpanAllColumns)) {
                    picked = i;
                    snprintf(pick, sizeof(pick), "%s", saves[i].name);
                    char* pref = userFolder();
                    snprintf(savePath, sizeof(savePath), "%s%s.mcs", pref != NULL ? pref : "", saves[i].name);
                    SDL_free(pref);
                }
                ImGui::PopID();
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%d", saves[i].blocks);
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(saves[i].title);
            }
            ImGui::EndTable();
        }
    }
    hint("The saves on this card: choose one to export it below.");
    } // Saves

    const bool singleSaveShown = row("Single save");
    if (singleSaveShown) {
    ImGui::BeginDisabled(busy || !c->present || n < 0);
    // The field's own button imports from it; Export writes to it (or asks for a file).
    if (pathField("mcs", savePath, sizeof(savePath), 20, false, importFilters, IM_COUNTOF(importFilters), "Import",
                  false)) {
        importSave(cardSlot, savePath, false);
    }
    const bool chosen = pick[0] != '\0';
    ImGui::BeginDisabled(!chosen);
    if (ImGui::Button(tr("Export to this file")) && chosen) {
        exportSave(cardSlot, pick);
    }
    sameLineFor("Export to...");
    if (ImGui::Button(tr("Export to...")) && chosen &&
        browse(21, true, saveFilters, saveFilterCount, savePath[0] != '\0' ? savePath : NULL)) {
        // (Its answer may be there already: it is taken below, after this.)
        exportSlot = cardSlot;
        snprintf(exportName, sizeof(exportName), "%s", pick);
        snprintf(exportImage, sizeof(exportImage), "%s", c->path);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    dialogFailureLine(21);
    hint("Choose a save above to export it as an .mcs file; Import puts an .mcs save from the file on this card.");
    if (busy) {
        warning("The game is using this card right now: go back to the game and try again in a moment.");
    }
    } // Single save
    if (opt::indexing()) return;
    if (backupsShown || singleSaveShown) cardMsg.draw();

    // An export chosen in the desktop's dialog (its answer may come later): the save it was asked for,
    // whatever the menu shows by now.
    if (browsed(21, savePaths[exportSlot], sizeof(savePaths[exportSlot]))) {
        const Card& from = cards[exportSlot];
        if (from.present && strcmp(from.path, exportImage) == 0) {
            exportSave(exportSlot, exportName);
        } else {
            cardMsg.set(true, "The card in slot %d was changed or taken out; nothing exported.", exportSlot + 1);
        }
    }

    opt::plain(); // (the table closed: the popups outside it)
    if (restoreAsk) {
        ImGui::OpenPopup("Restore card");
        restoreAsk = false;
    }
    if (beginModal("Restore card")) {
        wrappedText(tr("Replace all saves in slot %d with this backup? The current card will be kept in its "
                           "backup history."), restoreSlot + 1);
        bool changed = strcmp(cards[restoreSlot].path, restoreImage) != 0;
        bool unavailable = changed || cardBusy(restoreSlot) || !cards[restoreSlot].present;
        if (unavailable) {
            warning("The card changed or is in use. Cancel and select its backup again.");
        }
        ImGui::BeginDisabled(unavailable);
        if (ImGui::Button(tr("Restore whole card"))) {
            int ok = cardRestoreBackup(restoreSlot, restoreName, msg, sizeof(msg));
            cardMsg.set(!ok, "%s", msg);
            if (ok) {
                cardPick[restoreSlot][0] = '\0';
                backupSlot = -1;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        sameLineFor("Cancel");
        if (ImGui::Button(tr("Cancel"))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (replaceAsk) {
        ImGui::OpenPopup("Replace");
        replaceAsk = false;
    }
    if (beginModal("Replace")) {
        wrappedText(tr("A save of that name is on the card in slot %d already. Replace it with the one in the file?"),
                           cardSlot + 1);
        if (ImGui::Button(tr("Replace"))) {
            importSave(cardSlot, replaceFrom, true);
            ImGui::CloseCurrentPopup();
        }
        sameLineFor("Keep the one on the card");
        if (ImGui::Button(tr("Keep the one on the card"))) {
            cardMsg.set(false, "Nothing imported");
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void cardsPageSection() {
    opt::beginPage("cards", CARDS);
    cardsSection();
#ifdef __ANDROID__
    androidBackupRows();
#endif
    opt::endPage();
}

void statesPageSection() {
    opt::beginPage("states", STATES);
    statesSection(); // states.cpp: the Save states group and its Advanced group
    opt::endPage();
}

// ---- Gameplay -----------------------------------------------------------------------------------

// A 60 Hz mode's row: the Enhanced engine's switch, or why it is not here (about, original: N_() text).
void hz60Row(const char* key, int (*get)(void), void (*set)(int), const char* about, const char* original) {
    if (!opt::settingRow(key)) return;
    if (engineThis() == ENGINE_ENHANCED) {
        int on = get() != 0 ? 1 : 0;
        int chosen = opt::valueChoice(key, on);
        if (chosen != on) set(chosen);
        hint("%s", tr(about));
        overrideNote(key);
    } else {
        ImGui::TextDisabled("%s", tr("Enhanced engine only (System > Engine)."));
        hint("%s", tr(original));
    }
}

void gameplaySection() {
    opt::beginPage("gameplay", GAMEPLAY);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Speed"), opt::NO_MAIN);
    opt::specRow("speedup");
    opt::specRow("battle_speed");
    opt::specRow("field_speed");
    opt::specRow("speedup_transitions");
    opt::specRow("ps1_frame_rate");
    // ---- every 60 Hz mode, and the motion between pictures
    opt::group(N_("60 Hz & motion"));
    if (engineThis() != ENGINE_ENHANCED) opt::mainValue(tr("Enhanced engine only (System > Engine)."), "field60"); // (hz60Row's)
    hz60Row("field60", pcGameplayField60, pcGameplaySetField60,
            N_("Fields run their logic every vblank: input every vblank, the player, sprites and camera moving every "
               "frame at their authored speed, scripts, dialogue, random encounters and effects at their authored "
               "cadence. Fields authored at 20 or 15 frames per second keep that. Takes effect at once."),
            N_("The Original engine runs fields as the PlayStation did, at 30 frames per second."));
    opt::specRow("field60slow", engineThis() == ENGINE_ENHANCED && !pcGameplayField60());
    hz60Row("worldmap60", pcGameplayWorldmap60, pcGameplaySetWorldmap60,
            N_("The world map draws every vblank: the party, vehicles, camera, clouds and dust move every frame, "
               "and the game itself (input, random encounters, the rest) runs at its authored cadence, exactly as "
               "on the PlayStation. Story scenes on the world map keep 30 frames per second. Takes effect at once."),
            N_("The Original engine runs the world map as the PlayStation did, at 30 frames per second."));
    hz60Row("battle60", pcGameplayBattle60, pcGameplaySetBattle60,
            N_("Battles move every vblank: the Gears' animation, which the game steps every other frame, and what "
               "follows it, while the battle itself (turns, damage, random rolls) runs exactly as on the PlayStation. "
               "Takes effect at once."),
            N_("The Original engine runs battles as the PlayStation did."));
    if (opt::specRow("interpolation", !speedupEnabled()) && interpolationSetting() && interpolationStandsAside())
        hint("Standing aside: the 60 Hz fields and world map already draw every vblank, so at 60 Hz or the native rate the game's own pictures are shown, with no added delay. Higher motion display rates still add pictures between.");
    if (opt::specRow("interpolation_hz", !interpolationSetting())) {
        char rateStatus[384]; presentationRateDescribe(rateStatus, sizeof(rateStatus)); hint("%s", rateStatus);
    }

    // ---- the original game's and the mods' fixes
    opt::group(N_("Fixes"));
    if (opt::specRow("original_bug_fixes")) {
        hint("Like his status screen, the item shop shows Billy's attack as 60%% of his combined handgun and "
             "shotgun power. Battle damage is unchanged.");
        hint("Shows the full Frame HP repair fuel cost, including costs of 10,000 or more. "
             "Off shows the last four digits. With fixes on, Hob-Jerky, Hob-Meat and Hob-Steak "
             "restore 50, 150 and 500 HP, and the item menu and shop show these amounts in Japanese too.");
    }
    // Detected features, including those shared with translations.
    if (gameplayModOnDisc()) {
        if (opt::specRow("perfect_works")) {
            const DiscMenuText text = discMenuText();
            hint(text.hint, discParts(text).c_str());
        }
        opt::specRow("perfect_works_fixes");
        if (opt::specRow("perfect_works_original_words") && perfectWorksOriginalWords() && !pcWordPicturesRelease())
            hint("Your unpatched US disc was not found beside these discs: Perfect Works' words stay.");
    }
    opt::specRow("deus_camera_fix");
    opt::endPage();
}

// ---- Battles ------------------------------------------------------------------------------------

void battlesSection() {
    opt::beginPage("battles", BATTLES);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Battles"));
    opt::specRow("difficulty");
    opt::specRow("battle_retry");
    opt::specRow("enemy_info");
    if (opt::settingRow("encounter_rate")) {
        int rate = pcGameplayEncounterRate();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##encounter_rate", &rate, 0, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetEncounterRate(rate);
        }
        hint("Applies while walking in fields and on the world map. 0%% turns random encounters off; 100%% is the "
             "original rate. Story battles still occur.");
        overrideNote("encounter_rate");
    }
    if (opt::settingRow("deathblow_learning")) {
        int practice = pcGameplayDeathblowLearning();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##deathblow_learning", &practice, 0, 1000, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetDeathblowLearning(practice);
        }
        hint("Practice each normal attack gives toward new deathblows. 100%% is original; 0%% adds none. "
             "Deathblows are still learned after a battle, at their original levels and in their original order.");
        overrideNote("deathblow_learning");
    }
    opt::specRow("uninterrupted_combos");
    opt::specRow("disable_battle_flashes");

    opt::group(N_("More battles"));
    opt::group(N_("Enemy stats"), opt::NO_MAIN);
    for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT; stat++) {
        if (!opt::settingRow(pcGameplayEnemyKey(stat))) continue;
        ImGui::PushID(stat);
        int percent = pcGameplayEnemyMultiplier(stat);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##enemy_stat", &percent, 25, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetEnemyMultiplier(stat, percent);
        }
        overrideNote(pcGameplayEnemyKey(stat));
        ImGui::PopID();
        hint("Multipliers apply on top of Normal or Hard, in character and Gear battles. Stats stop at their native "
             "limits; agility stops at 16. Normal with every multiplier at 100%% keeps the original balance.");
    }
    if (row("Reset difficulty")) {
        if (ImGui::Button(tr("Reset difficulty"))) {
            pcGameplaySetHardMode(0);
            for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT; stat++) pcGameplaySetEnemyMultiplier(stat, 100);
        }
        hint("Normal, and every enemy multiplier at 100%%.");
    }

    opt::group(N_("Rewards"), opt::NO_MAIN);
    for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT; reward++) {
        if (!opt::settingRow(pcGameplayRewardKey(reward))) continue;
        ImGui::PushID(100 + reward);
        int percent = pcGameplayRewardMultiplier(reward);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##reward", &percent, 0, 1000, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetRewardMultiplier(reward, percent);
        }
        overrideNote(pcGameplayRewardKey(reward));
        ImGui::PopID();
        hint("Random battles are the ones the encounter rate controls, while walking in fields and on the world map. "
             "Scripted battles are every other fight: bosses, story battles and enemies you walk into. 100%% is "
             "original, 0%% gives none. EXP includes ether EXP and reserve characters. To make up for fewer "
             "encounters, raise the random-battle rewards: try 200%% with 50%% encounters, or 400%% with 25%%.");
    }
    if (row("Reset rewards")) {
        if (ImGui::Button(tr("Reset rewards"))) {
            for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT; reward++) pcGameplaySetRewardMultiplier(reward, 100);
        }
        hint("Every reward multiplier at 100%%.");
    }

    opt::group(N_("Cheats"));
    opt::mainValue(tr("Off")); // (each is, unless some changed)
    for (int cheat = 0; cheat < PC_CHEAT_COUNT; cheat++) opt::specRow(pcGameplayCheatKey(cheat));
    if (row("Turn cheats off", nullptr, opt::SIMPLE)) {
        if (ImGui::Button(tr("Turn cheats off"))) {
            for (int cheat = 0; cheat < PC_CHEAT_COUNT; cheat++) pcGameplaySetCheat(cheat, 0);
        }
        hint("Cheats apply to the party in battle, and never in a versus match. Online, both players use the host's.");
    }

    opt::endPage();
}

// ---- Language and text --------------------------------------------------------------------------

void interfaceLanguageRow();
const char* interfaceLanguageWords(char* words, size_t size);
void translationReloadRow();

// What the port's caption tracks show besides the dialogue (the setup wizard's too: `wizard`, no setting keys).
void captionOptionRows(bool wizard) {
    bool captionText = regionalCaptionsAvailable() != 0;
    if (captionText) {
        // The setup wizard shows them without their setting keys (no changed marker, no reset).
        opt::specRow("cutscene_sound_captions", false, !wizard);
        opt::specRow("cutscene_lyrics", false, !wizard);
        opt::specRow("cutscene_invented_language", false, !wizard);
    }
}

void subtitleRows() {
    subtitleTrackRow(); // gametext.cpp: the caption tracks and the saved translations' movies
    captionLanguageRow();
    captionOptionRows(false);
}

void languageSection() {
    opt::beginPage("language", LANGUAGE);
    opt::categories(); // its groups listed, one opened at a time
    opt::group(N_("Language"));
    if (opt::previewing()) {
        char words[160];
        opt::mainValue(interfaceLanguageWords(words, sizeof words));
    }
    interfaceLanguageRow();
    translationReloadRow();
    gameTextRows(); // gametext.cpp: Game text language, plus collapsed Individual text settings & Translation sources
    nameRows();     // gametext.cpp: Names (the original English release's or a fan retranslation's spellings)

    opt::group(N_("Text"));
    opt::specRow("text_speed");
    opt::specRow("text_hold_fast");
    opt::specRow("text_auto_advance");
    opt::specRow("dialogue_backlog");

    opt::group(N_("Subtitles"));
    if (opt::previewing()) opt::mainValue(subtitlesInUse(), "cutscene_subtitles");
    subtitleRows();
    opt::endPage();
}

// ---- System -------------------------------------------------------------------------------------

// The engine choice (system/engine.h): Original, the game as the PS1 ran it,
// or Enhanced, the port's own engine. The build that is handed out
// (XG_ENGINE_BOTH) holds both engines in one executable, which runs the one
// the setting names at start (engine.c enginePass). A choice other than the
// running engine takes effect at the next launch, or now from the settings
// menu (the game ends and this same file starts again as the chosen engine,
// XG_ENGINE_PICK). A build of one engine alone starts the other engine's
// executable (xenogears or xenogears-enhanced) found beside it instead.
void engineRow(int* engine, bool live) {
    if (!(live ? opt::settingRow("engine") : row("Engine", nullptr, opt::SIMPLE))) return;
    *engine = opt::valueChoice("engine", *engine);
    hint("Original: the game exactly as the PlayStation ran it, validated frame for frame. Enhanced: the port's "
         "own engine, which may change timing, pictures and loading on purpose. Saves on the memory cards are "
         "shared; save states and rewinds belong to the engine that made them.");
    if (!live) return;
    hint("Running: the %s engine.", tr(engineTitle(engineThis())));
    if (*engine != engineThis()) {
        const char* exe = engineExecutable(*engine);
        if (exe == NULL) {
#ifdef __ANDROID__
            warning("The %s engine is not part of this app.", tr(engineTitle(*engine)));
#elif defined(XG_ENGINE_BOTH)
            warning("Saved for the next launch."); // (both engines are in this file, which could not name itself to start again)
#else
            warning("The %s engine's executable was not found beside this one (%s).", tr(engineTitle(*engine)),
                    *engine == ENGINE_ENHANCED ? "xenogears-enhanced" : "xenogears");
#endif
        } else {
            warning("Saved for the next launch.");
            char label[160];
            snprintf(label, sizeof label, tr("Restart into the %s engine now"), tr(engineTitle(*engine)));
            if (ImGui::Button(label)) {
                engineRestart(*engine);
            }
#ifdef __ANDROID__
            hint("Ends this game now: anything not saved to a memory card is lost. Then the app starts again in "
                 "the %s engine.", tr(engineTitle(*engine)));
#else
            hint("Ends this game now: anything not saved to a memory card is lost. Then %s starts with the same "
                 "arguments.", exe);
#endif
        }
    }
    overrideNote("engine");
}

const SDL_DialogFileFilter biosFilters[] = {{"BIOS images", "bin;rom"}, {"All files", "*"}};
const SDL_DialogFileFilter discFilters[] = {{"Disc images", "cue;bin;iso;img;chd;pbp"}, {"All files", "*"}};

#ifndef __ANDROID__ // there the activity picks the files (androidBiosChoose, androidDiscChoose)
char biosPath[1024];
char disc2Path[1024];
#endif
Message biosMsg, discMsg;

// Why cdSwapSetOther refused `path` as the other disc, in `msg`.
void otherDiscRefused(Message& msg, const char* path) {
    CdImageInfo info[2];
    char why[1024];
    if (cdVerifyPair(cdSwapPath(0), path, NULL, info, why, sizeof why)) msg.set(true, "%s cannot be read.", shownPath(path));
    else msg.set(true, "%s", why);
}

#ifdef __ANDROID__
// The activity's answer to androidDiscChoose (the system's file picker; system/android.h), for the
// disc question or the Other disc row: true with `path` the file opened, which the caller offers to
// cdSwapSetOther and then hands to androidDiscDone; a refusal or failure is told in `msg`.
bool androidDiscTaken(Message& msg, char* path, size_t size) {
    char taken[1200];
    int answer = androidDiscTake(path, size, taken, sizeof taken);
    if (answer == -1) {
        char* arg = strchr(taken, '|');
        if (arg != NULL) *arg++ = '\0';
        else arg = taken + strlen(taken); // ""
        if (!strcmp(taken, "cue")) msg.set(true, "%s is a cue sheet: choose the .bin file it names.", arg);
        else if (!strcmp(taken, "open")) msg.set(true, "%s cannot be opened", arg);
        else msg.set(true, "The system has no file picker");
    }
    return answer == 1;
}
#endif

// The setup screen (ui.h uiDiscSetup): its two pages and what they hold.
struct DiscSetup {
    char first[4096], other[4096], region[3];
    char imageDir[4096], biosDir[4096], bios[4096];
    PathScroll imageScroll, biosScroll;
    CdImageInfo info[2];
    CdSetupImage found[16];
    int foundCount;
    // The images in the folder to read text from (a translation's discs too, those that cannot start the game
    // included: cdSetupFindTextImages), and the wizard's translation being entered.
    CdSetupImage texts[16];
    int textCount;
    char translation[2][4096], translationName[128];
    bool enteringTranslation; // Game text language's Another translation...: its fields shown
    Message translationMessage;
    char japanese[2][4096]; // the Japanese discs for the voices, entered when they are not in the disc folder
    Message japaneseMessage;
    bool releaseSwitch; // closed for a starting disc of the other release (main.c startChosenRelease)
    bool searched, valid;
    bool searchOpened; // opened on an image: the wizard searches the folder it starts with, once (setupWizardStep1)
    bool keepOther; // `other` is empty because none was found, not by the player: a saved disc2 stays (keepSavedOther)
    Message message, biosMessage;
    bool accepted, noDisc, startupMenu, withoutBios, biosOk, askBios, chooseMode;
    char chosen[4096];
    int engine; // system/engine.h: synced with engineSetting()
} setup;

void presetsSection() {
    opt::beginPage("presets", PRESETS);
    opt::group(N_("Presets"));
    const bool simple = simpleSettings();
    opt::presetRows(simple, setup.valid && !setup.accepted ? setup.first : nullptr);
    if (!simple) {
        opt::group(N_("Reset"));
        opt::resetAllRow();
    }
    opt::endPage();
}

// A path into one of the setup's 4096-byte fields (from another of them).
void copyPath(char* dst, const char* src) {
    size_t n = strlen(src);
    n = n < 4095 ? n : 4095;
    memmove(dst, src, n);
    dst[n] = '\0';
}

// An image's edition (system/gametext.h gtImageIdentity), kept by path for the setup: a copy of an image, or
// the same image by another path, is the same edition; 0 when it cannot be read.
uint64_t imageIdentity(const char* path) {
    static std::map<std::string, uint64_t> known;
    if (path == nullptr || !path[0]) return 0;
    auto it = known.find(path);
    if (it != known.end()) return it->second;
    char why[256];
    GtImage* image = gtImageOpen(path, why, sizeof why);
    uint64_t id = gtImageIdentity(image);
    gtImageClose(image);
    return known[path] = id;
}

bool switchStartingImage();

bool verifySetup(bool allowSwitch = false) {
    if (setup.other[0]) setup.keepOther = false; // emptied after this, the player emptied it
    char why[1024];
    char first[4096], other[4096];
    if (!cdSetupPath(setup.first, first, sizeof first) || !cdSetupPath(setup.other, other, sizeof other)) {
        setup.message.set(true, "Cannot resolve the image path. Use a complete path within 4095 bytes.");
        return setup.valid = false;
    }
    snprintf(setup.first, sizeof setup.first, "%s", first);
    snprintf(setup.other, sizeof setup.other, "%s", other);
    setup.valid = cdVerifyPair(setup.first, setup.other, setup.region[0] ? setup.region : NULL,
                               setup.info, why, sizeof why) != 0;
    if (setup.valid) {
        setup.message.set(false, "Image identity and file-table checks passed%s", setup.other[0] ? tr(" for both discs") : "");
        // A translation's discs chosen to start the game: its text and movie captions now, so Game text language
        // shows it and a choice made after it stays (system/gametext.h)
        gameTextFollowDisc(setup.info[0].mod, setup.info[0].language);
    } else if (!allowSwitch || !switchStartingImage()) {
        setup.message.set(true, "%s", why);
    }
    return setup.valid;
}

// The other release's unpatched discs the search found, kept where the game reads them: for the Japanese voices and
// text (US build: japanese_disc<n>, cd/regional.h) or the English text (JP build: text_other_disc<n>,
// system/gametext.h). With none set, only a disc further down than the game looks beside its own disc. One set stays
// while its image is that release's disc of that number, a translation's too; gone or another disc, it is replaced,
// also by a disc beside the game's (a path set is used alone: cd/regional.c).
void rememberOtherDiscs() {
    const char* other = gameTextOtherRegion();
    for (int i = 0; i < setup.textCount; i++) {
        const CdSetupImage& f = setup.texts[i];
        if (f.info.mod != nullptr || strcmp(f.info.region, other) != 0) continue;
        char key[32], beside[4096];
        snprintf(key, sizeof key, !strcmp(other, "JP") ? "japanese_disc%d" : "text_other_disc%d", f.info.disc);
        const char* set = settingsGet(key);
        if (set && *set) {
            CdImageInfo info;
            char why[256];
            if (cdVerifyImage(set, &info, why, sizeof why) && !strcmp(info.region, other) && info.disc == f.info.disc)
                continue;
        } else if (!setup.first[0] || cdFindImageBeside(setup.first, other, f.info.disc, beside, sizeof beside)) {
            continue;
        }
        settingsSet(key, f.path);
        settingsSave();
        fprintf(stderr, "ui: %s Disc %d for the other release: %s\n", other, f.info.disc, f.path);
    }
}

// The searches so far: what was found beside the starting disc is looked for again after one (japaneseDiscsBeside).
unsigned textSearches;

void searchTextImages() {
    textSearches++;
    setup.textCount = cdSetupFindTextImages(setup.imageDir, setup.texts, (int)IM_COUNTOF(setup.texts));
}

// A translation's disc the search found that cannot start this build's game: its name, else NULL.
const char* translationOnly() {
    for (int i = 0; i < setup.textCount; i++) {
        const CdImageInfo& info = setup.texts[i].info;
        if (info.mod != nullptr && !info.modPlays && setup.region[0] && strcmp(info.region, setup.region) != 0)
            return info.mod;
    }
    return nullptr;
}

#ifndef __ANDROID__
// The images the setup screen's own folder search left out (cd/setup.h cdSetupSkipped), kept short (each path's
// last 255 bytes: its file name) so a later search for another purpose leaves what the screen shows as it is, and
// shown in the interface's language of the moment (cdSetupSkipLine).
struct SetupSkipped {
    struct {
        char path[256];
        int kind;
        char why[256];
    } entry[CD_SETUP_SKIP_MAX];
    int count, more;
} setupSkipped;

void setupKeepSkipped() {
    const CdSetupSkip* skip = nullptr;
    int more = 0;
    int count = cdSetupSkipped(&skip, &more);
    setupSkipped.count = 0;
    for (int i = 0; skip != nullptr && i < count && i < (int)IM_COUNTOF(setupSkipped.entry); i++) {
        auto& e = setupSkipped.entry[setupSkipped.count++];
        size_t n = strlen(skip[i].path), keep = n < sizeof e.path ? n : sizeof e.path - 1;
        memcpy(e.path, skip[i].path + n - keep, keep);
        e.path[keep] = '\0';
        e.kind = skip[i].kind;
        snprintf(e.why, sizeof e.why, "%s", skip[i].why);
    }
    setupSkipped.more = more + (count - setupSkipped.count);
}

// Each image left out, its name and why, in the screen's error colour; "(+N)" when more were.
void setupDrawSkipped() {
    if (setupSkipped.count == 0) return;
    char line[1024];
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
    for (int i = 0; i < setupSkipped.count; i++) {
        const auto& e = setupSkipped.entry[i];
        cdSetupSkipLine(e.path, e.kind, e.why, line, sizeof line);
        wrappedText("%s", line);
    }
    if (setupSkipped.more > 0) {
        snprintf(line, sizeof line, "(+%d)", setupSkipped.more);
        wrappedText("%s", line);
    }
    ImGui::PopStyleColor();
}
#endif

// While there is no BIOS: one beside the starting disc, else in the folder above it, as the game looks
// (system/krom.c). The choice to play without one stays, and so does a message shown when none is found.
void searchBiosByDisc() {
    char first[4096], found[4096];
    if (setup.biosOk || setup.withoutBios || !setup.first[0] || !cdSetupPath(setup.first, first, sizeof first)) return;
    std::string below = first, dir = parentDir(below);
    for (int up = 0; up < 2 && !dir.empty() && dir != below; up++) { // (nothing is above the root)
        if (cdSetupFindBios(dir.c_str(), found, sizeof found)) {
            copyPath(setup.biosDir, dir.c_str());
            copyPath(setup.bios, found);
            setup.biosMessage.set(false, "BIOS image: %s", found);
            setup.biosOk = true;
            return;
        }
        below = dir;
        dir = parentDir(dir);
    }
}

// True when the search picked this release's starting disc.
bool searchImages() {
    char dir[4096];
    if (!cdSetupPath(setup.imageDir, dir, sizeof dir)) dir[0] = '\0';
    snprintf(setup.imageDir, sizeof setup.imageDir, "%s", dir);
    setup.foundCount = cdSetupFindImages(dir, setup.found, (int)IM_COUNTOF(setup.found));
#ifndef __ANDROID__
    setupKeepSkipped();
#endif
    setup.searched = true;
    searchTextImages();
    int first, other;
    const bool picked = cdSetupPick(setup.found, setup.foundCount, setup.region[0] ? setup.region : NULL,
                                    &first, &other);
    if (picked) {
        copyPath(setup.first, setup.found[first].path);
        copyPath(setup.other, other >= 0 ? setup.found[other].path : "");
        if (verifySetup()) searchBiosByDisc();
        rememberOtherDiscs();
    }
    setup.keepOther = !setup.other[0];
    return picked;
}

void noSetupImages() {
    const char* dir = setup.imageDir;
    if (const char* translated = translationOnly()) {
        if (!strcmp(setup.region, "JP"))
            setup.message.set(true, "Only a translation's discs are in %s (%s). Put your unpatched Japanese discs in "
                                    "this folder too: the game starts from them, and the translation is chosen "
                                    "under Game text language.", dir, translated);
        else
            setup.message.set(true, "Only a translation's discs are in %s (%s). Put your unpatched US discs in this "
                                    "folder too: the game starts from them, and the translation is chosen under "
                                    "Game text language.", dir, translated);
    } else {
        setup.message.set(true, setup.foundCount > 0 ? "No %s Xenogears image in %s or the folders in it (only "
                                                       "another release's)."
                                                     : "No%s Xenogears image in %s or the folders in it.",
                          setup.region[0] && setup.foundCount > 0 ? setup.region : "", dir[0] ? dir : tr("that folder"));
    }
}

bool switchToOnlyRelease();

// Only a search the player requested can close the menu for the other release.
void searchDiscFolder() {
    if (!searchImages() && !switchToOnlyRelease()) noSetupImages();
}

void checkBios() {
    makeWhole(setup.bios, sizeof setup.bios); // (typed, not used yet)
    setup.biosOk = cdSetupIsBios(setup.bios);
}

// The BIOS folder searched (or the path given, a BIOS image itself).
void searchBios() {
    char dir[4096], found[4096];
    if (!cdSetupPath(setup.biosDir, dir, sizeof dir)) dir[0] = '\0';
    snprintf(setup.biosDir, sizeof setup.biosDir, "%s", dir);
    if (cdSetupFindBios(dir, found, sizeof found)) {
        snprintf(setup.bios, sizeof setup.bios, "%s", found);
        setup.withoutBios = false;
        setup.biosMessage.set(false, "BIOS image: %s", found);
    } else {
        setup.biosMessage.set(true, "No PS1 BIOS image (scph5501.bin, scph1001.bin... 512 KB) in %s.",
                              dir[0] ? dir : tr("that folder"));
    }
    checkBios();
}

// No other disc was found: the saved disc2 stays as it is (cdSwapInit skips one that is gone or no pair), unless it
// is the other disc of another edition than the starting one.
bool keepSavedOther() {
    if (!setup.keepOther || setup.other[0]) return false;
    const char* saved = settingsGet("disc2");
    CdImageInfo info[2];
    char why[1024];
    if (saved == nullptr || !saved[0] || !cdVerifyPair(setup.first, saved, NULL, info, why, sizeof why)) return true;
    return strcmp(info[0].mod ? info[0].mod : "", info[1].mod ? info[1].mod : "") == 0;
}

bool acceptSetup() {
    if (!verifySetup()) return false;
    checkBios();
    if (!setup.biosOk && !setup.withoutBios) {
        setup.askBios = true; // the explicit choice to go on without one (drawSetupSection's modal)
        return false;
    }
    if (setup.noDisc) {
        // main.c opens it (nothing is in the drive yet).
        snprintf(setup.chosen, sizeof setup.chosen, "%s", setup.first);
        if (!keepSavedOther()) settingsSet("disc2", setup.other);
    } else {
        if (!cdInsertDisc(setup.first)) {
            setup.message.set(true, "Cannot reopen the starting image. Check its files and try again.");
            return false;
        }
        cdSwapInit(setup.first); // (reads disc2)
        if (!keepSavedOther() && !cdSwapSetOther(setup.other)) {
            setup.message.set(true, "Cannot use the other image. Check its files and try again.");
            return false;
        }
    }
    settingsDescribe("disc", "disc: the starting disc image (XG_DISC overrides for one run)");
    settingsSet("disc", setup.first);
    if (!(setup.biosOk ? kromSetBios(setup.bios) : kromSetBios("none"))) {
        setup.biosMessage.set(true, "%s is not a 512 KB PS1 BIOS image.", setup.bios);
        return false;
    }
    if (!settingsSave()) setup.message.set(true, "Starting with these images; settings could not be saved.");
    setup.accepted = true;
    return true;
}

// The menu's and the extras' language (l10n.h), each name in its own
// language (never translated).
const char* interfaceLanguageWords(char* words, size_t size) {
    const char* name = l10nLanguageName(l10nLanguage());
    if (!l10nIsAutomatic()) return name;
    snprintf(words, size, tr("Automatic (%s)"), name);
    return words;
}

void interfaceLanguageRow() {
    if (opt::settingRow("ui_language")) {
        int count = l10nLanguageCount(), now = l10nLanguage();
        bool automatic = l10nIsAutomatic();
        char words[160];
        if (skin::beginCombo("##ui_language", interfaceLanguageWords(words, sizeof words), ImGuiComboFlags_HeightLarge)) {
            if (skin::comboItem(tr("Automatic"), automatic) && !automatic) l10nSetLanguage(L10N_AUTOMATIC);
            if (automatic) ImGui::SetItemDefaultFocus();
            for (int i = 0; i < count; i++) {
                const char* name = l10nLanguageName(i);
                bool selected = !automatic && now == i;
                ImGui::PushID(i);
                if (skin::comboItem(name, selected) && !selected) l10nSetLanguage(i);
                if (selected) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        hint("Automatic follows your system language.");
        overrideNote("ui_language");
    }
}

void translationReloadRow() {
    if (row("Translations", nullptr, opt::SIMPLE)) {
        if (ImGui::Button(tr("Reload"))) l10nReload();
        hint("Your own translations: a gettext .po file in the save folder's lang folder (tools/l10n.py makes one). "
             "Reload reads them again after an edit.");
    }
}

// This menu's own look (skin.h; they were Display's).
void menuLookRows() {
    if (opt::settingRow("menu_scale")) {
        // In steps of 10 (a value set in settings.ini shows as it is).
        // A choice made from a list, so the menu does not change size under the mouse while it drags.
        static bool rescaled; // the menu changed size last frame: this row back in view
        int percent = skin::scalePercent();
        char now[16];
        snprintf(now, sizeof(now), "%d%%", percent);
        static const char* const scaleNames[] = {"50%",  "60%",  "70%",  "80%",  "90%",  "100%", "110%", "120%",
                                                 "130%", "140%", "150%", "160%", "170%", "180%", "190%", "200%"};
        ImGui::SetNextItemWidth(comboWidth(scaleNames, (int)IM_COUNTOF(scaleNames), now));
        int chosen = percent;
        if (skin::beginCombo("##menuscale", now)) {
            for (int p = skin::SCALE_MIN; p <= skin::SCALE_MAX; p += 10) {
                char name[16];
                snprintf(name, sizeof(name), "%d%%", p);
                if (skin::comboItem(name, p == percent)) chosen = p;
                if (p == percent) ImGui::SetItemDefaultFocus();
            }
            skin::endCombo();
        }
        if (rescaled) {
            ImGui::SetScrollHereY(0.5f);
            rescaled = false;
        }
        if (chosen != percent) {
            skin::setScalePercent(chosen);
            rescaled = true;
        }
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window(), &pw, &ph);
        float base = (float)skin::unitFor(pw, ph), unit = skin::menuUnitFor(pw, ph);
        hint("Scales the whole menu to %d%% of its base size (100%% uses whole pixels for the sharpest image).", percent);
        if (fabsf(unit - base * percent / 100.0f) > 0.01f) {
            if (unit > base * percent / 100.0f) {
                hint("In this window it goes no smaller than %d%% (a window pixel for each of the game's).",
                     (int)lroundf(unit * 100.0f / base));
            } else {
                hint("In this window it goes no larger than %d%% (the game's 320 x 216 screen filling it).",
                     (int)lroundf(unit * 100.0f / base));
            }
        }
        overrideNote("menu_scale");
    }

    if (opt::settingRow("menu_font_scale")) {
        static const int fontSteps[] = {75, 80, 85, 90, 95, 100, 110, 120, 130, 140, 150};
        int percent = skin::fontScalePercent();
        char now[16];
        snprintf(now, sizeof now, "%d%%", percent);
        int chosen = percent;
        if (skin::beginCombo("##menufontscale", now)) {
            for (int step : fontSteps) {
                char label[16];
                snprintf(label, sizeof label, "%d%%", step);
                if (skin::comboItem(label, step == percent)) chosen = step;
                if (step == percent) ImGui::SetItemDefaultFocus();
            }
            skin::endCombo();
        }
        if (chosen != percent) {
            skin::setFontScalePercent(chosen);
        }
        hint("Changes the text size without resizing the menu.");
        overrideNote("menu_font_scale");
    }

    opt::specRow("menu_preview");
    opt::specRow("menu_dark");
    opt::specRow("menu_desc_autoscroll");
    opt::specRow("menu_on_startup");
    opt::specRow("menu_reopen");
}

void aboutRows(); // System's About group (below)

const char* const settingsModeNames[] = {N_("Simple"), N_("Advanced")};

void saveSettingsMode(int chosen) {
    settingsSet("menu_mode", chosen == 0 ? "simple" : "advanced");
    settingsSave();
}

void settingsModeRow() {
    if (!row("Settings mode", nullptr, opt::SIMPLE)) return;
    const int current = simpleSettings() ? 0 : 1;
    ImGui::BeginDisabled(opt::indexing() || opt::filtering());
    const int chosen = opt::listChoice("##settings_mode", settingsModeNames, 2, current);
    ImGui::EndDisabled();
    if (chosen != current && !opt::indexing() && !opt::filtering()) {
        saveSettingsMode(chosen);
        opt::opened();
    }
    hint("Simple shows the settings most players need, Advanced every one. A setting not shown keeps its value.");
}

void systemSection() {
    opt::beginPage("system", SYSTEM);
    opt::categories(); // its groups listed, one opened at a time

    opt::group(N_("Engine"));
    int engine = engineSetting() >= 0 ? engineSetting() : engineThis();
    int chosenEngine = engine;
    engineRow(&chosenEngine, true);
    if (chosenEngine != engine) engineSetSetting(chosenEngine);

#ifdef XG_UPDATER
    updatesRows(); // updates.cpp: a newer version, the update check's setting, its last check
#endif

    opt::group(N_("This menu"));
    opt::mainValue(tr(settingsModeNames[simpleSettings() ? 0 : 1]));
    settingsModeRow();
    menuLookRows();

    opt::group(N_("Discs and BIOS"));
    if (opt::previewing()) {
        const int other = cdSwapOtherNumber();
        char disc[32];
        snprintf(disc, sizeof disc, tr("Disc %d"), 3 - other);
        opt::mainValue(other != 0 ? disc : "-"); // the disc in the drive (Current disc: "-" without one)
    }
#ifdef __ANDROID__
    androidDiscRow();
    // The activity holds the choice and opens the file (XgActivity: a file chosen here, else none
    // when so chosen, else the disc folder's), read where it is (system/android.c).
    if (opt::settingRow("bios")) {
        char shown[1024], taken[1024];
        androidActivityText("biosName", shown, sizeof shown);
        pathText(kromPath() == NULL ? NULL : shown[0] ? shown : kromPath(),
                 "None read: the save titles on the memory card screens and the text that scrolls over some "
                 "scenes are blank");
        int answer = androidBiosTake(taken, sizeof taken);
        if (answer == 1) {
            biosMsg.set(false, "Kanji glyphs from %s", taken);
        } else if (answer == -1) {
            char* arg = strchr(taken, '|');
            if (arg != NULL) *arg++ = '\0';
            else arg = taken + strlen(taken); // ""
            if (!strcmp(taken, "notbios")) biosMsg.set(true, "%s is not a 512 KB PS1 BIOS image", arg);
            else if (!strcmp(taken, "nofolder")) biosMsg.set(true, "No BIOS image (a 512 KB .bin) in the disc folder %s", arg);
            else if (!strcmp(taken, "open")) biosMsg.set(true, "%s cannot be opened", arg);
            else biosMsg.set(true, "The system has no file picker");
        }
        if (ImGui::Button(tr("Choose a BIOS file"))) androidBiosChoose();
        sameLineFor("Use the disc folder's");
        if (ImGui::Button(tr("Use the disc folder's"))) androidBiosFromFolder();
        sameLineFor("None##bios");
        if (ImGui::Button(tr("None##bios"))) {
            androidBiosNone();
            biosMsg.set(false, "No BIOS: the kanji glyphs are blank");
        }
        biosMsg.draw();
        hint("Only the font in the BIOS image is used (save titles, some text over movies): a file chosen here, else "
             "a 512 KB .bin in the disc folder. It is read where it is and never copied.");
    }
#else
    const char* const biosHint =
        N_("Only the font in the BIOS image is used (save titles, some text over movies). The image is read where it "
           "is and never copied.");
    if (opt::settingRow("bios", nullptr, true, biosHint)) {
        const char* const noBiosMessage = N_("No BIOS: the kanji glyphs are blank");
        pathText(kromPath(), "None read: the save titles on the memory card screens and the text that scrolls over some "
                             "scenes are blank");
        if (pathField("bios", biosPath, sizeof(biosPath), 30, false, biosFilters, 2, "Use")) {
            if (!kromSetBios(biosPath)) {
                biosMsg.set(true, "%s is not a 512 KB PS1 BIOS image", biosPath);
            } else if (strcmp(biosPath, "none") == 0) {
                biosMsg.set(false, noBiosMessage);
            } else {
                biosMsg.set(false, "Kanji glyphs from %s", biosPath);
            }
        }
        if (ImGui::Button(tr("Look beside the disc"))) {
            if (kromSetBios("")) {
                biosMsg.set(false, "Kanji glyphs from %s", kromPath());
            } else {
                biosMsg.set(true, "No BIOS image beside the disc or in the save folder");
            }
        }
        sameLineFor("None##bios");
        if (ImGui::Button(tr("None##bios"))) {
            kromSetBios("none");
            biosMsg.set(false, noBiosMessage);
        }
        biosMsg.draw();
        hint(biosHint);
        overrideNote("bios");
    }
#endif

    if (row("Current disc", nullptr, opt::SIMPLE)) {
        pathText(cdSwapPath(0), "-");
        hint("The disc image in the drive now.");
        if (cdDiscCooked())
            warning("A 2048-byte ISO image: the movies play with part of their sound filled in. A .cue/.bin image "
                    "of the disc plays all of it.");
        // A modified disc (system/gamedata.h, xg-mrj.4.11): what of its mod plays here.
        const DiscMenuText text = discMenuText();
        if (text.current) {
            char title[256], line[2048];
            snprintf(title, sizeof title, tr(text.title), portDataReport()->mod);
            snprintf(line, sizeof line, tr(text.current), discParts(text).c_str());
            warning("%s %s", title, line);
        }
    }
    const char* const otherDiscHint =
        N_("Swapping works while the game asks for a disc (\"insert disc\"); F2 does the same. The game asks for disc 2 "
           "at the end of disc 1, and for the other disc when a save from it is loaded. A swap at any other time would "
           "break the game, as opening the lid mid-game does on a PS1.");
    if (opt::settingRow("disc2", "disc_swap", true, otherDiscHint)) {
        pathText(cdSwapPath(1), "None found: set the other disc's image");
#ifdef __ANDROID__
        // The activity opens the file (the folder's images come from the loader; there is no
        // image "beside" a descriptor, so no Default here).
        if (ImGui::Button(tr("Choose its image..."))) androidDiscChoose();
        char chosen[64];
        if (androidDiscTaken(discMsg, chosen, sizeof chosen)) {
            if (cdSwapSetOther(chosen)) discMsg.set(false, "Other disc: %s", shownPath(chosen));
            else otherDiscRefused(discMsg, chosen);
            androidDiscDone(chosen); // kept for the next starts, or closed
        }
#else
        if (pathField("disc2", disc2Path, sizeof(disc2Path), 31, false, discFilters, 2, "Use")) {
            if (cdSwapSetOther(disc2Path)) {
                discMsg.set(false, "Other disc: %s", disc2Path);
            } else {
                otherDiscRefused(discMsg, disc2Path);
            }
        }
        if (ImGui::Button(tr("Default##disc2"))) {
            cdSwapSetOther("");
            discMsg.set(false, cdSwapPath(1) != NULL ? "Other disc: the image beside the first one"
                                                     : "No image beside the first one");
        }
#endif
        sameLineFor("Swap discs now");
        ImGui::BeginDisabled(cdSwapPath(1) == NULL || !cdSwapWanted());
        if (ImGui::Button(tr("Swap discs now"))) {
            if (cdSwapRequest() > 0) {
                discMsg.set(false, "Swapped: the drive has %s", shownPath(cdSwapPath(0)));
            } else {
                discMsg.set(true, "Could not swap discs");
            }
        }
        ImGui::EndDisabled();
        discMsg.draw();
        hint(otherDiscHint);
#ifdef __ANDROID__
        hint("A file chosen here is read where it is and used again at the next starts; one in the disc folder "
             "comes first.");
#endif
        overrideNote("disc2");
    }
    if (opt::specRow("disc_swap")) {
#ifdef __ANDROID__
        hint("The other disc is found in the disc folder whatever its file name; if it is not there, the game asks "
             "you to choose it.");
#else
        hint("The other disc is found beside the first one whatever its file name; if none is, the game asks you "
             "to choose it.");
#endif
    }

    opt::group(N_("Advanced"), opt::NO_MAIN);
    opt::specRow("pause_minimized");
    if (row("Settings file")) {
        pathText(settingsPath(), "None (XG_SETTINGS=none): nothing is kept");
        hint("Every change here is written to it at once. XG_<KEY> in the environment overrides a key for one run.");
    }
    if (row("Save folder")) {
        char* folder = userFolder(); // (settings.h: XG_DATA_DIR, a portable copy's, or the usual one)
        pathText(folder, "None: nothing is kept");
#ifndef __ANDROID__ // the app's own folder: no file manager opens it
        if (folder != nullptr && ImGui::Button(tr("Open the folder"))) {
            std::string url = "file://";
#ifdef _WIN32
            url += "/";
#endif
            url += folder;
            SDL_OpenURL(url.c_str());
        }
#endif
        SDL_free(folder);
        char why[2600];
        if (userFolderMode(why, sizeof why) == USER_FOLDER_PORTABLE_FAILED) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
            wrappedText(tr("portable.txt is beside the game, but its folder cannot be used: %s"), why);
            ImGui::PopStyleColor();
        }
#ifndef __ANDROID__
        hint("Settings, memory cards, save states and caches. A file named portable.txt beside the game keeps them "
             "in a userdata folder there instead, for a portable copy.");
#endif
    }

    opt::group(N_("About"), opt::STACKED);
    if (opt::previewing()) opt::mainValue(releaseVersion()[0] ? releaseVersion() : tr("a development build"));
    aboutRows();
    opt::endPage();
}

// ---- About (System's About group) ---------------------------------------------------------------

char deviceLine[320] = "-";

// A licence's text as paragraphs: its hard line breaks joined, so it wraps
// to the pane (blank lines and numbered clauses stay).
const char* reflow(const char* text, char* out, size_t size) {
    size_t o = 0;
    for (const char* p = text; *p != '\0' && o + 1 < size; p++) {
        if (*p == '\r') {
            continue;
        }
        if (*p == '\n' && p[1] != '\n' && p[1] != '\0' && !(p[1] >= '0' && p[1] <= '9' && p[2] == '.') &&
            o > 0 && out[o - 1] != '\n') {
            out[o++] = ' ';
            while (p[1] == ' ') {
                p++; /* the next line's indent */
            }
            continue;
        }
        out[o++] = *p;
    }
    out[o] = '\0';
    return out;
}

void aboutRows() {
    if (row("This build", nullptr, opt::SIMPLE)) {
#ifdef VERSION_JP
        const char* game = tr("Japanese version (SLPS-01160)");
#else
        const char* game = tr("US version (SLUS-00664)");
#endif
        wrappedText(tr("Xenogears PC port, %s"), game);
        wrappedText(tr("Build %s, %s, %s"), XG_BUILD_REV, XG_BUILD_DAY, XG_BUILD_TYPE);
        // How this copy was installed (system/release.h): what an update of it would replace.
        static const char* const kindTitle[RELEASE_KINDS] = {
            N_("a development build"), N_("Linux tarball"),  N_("Windows zip"),    N_("Windows installer"),
            N_("Android app"),         N_("Ubuntu package"), N_("Arch package"),   N_("Gentoo package"),
        };
        if (releaseKind() == RELEASE_DEV) {
            wrappedText("%s", tr("Not a release: a development build"));
        } else {
            wrappedText(tr("Release %s, %s"), releaseVersion(), tr(kindTitle[releaseKind()]));
        }
#ifdef XG_ENGINE_BOTH // one executable with both engines (port/CMakeLists.txt XG_ENGINE=both)
        wrappedText(tr("Engine: %s (%s)"), tr(engineTitle(engineThis())),
                           engineThis() == ENGINE_ENHANCED ? "xenogears, engine/" : "xenogears, src/");
#else
        wrappedText(tr("Engine: %s (%s)"), tr(engineTitle(engineThis())),
                           engineThis() == ENGINE_ENHANCED ? "xenogears-enhanced, engine/" : "xenogears, src/");
#endif
#if defined(__clang__)
        wrappedText(tr("Compiler: clang %s"), __clang_version__);
#elif defined(__GNUC__)
        wrappedText(tr("Compiler: GCC %s"), __VERSION__);
#endif
        int sdl = SDL_GetVersion();
        wrappedText(tr("SDL %d.%d.%d (built with %d.%d.%d), video %s, audio %s"), SDL_VERSIONNUM_MAJOR(sdl),
                    SDL_VERSIONNUM_MINOR(sdl), SDL_VERSIONNUM_MICRO(sdl), SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
                    SDL_MICRO_VERSION, SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "-",
                    SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "-");
        wrappedText(tr("Vulkan: %s"), deviceLine);
        wrappedText(tr("Dear ImGui %s"), ImGui::GetVersion());
        hint("The game's code is rebuilt from the original as C (a matching decompilation); its data is read from "
             "your own disc. Keep this build for your own use.");
    }
    if (row("Licences", nullptr, opt::SIMPLE)) {
        // The GPL's "Appropriate Legal Notices" (GPLv3 section 0 and 5d): who
        // holds the copyright, that there is no warranty, and where the licence is.
        wrappedText(tr("Xenogears PC port. Copyright (C) 2026 carl. This program is free software under the GNU "
                           "General Public License, version 3 or any later version, and comes with ABSOLUTELY NO "
                           "WARRANTY; see the licence below. The licence does not cover Xenogears itself: the game's "
                           "data comes from your own discs."));
        static char portText[sizeof(xgLicensePort)];
        if (portText[0] == '\0') {
            reflow(xgLicensePort, portText, sizeof(portText));
        }
        markBlock();
        if (ImGui::CollapsingHeader(tr("Xenogears PC port (GNU GPL v3 or later)"))) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(portText);
            ImGui::PopTextWrapPos();
        }
        ImGui::Spacing();
        textLines("Licences of the libraries in this program");
        static char sdlText[sizeof(xgLicenseSdl)], imguiText[sizeof(xgLicenseImgui)], fontText[sizeof(xgLicenseJukeboxFont)];
        if (sdlText[0] == '\0') {
            reflow(xgLicenseSdl, sdlText, sizeof(sdlText));
            reflow(xgLicenseImgui, imguiText, sizeof(imguiText));
            reflow(xgLicenseJukeboxFont, fontText, sizeof(fontText));
        }
        markBlock();
        if (ImGui::CollapsingHeader(tr("Binaural headphone measurements"))) {
            wrappedText("%s", "HRTF Measurements of a KEMAR Dummy-Head Microphone, Bill Gardner and Keith Martin. "
                                "Copyright 1994 MIT Media Laboratory. Use is permitted with attribution to the authors. "
                                "https://sound.media.mit.edu/resources/KEMAR.html");
        }
        markBlock();
        if (ImGui::CollapsingHeader(tr("SDL 3 (zlib licence)"))) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(sdlText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
        if (ImGui::CollapsingHeader(tr("Dear ImGui (MIT licence)"))) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(imguiText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
        if (ImGui::CollapsingHeader(tr("libchdr, Zstandard, miniz, LZMA SDK and dr_flac (BSD, MIT and public domain; "
                                       ".chd discs)"))) {
            static char chdText[sizeof(xgLicenseChd)];
            if (chdText[0] == '\0') {
                reflow(xgLicenseChd, chdText, sizeof(chdText));
            }
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(chdText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
#ifdef XG_LICENSE_GLSLANG
        if (ImGui::CollapsingHeader(tr("Khronos glslang (BSD, MIT, Apache 2.0; shader presets)"))) {
            static char glslangText[sizeof(xgLicenseGlslang)];
            if (glslangText[0] == '\0') {
                reflow(xgLicenseGlslang, glslangText, sizeof(glslangText));
            }
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(glslangText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
#endif
#ifdef XG_LICENSE_DAV1D
        if (ImGui::CollapsingHeader(tr("dav1d (BSD 2-clause licence; AV1 movie videos)"))) {
            static char dav1dText[sizeof(xgLicenseDav1d)];
            if (dav1dText[0] == '\0') {
                reflow(xgLicenseDav1d, dav1dText, sizeof(dav1dText));
            }
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(dav1dText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
#endif
#ifdef XG_LICENSE_LIBCXX
        if (ImGui::CollapsingHeader(tr("LLVM libc++ and libunwind (Apache 2.0, LLVM exceptions)"))) {
            static char libcxxText[sizeof(xgLicenseLibcxx)];
            if (libcxxText[0] == '\0') {
                reflow(xgLicenseLibcxx, libcxxText, sizeof(libcxxText));
            }
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(libcxxText);
            ImGui::PopTextWrapPos();
        }
        markBlock();
#endif
        if (ImGui::CollapsingHeader(tr("Japanese font of the OST titles and this menu (SIL Open Font Licence)"))) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(fontText);
            ImGui::PopTextWrapPos();
        }
        hint("Vulkan is reached through the system's own loader. The right stick or the mouse wheel scrolls.");
    }
}

// ---- the missing disc's question (menu.h drawDiscQuestion; cd.h cdSwapTakeMissing) -------------

bool discAskFocus;
Message discAskMsg;

// The image chosen as the other disc, and in it goes (the game waits for it): true when it went in.
bool discAskPut(const char* path) {
    if (!cdSwapSetOther(path)) {
        otherDiscRefused(discAskMsg, path);
        return false;
    }
    int disc = cdSwapOtherNumber();
    if (cdSwapRequest() <= 0) {
        discAskMsg.set(true, "Could not put %s in the drive.", shownPath(path));
        return false;
    }
    fprintf(stderr, "ui: disc question: %s went in\n", shownPath(path));
    if (disc == 1 || disc == 2) presentNotice(N_("Disc %d is in"), disc);
    else presentNotice(N_("The other disc is in"));
    return true;
}

#ifndef __ANDROID__
enum { DISC_ASK_IMAGE = 960, DISC_ASK_FOLDER = 961 }; // the browser's answers (browsed)

// The image chosen in the browser as the other disc, and in it goes: true when it went in.
bool discAskUse(const char* chosen) {
    char path[4096];
    if (!cdSetupPath(chosen, path, sizeof path)) {
        discAskMsg.set(true, "Cannot resolve the image path. Use a complete path within 4095 bytes.");
        return false;
    }
    return discAskPut(path);
}

// A folder searched for the disc the game waits for (as the setup's search: the folder and the
// folders in it, three levels down), and in it goes: true when it went in.
bool discAskSearch(const char* chosen) {
    char dir[4096], why[256];
    if (!cdSetupPath(chosen, dir, sizeof dir)) dir[0] = '\0';
    static CdSetupImage found[16];
    int count = cdSetupFindImages(dir, found, (int)IM_COUNTOF(found));
    int want = cdSwapOtherNumber();
    CdImageInfo drive;
    if (cdSwapPath(0) != NULL && cdVerifyImage(cdSwapPath(0), &drive, why, sizeof why)) {
        for (int i = 0; i < count; i++) {
            if (!strcmp(found[i].info.region, drive.region) && found[i].info.disc == want) return discAskUse(found[i].path);
        }
    }
    discAskMsg.set(true, "No Disc %d of this release in %s or the folders in it.", want, dir[0] ? dir : tr("that folder"));
    return false;
}
#endif

} // namespace

// ---- menu.h ---------------------------------------------------------------------------------

void discQuestionOpened() {
    discAskFocus = true;
    discAskMsg.text[0] = '\0';
}

// A window of its own placed as the game's message box, as the update question's (updates.cpp).
bool drawDiscQuestion() {
    if (discAskFocus) {
        ImGui::SetNextWindowFocus(); // the cursor on its first button
        discAskFocus = false;
    }
    bool done = false, later = false;
    int want = cdSwapOtherNumber();
    nextModal();
    ImGui::Begin("##disc-question", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    modalStyleEnd();
    skin::frameWindow(true);
    if (want == 1 || want == 2) {
        char line[160];
        snprintf(line, sizeof line, tr("The game asks for Disc %d."), want);
        textLines(line);
    } else {
        textLines("The game asks for the other disc.");
    }
    ImGui::Spacing();
#ifdef __ANDROID__
    textLines("It is not in your disc folder. Choose its image (the .bin file): it goes in at once and is used "
              "again at the next starts.");
    ImGui::Spacing();
    if (ImGui::Button(tr("Choose its image..."))) androidDiscChoose();
    sameLineFor("Not now");
    later = ImGui::Button(tr("Not now"));
    char chosen[64];
    if (androidDiscTaken(discAskMsg, chosen, sizeof chosen)) {
        done = discAskPut(chosen);
        androidDiscDone(chosen); // kept for the next starts, or closed
    }
    discAskMsg.draw();
#else
    wrappedText(tr("No image of it was found beside %s."), shownPath(cdSwapPath(0)));
    textLines("Choose its image (.cue, .bin, .iso, .chd or .pbp), or a folder to search. It goes in at once and is "
              "used again at the next starts.");
    ImGui::Spacing();
    ImGui::BeginDisabled(dialogOpen());
    bool row = buttonsFitOneRow({"Choose its image...", "Search a folder...", "Not now"});
    if (ImGui::Button(tr("Choose its image..."))) browse(DISC_ASK_IMAGE, false, discFilters, 2, cdSwapPath(0));
    if (row) ImGui::SameLine();
    if (ImGui::Button(tr("Search a folder..."))) browseFolder(DISC_ASK_FOLDER, cdSwapPath(0));
    if (row) ImGui::SameLine();
    later = ImGui::Button(tr("Not now"));
    ImGui::EndDisabled();
    char chosen[4096];
    if (browsed(DISC_ASK_IMAGE, chosen, sizeof chosen) && discAskUse(chosen)) done = true;
    if (!done && browsed(DISC_ASK_FOLDER, chosen, sizeof chosen) && discAskSearch(chosen)) done = true;
    dialogFailureLine(DISC_ASK_IMAGE);
    dialogFailureLine(DISC_ASK_FOLDER);
    discAskMsg.draw();
#endif
    // Esc and the cancel button belong to the browser while it is open.
    if (!done && !dialogOpen() &&
        (later || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        fprintf(stderr, "ui: disc question: not now (the game waits)\n");
        if (!later) sfx::play(sfx::BACK);
        done = true;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
    textLines("Not now: the game waits on its screen. F1, System, Discs and BIOS sets the image later; it goes in "
              "then.");
    ImGui::PopStyleColor();
#ifndef __ANDROID__
    drawBrowser();
#endif
    ImGui::End();
    return done;
}

// What the section list shows of the section under its cursor (sectionPreview), kept between frames.
static struct {
    SectionPreview shown;
    int section = -1;  // shown's
    bool again = true; // to be read again: the menu opened, or some save slots are still to be read
    unsigned settings = 0; // settingsRevision, l10nSerial and ImGui's frame count when it was read
    int language = 0, frame = 0;
} listed;

void sectionsOpened(bool keepPlace) {
    opt::opened(keepPlace);
    setup.noDisc = cdDiscSectorCount() == 0;
    listed.again = true;
    readWindowSize();
    cap.active = false;
    touchKeptOpen = false;
    backupSlot = -1;
    cardMsg.text[0] = imageMsg.text[0] = biosMsg.text[0] = discMsg.text[0] = aspectMsg.text[0] = '\0';
    regionalMsg[0].text[0] = regionalMsg[1].text[0] = '\0';
    if (GImGui != nullptr) statesOpened(); // Only a live menu context can have Save states popups to close.
}

// The system's first language is Japanese (SDL's preferred locales, as Automatic's interface language reads them).
static bool systemJapanese() {
    int count = 0;
    SDL_Locale** locales = SDL_GetPreferredLocales(&count);
    const bool japanese = locales != nullptr && count > 0 && locales[0]->language != nullptr &&
                          SDL_strcasecmp(locales[0]->language, "ja") == 0;
    SDL_free(locales);
    return japanese;
}

void discSetupOpened(const char* region, bool noDisc, bool startupMenu) {
    setup = {};
    setup.noDisc = noDisc;
    setup.startupMenu = startupMenu;
    // Existing profiles may predate the mode preference. Release hand-offs
    // also have a settings file, since the departing setup saves the disc.
    const char* profile = settingsPath();
    setup.chooseMode = !startupMenu && (!profile || !SDL_GetPathInfo(profile, nullptr)) &&
                       !settingsGet("menu_mode");
    setup.engine = engineSetting() >= 0 ? engineSetting() : engineThis();
    const char* first = noDisc ? settingsGet("disc") : cdSwapPath(0);
    snprintf(setup.first, sizeof setup.first, "%s", first ? first : "");
    snprintf(setup.other, sizeof setup.other, "%s", !noDisc && cdSwapPath(1) ? cdSwapPath(1) : "");
    setup.keepOther = noDisc;
    snprintf(setup.region, sizeof setup.region, "%s", region ? region : "");
    // The folders: the starting image's (or its folder's folder: one a disc).
    std::string where = parentDir(setup.first);
    if (where != setup.first && !where.empty()) {
        std::string above = parentDir(where);
        snprintf(setup.imageDir, sizeof setup.imageDir, "%s",
                 (above != where && strstr(where.c_str(), "Disc") != nullptr ? above : where).c_str());
    }
    const char* bios = kromPath() != nullptr ? kromPath() : settingsGet("bios");
    snprintf(setup.bios, sizeof setup.bios, "%s", bios && strcmp(bios, "none") != 0 ? bios : "");
    setup.withoutBios = bios != nullptr && strcmp(bios, "none") == 0;
    std::string biosDir = parentDir(setup.bios[0] ? setup.bios : setup.first);
    snprintf(setup.biosDir, sizeof setup.biosDir, "%s", biosDir.c_str());
    checkBios();
    if (!setup.biosOk && !setup.withoutBios && setup.biosDir[0]) {
        searchBios(); // beside the image, as the game would look
        if (!setup.biosOk && !setup.bios[0]) setup.biosMessage.text[0] = '\0'; // none was set: nothing is wrong
    }
    searchBiosByDisc();
    // The other release's setup screen, opened for a starting disc of this one: the folder it searched.
    const char* searched = envText("XG_SETUP_FOLDER");
    if (searched != nullptr && searched[0]) snprintf(setup.imageDir, sizeof setup.imageDir, "%s", searched);
    setup.searchOpened = setup.first[0] && setup.imageDir[0];
    if (setup.first[0]) verifySetup();
    else if (setup.imageDir[0] && !searchImages()) noSetupImages();
    // The control scheme before the player chooses one: the Japanese layout on a Japanese system.
    // (The Japanese release starts on it anyway, and switchRelease takes Japanese discs there.)
    if (strcmp(gameTextOtherRegion(), "JP") == 0 && settingsGet("jp_controls_us") == nullptr && systemJapanese())
        padSetRegionalControls(0, 1);
}
bool setupWizardChoosingMode() { return setup.chooseMode; }
bool discSetupAccepted() { return setup.accepted; }
bool discSetupReleaseSwitch(char* folder, unsigned long size) {
    if (size) snprintf(folder, size, "%s", setup.imageDir);
    return setup.releaseSwitch;
}
bool discSetupNoDisc() { return setup.noDisc; }
const char* discSetupChosen() { return setup.chosen; }
bool discSetupCommand(const char* command, const char* argument) {
    if (!strcmp(command, "setup-first") || !strcmp(command, "setup-other")) {
        char* path = !strcmp(command, "setup-first") ? setup.first : setup.other;
        snprintf(path, 4096, "%s", argument);
        verifySetup();
        return false;
    }
    if (!strcmp(command, "setup-folder")) {
        snprintf(setup.imageDir, sizeof setup.imageDir, "%s", argument);
        searchDiscFolder();
        return false;
    }
    if (!strcmp(command, "setup-bios")) {
        snprintf(setup.biosDir, sizeof setup.biosDir, "%s", argument);
        searchBios();
        return false;
    }
    if (!strcmp(command, "setup-nobios")) {
        setup.withoutBios = true;
        setup.bios[0] = setup.biosMessage.text[0] = '\0';
        checkBios();
        return false;
    }
    return !strcmp(command, "setup-start") && acceptSetup();
}

const char* const setupSectionNames[SETUP_SECTIONS] = {N_("Disc images"), "BIOS", N_("Presets")};
const char* const wizardStepNames[WIZARD_STEPS] = {N_("Discs and languages"), N_("Game setup")};

// What a missing BIOS takes away: what the game draws with the BIOS's own
// font (B(51h) Krom2RawAdd, port/src/system/krom.c): the save titles on the
// memory card screens (renderSaveTitleImage) and the text that scrolls over
// some scenes (the field's EX BEh lines, getScrollingTextGlyph).
const char* const biosFeatures[] = {N_("Save titles on the memory card screens"), N_("Text that scrolls over some scenes")};

void startupMenuRow(const char* id, bool wizard = false) {
    if (wizard ? row("Startup menu") : opt::settingRow("menu_on_startup")) {
        bool on = settingsBool("menu_on_startup", 0) != 0;
        if (offOnList(id, &on)) {
            settingsDescribe("menu_on_startup",
                             "menu_on_startup: 1 opens the pre-game menu before the game starts (0, default: launch straight in)");
            settingsSetInt("menu_on_startup", on ? 1 : 0);
            settingsSave();
        }
        if (wizard) hint("Show the pre-game menu on every launch.");
        else hint("On: open the pre-game menu (Presets, Settings, Discs, BIOS, Start) on every launch. Off (default): "
                  "boot straight into the game next time. Change this anytime in Settings (F1 > System > This menu > "
                  "Startup menu), or pass --menu to open it once.");
    }
}

const char* setupFileName(const char* path) {
    const char* name = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') name = p + 1;
    }
    return name;
}

// The starting disc's choices: each edition of the release's discs the search found, once (a copy, or the same
// image by another path, is not listed again; the other release's discs are for its voices and text).
std::vector<int> startingChoices() {
    std::vector<int> out;
    std::vector<uint64_t> seen;
    // The release's own discs, then the other release's where its executable is installed (system/engine.h
    // engineOtherRelease: choosing one hands the setup to it).
    const bool other = setup.region[0] && engineOtherRelease() != nullptr;
    for (int pass = 0; pass < (other ? 2 : 1); pass++) {
        for (int i = 0; i < setup.foundCount; i++) {
            const CdSetupImage& f = setup.found[i];
            if (setup.region[0] && (strcmp(f.info.region, setup.region) == 0) != (pass == 0)) continue;
            uint64_t id = imageIdentity(f.path);
            if (id != 0 && std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
            seen.push_back(id);
            out.push_back(i);
        }
    }
    return out;
}

// A starting disc of the other release chosen (its executable plays it): kept as the starting discs, the
// player's BIOS, text and buttons carried over, and the setup closes for that release's setup screen (main.c
// startChosenRelease), which offers its own languages.
void switchRelease(const CdSetupImage& f, const char* partner) {
    if (setup.releaseSwitch) return; // closeMenu takes effect at the end of the frame
    const bool toJapanese = !strcmp(f.info.region, "JP");
    // The game's text in the new release's own language: "disc" and "other" name a release from the running
    // one's side (system/gametext.h); a translation's images and a text pack stay as chosen.
    for (int c = 0; c < GT_CATEGORIES; c++) {
        char key[32];
        snprintf(key, sizeof key, "text_%s", gameTextCategoryKey(c));
        const char* value = settingsGet(key);
        if (value != nullptr && !strcmp(value, "other")) settingsSet(key, "disc");
    }
    // The buttons as the player chose them: each release's setting swaps in the other's layout (pad.h). None chosen
    // yet: the new release's own, so Japanese discs start on the Japanese layout.
    if (settingsGet(toJapanese ? "jp_controls_us" : "us_controls_jp") != nullptr)
        padSetRegionalControls(toJapanese ? 1 : 0, !padRegionalControls(toJapanese ? 0 : 1));
    // The BIOS image found here, which only Start Game saves otherwise. Without one the setting stays as it is.
    if (setup.biosOk) settingsSet("bios", setup.bios);
    // The release left behind becomes the other release's discs there: the English text of the JP release
    // (text_other_disc<n>), or the Japanese voices and text of the US release (japanese_disc<n>). In place of a mod's
    // or a translation's disc, the first unpatched one of its number the search found, else none. One set stays while
    // its image is that release's disc of that number, a translation's too; gone or another disc, it is replaced
    // (rememberOtherDiscs).
    for (int i = 0; i < 2 && setup.valid; i++) {
        const CdImageInfo& left = setup.info[i];
        if (!left.disc) continue;
        const char* path = left.mod != nullptr ? nullptr : i == 0 ? setup.first : setup.other;
        for (int j = 0; j < setup.foundCount && path == nullptr; j++) {
            const CdSetupImage& o = setup.found[j];
            if (o.info.mod == nullptr && o.info.disc == left.disc && !strcmp(o.info.region, left.region)) path = o.path;
        }
        if (path == nullptr) continue;
        char key[32], why[256];
        snprintf(key, sizeof key, toJapanese ? "text_other_disc%d" : "japanese_disc%d", left.disc);
        const char* set = settingsGet(key);
        CdImageInfo info;
        if (set == nullptr || !set[0] || !cdVerifyImage(set, &info, why, sizeof why) ||
            strcmp(info.region, left.region) != 0 || info.disc != left.disc)
            settingsSet(key, path);
    }
    settingsSet("disc", f.path);
    settingsSet("disc2", partner);
    settingsSave();
    fprintf(stderr, "ui: %s Disc %d starts the other release: %s\n", f.info.region, f.info.disc, f.path);
    setup.message = {}; // no earlier error on the closing frame
    setup.releaseSwitch = true;
    closeMenu();
}

namespace {

// No starting disc of this release was found. Only the game images, never the text search, can start the other.
bool switchToOnlyRelease() {
    if (!setup.region[0] || engineOtherRelease() == nullptr) return false;
    int first, partner;
    if (!cdSetupPick(setup.found, setup.foundCount, gameTextOtherRegion(), &first, &partner)) return false;
    switchRelease(setup.found[first], partner >= 0 ? setup.found[partner].path : "");
    return true;
}

// Starting image failed verification here. Other image may still be a disc of the release being left.
bool switchStartingImage() {
    if (!setup.region[0] || engineOtherRelease() == nullptr) return false;
    CdSetupImage f;
    char why[1024];
    if (!cdVerifyImage(setup.first, &f.info, why, sizeof why) || strcmp(f.info.region, gameTextOtherRegion()) != 0)
        return false;
    copyPath(f.path, setup.first);
    CdImageInfo info[2];
    const bool pair = setup.other[0] && cdVerifyPair(f.path, setup.other, f.info.region, info, why, sizeof why);
    switchRelease(f, pair ? setup.other : "");
    return true;
}

// Both lists take the chosen edition's partner. The wizard keeps a saved Disc 2 when none was found.
void chooseSetupImage(int i, bool wizard) {
    const CdSetupImage& f = setup.found[i];
    const int j = cdSetupPartner(setup.found, setup.foundCount, i);
    const char* partner = j >= 0 ? setup.found[j].path : "";
    if (setup.region[0] && strcmp(f.info.region, setup.region) != 0) {
        switchRelease(f, partner);
        return;
    }
    copyPath(setup.first, f.path);
    copyPath(setup.other, partner);
    setup.keepOther = wizard && !partner[0];
    if (verifySetup()) searchBiosByDisc();
}

} // namespace

// "US Disc 1", with the edition's mod or file name when two choices of a release would otherwise read alike.
std::string startingLabel(const std::vector<int>& choices, int i) {
    const CdSetupImage& f = setup.found[i];
    int same = 0;
    for (int j : choices) same += setup.found[j].info.disc == f.info.disc && !strcmp(setup.found[j].info.region, f.info.region);
    char label[700];
    if (same > 1)
        snprintf(label, sizeof label, tr("%s Disc %d: %s"), f.info.region, f.info.disc,
                 f.info.mod != nullptr ? f.info.mod : setupFileName(f.path));
    else
        snprintf(label, sizeof label, tr("%s Disc %d"), f.info.region, f.info.disc);
    return label;
}

void setupStartingDisc() {
    const std::vector<int> choices = startingChoices();
    const uint64_t firstId = imageIdentity(setup.first);
    int now = -1;
    for (int i : choices)
        if (!strcmp(setup.found[i].path, setup.first) || (firstId != 0 && imageIdentity(setup.found[i].path) == firstId)) now = i;
    char value[80];
    if (now < 0 && setup.valid)
        snprintf(value, sizeof value, tr("%s Disc %d"), setup.info[0].region, setup.info[0].disc);
    else if (now < 0)
        snprintf(value, sizeof value, "%s", setup.searched ? tr(NC_("starting disc", "Not found")) : tr(NC_("starting disc", "None")));
    std::string shown = now >= 0 ? startingLabel(choices, now) : std::string(value);
    if (choices.empty()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(shown.c_str());
    } else if (skin::beginCombo("##starting-disc", shown.c_str())) {
        for (int i : choices) {
            ImGui::PushID(i);
            if (skin::comboItem(startingLabel(choices, i).c_str(), i == now) && i != now) chooseSetupImage(i, true);
            if (i == now) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    hint("The disc a new game starts on. Loading a save from the other disc puts that disc in by itself.");
    if (setup.region[0] && engineOtherRelease() != nullptr) {
        if (!strcmp(setup.region, "US"))
            hint("A Japanese disc starts the Japanese release: the setup opens again for it, with its languages.");
        else
            hint("A US disc starts the US release: the setup opens again for it, with its languages.");
    }
}

bool wizardButton(const char* label) {
    const char* text = tr(label);
    float width = ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
    return ImGui::Button(text);
}

void translationRow();
void movieLanguageRow(const char* startingImage);
void battleVoicesRow(const char* startingImage);
std::vector<FoundTranslation> foundTranslations();

// The buttons at the first setup: the US layout (Cross confirms) or the Japanese one (Circle confirms), whichever
// release runs: the setting swaps in the other release's layout (pad.h padRegionalControls, F1 > Controls). The
// setup's own Choose and Back follow a change at once (menu.cpp menuConfirmButton); it starts on the Japanese
// layout for Japanese discs and on a Japanese system (discSetupOpened, switchRelease).
void controlSchemeRow() {
    if (!row("Control scheme")) return;
    const bool jpBuild = strcmp(gameTextOtherRegion(), "JP") != 0;
    const int game = jpBuild ? 1 : 0;
    // The buttons in use, as the footer's Choose and Back have them: a disc that comes with the Japanese buttons
    // (pad.h padDiscJapaneseControls) plays with them unless the US ones are chosen here.
    const bool disc = padDiscJapaneseControls() != 0;
    const int now = padJapaneseControls() ? 1 : 0; // 0 the US layout, 1 the Japanese one
    static const char* const schemes[] = {N_("US: Cross confirms"), N_("Japanese: Circle confirms")};
    const int chosen = listChoice("##control_scheme", schemes, 2, now);
    if (chosen >= 0 && chosen != now) {
        if (disc) padSetDiscControlsFollowed(chosen == 1);
        if (!disc || chosen == 0) padSetRegionalControls(game, jpBuild ? chosen == 0 : chosen == 1);
    }
    if (disc) hint("This disc comes with the Japanese buttons: Circle confirms, Cross cancels. The US ones can be "
                   "chosen instead; button pictures in the disc's own text may still show the Japanese ones.");
    hint("Which button confirms and which cancels, with Triangle and Square to match. F1 > Controls changes it "
         "later.");
}

// The button symbols at the first setup (pad.h button_symbols, F1 > Controls; the same names and hint).
void buttonSymbolsRow() {
    if (!row("Button symbols")) return;
    static const char* const names[] = {N_("Automatic"), N_("PlayStation"), N_("Xbox"), N_("Nintendo"),
                                        N_("Keyboard")};
    static_assert(IM_COUNTOF(names) == PAD_SYMBOLS_COUNT);
    const int now = padButtonSymbols();
    const int chosen = listChoice("##button_symbols", names, PAD_SYMBOLS_COUNT, now);
    if (chosen >= 0 && chosen != now) padSetButtonSymbols(chosen);
    hint("The symbols the game's prompts and the menus show for a controller's buttons. Automatic: the "
         "controller's own. PlayStation, Xbox or Nintendo: that family's on any controller, each for "
         "the button in its place.");
    hint("Keyboard: the keys bound to the buttons, drawn as keys.");
}

void setupWizardStep1() {
    if (setup.chooseMode) {
        markBlock();
        for (int i = 0; i < (int)IM_COUNTOF(settingsModeNames); ++i) {
            if (i != 0) ImGui::SameLine();
            if (ImGui::Button(tr(settingsModeNames[i]))) {
                saveSettingsMode(i);
                setup.chooseMode = false;
                sfx::play(sfx::CHOOSE);
                showSetupSection(0);
            }
        }
        return;
    }
    // The folder's images, when the setup started from an image rather than from a search: the game's for the
    // starting disc's choices (the pick stays the one it started with), and those to read text from. Once, before
    // the field below is drawn: it holds each character as it is typed, and a folder entered there is searchImages'.
    if (setup.searchOpened && !setup.searched) {
        setup.foundCount = cdSetupFindImages(setup.imageDir, setup.found, (int)IM_COUNTOF(setup.found));
#ifndef __ANDROID__
        setupKeepSkipped();
#endif
        searchTextImages();
        rememberOtherDiscs();
        setup.searched = true;
    }
    opt::beginPage("setup-wiz-1", -1);
    interfaceLanguageRow();
    if (row("Disc folder")) {
        if (folderField("setup-folder", setup.imageDir, sizeof setup.imageDir, 42, nullptr, false, &setup.imageScroll)) {
            searchDiscFolder();
        }
        if (engineOtherRelease() != nullptr)
            hint("Your unpatched US or Japanese discs, or both: the US release can then play the Japanese voices. "
                 "A translation's discs can go here as well.");
        else if (!strcmp(gameTextOtherRegion(), "JP"))
            hint("Your unpatched US discs. For Japanese voices, put your unpatched Japanese discs here too. A "
                 "translation's discs can go here as well.");
        else
            hint("Your unpatched Japanese discs. A translation's discs can go here as well.");
        if (setup.message.error && setup.message.text[0]) hint("%s", setup.message.text);
        else hint("Browse or type a folder path and press Enter.");
#ifndef __ANDROID__
        setupDrawSkipped();
#endif
    }
    if (row("Starting disc")) {
        setupStartingDisc();
        // A translation's disc starts the game in its language (gameTextFollowDisc)
        if (setup.valid && setup.info[0].mod != nullptr && setup.info[0].language != nullptr)
            hint("This disc is %s. The game shows its text, with movie subtitles in its language where its movies "
                 "have none of their own.", setup.info[0].mod);
    }
    if (row("BIOS folder")) {
        if (folderField("setup-biosdir", setup.biosDir, sizeof setup.biosDir, 43, nullptr, false, &setup.biosScroll)) {
            searchBios();
        }
        if (setup.biosMessage.error && setup.biosMessage.text[0]) hint("%s", setup.biosMessage.text);
        else hint("Optional PS1 BIOS for save titles and scrolling scene text.");
    }
    if (row("BIOS")) {
        ImGui::AlignTextToFramePadding();
        if (setup.biosOk) wrappedText("%s", setupFileName(setup.bios));
        else ImGui::TextDisabled("%s", setup.biosMessage.text[0] ? tr(NC_("BIOS", "Not found")) : tr(NC_("BIOS", "None")));
    }
    // The languages: the game's text (a translation found in the folder by name), the movies' voices and the
    // port's subtitles with what they show, and the battle voices.
    gameTextLanguageRow(setup.first, foundTranslations(), &setup.enteringTranslation);
    translationRow();
    if (!simpleSettings()) {
        movieLanguageRow(setup.first);
        const int track = regionalSubtitlesEnabled();
        if (track == 2) captionLanguageRow(true);
        if (track == 1 || track == 2) captionOptionRows(true);
        battleVoicesRow(setup.first);
        controlSchemeRow();
        buttonSymbolsRow();
        startupMenuRow("##setup_wizard_menu_on_startup", true);
    }
    opt::endPage();

    ImGui::Spacing();
    markBlock();
    ImGui::BeginDisabled(!setup.valid);
    if (wizardButton(NC_("setup wizard", "Next"))) {
        sfx::play(sfx::CHOOSE);
        showSetupSection(1);
    }
    ImGui::EndDisabled();
    hint("Choose a preset or start with your current settings.");
}

// The movies' language at the first setup, so nobody has to hunt for it in F1 afterwards (the same
// settings as Audio > Japanese audio > Cutscene audio and Language and text > Subtitles): the voices,
// and the port's captions with them. In the US version the Japanese voices are read from the player's
// Japanese discs (cd/regional.h), so those choices are a check: offered once a Japanese disc is found,
// configured or beside the starting disc, and a disc still missing is named. The search reads folders
// and images, so its answer is kept until the starting disc or a setting changes or the disc folder is
// searched again (the discs may have been put there since).
const bool* japaneseDiscsBeside(const char* startingImage) {
    static std::string checkedImage;
    static unsigned checkedRevision = ~0u, checkedSearches;
    static bool japanese[2];
    if (checkedRevision != settingsRevision() || checkedSearches != textSearches || checkedImage != startingImage) {
        checkedRevision = settingsRevision();
        checkedSearches = textSearches;
        checkedImage = startingImage;
        for (int disc = 1; disc <= 2; ++disc) japanese[disc - 1] = regionalSourceFoundBeside(disc, startingImage) != 0;
    }
    return japanese;
}

void movieLanguageRow(const char* startingImage) {
    if (!row("Movie language")) return;
    const bool us = !strcmp(gameTextOtherRegion(), "JP"); // the US discs run: Japanese voices are the other release's
    const bool captions = regionalCaptionsAvailable() != 0;
    static const bool none[2] = {false, false};
    const bool* japanese = us ? japaneseDiscsBeside(startingImage) : none;
    const bool discs = !us || japanese[0] || japanese[1];
    // The Japanese translation track's language is this menu's, where it has that track.
    const char* language = "English";
    const char* code = l10nLanguageCode(l10nLanguage());
    for (int i = 0; i < regionalCaptionLanguageCount(); ++i)
        if (!strcmp(regionalCaptionLanguageCode(i), code)) language = l10nLanguageName(l10nLanguage());
    char translated[160];
    snprintf(translated, sizeof translated, tr("Japanese voices, subtitles: %s"), language);
    struct Choice { const char* label; int voices, track; bool needsDiscs; };
    std::vector<Choice> choices;
    if (us) {
        choices.push_back({tr("English voices"), 0, 0, false});
        if (captions) choices.push_back({tr("English voices, English subtitles"), 0, 1, false});
        // Japanese game text puts the Japanese script's subtitles under the movies (gametext.c languageTrack),
        // with whichever voices: a choice of its own while that is the game's text or the movies' state.
        if (captions && (gameTextLanguage() == GT_SOURCE_OTHER || (!regionalMovieEnabled() && regionalSubtitlesEnabled() == 2)))
            choices.push_back({tr("English voices, subtitles of the Japanese script"), 0, 2, false});
        choices.push_back({tr("Japanese voices"), 1, 0, true});
        if (captions) choices.push_back({translated, 1, 2, true});
    } else {
        choices.push_back({tr("Japanese voices"), 0, 0, false});
        if (captions) choices.push_back({translated, 0, 2, false});
    }
    const int voices = us && regionalMovieEnabled() ? 1 : 0, track = regionalSubtitlesEnabled();
    int now = -1;
    for (size_t i = 0; i < choices.size(); ++i)
        if (choices[i].voices == voices && choices[i].track == track) now = (int)i;
    if (skin::beginCombo("##movie-language", now >= 0 ? choices[now].label : tr("Custom"))) {
        for (size_t i = 0; i < choices.size(); ++i) {
            const Choice& c = choices[i];
            // A language whose discs are not there is not offered (the one chosen already stays listed).
            if (c.needsDiscs && !discs && (int)i != now) continue;
            ImGui::PushID((int)i);
            if (skin::comboItem(c.label, (int)i == now) && (int)i != now) {
                if (us) regionalSetMovie(c.voices);
                regionalSetSubtitles(c.track);
                if (c.track == 2) regionalSetCaptionLanguage("auto");
            }
            if ((int)i == now) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    hint("The movies' voices and subtitles. Subtitles with the Japanese voices are in this menu's language.");
}

// The battles' voices (US build: the Japanese ones read from the player's Japanese discs, cd/regional.h), and
// under it what both voice rows need: the unpatched Japanese discs, asked for while none is found.
void battleVoicesRow(const char* startingImage) {
    if (strcmp(gameTextOtherRegion(), "JP") != 0) return;
    const bool* japanese = japaneseDiscsBeside(startingImage);
    bool on = settingsBool("japanese_battle_voices", 0) != 0;
    // Without the Japanese discs there is only English: no choice to offer (on already: it can be turned off).
    if ((!japanese[0] && !japanese[1] && !on) || !row("Battle voices")) return;
    if (offOnList("##wizard_battle_voices", &on, N_("English"), N_("Japanese"))) regionalSetBattle(on);
    hint("The voices in battle.");
    // With a disc in the drive the battle voices were fixed at launch (regional.h); before it, nothing is yet.
    if (!setup.noDisc && on != (regionalBattleEnabled() != 0)) warning("Saved for the next launch.");
    const bool voices = on || regionalMovieEnabled();
    if (!japanese[0] && !japanese[1]) {
        const char* ask = N_("Japanese voices need your unpatched Japanese discs: put them in the disc folder above, "
                             "or add them later under F1 > Audio > Japanese audio.");
        if (voices) warning("%s", tr(ask));
        else hint("%s", tr(ask));
    } else if (!japanese[0] || !japanese[1]) {
        // One disc of the two: said plainly, and as a warning once the Japanese voices are chosen.
        const char* missing = !japanese[0] ? "No Japanese Disc 1 image: Disc 1 keeps the US audio."
                                           : "No Japanese Disc 2 image: Disc 2 keeps the US audio.";
        if (voices) warning("%s", tr(missing));
        else hint("%s", tr(missing));
    } else {
        hint("Your Japanese discs were found.");
    }
    if (!voices) return;
    // Japanese voices chosen and a disc not found: its image, wherever it is. Checked and saved as F1 > Audio >
    // Japanese audio does (regionalSetSource), but without starting the regional audio before the game, which
    // fixes the battle voices when it starts (cd/regional.c regionalInit).
    for (int disc = 1; disc <= 2; disc++) {
        if (japanese[disc - 1] || !row(disc == 1 ? "Japanese Disc 1" : "Japanese Disc 2")) continue;
        ImGui::PushID(disc);
        if (pathField("japanese-image", setup.japanese[disc - 1], sizeof setup.japanese[0], 71 + disc, false,
                      japaneseFilters, 2, "Use")) {
            CdImageInfo info;
            char absolute[4096], why[1024];
            if (!cdSetupPath(setup.japanese[disc - 1], absolute, sizeof absolute) ||
                !cdVerifyImage(absolute, &info, why, sizeof why)) {
                setup.japaneseMessage.set(true, "%s", why);
            } else if (strcmp(info.region, "JP") != 0 || info.disc != disc) {
                setup.japaneseMessage.set(true, "Choose Japanese Disc %d; selected %s Disc %d.", disc, info.region,
                                          info.disc);
            } else {
                settingsSet(disc == 1 ? "japanese_disc1" : "japanese_disc2", absolute);
                settingsSave();
                setup.japaneseMessage.set(false, "Japanese Disc %d saved.", disc);
            }
        }
        hint("Your Japanese disc's image, for its battle voices and cutscene audio.");
        setup.japaneseMessage.draw();
        ImGui::PopID();
    }
}

// The images offered as translations: those the search found that are neither the game's own discs (by any path,
// or a copy of them: the same edition) nor the other release's unpatched discs (Game text language offers those
// as its language).
bool translationCandidate(const CdSetupImage& f) {
    if (!strcmp(f.path, setup.first) || !strcmp(f.path, setup.other)) return false;
    const uint64_t id = imageIdentity(f.path);
    if (id != 0 && (id == imageIdentity(setup.first) || id == imageIdentity(setup.other))) return false;
    return f.info.mod != nullptr || !setup.region[0] || !strcmp(f.info.region, setup.region);
}

// `name` with the last `folders` folders of the image's `path` after it, as in "Disc 1 (x/Alpha)"; with more than the
// path has, the whole path, then a number too: there is always another name to take.
std::string nameWithFolders(const std::string& name, const std::string& path, int folders) {
    const char* const separators = "/\\";
    size_t end = path.find_last_of(separators); // the folder's end, before the separator (npos + 1: 0, no folder)
    end = end == std::string::npos ? 0 : path.find_last_not_of(separators, end) + 1;
    size_t from = end;
    for (; folders > 0 && from > 0; folders--) {
        from = path.find_last_not_of(separators, from - 1);
        from = from == std::string::npos ? 0 : path.find_last_of(separators, from) + 1;
    }
    if (folders == 0) return name + " (" + path.substr(from, end - from) + ")";
    return name + " (" + path + ")" + (folders > 1 ? " " + std::to_string(folders) : "");
}

// A name that two pairs have, or a pair and a saved translation with other paths (text_library_<n>_name, whose place
// the pair would take once chosen: gametext.cpp saveImages), gets the folder of each such pair's first image, and the
// folders above it until it differs from them all. Any other name stays. A saved translation with the pair's own paths
// is the pair itself, so choosing one changes no name.
void tellTranslationsApart(std::vector<FoundTranslation>& pairs) {
    std::vector<FoundTranslation> saved;
    for (int slot = 0; !pairs.empty(); slot++) {
        auto value = [slot](const char* field) -> std::string {
            const char* set = settingsGet(("text_library_" + std::to_string(slot) + "_" + field).c_str());
            return set != nullptr ? set : "";
        };
        const std::string name = value("name");
        if (name.empty()) break;
        saved.push_back({name, {value("disc1"), value("disc2")}});
    }
    const size_t count = pairs.size();
    std::vector<std::string> own(count); // the names as they would be saved: without the spaces at their ends
    for (size_t i = 0; i < count; i++) {
        const std::string& name = pairs[i].name;
        const size_t first = name.find_first_not_of(" \t\r");
        if (first != std::string::npos) own[i] = name.substr(first, name.find_last_not_of(" \t\r") + 1 - first);
    }
    std::vector<std::string> now = own;
    std::vector<bool> settled(count, false);
    size_t left = count;
    for (int folders = 0; left > 0; folders++) {
        for (size_t i = 0; i < count && folders > 0; i++)
            if (!settled[i]) now[i] = nameWithFolders(own[i], pairs[i].paths[pairs[i].paths[0].empty() ? 1 : 0], folders);
        for (size_t i = 0; i < count; i++) {
            if (settled[i]) continue;
            bool taken = std::any_of(saved.begin(), saved.end(), [&](const FoundTranslation& s) {
                return s.name == now[i] && (s.paths[0] != pairs[i].paths[0] || s.paths[1] != pairs[i].paths[1]);
            });
            for (size_t j = 0; j < count && !taken; j++) taken = j != i && (now[i] == own[j] || now[i] == now[j]);
            if (taken) continue;
            if (folders > 0) pairs[i].name = now[i];
            settled[i] = true;
            left--;
        }
    }
}

// The translations among the images found: the candidates in pairs, each with the other disc of the same translation
// (the same known mod's, else of the same release), the two whose paths are most alike first, then the closest of
// those left; an image left over is alone. In the images' order, each named after the mod or the first image's file,
// with its folder where that name is another's (tellTranslationsApart).
std::vector<FoundTranslation> foundTranslations() {
    std::vector<FoundTranslation> pairs;
    std::vector<bool> used((size_t)setup.textCount, false);
    // A copy of an edition already offered (or the same image by another path) is not offered again.
    for (int i = 0; i < setup.textCount; i++)
        for (int j = 0; j < i && !used[i]; j++)
            used[i] = imageIdentity(setup.texts[i].path) != 0 &&
                      imageIdentity(setup.texts[i].path) == imageIdentity(setup.texts[j].path);
    for (int i = 0; i < setup.textCount; i++) used[i] = used[i] || !translationCandidate(setup.texts[i]);
    struct Match { int i, j; size_t score; };
    std::vector<Match> matches;
    for (int i = 0; i < setup.textCount; i++) {
        const CdSetupImage& f = setup.texts[i];
        for (int j = i + 1; j < setup.textCount; j++) {
            const CdSetupImage& g = setup.texts[j];
            if (used[i] || used[j] || g.info.disc == f.info.disc) continue;
            if ((f.info.mod == nullptr) != (g.info.mod == nullptr)) continue;
            if (f.info.mod != nullptr ? strcmp(f.info.mod, g.info.mod) != 0 : strcmp(f.info.region, g.info.region) != 0)
                continue;
            size_t a = strlen(f.path), b = strlen(g.path), prefix = 0, suffix = 0;
            while (prefix < a && prefix < b && f.path[prefix] == g.path[prefix]) prefix++;
            while (suffix < a - prefix && suffix < b - prefix && f.path[a - 1 - suffix] == g.path[b - 1 - suffix])
                suffix++;
            matches.push_back({i, j, prefix + suffix});
        }
    }
    // (Stable: of equals the first in the images' order.)
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.score > b.score; });
    std::vector<int> partner((size_t)setup.textCount, -1);
    for (const Match& m : matches)
        if (partner[m.i] < 0 && partner[m.j] < 0) partner[m.i] = m.j, partner[m.j] = m.i;
    for (int i = 0; i < setup.textCount; i++) {
        const CdSetupImage& f = setup.texts[i];
        if (used[i]) continue;
        FoundTranslation pair;
        pair.paths[f.info.disc - 1] = f.path;
        if (partner[i] >= 0) {
            used[partner[i]] = true;
            pair.paths[setup.texts[partner[i]].info.disc - 1] = setup.texts[partner[i]].path;
        }
        if (f.info.mod != nullptr) {
            pair.name = f.info.mod;
        } else {
            const char* name = setupFileName(pair.paths[0].empty() ? pair.paths[1].c_str() : pair.paths[0].c_str());
            const char* dot = strrchr(name, '.');
            pair.name.assign(name, dot != nullptr ? (size_t)(dot - name) : strlen(name));
        }
        pairs.push_back(pair);
    }
    tellTranslationsApart(pairs);
    return pairs;
}

// A translation's images: read for their text, font and labels only (system/gametext.h text images), found in
// the disc folder or entered, then saved under a name and made the game's text (gameTextUseTranslation).
void translationRow() {
    if (!setup.enteringTranslation || !row("Translation")) return;
    for (int d = 0; d < 2; d++) {
        ImGui::PushID(70 + d);
        char label[32];
        snprintf(label, sizeof label, tr("Disc %d"), d + 1);
        ImGui::TextUnformatted(label);
        if (pathField("translation", setup.translation[d], sizeof setup.translation[d], 70 + d, false, discFilters, 2,
                      "Verify", true, true)) {
            CdImageInfo info;
            char why[1024];
            if (!cdVerifyTextImage(setup.translation[d], &info, why, sizeof why))
                setup.translationMessage.set(true, "%s", why);
            else if (info.disc != d + 1)
                setup.translationMessage.set(true, "This is Disc %d, not Disc %d.", info.disc, d + 1);
            else if (info.mod != nullptr)
                setup.translationMessage.set(false, "Disc %d: %s.", d + 1, info.mod);
            else
                setup.translationMessage.set(false, "Disc %d can be read for its text.", d + 1);
        }
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##translation-name", tr("Translation name"), setup.translationName,
                             sizeof setup.translationName);
    ImGui::BeginDisabled(!setup.translationName[0] || (!setup.translation[0][0] && !setup.translation[1][0]));
    if (ImGui::Button(tr("Use this translation"))) {
        char why[256] = "";
        for (auto& path : setup.translation) makeWhole(path, sizeof path); // (typed, not verified yet)
        if (gameTextUseTranslation(setup.translationName, setup.translation[0], setup.translation[1], why, sizeof why)) {
            setup.translationMessage.set(false, "The game's text: %s.", setup.translationName);
            setup.enteringTranslation = false; // Game text language lists it now
        } else
            setup.translationMessage.set(true, "%s", why);
    }
    ImGui::EndDisabled();
    setup.translationMessage.draw();
    hint("A translation's discs, or copies of your discs with its patch applied. The game still starts from your "
         "unpatched discs: these give only its text, font and labels. Game text language lists it once it is used.");
}

void setupWizardStep2() {
    const bool simple = simpleSettings();
    opt::beginPage("setup-wiz-2", simple ? (int)PRESETS : -1);
    opt::filterSimple(simple);
    opt::presetRows(true, setup.first);
    opt::filterSimple(false);
    fullscreenRow(window(), true);
    resolutionRow(true);
    if (!simple && row("Settings")) {
        if (ImGui::Button(tr("Configure"))) openPreGameSettings();
        hint("Open the full F1 settings menu.");
    }
    opt::endPage();

    ImGui::Spacing();
    markBlock();
    if (wizardButton(N_("Start Game"))) {
        // None found: started without one. A start that is refused leaves the flag as it was, so the BIOS of a disc
        // folder given after it is found (searchBiosByDisc).
        const bool withoutBios = setup.withoutBios;
        if (!setup.biosOk) setup.withoutBios = true;
        if (setupStart()) {
            sfx::play(sfx::CHOOSE);
            closeMenu();
        } else {
            setup.withoutBios = withoutBios;
        }
    }
    hint("Save your setup and launch Xenogears.");
}

void setupPresets() {
    opt::beginPage("setup-presets", -1);
    opt::group(N_("Presets"));
    opt::presetRows(false, setup.first);
    opt::group(N_("Startup"));
    startupMenuRow("##setup_menu_on_startup");
    opt::endPage();
}

void setupDiscs() {
    opt::beginPage("setup-discs", -1, true);
    row("Image folder");
    if (folderField("setup-folder", setup.imageDir, sizeof setup.imageDir, 42, NC_("button", "Search"), true))
        searchDiscFolder();
    hint("The folder your Xenogears images are in: it and the folders in it are searched, three levels down (a "
         "folder for each disc is fine). Browse lists folders here; Search finds the images.");
    if (setup.searched) {
        row("Found");
        const bool ownOnly = setup.region[0] && engineOtherRelease() == nullptr;
        if (setup.foundCount == 0) ImGui::TextDisabled(tr(NC_("found images", "None")));
        for (int i = 0; i < setup.foundCount; i++) {
            const CdSetupImage& f = setup.found[i];
            const char* name = strrchr(f.path, '/');
            char label[600];
            snprintf(label, sizeof label, "%s Disc %d: %s##found%d", f.info.region, f.info.disc, name ? name + 1 : f.path, i);
            ImGui::BeginDisabled(ownOnly && strcmp(f.info.region, setup.region) != 0);
            if (skin::selectable(label, !strcmp(f.path, setup.first) || !strcmp(f.path, setup.other)))
                chooseSetupImage(i, false);
            ImGui::EndDisabled();
        }
#ifndef __ANDROID__
        setupDrawSkipped();
#endif
        hint("Choose the disc to start on; the other disc of the same release goes with it.%s",
             ownOnly ? tr(" This build plays its own release's images only.") : "");
    }
    row("Starting image");
    if (pathField("setup-first", setup.first, sizeof setup.first, 40, false, discFilters, 2, "Verify", true, true)) {
        if (verifySetup(true)) searchBiosByDisc();
    }
    hint("Your Disc 1 or Disc 2 .cue sheet (its BINARY files beside it), or a .bin, .iso, .chd or .pbp image.");
    row("Other image");
    if (pathField("setup-other", setup.other, sizeof setup.other, 41, false, discFilters, 2, "Verify", true, true)) {
        verifySetup();
    }
    if (setup.other[0]) setup.keepOther = false; // (typed, not verified yet)
    hint("Optional: the other disc of the same release. Empty: found beside the starting image when it is there.");
    row("Status");
    setup.message.draw();
    for (int i = 0; i < 2; i++) {
        if (setup.info[i].disc) {
            ImGui::Text(tr("%s Disc %d: %s"), setup.info[i].region, setup.info[i].disc, setup.info[i].boot);
        }
    }
    hint("Start saves these and plays. XG_DISC and XG_DISC2 override them for one run.");
    int engine = engineSetting() >= 0 ? engineSetting() : engineThis();
    int chosenEngine = engine;
    engineRow(&chosenEngine, false);
    if (chosenEngine != engine) {
        engineSetSetting(chosenEngine);
        settingsSave();
    }
    setup.engine = chosenEngine;
    opt::endPage();
}

void setupBios() {
    opt::beginPage("setup-bios", -1, true);
    row("BIOS folder");
    if (folderField("setup-biosdir", setup.biosDir, sizeof setup.biosDir, 43, NC_("button", "Search"), true)) searchBios();
    hint("A folder with your PS1 BIOS image (scph5501.bin, scph1001.bin and the like: 512 KB). It is read where it "
         "is and never copied.");
    row("BIOS image");
    if (pathField("setup-bios", setup.bios, sizeof setup.bios, 44, false, biosFilters, 2, "Use", true, true)) {
        checkBios();
        setup.withoutBios = false;
        if (setup.biosOk) setup.biosMessage.set(false, "BIOS image: %s", setup.bios);
        else setup.biosMessage.set(true, "%s is not a 512 KB PS1 BIOS image.", setup.bios);
    }
    hint("Or the image itself.");
    row("Status");
    setup.biosMessage.draw();
    if (setup.biosOk) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textGood);
        textLines("Everything is available.");
        ImGui::PopStyleColor();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
        textLines(setup.withoutBios ? tr("Playing without a BIOS. Not available:") : tr("No BIOS image. Without one, not available:"));
        ImGui::PopStyleColor();
        for (const char* f : biosFeatures) {
            char line[160];
            snprintf(line, sizeof line, tr("- %s (blank)"), tr(f));
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
            textLines(line);
            ImGui::PopStyleColor();
        }
    }
    hint("The game uses its BIOS only for its own font in those two places; everything else is complete without "
         "one. It can be set later in the settings menu (F1, System).");
    row("Without a BIOS");
    static const char* const playWithout[] = {"No", "Yes"};
    int without = setup.withoutBios ? 1 : 0;
    int v = choice("setup-without", playWithout, 2, without);
    if (v != without) {
        setup.withoutBios = v == 1;
        if (setup.withoutBios) setup.bios[0] = setup.biosMessage.text[0] = '\0';
        checkBios();
        // No: looked for again, as when the setup opens (an image typed above stays)
        if (!setup.withoutBios && !setup.biosOk && setup.biosDir[0]) searchBios();
        searchBiosByDisc();
    }
    hint("Yes: play without one, and do not ask again (later launches start right away).");
    opt::endPage();
}

void drawSetupSection(int section, bool wizard) {
    // Before the first start the menu has ImGui's plain look: nothing is in
    // the drive to read the game's from. Once the images check out, the
    // game's own look is read from the starting image (menu.h gameLookFrom).
    // The BIOS plays no part in it (its font is only the save titles' and the
    // scrolling scene text's), so it is not waited for (user).
    if (setup.noDisc && setup.valid) {
        gameLookFrom(setup.first);
    }
    if (wizard) {
        if (section == 0) setupWizardStep1();
        else setupWizardStep2();
    } else {
        if (section == SETUP_DISCS) setupDiscs();
        else if (section == SETUP_BIOS) setupBios();
        else setupPresets();
    }
    drawBrowser();
}

void drawSetupModals() {
    // Start without a BIOS: asked once, explicitly (rendered outside the pane so
    // clicking Start from the root commands' arc opens it).
    if (setup.askBios) {
        ImGui::OpenPopup("No BIOS");
        setup.askBios = false;
    }
    if (beginModal("No BIOS")) {
        textLines("No BIOS image is set. Everything works without one but the save titles on the memory card "
                  "screens and the text that scrolls over some scenes, which stay blank. A BIOS can be set later in "
                  "the settings menu (F1, System).");
        if (ImGui::Button(tr("Play without a BIOS"))) {
            setup.withoutBios = true;
            ImGui::CloseCurrentPopup();
            if (acceptSetup()) closeMenu();
        }
        sameLineFor("Choose a BIOS");
        if (ImGui::Button(tr("Choose a BIOS")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
            showSetupSection(SETUP_BIOS);
        }
        ImGui::EndPopup();
    }
}

bool setupStart() {
    if (acceptSetup()) return true;
    if (setup.askBios) {
        sfx::play(sfx::CHOOSE);
    } else {
        sfx::play(sfx::BUZZ); // the game's sound for a choice it refuses
        if (!setup.valid) showSetupSection(SETUP_DISCS); // what is wrong, there
    }
    return false;
}

namespace {

bool simpleGameplayPane(int section) {
    return section == STATES || section == CARDS || section == EXTRAS;
}

// A section's page (the Search page draws them all, filtered: no Extras, no
// Search; options.h).
void drawPage(int section) {
    switch (section) {
    case PRESETS:
        presetsSection();
        break;
    case DISPLAY:
        displaySection();
        break;
    case EFFECTS:
        effectsSection();
        break;
    case AUDIO:
        audioSection();
        break;
    case CONTROLS:
        controlsSection();
        break;
    case CAMERA:
        cameraSection();
        break;
    case HOTKEYS:
        hotkeysSection();
        break;
    case GAMEPLAY:
        gameplaySection();
        break;
    case BATTLES:
        battlesSection();
        break;
    case LANGUAGE:
        languageSection();
        break;
    case PACKS:
        packsSection();
        break;
    case CARDS:
        if (setup.noDisc && !opt::indexing()) {
            markBlock();
            textLines("Memory cards become available once a disc image is selected.");
        } else {
            cardsPageSection();
        }
        break;
    case STATES:
        if (setup.noDisc && !opt::indexing()) {
            markBlock();
            textLines("Save states become available once the game is running.");
        } else {
            statesPageSection();
        }
        break;
    case SYSTEM:
        systemSection();
        break;
    default:
        break;
    }
}

} // namespace

bool simpleSettings() {
    const char* mode = settingsGet("menu_mode");
    return mode && !strcmp(mode, "simple");
}

void drawSection(int section) {
    // Simple settings: every section, each with its Simple rows (Spec::simple, opt::SIMPLE); these
    // panes keep their existing controls. Simple Search indexes the Simple rows.
    opt::filterSimple(simpleSettings() && !simpleGameplayPane(section));
    if (section == EXTRAS) {
        // The menu normally opens the Extras hub directly. This pane covers
        // setup without a disc, online sessions and builds without viewers.
        markBlock();
        if (setup.noDisc) {
            textLines("Extras become available once a disc image is selected.");
        } else {
            arenaFallback(closeMenu);
        }
    } else if (section == SEARCH) {
        opt::searchPage(drawPage, SECTION_COUNT);
    } else {
        drawPage(section);
    }
    opt::filterSimple(false);
    drawBrowser();
}

namespace {

// The cards as they are in memory, in their page's words: nothing until they have been read, both at once
// (cardImagesInit: the game's card code, or their page).
void cardLines(std::vector<PreviewLine>& lines) {
    auto none = [](const char* key) {
        const char* image = settingsGet(key);
        return image != nullptr && strcmp(image, "none") == 0;
    };
    if (!cards[0].present && !cards[1].present && !(none("card1") && none("card2"))) return;
    for (int i = 0; i < 2; i++) {
        char held[128];
        const char* words = tr("No card in this slot");
        if (cards[i].present) {
            CardSave saves[CARD_BLOCKS];
            const int n = cardListSaves(cards[i].data, saves, CARD_BLOCKS), left = cardFreeBlocks(cards[i].data);
            snprintf(held, sizeof held, tr("%d save%s, %d free block%s"), n, n == 1 ? "" : "s", left, left == 1 ? "" : "s");
            words = n < 0 ? tr("Not formatted (the game formats it when it saves)") : held;
        }
        lines.push_back({tr(i == 0 ? N_("Slot 1") : N_("Slot 2")), words});
    }
}

} // namespace

// Read again when the cursor comes to another section or a setting changed, and twice a second for what
// is no setting (the disc in the drive, a pack found).
const SectionPreview& sectionPreview(int section) {
    SectionPreview& out = listed.shown;
    const int frame = ImGui::GetFrameCount();
    if (!listed.again && listed.section == section && listed.settings == settingsRevision() &&
        listed.language == l10nSerial() && frame >= listed.frame && frame < listed.frame + 30) {
        return out;
    }
    std::vector<PreviewLine> slots; // the save slots as listed until all are read again
    if (section == STATES && listed.section == STATES) slots = std::move(out.lines);
    listed.again = false;
    listed.section = section;
    listed.settings = settingsRevision();
    listed.language = l10nSerial();
    listed.frame = frame;
    out = {};
    if (section == EXTRAS || (setup.noDisc && (section == CARDS || section == STATES))) return out;
    if (section == SEARCH || section == PRESETS) {
        out.changed = opt::resetAllCount(); // the whole menu's
        if (section == PRESETS) {
            const char* active = opt::activePreset();
            out.lines.push_back({tr("Active"), tr(active != nullptr ? active : N_("Custom"))});
        }
        return out;
    }
    if (section == CARDS) {
        cardLines(out.lines);
        return out;
    }
    opt::filterSimple(simpleSettings() && !simpleGameplayPane(section));
    opt::previewPage(drawPage, section, out);
    opt::filterSimple(false);
    if (section == STATES) {
        listed.again = !statesPreview(slots);
        out.lines = std::move(slots);
    }
    return out;
}

bool capturing() {
    return cap.active;
}

bool captureEvent(const SDL_Event* e) {
    if (cap.gamepad && cap.device != 0 && padProfileDevice(cap.profile) != cap.device) {
        cap.active = false;
        return false;
    }
    // A minimised window still pumps events without drawing Bind. Consume the
    // same input on expiry so the press cannot act on the menu underneath.
    checkCaptureTimeout();
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        SDL_Scancode k = e->key.scancode;
        if (!cap.active || e->key.repeat) {
            return true;
        }
        if (k == SDL_SCANCODE_ESCAPE) {
            cap.active = false;
        } else if (cap.gamepad) {
            snprintf(cap.note, sizeof(cap.note), "That is a key: press a gamepad button (Esc cancels).");
        } else if (k == SDL_SCANCODE_DELETE) {
            padSetKey(cap.button, cap.slot, SDL_SCANCODE_UNKNOWN);
            cap.active = false;
        } else if (padKeyReserved(k)) {
            snprintf(cap.note, sizeof(cap.note), tr("%s is a hotkey: choose another key."), keyLabel(k));
        } else if (k != SDL_SCANCODE_UNKNOWN) { // Only Delete should send the clear sentinel to padSetKey.
            padSetKey(cap.button, cap.slot, k);
            cap.active = false;
        }
        return true;
    }
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (!cap.active) {
            return true;
        }
        if (!cap.gamepad) {
            cap.active = false; /* a key was asked for: a gamepad can still back out */
            return true;
        }
        if (cap.device != 0 && e->gbutton.which != cap.device) {
            return true;
        }
        padSelectProfile(cap.profile);
        if (e->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
            snprintf(cap.note, sizeof(cap.note), "Guide opens the menu: choose another button.");
        } else {
            padSetGamepadInput(cap.button, e->gbutton.button);
            cap.active = false;
        }
        return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (cap.device != 0 && e->gaxis.which != cap.device) {
            return true;
        }
        if (cap.active && cap.gamepad && e->gaxis.value > 16000 &&
            (e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
            padSelectProfile(cap.profile);
            padSetGamepadInput(cap.button, e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? PAD_INPUT_LEFT_TRIGGER
                                                                                         : PAD_INPUT_RIGHT_TRIGGER);
            cap.active = false;
        }
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return true;
    default:
        return false;
    }
}

bool folderPicker(const char* id, char* buf, size_t size, int tag, const char* use) {
    return folderField(id, buf, size, tag, use);
}

#ifdef XG_UI_SEARCH_TEST
void startSearchTestKeyCapture(int button) {
    startCapture(false, button, 0);
}

void startSearchTestGamepadCapture(int button) {
    startCapture(true, button, 0);
}

// Whether the last frame showed that name of Button bindings (button -1: a heading, -2: a reset button), its box's edges,
// where it starts and its colour.
bool searchTestDrawnName(int button, int column, float* left, float* right, float* name, unsigned* color) {
    const auto found = drawnNames.find({button, column});
    if (found == drawnNames.end() || found->second.frame != ImGui::GetFrameCount()) return false;
    *left = found->second.left;
    *right = found->second.right;
    *name = found->second.name;
    *color = found->second.color;
    return true;
}

int searchTestBindingLayout() {
    return drawnLayout;
}

bool searchTestBrowseFolder(int tag, const char* folder) {
    browseFolder(tag, folder);
    return browser.want && browser.dir == folder && dialogOpen();
}

std::string searchTestBrowseFrom(int tag, const char* start) {
    browseFolder(tag, start);
    return browser.dir;
}

// Browse as the path field `field` asks for it, for `tag`.
std::string searchTestBrowseAs(int field, int tag, const char* start) {
    const FieldFilters given = searchTestFilters[field];
    browse(tag, false, given.filters, given.count, start);
    return browser.dir;
}

std::string searchTestBrowserDir() {
    return browser.dir;
}

std::vector<std::string> searchTestBrowserFiles() {
    return browser.matches;
}

// The endings Export to... offers.
std::string searchTestExportKinds() {
    std::string kinds;
    for (int i = 0; i < saveFilterCount; ++i) kinds += (i ? ";" : "") + std::string(saveFilters[i].pattern);
    return kinds;
}

// The pick, taken as a field takes it.
std::string searchTestBrowsed(int tag) {
    char path[4096];
    return browsed(tag, path, sizeof path) ? path : "";
}

bool searchTestBrowserIdle() {
    SDL_LockMutex(dialog.lock);
    const bool idle = !dialog.pending && dialog.ready.empty();
    SDL_UnlockMutex(dialog.lock);
    return idle && !browser.open;
}

void finishSearchTestBrowse() {
    SDL_DestroyMutex(dialog.lock);
    dialog = {};
    browser = {};
}

void queueSearchTestImport() {
    if (!beginDialog(20)) abort(); // Single save import
    const char* const paths[] = {"ui-search-fixture.mcs", nullptr};
    dialogDone(nullptr, paths, 0);
}

bool searchTestImportReady() {
    SDL_LockMutex(dialog.lock);
    bool ready = dialog.ready.count(20) != 0;
    SDL_UnlockMutex(dialog.lock);
    return ready;
}

int searchTestImportCount() {
    return searchTestImports;
}

// The desktop's dialog for `tag`, answered as SDL does when it fails (why) or is cancelled (null). None opens.
bool searchTestDialogEnds(int tag, const char* why) {
    if (!beginDialog(tag)) return false;
    SDL_SetError("%s", why ? why : "an earlier error, not the dialog's");
    const char* const cancelled[] = {nullptr};
    dialogDone(nullptr, why ? nullptr : cancelled, 0);
    SDL_ClearError();
    return true;
}

// The save dialog browse() left open for `tag`, answered with a path as SDL does.
bool searchTestDialogAnswers(int tag, const char* path) {
    if (!dialogOpen() || dialog.tag != tag) return false;
    const char* const paths[] = {path, nullptr};
    dialogDone(nullptr, paths, 0);
    return true;
}

std::string searchTestDialogFailure(int tag) {
    return dialogFailure(tag);
}

// As Card in shows a slot.
void searchTestShowCard(int slot) {
    cardSlot = slot;
    cardMsg.text[0] = imageMsg.text[0] = '\0';
}

// A slot's Image field.
std::string searchTestImagePath(int slot) {
    return imagePath[slot];
}

// The Image row's message, if it is a failure's (or is not).
std::string searchTestImageMessage(bool failed) {
    return imageMsg.error == failed ? imageMsg.text : "";
}

// A slot's Single save field.
std::string searchTestSavePath(int slot) {
    return savePaths[slot];
}

void searchTestSetSavePath(int slot, const std::string& path) {
    snprintf(savePaths[slot], sizeof(savePaths[slot]), "%s", path.c_str());
}

// Memory cards' message, if it is a failure's (or is not).
std::string searchTestCardMessage(bool failed) {
    return cardMsg.error == failed ? cardMsg.text : "";
}

void resetSearchTestCards() {
    searchTestShowCard(0);
    for (int slot = 0; slot < 2; ++slot) {
        cardPick[slot][0] = imagePath[slot][0] = savePaths[slot][0] = '\0';
    }
    exportSlot = 0;
    exportName[0] = exportImage[0] = '\0';
}

void finishSearchTestImport() {
    SDL_DestroyMutex(dialog.lock);
    dialog.lock = nullptr;
}
#endif

void sectionsVulkan(void* physical, void* getInstanceProcAddr, void* instance) {
    PFN_vkGetPhysicalDeviceProperties props = (PFN_vkGetPhysicalDeviceProperties)((PFN_vkGetInstanceProcAddr)
                                                                                     getInstanceProcAddr)(
        (VkInstance)instance, "vkGetPhysicalDeviceProperties");
    if (props == NULL) {
        return;
    }
    VkPhysicalDeviceProperties p;
    props((VkPhysicalDevice)physical, &p);
    // A device below 1.3 (vk_compat.c): how it takes the renderer's 1.3 calls, for a player's report.
    const char* compat = gpuVulkanCompat();
    snprintf(deviceLine, sizeof(deviceLine), "%.160s, Vulkan %u.%u.%u%s%.80s", p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion),
             compat[0] ? "; " : "", compat);
}

const char* sectionsVulkanDevice() {
    return deviceLine;
}

} // namespace menu
#endif // __cplusplus
