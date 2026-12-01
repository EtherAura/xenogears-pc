// The settings menu's sections (menu.h): each control reads the setting it
// shows from its module, and a change goes through that module, which
// writes settings.ini at once and applies it where it can.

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
#include "system/gamedata.h"
#include "system/perfectworks.h"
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

namespace {

// ---- layout helpers ---------------------------------------------------------------------

// A setting's row (options.h): the label on the left, the control after
// (sizes in the game's pixels: menu.h scale()); where the pane is narrow (a
// small window), each label is a line of its own above its controls. False
// when the row is not shown (a collapsed group, the Search page's filter):
// its controls are skipped. keys: the settings it shows (changed markers,
// reset, search); flags: opt::RESTART, opt::ENHANCED.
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

// A setting's choices: a drop-down (every setting's the same width), the chosen one shown at its right.
int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled = 0);
int choice(const char* id, const char* const* names, int count, int value) {
    return listChoice(id, names, count, value);
}

int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled) {
    int chosen = value;
    const char* preview = value >= 0 && value < count ? tr(names[value]) : tr("Custom");
    char hiddenId[128];
    const char* comboId = id;
    if (id != nullptr && id[0] != '#') {
        snprintf(hiddenId, sizeof hiddenId, "##%s", id);
        comboId = hiddenId;
    }
    ImGui::SetNextItemWidth(comboWidth(names, count, preview));
    if (skin::beginCombo(comboId, preview)) {
        for (int i = 0; i < count; i++) {
            if (i < 32 && (disabled & (1u << i))) {
                ImGui::BeginDisabled();
                skin::comboItem(tr(names[i]), value == i);
                ImGui::EndDisabled();
                continue;
            }
            if (skin::comboItem(tr(names[i]), value == i)) {
                chosen = i;
            }
            if (value == i) {
                ImGui::SetItemDefaultFocus();
            }
        }
        skin::endCombo();
    }
    return chosen;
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
    bool ready;
    int tag;
    char path[1024];
};
Dialog dialog;

void SDLCALL dialogDone(void* user, const char* const* list, int filter) {
    (void)user;
    (void)filter;
    SDL_LockMutex(dialog.lock);
    dialog.pending = false;
    if (list != NULL && list[0] != NULL) {
        snprintf(dialog.path, sizeof(dialog.path), "%s", list[0]);
        dialog.ready = true;
    } else if (list == NULL) {
        fprintf(stderr, "ui: file dialog: %s\n", SDL_GetError());
    }
    SDL_UnlockMutex(dialog.lock);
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

// Where to start: the field's folder (or the field, a folder), else home.
std::string startDir(const char* start) {
    SDL_PathInfo info;
    if (start != nullptr && start[0] != '\0') {
        std::string p = start;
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
    if (dialog.lock == NULL) dialog.lock = SDL_CreateMutex();
    SDL_LockMutex(dialog.lock);
    dialog.pending = false;
    if (path != nullptr) {
        snprintf(dialog.path, sizeof(dialog.path), "%s", path);
        dialog.ready = true;
    }
    SDL_UnlockMutex(dialog.lock);
}

// Ask for a file for the field `tag`; browsed() hands it over when chosen.
// Open: the menu's browser; save (a name to give): the desktop's dialog.
void browse(int tag, bool save, const SDL_DialogFileFilter* filters, int count, const char* start) {
    if (dialog.lock == NULL) {
        dialog.lock = SDL_CreateMutex();
    }
    SDL_LockMutex(dialog.lock);
    bool busy = dialog.pending;
    if (!busy) {
        dialog.pending = true;
        dialog.ready = false;
        dialog.tag = tag;
    }
    SDL_UnlockMutex(dialog.lock);
    if (busy) {
        return;
    }
    if (save) {
        SDL_ShowSaveFileDialog(dialogDone, NULL, window(), filters, count, start);
    } else {
        openBrowser(tag, true, filters, count, start);
    }
}

void browseFolder(int tag, const char* start) {
    if (dialog.lock == NULL) dialog.lock=SDL_CreateMutex();
    SDL_LockMutex(dialog.lock);
    bool busy=dialog.pending;
    if (!busy) { dialog.pending=true; dialog.ready=false; dialog.tag=tag; }
    SDL_UnlockMutex(dialog.lock);
    if (!busy) openBrowser(tag, false, nullptr, 0, start);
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
        if (dialog.pending && dialog.tag == browser.tag) browserDone(nullptr); // closed some other way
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
        bool chosen = skin::selectable(label, false);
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
    bool got = dialog.ready && dialog.tag == tag;
    if (got) {
        snprintf(out, size, "%s", dialog.path);
        dialog.ready = false;
    }
    SDL_UnlockMutex(dialog.lock);
    return got;
}

bool dialogOpen() {
    return dialog.pending;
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
        // Travel in both directions, pausing at each end. Round the
        // position to a screen pixel so the moving glyphs stay sharp.
        const double speed = 48.0 * scale();
        const double period = 2.0 * (overflow / speed + 1.0);
        const double phase = fmod(now - scroll.idleSince, period);
        const double travel = std::min(phase, period - phase) - 0.5;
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
    ImGui::PushID(id);
    float padding = ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    float buttons = ImGui::CalcTextSize(tr("Browse...")).x + padding;
    if (use != nullptr) buttons += ImGui::CalcTextSize(tr(use)).x + padding;
    ImGui::SetNextItemWidth(wide ? -1.0f : -buttons);
    bool go = scroll ? scrollingFolderInput(buf, size, *scroll)
                     : ImGui::InputText("##folder", buf, size, ImGuiInputTextFlags_EnterReturnsTrue);
    if (!wide) ImGui::SameLine();
    ImGui::BeginDisabled(dialogOpen());
    if (ImGui::Button(tr("Browse..."))) browseFolder(tag, buf[0] ? buf : NULL);
    ImGui::EndDisabled();
    if (use != nullptr) {
        ImGui::SameLine();
        go |= ImGui::Button(tr(use));
    }
    go |= browsed(tag, buf, size);
    ImGui::PopID();
    return go;
}

// A path to type (keyboard) or pick (Browse: SDL's file dialog), and a button
// that uses it. True when it is to be used: the button, a pick, or (enterUses)
// Enter in the field.
bool pathField(const char* id, char* buf, size_t size, int tag, bool save, const SDL_DialogFileFilter* filters,
               int count, const char* use, bool enterUses = true, bool wide = false) {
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
    go |= browsed(tag, buf, size);
    ImGui::PopID();
    return go && buf[0] != '\0';
}

// ---- Display ----------------------------------------------------------------------------

const struct {
    const char* value;
    const char* name;
    const char* about;
} aspects[] = {
    {"4:3tv", N_("4:3 TV"), N_("The picture as a TV showed it: the 4:3 frame, Xenogears' 216 lines at their size and place.")},
    {"4:3fill", N_("4:3 fill"), N_("The picture stretched to fill 4:3 (its 216 lines drawn 11% taller).")},
    {"1:1", N_("1:1 square pixels"), N_("Each PS1 pixel square: 320x216 is 1.48:1.")},
    {"16:9", N_("16:9 wide"), N_("Widescreen: more of the scene at the sides. Movies stay 4:3.")},
    {"16:10", N_("16:10 wide"), N_("Widescreen: more of the scene at the sides. Movies stay 4:3.")},
    {"21:9", N_("21:9 wide"), N_("Widescreen: more of the scene at the sides. Movies stay 4:3.")},
    {"32:9", N_("32:9 wide"), N_("Widescreen: more of the scene at the sides. Movies stay 4:3.")},
};
#define ASPECT_COUNT (int)IM_COUNTOF(aspects)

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
    if (row("Fullscreen", wizard ? nullptr : "fullscreen")) {
        if (offOnList("fullscreen", &full)) presentSetFullscreen(full);
        hint(wizard ? "Use the whole screen." : "F11 or Alt+Enter too.");
        overrideNote("fullscreen");
    }
    return full;
}

void resolutionRow(bool wizard = false) {
    if (!row(wizard ? "Render scale" : "Resolution", wizard ? nullptr : "upscale")) return;

    // The list: exact first, then auto, then 2x..12x (hires.c's values 1, 0, 2..12).
    static const char* const names[] = {"1x (PS1 resolution)", "Auto (from the window)", "2x", "3x", "4x",
                                        "5x", "6x", "7x", "8x", "9x", "10x", "11x", "12x"};
    int up = hiresUpscale();
    int index = up == 1 ? 0 : up == 0 ? 1 : up;
    const char* preview = wizard && index < 2 ? (index == 0 ? "1x" : tr("Auto")) : tr(names[index]);
    if (skin::beginCombo("##upscale", preview)) {
        for (int i = 0; i < (int)IM_COUNTOF(names); i++) {
            if (skin::comboItem(tr(names[i]), index == i)) hiresSetUpscale(i == 0 ? 1 : i == 1 ? 0 : i);
            if (index == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    if (wizard) {
        hint("1x uses the PS1 resolution. Auto adapts to the window.");
    } else if (up == 1) {
        hint(hiresPrecision() ? "PS1 resolution, with subpixel geometry in the displayed picture."
                             : "The PS1's picture pixel for pixel, as it always was.");
    } else {
        hint("Drawn at %dx the PS1's resolution in a copy of the picture the game never reads. Movies stay "
             "as they are.", hiresScaleNow());
        if (up == 0) {
            hint("Auto: as many times as the window's height holds PS1 lines (4x in a 1868x965 window, 9x at "
                 "4K).");
        }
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
     N_("9300 K with the red beam weak and green a little: an old set as photographs of one show it. Shevat's "
        "lavender barrier turns blue."),
     9300, 0, 0, 100, {60, 85, 100}},
};

void tvColorRows() {
    bool on = presentTvColorOn() != 0;
    if (row("TV colour", "tv_color")) {
        if (offOnList("##tv_color", &on)) presentSetTvColorOn(on);
        hint("The picture's colours as a CRT television showed them: the set's own white, phosphors and knobs. "
             "With a shader preset, the preset is given the picture in these colours. The Faithful preset turns "
             "it on.");
        overrideNote("tv_color");
    }
    int white = presentTvWhite(), phosphors = presentTvPhosphors(), tint = presentTvTint();
    int saturation = presentTvSaturation(), drive[3] = {presentTvDrive(0), presentTvDrive(1), presentTvDrive(2)};
    if (row("Television")) {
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
    if (row("White point", "tv_white")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_white", &white, 5000, 12000, "%d K", ImGuiSliderFlags_AlwaysClamp, 100))
            presentSetTvWhite(white);
        hint("The set's white. 9300 K was Japanese television's and the cool setting of most sets, bluer than a "
             "studio monitor's 6500 K (D65).");
        overrideNote("tv_white");
    }
    if (row("Phosphors", "tv_phosphors")) {
        static const char* const names[] = {N_("CRT (SMPTE C)"), N_("The display's")};
        int v = choice("##tv_phosphors", names, 2, phosphors);
        if (v != phosphors && v >= 0) presentSetTvPhosphors(v);
        hint("A CRT's red, green and blue (SMPTE C, the NTSC sets' and monitors'), or the display's own: then only "
             "the white and the knobs change the colours.");
        overrideNote("tv_phosphors");
    }
    if (row("Tint", "tv_tint")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_tint", &tint, -45, 45, "%+d", ImGuiSliderFlags_AlwaysClamp)) presentSetTvTint(tint);
        hint("The set's hue knob, in degrees: + greener, - redder.");
        overrideNote("tv_tint");
    }
    if (row("Saturation", "tv_saturation")) {
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##tv_saturation", &saturation, 0, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp, 5))
            presentSetTvSaturation(saturation);
        hint("The set's colour knob: 100%% as the console sent it, 0%% grey.");
        overrideNote("tv_saturation");
    }
    static const char* const driveRows[3] = {N_("Red drive"), N_("Green drive"), N_("Blue drive")};
    static const char* const driveKeys[3] = {"tv_red", "tv_green", "tv_blue"};
    static const char* const driveIds[3] = {"##tv_red", "##tv_green", "##tv_blue"};
    for (int b = 0; b < 3; b++) {
        if (!row(driveRows[b], driveKeys[b])) continue;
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

    // ---- what the picture is: its shape, scale, the window
    opt::group(NC_("display", "Picture"));
    const char* now = presentAspectText();
    int current = ASPECT_COUNT; // custom
    for (int i = 0; i < ASPECT_COUNT; i++) {
        if (strcmp(now, aspects[i].value) == 0) {
            current = i;
        }
    }
    if (row("Aspect", "aspect")) {
        char customName[48];
        snprintf(customName, sizeof(customName), current == ASPECT_COUNT ? tr("Custom %s") : tr("Custom w:h"), now);
        const char* preview = current < ASPECT_COUNT ? tr(aspects[current].name) : customName;
        const char* aspectNames[ASPECT_COUNT + 1];
        for (int i = 0; i < ASPECT_COUNT; i++) aspectNames[i] = aspects[i].name;
        aspectNames[ASPECT_COUNT] = customName;
        ImGui::SetNextItemWidth(comboWidth(aspectNames, ASPECT_COUNT + 1, preview));
        if (skin::beginCombo("##aspect", preview)) {
            for (int i = 0; i < ASPECT_COUNT; i++) {
                if (skin::comboItem(tr(aspects[i].name), current == i)) {
                    presentSetAspectText(aspects[i].value);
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
            hint("%s", tr(aspects[current].about));
        } else {
            hint("Widescreen at %s: more of the scene at the sides. Movies stay 4:3.", now);
        }
        if (presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE) {
            hint("The paused picture stays as it was drawn; the game draws the wide picture when it goes on.");
        }
        overrideNote("aspect");
    }
    if ((customOpen || current == ASPECT_COUNT) && row("Custom aspect")) {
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

    if (row("Vertical framing", "expanded_vertical")) {
        static const char* const framing[] = {"Original", "Expanded"};
        int expanded = presentExpandedVertical();
        int framingChoice = choice("expanded_vertical", framing, 2, expanded);
        if (framingChoice != expanded) presentSetExpandedVertical(framingChoice);
        hint("Expanded draws more above and below fields, battles and the world map, including menu backdrops. The title zooms to fill.");
        overrideNote("expanded_vertical");
    }

    int scaleMode = presentScaleMode();
    if (row("Scale", "scale")) {
        static const char* const scales[] = {"Fit", "Integer", "Stretch"};
        int v = choice("scale", scales, 3, scaleMode);
        if (v != scaleMode) {
            presentSetScale(v);
        }
        hint(v == 0   ? "As large as the window allows, in the aspect's shape."
             : v == 1 ? "Each PS1 pixel a whole number of window pixels: sharp and even."
                      : "The whole window, whatever its shape.");
        overrideNote("scale");
    }

    if (row("Wide fill", "widefill")) {
        static const char* const fills[] = {"Bars", "Zoom", "Blur"};
        int fill = presentFillMode();
        int v = choice("fill", fills, 3, fill);
        if (v != fill) {
            presentSetFill(v);
        }
        hint("Beside a 4:3 picture in a wide frame (movies): black bars, the picture zoomed to the frame's width "
             "(top and bottom cut), or the picture blurred.");
        overrideNote("widefill");
    }

    SDL_Window* win = window();
    bool full = fullscreenRow(win);

    if (row("HDR output", "hdr_output")) {
        bool requested = gpuHdrRequested() != 0;
        if (offOnList("##hdr_output", &requested)) gpuSetHdrRequested(requested);
        if (gpuHdrActive()) hint("HDR output is active.");
        else if (gpuHdrAvailable()) hint("HDR is available on this display.");
        else hint("SDR output. HDR requires support from the display, operating system and graphics driver.");
        overrideNote("hdr_output");
    }
    if (row("HDR paper white", "hdr_paper_white")) {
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
    if (row("HDR highlight strength", "hdr_highlights")) {
        int strength = gpuHdrHighlightStrength();
        ImGui::BeginDisabled(!gpuHdrRequested());
        ImGui::SetNextItemWidth(78.0f * scale());
        if (skin::sliderInt("##hdr_highlights", &strength, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp))
            gpuSetHdrHighlightStrength(strength);
        ImGui::EndDisabled();
        hint("Extra brightness for effects. At zero, all content stays at or below paper white.");
        overrideNote("hdr_highlights");
    }

#ifndef __ANDROID__ // the window fills the screen there, with or without the system bars
    if (row("Window size", "window_width window_height")) {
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
    if (customWindowOpen && row("Custom size")) {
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

    // ---- how sharp: the resolution, colour and the filters
    opt::group(N_("Quality"));
    resolutionRow();

    if (row("Scene render scale", "scene_render_scale")) {
        int scale = hiresSceneScale();
        int selected = choice("##scene_render_scale", opt::sceneScaleNames, IM_COUNTOF(opt::sceneScaleNames), scale);
        if (selected != scale) hiresSetSceneScale(selected);
        int sw, sh, ow = 0, oh = 0;
        hiresSceneSize(&sw, &sh);
        if (win) SDL_GetWindowSizeInPixels(win, &ow, &oh);
        if (sw > 0 && sh > 0 && ow > 0 && oh > 0) hint("Scene %dx%d (%dx), output %dx%d.", sw, sh, hiresSceneScaleNow(), ow, oh);
        hint("Display copy %dx. Auto and its GPU budget still set its resolution.", hiresScaleNow());
        if (hiresSceneScale() && hiresSceneScaleNow() == hiresScaleNow()) {
            if (const char* status = hiresSceneScaleStatus()) hint("%s", tr(status));
        }
        overrideNote("scene_render_scale");
    }

    if (row("Scene MSAA", "scene_msaa")) {
        int selected = hiresSceneMsaa() / 2;
        unsigned disabled = 0;
        for (int i = 1; i < IM_COUNTOF(opt::sceneMsaaNames); i++) {
            if (!hiresSceneMsaaSupported(i * 2)) disabled |= 1u << i;
        }
        int value = listChoice("##scene_msaa", opt::sceneMsaaNames, IM_COUNTOF(opt::sceneMsaaNames), selected, disabled);
        if (value != selected) hiresSetSceneMsaa(value * 2);
        if (const char* status = hiresSceneMsaaStatus()) hint("%s", tr(status));
        else if (disabled == 6) hint("Scene MSAA is unavailable on this renderer.");
        overrideNote("scene_msaa");
    }

    if (row("Anisotropic filtering", "texture_anisotropy")) {
        int current = hiresAnisotropy(), selected = 0;
        for (int i = 1; i < IM_COUNTOF(opt::anisotropyLevels); i++)
            if (opt::anisotropyLevels[i] == current) selected = i;
        int value = choice("##texture_anisotropy", opt::anisotropyNames, IM_COUNTOF(opt::anisotropyNames), selected);
        if (value != selected) hiresSetAnisotropy(opt::anisotropyLevels[value]);
        if (const char* status = hiresAnisotropyStatus()) hint("%s", tr(status));
        else hint("Reduces shimmer on angled 3D textures, including texture packs.");
        overrideNote("texture_anisotropy");
    }

    if (row("Colour", "upscale_color")) {
        static const char* const colours[] = {"True colour", "15-bit", "15-bit fine", "Raw 8-bit"};
        static const char* const about[] = {
            "No dither: smooth shading, as bright as the PS1's dither pattern; blending in 8 bits a colour.",
            "The PS1's 15-bit colour and its dither, each dot as large as a PS1 pixel.",
            "The PS1's 15-bit colour, dithered at the sharper resolution: finer, harder to see.",
            "No dither, all colours in 8 bits: dim glow layers add up, making dark areas brighter than the PS1.",
        };
        int c = hiresColor();
        int nc = choice("##upcolor", colours, IM_COUNTOF(colours), c);
        if (nc != c) {
            hiresSetColor(nc);
        }
        hint("%s%s", tr(about[nc]), hiresUpscale() == 1 && !hiresPrecision() ? tr(" (when the resolution is above 1x)") : "");
        overrideNote("upscale_color");
    }

    if (row("Filter", "present_filter")) {
        static const char* const filters[] = {"Nearest", "Linear", "Sharp", "Bicubic", "xBR (edges)"};
        static const char* const filterHints[] = {
            "Sharp pixels, as the PS1 drew them.",
            "Smoothed pixels (bilinear).",
            "Crisp pixels, all the same size at any scale: only where two meet is a window pixel blended.",
            "Smooth (bicubic); made for movies.",
            "The pixel art's edges smoothed (xBR): diagonals and curves without steps.",
        };
        int filter = presentFilter();
        int v = choice("##filter", filters, PRESENT_FILTER_COUNT, filter);
        if (v != filter) {
            presentSetFilter(v);
        }
        hint("%s", tr(filterHints[v]));
        if (scaleMode == 1 && (v == PRESENT_FILTER_LINEAR || v == PRESENT_FILTER_BICUBIC)) {
            hint("Integer scale keeps it sharp (nearest).");
        }
        overrideNote("present_filter");
    }

    if (row("Movies", "present_movie_filter")) {
        static const char* const movieFilters[] = {"Same as the filter", "Nearest", "Linear", "Sharp", "Bicubic",
                                                   "xBR (edges)"};
        int movie = presentMovieFilter() - PRESENT_FILTER_SAME;
        int v = listChoice("##moviefilter", movieFilters, PRESENT_FILTER_COUNT + 1, movie);
        if (v != movie) {
            presentSetMovieFilter(v + PRESENT_FILTER_SAME);
        }
        hint("For the movies: the filter above, or one of their own (bicubic suits them).");
        overrideNote("present_movie_filter");
    }

    // ---- nested submenus for art, shaders, performance and advanced display options
    opt::group(N_("More display"));
    if (opt::beginSubmenu("textures", N_("Textures and art"), nullptr,
                          N_("Per-category texture filters, cel redraws, enhanced text and portrait packs."))) {
        opt::group(N_("Textures and art"));
        /* One appearance control per category: native, filter, upscale or art. */
        auto appearanceRow = [&](const char* label, const char* keys, int kind, int portrait, bool last) {
            if (!row(label, keys)) return;
            ImGui::PushID(kind);
            auto selectedSet=[&]() {return portrait==1?portraitBattlePackSelected():portrait==2?portraitMenuPackSelected():portraitPackSelected();};
            auto selectSet=[&](const char* id) {if(portrait==1)portraitBattlePackSelect(id);else if(portrait==2)portraitMenuPackSelect(id);else portraitPackSelect(id);};
            static const char* names[]={"Original","Linear","Edge","Upscaled 2x","Upscaled 4x","Texture pack","Enhanced text","Cel 2x","Cel 4x","Cel 8x"};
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
                        if(skin::comboItem(set->name,selected)) {selectSet(set->id);textureSetFilter(kind,0);}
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
            if (last) {
                hint("Each category uses its selected filter, faithful native upscale or artwork pack. Text controls labels and numbers. Battle portraits also cover results; menu portraits reuse the dialogue artwork.");
                hint("Applies with upscaling or subpixel geometry. Missing pack images use the originals.");
                hint("Cel 2x/4x/8x uses faithful cel redraws of the original HUD and icons. Upscaled 2x/4x retains the original pixel artwork. Sprites -> Cel 8x uses the field sprite cel library (Packs > Sprite packs): redrawn sprites through the game\'s own palettes. 3D textures -> Cel 8x uses the field texture library (Packs > Texture pack): repainted scenery at 8x.");
                overrideNote("portrait_set");overrideNote("menu_portrait_set");overrideNote("battle_portrait_set");
                overrideNote("text_glyphs");
            }
        };
        appearanceRow("3D textures","texture_style_3d",PC_TEX_3D,-1,false);
        appearanceRow("Sprites","texture_style_sprite",PC_TEX_SPRITE,-1,false);
        appearanceRow("HUD","texture_style_hud",PC_TEX_HUD,-1,false);
        appearanceRow("Battle HUD","texture_style_battle_hud",PC_TEX_BATTLE_HUD,-1,false);
        if (row("Interface art", "texture_filter_interface")) {
            static const char* const filters[] = {"Original", "Linear", "Edge"};
            int filter = textureInterfaceFilter();
            int selected = choice("##interface", filters, TEXTURE_FILTER_COUNT, filter);
            if (selected != filter) textureSetInterfaceFilter(selected);
            hint("Smoothing for textured artwork in the in-game menus. Applies with upscaling or subpixel geometry.");
            overrideNote("texture_filter_interface");
        }
        appearanceRow("Text","texture_style_text",PC_TEX_TEXT,-1,false);
        appearanceRow("Battle icons","texture_style_icon",PC_TEX_ICON,-1,false);
        appearanceRow("Dialogue portraits","texture_filter_portrait portrait_set",PC_TEX_PORTRAIT,0,false);
        appearanceRow("Menu portraits","texture_filter_menu_portrait menu_portrait_set",PC_TEX_MENU_PORTRAIT,2,false);
        appearanceRow("Battle portraits","texture_filter_battle_portrait battle_portrait_set",PC_TEX_BATTLE_PORTRAIT,1,true);

        if (row("Text edges", "text_smooth")) {
            bool smoothText = textureGlyphSmooth() != 0;
            ImGui::BeginDisabled(textureAppearance(PC_TEX_TEXT) != 6);
            if (offOnList("##text_smooth", &smoothText, NC_("text edges", "Hard"), N_("Smooth"))) textureSetGlyphSmooth(smoothText);
            ImGui::EndDisabled();
            hint("With Text -> Enhanced text: the letters' edges blend into the picture and their outline meets the face softly. Hard keeps the crisp edges of the 8x glyphs.");
            overrideNote("text_smooth");
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("shaders", N_("Shaders"), nullptr,
                          N_("Post-processing shaders (.slangp / .slang) for the game and movies."))) {
        opt::group(N_("Shaders"));
        shaderPresetRows(); // shaders.cpp: Shader, Movie shader and their parameters
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("tvcolor", N_("TV colour"), nullptr,
                          N_("The picture's colours as a CRT television showed them, with or without a shader."))) {
        opt::group(N_("TV colour"));
        tvColorRows();
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("performance", N_("Performance"), nullptr,
                          N_("GPU frame-time budget, half-resolution large surfaces and performance overlays."))) {
        opt::group(N_("Performance"));
        if (row("Auto GPU limit", "upscale_gpu_ms")) {
            ImGui::BeginDisabled(hiresUpscale() != 0);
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
        if (hiresGpuBudget() > 0 && row("GPU frame budget", "upscale_gpu_ms")) {
            ImGui::BeginDisabled(hiresUpscale() != 0);
            int gpuBudget = hiresGpuBudget();
            ImGui::SetNextItemWidth(sliderWidth());
            if (skin::sliderInt("##gpu_budget", &gpuBudget, 1, 50, "%d ms", ImGuiSliderFlags_AlwaysClamp))
                hiresSetGpuBudget(gpuBudget);
            ImGui::EndDisabled();
            hint("The budget covers GPU work per video frame. CPU or display waits can still limit speed.");
        }
        if (row("Large surfaces", "upscale_large", opt::ENHANCED)) {
            bool coarseLarge = hiresCoarseLarge();
            ImGui::BeginDisabled(hiresSceneScale() != 0);
            if (offOnList("##upscale_large", &coarseLarge, N_("Full resolution"), N_("Half resolution")))
                hiresSetCoarseLarge(coarseLarge);
            ImGui::EndDisabled();
            if (hiresSceneScale()) hint("Available when Scene render scale is set to Match Resolution.");
            else hint("Arenas, Gears and screen-covering layers drawn at half the upscale; text, the HUD and small things stay at full. Cheaper on handheld GPUs; 2x2 blocks on their edges. Off by default.");
            overrideNote("upscale_large");
        }
        // ===== INTEGRATION POINT: port/src/ui/diagnostics.cpp (diagnostics.h) =====
        if (diagnosticsPerfRows && opt::plain()) {
            diagnosticsPerfRows();
        }
        // ===== end of the integration point =====
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("advanced", N_("Advanced"), nullptr,
                          N_("GPU batch ordering, VSync wait, display lock, pause blur and geometry precision."))) {
        opt::group(N_("Advanced"));
        if (row("GPU ordering", "gpu_ordered_batches")) {
            static const char* const modes[] = {N_("Auto"), N_("Split batches"), N_("Ordered fallback")};
            int mode = gpuOrderingMode();
            int selected = choice("##gpu_ordered_batches", modes, IM_COUNTOF(modes), mode - GPU_ORDERING_AUTO)
                           + GPU_ORDERING_AUTO;
            if (selected != mode) gpuSetOrderingMode(selected);
            static const char* const statuses[] = {
                N_("Renderer inactive."),
                N_("Hardware ordered rendering is active."),
                N_("Accelerated tile reads are active."),
                N_("Tile reads and ordered compute are active."),
                N_("Ordered compute is active."),
                N_("Exact split batches are active."),
                N_("Using exact split batches because ordered rendering is unavailable."),
            };
            hint("Hardware ordering always takes priority. On other GPUs, Auto prefers accelerated tile reads, then ordered compute. "
                 "The ordered fallback uses about 24 MiB of GPU memory.");
            hint("%s", tr(statuses[gpuOrderingStatus()]));
            overrideNote("gpu_ordered_batches");
        }

        if (row("VSync wait", "vsync_wait")) {
            static const char* const vsyncWaits[] = {"Sleep", "Spin"};
            int spin = hwSpinWait() ? 1 : 0;
            int spinChoice = choice("##vsync_wait", vsyncWaits, 2, spin);
            if (spinChoice != spin && spinChoice >= 0) hwSetSpinWait(spinChoice);
            hint("Sleep rests the game thread until its next event, so the CPU may clock down between frames. Spin keeps it busy-waiting: a steady CPU clock and vblanks delivered on time, with one core always busy and more power used.");
            overrideNote("vsync_wait");
        }

        bool lockOn = settingsInt("display_lock", 0) != 0;
        if (row("Display lock", "display_lock")) {
            if (offOnList("##display_lock", &lockOn)) {
                settingsDescribe("display_lock", "display_lock: 1 ties the game's vblank to the display's refresh when they "
                                                 "are within display_lock_tolerance Hz (FIFO; the game that much faster or "
                                                 "slower), 0 off (default)");
                settingsSetInt("display_lock", lockOn ? 1 : 0);
                settingsSave();
            }
            hint("On: when the display refreshes within the tolerance below of the game's 59.83 Hz, the game runs at the "
                 "display's rate instead (at most 0.4%% faster or slower, its sound too) and each picture is shown exactly "
                 "once, with no repeated or dropped frame. Adds the FIFO queue's latency. Off by default. Applies within "
                 "a second.");
            overrideNote("display_lock");
        }
        if (row("Lock tolerance", "display_lock_tolerance")) {
            static const char* const names[] = {"0.01 Hz", "0.02 Hz", "0.05 Hz", "0.10 Hz", "0.15 Hz", "0.20 Hz", "0.24 Hz"};
            static const int hundredths[] = {1, 2, 5, 10, 15, 20, 24};
            const char* t = settingsGet("display_lock_tolerance");
            int nowH = t != NULL && t[0] != '\0' ? (int)lround(atof(t) * 100) : 5, at = -1;
            for (int i = 0; i < 7; i++) if (hundredths[i] == nowH) at = i;
            ImGui::BeginDisabled(!lockOn);
            int v = listChoice("##display_lock_tolerance", names, 7, at);
            ImGui::EndDisabled();
            if (v != at && v >= 0) {
                char text[16];
                snprintf(text, sizeof text, "%d.%02d", hundredths[v] / 100, hundredths[v] % 100);
                settingsSet("display_lock_tolerance", text);
                settingsSave();
            }
            hint("The largest difference between the display's refresh and the game's vblank rate that Display lock "
                 "locks. 0.05 Hz by default; a display at exactly 60.00 Hz is 0.17 Hz from the game's rate, so it needs 0.20 "
                 "or more.");
            overrideNote("display_lock_tolerance");
        }

        if (row("Pause blur", "upscale_cpu_effects")) {
            bool cpuEffects = hiresCpuEffects();
            if (offOnList("##upscale_cpu_effects", &cpuEffects, N_("Original"), N_("High-res")))
                hiresSetCpuEffects(cpuEffects);
            hint("Keeps rendered detail through the Gear arena pause blur above 1x. Uses the original blur radius and colour steps. Off by default.");
            overrideNote("upscale_cpu_effects");
        }

        bool precise = hiresPrecision();
        if (row("Subpixel geometry", "geometry_precision")) {
            if (offOnList("##geometry_precision", &precise)) hiresSetPrecision(precise);
            hint("Smooths projected vertices as the camera moves. Enabled by default with upscaling.");
            overrideNote("geometry_precision");
        }
        if (row("Perspective textures", "perspective_textures")) {
            ImGui::BeginDisabled(!precise);
            bool perspective = hiresPerspective();
            if (offOnList("##perspective_textures", &perspective)) hiresSetPerspective(perspective);
            ImGui::EndDisabled();
            hint("Corrects texture swim on 3D surfaces. Screen-space sprites and menus keep their original mapping.");
            overrideNote("perspective_textures");
        }
        if (row("Restore thin surfaces", "geometry_slivers")) {
            ImGui::BeginDisabled(!precise);
            bool slivers = hiresSlivers();
            if (offOnList("##geometry_slivers", &slivers)) hiresSetSlivers(slivers);
            ImGui::EndDisabled();
            hint("Keeps thin terrain, shadows and custom surfaces visible when PS1 pixel rounding would remove them. Off by default.");
            overrideNote("geometry_slivers");
        }
        if (row("Close surface gaps", "geometry_seam_guard")) {
            ImGui::BeginDisabled(!precise);
            bool seamGuard = hiresSeamGuard();
            if (offOnList("##geometry_seam_guard", &seamGuard)) hiresSetSeamGuard(seamGuard);
            ImGui::EndDisabled();
            hint("Slightly overlaps opaque edges that met through PS1 pixel rounding.");
            overrideNote("geometry_seam_guard");
        }
        opt::endSubmenu();
    }

    opt::endPage();
}

// ---- Effects (HD-2D scene lighting, depth of field and atmosphere: gpu/scene.c) --------

void effectsSection() {
    opt::beginPage("effects", EFFECTS);

    // The reasons the scene effects give when they show nothing (port/src/gpu/scene.c),
    // named here for the catalogs (tools/l10n.py reads the UI's sources); hint() shows
    // them through tr().
    static const char* const sceneReasons[] = {
        N_("no focus point in this view"), N_("a movie-backed scene"), N_("no frame"), N_("no display copy yet"),
        N_("not available on this device, or without memory for it"),
        N_("the game gave no view for this scene"), N_("being prepared (shaders compiling)")};
    (void)sceneReasons;
    static const char* const levels[] = {N_("Off"), N_("Subtle"), N_("Medium"), N_("Strong")};

    // Quick preset row at the top of Effects so players can switch the whole HD-2D stack in one click.
    opt::group(N_("HD-2D preset"));
    if (row("All effects", nullptr, opt::ENHANCED)) {
        // Every effect with an Off/Subtle/Medium/Strong level below; the vignette is set one step
        // lighter at Medium and Strong.
        int core[] = {sceneDof(), sceneTiltShift(), sceneLighting(), sceneGlow(), sceneShadows(),
                      sceneCloudShadows(), sceneLightShafts(), sceneSunGlare(), sceneFog(), sceneGrade(),
                      sceneContrastKeep(), sceneBokeh(), sceneMetalSheen(), sceneWaterGlints(), sceneParticles()};
        auto vignetteFor = [](int level) { return level == 0 ? 0 : level == 3 ? 2 : 1; };
        int matched = core[0];
        for (int v : core) {
            if (v != matched) { matched = -1; break; }
        }
        if (matched >= 0 && sceneVignette() != vignetteFor(matched)) matched = -1;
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
             "and particles). Open a category below to tune individual effects.");
    }

    opt::group(N_("Categories"));
    char dofSummary[48], lightSummary[48], atmoSummary[48];
    {
        int n = (sceneDof() != 0) + (sceneTiltShift() != 0);
        if (n == 0) snprintf(dofSummary, sizeof dofSummary, "%s", tr("Off"));
        else if (sceneDof() != 0 && sceneTiltShift() == 0) snprintf(dofSummary, sizeof dofSummary, "%s", tr(levels[sceneDof()]));
        else snprintf(dofSummary, sizeof dofSummary, tr("%d on"), n);
    }
    {
        int n = (sceneLighting() != 0) + (sceneGlow() != 0) + (sceneShadows() != 0) +
                (sceneCloudShadows() != 0) + (sceneLightShafts() != 0) + (sceneSunGlare() != 0);
        if (n == 0) snprintf(lightSummary, sizeof lightSummary, "%s", tr("Off"));
        else snprintf(lightSummary, sizeof lightSummary, tr("%d on"), n);
    }
    {
        int n = (sceneFog() != 0) + (sceneGrade() != 0) + (sceneVignette() != 0) + (sceneContrastKeep() != 0) +
                (sceneBokeh() != 0) + (sceneMetalSheen() != 0) + (sceneWaterGlints() != 0) + (sceneParticles() != 0);
        if (n == 0) snprintf(atmoSummary, sizeof atmoSummary, "%s", tr("Off"));
        else snprintf(atmoSummary, sizeof atmoSummary, tr("%d on"), n);
    }

    if (opt::beginSubmenu("dof", N_("Depth of field"), dofSummary,
                          N_("Focus blur, focus range, dialogue focus and miniature tilt-shift."))) {
        opt::group(N_("Depth of field"));
        if (row("Depth of field", "depth_of_field", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneDof();
            int chosen = choice("##depth_of_field", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetDof(chosen);
            hint("In fields, battles and on the world map, scenery and characters behind and in front of the party "
                 "soften. Dialogue, portraits and the HUD stay sharp, and the PS1 picture itself is not changed. Off by "
                 "default.");
            if (sceneDofStatus() != nullptr) hint("Not shown now: %s.", tr(sceneDofStatus()));
            overrideNote("depth_of_field");
        }
        if (row("Focus range", "depth_of_field_focus", opt::ENHANCED)) {
            static const char* const ranges[] = {N_("Narrow"), N_("Normal"), N_("Wide")};
            ImGui::BeginDisabled(sceneDof() == 0);
            int range = sceneDofFocus();
            int chosen = choice("##depth_of_field_focus", ranges, IM_COUNTOF(ranges), range);
            ImGui::EndDisabled();
            if (chosen != range) sceneSetDofFocus(chosen);
            hint("How deep the sharp range around the party is. Narrow softens more of the scene; Wide only what is far "
                 "behind or close to the camera.");
            overrideNote("depth_of_field_focus");
        }
        if (row("Dialogue focus", "depth_of_field_dialogue", opt::ENHANCED)) {
            ImGui::BeginDisabled(sceneDof() == 0);
            bool on = sceneDofDialogue() != 0;
            if (offOnList("##depth_of_field_dialogue", &on)) sceneSetDofDialogue(on ? 1 : 0);
            ImGui::EndDisabled();
            hint("In fields, while someone speaks the focus moves to them and the room around them softens a little "
                 "more, easing in and back out over half a second. On by default, with Depth of field.");
            overrideNote("depth_of_field_dialogue");
        }
        if (row("Tilt-shift", "tilt_shift", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneTiltShift();
            int chosen = choice("##tilt_shift", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetTiltShift(chosen);
            hint("In fields and on the world map, the picture blurs toward its edges, faintly at first and most at the "
                 "edge, the miniature look. With Depth of field on too, the stronger blur of the two shows. Dialogue, "
                 "portraits and the HUD stay sharp. Off by default.");
            overrideNote("tilt_shift");
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("lighting", N_("Lighting"), lightSummary,
                          N_("Scene lighting, firelight flicker, character lighting, glow, shadows, clouds, shafts and sun glare."))) {
        opt::group(N_("Lighting and shadows"));
        if (row("Lighting", "lighting", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneLighting();
            int chosen = choice("##lighting", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetLighting(chosen);
            hint("In fields, battles and on the world map, the scenery gets light from above, shade in corners and under "
                 "overhangs, and light from bright spots such as lamps and fires. Dialogue, portraits and the HUD are not "
                 "touched, and the PS1 picture itself is not changed. Off by default.");
            if ((sceneLighting() || sceneGlow()) && sceneLightingStatus() != nullptr)
                hint("Not shown now: %s.", tr(sceneLightingStatus()));
            overrideNote("lighting");
        }
        if (row("Firelight", "lighting_firelight", opt::ENHANCED)) {
            ImGui::BeginDisabled(sceneLighting() == 0 && sceneGlow() == 0);
            bool on = sceneFirelight() != 0;
            if (offOnList("##lighting_firelight", &on)) sceneSetFirelight(on ? 1 : 0);
            ImGui::EndDisabled();
            hint("Indoors, at night and in battles, fires, torches and lamps flicker: the light they throw on what is "
                 "around them and their glow rise and fall, each fire in its own rhythm, and they keep their painted "
                 "brightness under the lighting's shade. Windows, the sky and white or blue lights stay steady. On by "
                 "default, with Lighting or Glow.");
            overrideNote("lighting_firelight");
        }
        if (row("Character light", "lighting_characters", opt::ENHANCED)) {
            ImGui::BeginDisabled(sceneLighting() == 0);
            bool on = sceneLightCharacters() != 0;
            if (offOnList("##lighting_characters", &on)) sceneSetLightCharacters(on ? 1 : 0);
            ImGui::EndDisabled();
            hint("The characters take the lighting too: brighter on the side toward the sun with a thin warm edge there, "
                 "darker on the far side, shade at their feet in corners, and a glow from what is near white. On by "
                 "default, with Lighting.");
            overrideNote("lighting_characters");
        }
        if (row("Glow", "glow", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneGlow();
            int chosen = choice("##glow", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetGlow(chosen);
            hint("In fields, battles and on the world map, bright areas such as lamps, fires and windows glow softly. Off by "
                 "default.");
            overrideNote("glow");
        }
        if (row("Shadows", "shadows", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneShadows();
            int chosen = choice("##shadows", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetShadows(chosen);
            hint("In fields, battles and on the world map, the scenery casts shadows from a sun set when each place starts, "
                 "and the characters cast theirs too. Dialogue, portraits and the HUD are not touched. Off by "
                 "default.");
            if (!sceneLighting() && !sceneGlow() && sceneLightingStatus() != nullptr)
                hint("Not shown now: %s.", tr(sceneLightingStatus()));
            overrideNote("shadows");
        }
        if (row("Cloud shadows", "cloud_shadows", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneCloudShadows();
            int chosen = choice("##cloud_shadows", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetCloudShadows(chosen);
            hint("On the world map and in fields outdoors, the soft shadows of clouds drift slowly over the ground. "
                 "Dialogue, portraits and the HUD are not touched. Off by default.");
            overrideNote("cloud_shadows");
        }
        if (row("Light shafts", "light_shafts", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneLightShafts();
            int chosen = choice("##light_shafts", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetLightShafts(chosen);
            hint("In fields and on the world map, light spills in shafts from windows, openings and the sky, and soft "
                 "sunbeams slant down from above. Dialogue, portraits and the HUD are not touched. Off by default.");
            overrideNote("light_shafts");
        }
        if (row("Sun glare", "sun_glare", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneSunGlare();
            int chosen = choice("##sun_glare", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetSunGlare(chosen);
            hint("On the world map and in fields outdoors by day, a soft warm glow spills in from the sun's side of the "
                 "picture, with a few faint lens rings across it, where sky or far scenery shows that way. Dialogue, "
                 "portraits and the HUD are not touched. Off by default.");
            overrideNote("sun_glare");
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("atmosphere", N_("Atmosphere"), atmoSummary,
                          N_("Distance fog, colour grade, vignette, ambient particles and footstep dust."))) {
        opt::group(N_("Atmosphere and colour"));
        if (row("Fog", "fog", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneFog();
            int chosen = choice("##fog", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetFog(chosen);
            hint("In fields, battles and on the world map, a haze that thickens past the characters, in the colour of the "
                 "farthest scenery. Small rooms barely change. Dialogue, portraits and the HUD are not touched. Off by "
                 "default.");
            if (!sceneLighting() && !sceneGlow() && !sceneShadows() && sceneLightingStatus() != nullptr)
                hint("Not shown now: %s.", tr(sceneLightingStatus()));
            overrideNote("fog");
        }
        if (row("Colour grade", "color_grade", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneGrade();
            int chosen = choice("##color_grade", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetGrade(chosen);
            hint("In fields, battles and on the world map, shadows a little cool and highlights a little warm, with a touch "
                 "more colour and contrast. Dialogue, portraits and the HUD are not touched. Off by default.");
            if (!sceneLighting() && !sceneGlow() && !sceneShadows() && !sceneFog() && sceneLightingStatus() != nullptr)
                hint("Not shown now: %s.", tr(sceneLightingStatus()));
            overrideNote("color_grade");
        }
        if (row("Adapt to the area", "color_grade_area", opt::ENHANCED)) {
            ImGui::BeginDisabled(sceneGrade() == 0);
            bool on = sceneGradeArea() != 0;
            if (offOnList("##color_grade_area", &on)) sceneSetGradeArea(on ? 1 : 0);
            ImGui::EndDisabled();
            hint("The colour grade also leans gently into each place's own colour: a sandy place a little warmer, a green "
                 "one a little greener, a dark one a little bluer in its shadows. Dialogue, portraits and the HUD are not "
                 "touched. On by default, with Colour grade.");
            overrideNote("color_grade_area");
        }
        if (row("Vignette", "vignette", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneVignette();
            int chosen = choice("##vignette", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetVignette(chosen);
            hint("In fields, battles and on the world map, the picture's edges a little darker, drawing the eye to the "
                 "middle. Dialogue, portraits and the HUD are not touched. Off by default.");
            overrideNote("vignette");
        }
        // Keep contrast (xg-rgcf.5.32): the finished picture's range brought back toward the game's own.
        if (row("Keep contrast", "contrast_keep", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneContrastKeep();
            int chosen = choice("##contrast_keep", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetContrastKeep(chosen);
            hint("With the effects above on, the picture can lose some of its range: haze lifts the darkest parts and "
                 "shade lowers the brightest. This measures both ends of each picture and brings them back toward the "
                 "game's own, part of the way or all of it (Strong), easing as the scene changes. It does nothing "
                 "with every effect off. Off by default.");
            overrideNote("contrast_keep");
        }
        // Film (xg-rgcf.5.41): a matte finish and a still grain, the scene's last step.
        if (row("Matte", "matte", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneMatte();
            int chosen = choice("##matte", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetMatte(chosen);
            hint("A matte finish on the picture in fields, battles and on the world map, characters included: the "
                 "deepest shadows lifted a little and cooled, the highlights rolled off softly, the middle as it is. "
                 "Dialogue, portraits and the HUD are not touched. Off by default.");
            overrideNote("matte");
        }
        if (row("Film grain", "film_grain", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneFilmGrain();
            int chosen = choice("##film_grain", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetFilmGrain(chosen);
            hint("A fine film grain on the picture in fields, battles and on the world map, characters included. The "
                 "grain holds still: one pattern fixed to the screen, so it does not crawl or flicker. Dialogue, "
                 "portraits and the HUD are not touched. Off by default.");
            overrideNote("film_grain");
        }
        if (row("Bokeh", "bokeh", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneBokeh();
            int chosen = choice("##bokeh", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetBokeh(chosen);
            hint("With the depth of field or the tilt-shift on, lamps, windows and sparks in the blurred parts "
                 "of the picture open into soft discs. A bright wall or sky makes none, and neither do the "
                 "characters. Off by default.");
            overrideNote("bokeh");
        }
        if (row("Metal sheen", "metal_sheen", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneMetalSheen();
            int chosen = choice("##metal_sheen", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetMetalSheen(chosen);
            hint("Gears, ships and the other models the game lights itself take a highlight from the room's "
                 "sun, as metal does. Painted scenery and the characters are not touched. Off by default.");
            overrideNote("metal_sheen");
        }
        if (row("Water glints", "water_glints", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneWaterGlints();
            int chosen = choice("##water_glints", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetWaterGlints(chosen);
            hint("The open sea round a ship and the pools in a room sparkle toward the room's sun: short "
                 "glints that gather on the waves and twinkle. Dialogue, portraits and the HUD are not "
                 "touched. Off by default.");
            overrideNote("water_glints");
        }
        if (row("Particles", "particles", opt::ENHANCED)) {
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED);
            int level = sceneParticles();
            int chosen = choice("##particles", levels, IM_COUNTOF(levels), level);
            ImGui::EndDisabled();
            if (chosen != level) sceneSetParticles(chosen);
            hint("In fields, battles and on the world map, fine dust drifting where the place is lit, and warm embers where "
                 "it is dark. Dialogue, portraits and the HUD are not touched. Off by default.");
            overrideNote("particles");
        }
        if (row("Particle size", "particle_size", opt::ENHANCED)) {
            static const char* const sizes[] = {N_("Small"), NC_("size", "Medium"), N_("Large")};
            ImGui::BeginDisabled(engineThis() != ENGINE_ENHANCED || sceneParticles() == 0);
            int size = sceneParticleSize();
            int chosen = choice("##particle_size", sizes, IM_COUNTOF(sizes), size);
            ImGui::EndDisabled();
            if (chosen != size) sceneSetParticleSize(chosen);
            hint("How big the particles are. Small by default.");
            overrideNote("particle_size");
        }
        if (row("Footstep dust", "particles_footsteps", opt::ENHANCED)) {
            ImGui::BeginDisabled(sceneParticles() == 0);
            bool on = sceneFootstepDust() != 0;
            if (offOnList("##particles_footsteps", &on)) sceneSetFootstepDust(on ? 1 : 0);
            ImGui::EndDisabled();
            hint("Characters kick up a little dust where they walk on sand, dirt or a dusty floor, more when they run, a "
                 "step paler than the ground, lingering a moment. On by default, with Particles.");
            overrideNote("particles_footsteps");
        }
        opt::endSubmenu();
    }

    opt::endPage();
}

// ---- Packs ------------------------------------------------------------------------------

// A pack library's folder kept in settings.ini as it is given ("none": no
// library; unset: the default folder beside the executable), read again with
// the packs (texturePackReload).
void libraryRow(const char* label, const char* key, int tag, const char* defaultName, const char* about) {
    if (!row(label, key)) return;
    static std::string texts[8];
    static bool loaded[8];
    int slot = tag % 8;
    char buf[3072];
    if (!loaded[slot]) {
        const char* v = settingsGet(key);
        texts[slot] = v != NULL ? v : "";
        loaded[slot] = true;
    }
    snprintf(buf, sizeof buf, "%s", texts[slot].c_str());
    ImGui::PushID(key);
    if (folderField(key, buf, sizeof buf, tag, "Use") && buf[0] != '\0') {
        settingsSet(key, buf);
        settingsSave();
        texturePackReload();
    }
    texts[slot] = buf;
    if (ImGui::Button(tr("None"))) {
        settingsSet(key, "none");
        settingsSave();
        texts[slot] = "none";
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
    if (!row("Disc folder")) return;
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
    if (!row("Copy in a pack")) return;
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
    if (!row("Packs in the app")) return;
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

void packsSection() {
    opt::beginPage("packs", PACKS);
    opt::group(N_("Pack folders"));
#ifdef __ANDROID__
    androidPacksRow();
#endif
    if (row("Texture pack", "texture_pack")) {
        static char packPath[3072];
        static bool texturePathsLoaded;
        if (!texturePathsLoaded) {
            snprintf(packPath,sizeof(packPath),"%s",texturePackRoot());
            texturePathsLoaded=true;
        }
        if (folderField("texture_pack",packPath,sizeof(packPath),901,"Use")) {textureFreezeAppearances();texturePackSetRoot(packPath);}
        if (ImGui::Button(tr("Reload pack"))) texturePackReload();
        ImGui::SameLine();
        if (ImGui::Button(tr("Disable pack"))) { texturePackSetRoot(""); packPath[0]=0; }
        TexturePackStats pack;
        texturePackStats(&pack);
        if (pack.name[0]) wrappedText("%s%s%s",pack.name,pack.author[0]?tr(" by "):"",pack.author);
        hint("%s: %s",texturePackVersion(),pack.message);
        if (pack.enabled) hint("%llu PNG loads, %llu replacement draws, %llu missing keys, %llu invalid files; %.1f MiB cached",
            (unsigned long long)pack.loads,(unsigned long long)pack.draws,(unsigned long long)pack.misses,
            (unsigned long long)pack.invalid,(double)pack.bytes/(1024*1024));
        hint("Choose the folder containing %s. Packs apply with upscaling or subpixel geometry. Reload after editing PNGs. Edge keeps authored detail above 1x. Display > Textures and art chooses where each kind of picture uses it.",texturePackVersion());
        overrideNote("texture_pack");
    }

    /* A Beetle PSX HW replacement folder (the community's HD packs), beside the texture pack. */
    if (row("Beetle PSX pack", "beetle_pack beetle_pack_order")) {
        static char beetlePath[3072];
        static bool beetlePathLoaded;
        if (!beetlePathLoaded) {
            snprintf(beetlePath,sizeof(beetlePath),"%s",texturePackBeetleRoot());
            beetlePathLoaded=true;
        }
        if (folderField("beetle_pack",beetlePath,sizeof(beetlePath),908,"Use")) {textureFreezeAppearances();texturePackBeetleSetRoot(beetlePath);}
        if (ImGui::Button(tr("Reload##beetle"))) texturePackReload();
        ImGui::SameLine();
        if (ImGui::Button(tr("Disable##beetle"))) { texturePackBeetleSetRoot(""); beetlePath[0]=0; }
        static const char* const orders[]={"Our texture pack first","Beetle pack first"};
        int first=texturePackBeetleFirst();
        int v=choice("##beetle_order",orders,2,first);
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

    if (row("HUD packs", "ui_packs")) {
        static char celPath[3072];static bool celPathLoaded;
        if(!celPathLoaded){snprintf(celPath,sizeof(celPath),"%s",textureCelRoot());celPathLoaded=true;}
        if(folderField("ui_packs",celPath,sizeof(celPath),905,"Use"))textureCelSetRoot(celPath);
        if(ImGui::Button(tr("Reload HUD artwork")))textureCelReload();
        hint("%s",textureCelStatus());overrideNote("ui_packs");
    }

    if (row("Portrait packs", "portrait_packs")) {
        static char portraitPath[3072];
        static bool portraitPathLoaded;
        if (!portraitPathLoaded) {
            snprintf(portraitPath,sizeof(portraitPath),"%s",portraitPackRoot());
            portraitPathLoaded=true;
        }
        if (folderField("portrait_packs",portraitPath,sizeof(portraitPath),904,"Use")) portraitPackSetRoot(portraitPath);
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

    libraryRow("Sprite packs", "sprite_packs", 906, "sprite-packs beside the executable",
               "The field sprite cel library (Display > Textures and art > Sprites -> Cel 8x): a folder holding a "
               "version folder (SLUS-00664 or SLPS-01160). None keeps the game's sprites. Read again at once.");
    libraryRow("Glyph packs", "glyph_packs", 907, "glyph-packs beside the executable",
               "The HD lettering library (Display > Textures and art > Text -> Enhanced text): a folder holding a "
               "version folder. None keeps the game's own letters. Read again at once.");

    moviePackRows(); // movies.cpp: Pack movies

    opt::group(N_("Advanced"), opt::COLLAPSED);
    if (row("Sprite preload", "sprite_preload")) {
        const char* p = settingsGet("sprite_preload");
        bool preload = !(p != NULL && strcmp(p, "0") == 0);
        if (offOnList("##sprite_preload", &preload, N_("At their first draw"), N_("While the room loads"))) {
            settingsSetInt("sprite_preload", preload ? 1 : 0);
            settingsSave();
            texturePackReload();
        }
        hint("A room's sprite pack cels and poses, and the party's poses, decoded in the background as the room "
             "loads (the default), or each when it is first drawn (less memory, a hitch where a new one appears). "
             "Reloads the packs.");
        overrideNote("sprite_preload");
    }
    if (row("Pack GPU memory", "texture_pack_gpu_mb", opt::RESTART)) {
        static const char* const names[] = {"256 MB", "512 MB", "1 GB", "2 GB", "4 GB"};
        static const int mb[] = {256, 512, 1024, 2048, 4096};
        int nowMb = settingsInt("texture_pack_gpu_mb", 512), at = -1;
        for (int i = 0; i < 5; i++) if (mb[i] == nowMb) at = i;
        int v = listChoice("##texture_pack_gpu_mb", names, 5, at);
        if (v != at && v >= 0) {
            settingsSetInt("texture_pack_gpu_mb", mb[v]);
            settingsSave();
        }
        hint("The GPU memory texture pack images may take (at most a quarter of the GPU's). 512 MB by default; "
             "more keeps more of a large pack ready, less leaves room on a small or shared GPU.");
        overrideNote("texture_pack_gpu_mb");
    }
    if (row("Discovery", "texture_dump")) {
        static char dumpPath[3072];
        static bool dumpPathLoaded;
        if (!dumpPathLoaded) {
            snprintf(dumpPath,sizeof(dumpPath),"%s",textureDumpRoot());
            dumpPathLoaded=true;
        }
        if (folderField("texture_dump",dumpPath,sizeof(dumpPath),902,"Start")) textureDumpSetRoot(dumpPath);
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

char japanesePaths[2][4096];
bool japanesePathsLoaded;
Message regionalMsg;
const SDL_DialogFileFilter japaneseFilters[] = {{"Japanese Xenogears discs", "cue;bin;img"}, {"All files", "*"}};

// A slider of milliseconds kept in settings.ini (the output reads it at once).
void audioSlider(const char* id, const char* key, int def, int lo, int hi) {
    int ms = settingsInt(key, def);
    ImGui::SetNextItemWidth(sliderWidth());
    if (skin::sliderInt(id, &ms, lo, hi, "%d ms")) {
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
    if (!japanesePathsLoaded) {
        for (int disc = 1; disc <= 2; ++disc)
            snprintf(japanesePaths[disc-1], sizeof japanesePaths[0], "%s", regionalSourcePath(disc));
        japanesePathsLoaded = true;
    }
    opt::beginPage("audio", AUDIO);
    opt::group(N_("Sound"));
    if (row("Volume", "volume")) {
        int volume = settingsInt("volume", 100);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##volume", &volume, 0, 100, "%d%%")) {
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

    if (row("Binaural audio", "binaural_headphones")) {
        bool on = spuHeadphonesEnabled() != 0;
        if (offOnList("##binaural_headphones", &on)) spuHeadphonesSet(on);
        hint("%s", tr("Hear instruments and sound effects across a front soundstage on stereo headphones. Movie audio keeps its original mix."));
        overrideNote("binaural_headphones");
    }

    if (row("Latency", "audio_latency")) {
        audioSlider("##latency", "audio_latency", 40, 10, 250);
        hint("How far ahead the sound is queued for the device: lower answers sooner, higher is safer if the sound "
             "crackles. 40 ms by default.");
        overrideNote("audio_latency");
    }

    opt::group(N_("More audio"));
    bool battle = settingsBool("japanese_battle_voices", 0);
    bool movies = regionalMovieEnabled();
    bool japanese1 = regionalSourceFound(1) != 0, japanese2 = regionalSourceFound(2) != 0;
    bool japanese = japanese1 || japanese2;
    const char* jpSummary = (battle && movies) ? tr("Voices & cutscenes")
                          : battle             ? tr("Battle voices")
                          : movies             ? tr("Cutscenes")
                                               : tr("Off");
    if (opt::beginSubmenu("japanese", N_("Japanese audio"), jpSummary,
                          N_("Use Japanese battle voices and cutscene audio from your own Japanese discs."))) {
        opt::group(N_("Japanese audio"));
        if (row("Battle voices", "japanese_battle_voices", opt::RESTART)) {
            ImGui::BeginDisabled(!japanese && !battle); // on already: it can still be turned off
            if (offOnList("##japanese_battle_voices", &battle)) regionalSetBattle(battle);
            ImGui::EndDisabled();
            hint("Uses your Japanese discs. Restart the game after changing this option.");
            japaneseDiscsNote(battle, japanese1, japanese2);
            if (battle != (regionalBattleEnabled() != 0)) warning("Saved for the next launch.");
            overrideNote("japanese_battle_voices");
        }
        if (row("Cutscene audio", "japanese_cutscene_audio")) {
            ImGui::BeginDisabled(!japanese && !movies);
            if (offOnList("##japanese_cutscene_audio", &movies)) regionalSetMovie(movies);
            ImGui::EndDisabled();
            hint("Applies to the next cutscene. Keeps this version's video and text.");
            japaneseDiscsNote(movies, japanese1, japanese2);
            overrideNote("japanese_cutscene_audio");
        }
        for (int disc = 1; disc <= 2; ++disc) {
            if (!row(disc == 1 ? "Japanese Disc 1" : "Japanese Disc 2", disc == 1 ? "japanese_disc1" : "japanese_disc2")) {
                continue;
            }
            ImGui::PushID(disc);
            if (pathField("japanese-image", japanesePaths[disc-1], sizeof japanesePaths[0], 60+disc,
                          false, japaneseFilters, 2, "Use")) {
                char why[1200];
                bool ok = regionalSetSource(disc, japanesePaths[disc-1], why, sizeof why);
                regionalMsg.set(!ok, "%s", why);
            }
            if (battle || movies) hint("%s", regionalSourceStatus(disc));
            hint("Your Japanese disc's image, for its battle voices and cutscene audio.");
            if (disc == 2) regionalMsg.draw();
            ImGui::PopID();
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("advanced", N_("Advanced"), nullptr,
                          N_("Audio latency ceiling and active SDL audio driver."))) {
        opt::group(N_("Advanced"));
        if (row("Latency ceiling", "audio_latency_max")) {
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
        opt::endSubmenu();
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
    char note[96];
};
Capture cap;

const char* keyLabel(SDL_Scancode key) {
    if (key == SDL_SCANCODE_UNKNOWN) {
        return "-";
    }
    const char* name = SDL_GetScancodeName(key);
    return name != NULL && name[0] != '\0' ? name : "?";
}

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
    if (SDL_GetTicksNS() - cap.since > CAPTURE_TIMEOUT_NS) {
        cap.active = false;
    }
    if (cap.note[0] != '\0') {
        warning("%s", cap.note);
    }
    if (ImGui::Button(tr("Clear"))) {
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

// The bindings: a row for each PS1 button, its keys and (or) its gamepad input.
void bindingTable(const char* id, bool keys, bool gamepad) {
    if (ImGui::GetContentRegionAvail().x < 240*scale()) {
        ImGui::PushID(id);
        for (int b = 0; b < PAD_BUTTONS; b++) {
            ImGui::PushID(b);
            markBlock();
            wrappedText("%s %s", skin::psButtonGlyph(padButtonName(b)), trc("pad", padButtonLabel(b)));
            for (int k = 0; keys && k < PAD_KEYS; k++) {
                ImGui::PushID(k);
                if (k) sameLineFor(keyLabel(padKey(b,k)));
                if (ImGui::Button(keyLabel(padKey(b,k)))) startCapture(false,b,k);
                ImGui::PopID();
            }
            if (gamepad && ImGui::Button(inputLabel(padGamepadInput(b)), ImVec2(-1,0))) startCapture(true,b,0);
            ImGui::PopID();
        }
        ImGui::PopID();
        return;
    }
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp;
    int columns = 1 + (keys ? PAD_KEYS : 0) + (gamepad ? 1 : 0);
    if (!ImGui::BeginTable(id, columns, tf)) {
        return;
    }
    ImGui::TableSetupColumn("PS1 button", ImGuiTableColumnFlags_WidthFixed, 86.0f * scale());
    const char* names[4] = {"PS1 button"};
    int n = 1;
    if (keys) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Second key", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        names[n++] = N_("Key");
        names[n++] = N_("Second");
    }
    if (gamepad) {
        ImGui::TableSetupColumn("Gamepad", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        names[n++] = N_("Gamepad");
    }
    headers(names, n);
    for (int b = 0; b < PAD_BUTTONS; b++) {
        ImGui::PushID(b);
        ImGui::TableNextRow(0, ROW * scale());
        ImGui::TableSetColumnIndex(0);
        markBlock();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s %s", skin::psButtonGlyph(padButtonName(b)), trc("pad", padButtonLabel(b)));
        for (int k = 0; keys && k < PAD_KEYS; k++) {
            ImGui::TableSetColumnIndex(1 + k);
            ImGui::PushID(k);
            if (ImGui::Button(keyLabel(padKey(b, k)), ImVec2(-1, 0))) {
                startCapture(false, b, k);
            }
            ImGui::PopID();
        }
        if (gamepad) {
            ImGui::TableSetColumnIndex(columns - 1);
            if (ImGui::Button(inputLabel(padGamepadInput(b)), ImVec2(-1, 0))) {
                startCapture(true, b, 0);
            }
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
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
    if (row("Touch pad", "touch_pad")) {
        static const char* const modes[] = {N_("Off"), N_("On"), N_("Automatic")};
        int m = touchMode();
        int chosen = choice("touch_pad", modes, 3, m);
        if (chosen != m) {
            touchSetMode(chosen);
            touchKeptOpen = true;
            off = chosen == 0;
        }
        hint("Automatic: shown from your first touch until you use a controller or a keyboard. The menu button "
             "opens this menu, the four squares the hotkeys' row (save and load states, the disc, the picture). "
             "Back opens and leaves the menu.");
    }
    if (row("Layout", "touch_pad_layout")) {
        static const char* const layouts[] = {N_("Buttons"), N_("Buttons and sticks")};
        int l = touchLayout();
        ImGui::BeginDisabled(off);
        ImGui::BeginGroup();
        int chosen = choice("touch_pad_layout", layouts, 2, l);
        ImGui::EndGroup();
        ImGui::EndDisabled();
        if (!off && chosen != l) {
            touchSetLayout(chosen);
            preview = true;
        }
        hint("Buttons and sticks adds a left stick, which moves as the D-pad does. In the Enhanced engine, with "
             "the free camera or the first-person look turned on (Camera), a right stick "
             "turns and tilts the camera and, with L2 held, zooms it; the button over the stick returns to the "
             "game's view, and the eye enters and leaves the first-person view.");
    }
    if (row("Touch opacity", "touch_pad_opacity")) {
        int opacity = touchOpacityPercent();
        ImGui::BeginDisabled(off);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##touch_opacity", &opacity, 10, 100, "%d%%")) {
            touchSetOpacityPercent(opacity);
            preview = !off;
        }
        preview |= !off && ImGui::IsItemActive();
        ImGui::EndDisabled();
        hint("The pad shows over the menu while you change it.");
    }
    if (row("Touch size", "touch_pad_size")) {
        int size = touchSizePercent();
        ImGui::BeginDisabled(off);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##touch_size", &size, 60, 140, "%d%%")) {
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
    opt::group(N_("Controller"));
    if (row("JP controls (US)", "jp_controls_us")) {
        bool jp = padRegionalControls(0);
        if (offOnList("##jp_controls_us", &jp)) padSetRegionalControls(0, jp);
        hint("Circle confirms, Cross cancels; Triangle and Square follow the Japanese convention too.");
        overrideNote("jp_controls_us");
    }
    if (row("US controls (JP)", "us_controls_jp")) {
        bool us = padRegionalControls(1);
        if (offOnList("##us_controls_jp", &us)) padSetRegionalControls(1, us);
        hint("Cross confirms, Circle cancels. Your keyboard and controller bindings stay independent.");
        overrideNote("us_controls_jp");
    }
    if (row("Auto-run", "auto_run")) {
        bool autoRun = pcGameplayAutoRunSetting() != 0;
        if (offOnList("##auto_run", &autoRun)) pcGameplaySetAutoRun(autoRun);
        hint("The party runs in fields without a button held, on foot or in a Gear. Hold the run button (Cancel) "
             "to walk, and to make the shorter jump. Rooms where the game allows no running stay as they are, and "
             "online play uses the original. Off: the original, hold the button to run.");
        overrideNote("auto_run");
    }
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
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        if (count == 0) {
            hint("No gamepad connected. The first one is pad 1 (with the keyboard), the second pad 2.");
        }
        for (int i = 0; i < count; i++) {
            const char* name = SDL_GetGamepadNameForID(ids[i]);
            hint("Pad %d: %s", i + 1, name != NULL ? name : tr("gamepad"));
        }
        SDL_free(ids);
    }

    if (row("Background input", "pad_background")) {
        bool background = padBackgroundInput() != 0;
        if (offOnList("##pad_background", &background)) {
            padSetBackgroundInput(background);
        }
        hint("Off: the controller is ignored while another window has the focus. On: it plays either way.");
        overrideNote("pad_background");
    }

    bool stick = padStickDpad();
    if (row("Left stick as D-pad", "pad_stick_dpad")) {
        if (offOnList("##pad_stick_dpad", &stick)) {
            padSetStickDpad(stick);
        }
        hint("Left stick drives the D-pad directions.");
        overrideNote("pad_stick_dpad");
    }
    if (row("Stick dead zone", "pad_stick_deadzone")) {
        int deadzone = padStickDeadzone();
        ImGui::BeginDisabled(!stick);
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##deadzone", &deadzone, 0, 95, "%d%%")) {
            padSetStickDeadzone(deadzone);
        }
        ImGui::EndDisabled();
        hint("The stick must move past this threshold to press a direction. Default: 50%%.");
        overrideNote("pad_stick_deadzone");
    }

    opt::group(N_("Vibration"));
    int rumbleNow = rumbleMode();
    if (row("Vibration", "vibration")) {
        static const char* const modes[] = {N_("Off"), N_("The game's"), NC_("vibration", "Enhanced")};
        static const char* const about[] = {
            "No controller vibration.",
            "As on a DualShock. Xenogears itself vibrates only in the gear battling arena, with the arena's "
            "Vibration option on.",
            "The game's own, and the port's: hits taken and dealt, knock-outs, gear impacts, deathblows, and the "
            "camera shakes of battles and fields."};
        int chosen = choice("vibration", modes, 3, rumbleNow);
        if (chosen != rumbleNow) {
            rumbleSetMode(chosen);
            settingsSave();
            rumbleNow = chosen;
        }
        hint("%s", tr(about[rumbleNow]));
        overrideNote("vibration");
    }
    if (row("Vibration strength", "vibration_strength")) {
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

    opt::group(N_("More controls"));
    if (opt::beginSubmenu("bindings", N_("Button bindings"), nullptr,
                          N_("Rebind keyboard keys and gamepad buttons, or restore default mappings."))) {
        opt::group(N_("Button bindings"), opt::STACKED);
        if (opt::plain()) {
            ImGui::Text(tr("%s Choose   %s Back"), skin::actionGlyph(padConfirmButton()), skin::actionGlyph(padCancelButton()));
            if (ImGui::GetContentRegionAvail().x >= 340.0f * scale()) {
                bindingTable("keys", true, true);
            } else {
                ImGui::TextUnformatted(tr("Keyboard"));
                bindingTable("keys", true, false);
                ImGui::Spacing();
                ImGui::TextUnformatted(tr("Gamepad"));
                bindingTable("pad", false, true);
            }
            markBlock();
            if (ImGui::Button(tr("Default keys"))) {
                padResetKeys();
            }
            const char* resetPad = padProfilePort() < 0 ? tr("Default gamepad") : tr("Reset controller profile");
            sameLineFor(resetPad);
            if (ImGui::Button(resetPad)) {
                padResetGamepad();
            }
            hint("Choose a key or button to rebind it. Default keys and Default gamepad restore all bindings.");
        }
        opt::endSubmenu();
    }

    const char* mouseSummary = mouseGameEnabled() ? tr("On") : skin::menuMouse() ? tr("F1 menu") : tr("Off");
    if (opt::beginSubmenu("mouse", N_("Mouse controls"), mouseSummary,
                          N_("Use the mouse for menus, battle targets, camera rotation and the F1 menu."))) {
        opt::group(N_("Mouse"));
        if (row("Mouse in F1 menu", "menu_mouse")) {
            bool v = skin::menuMouse();
            if (offOnList("##menu_mouse", &v)) {
                skin::setMenuMouse(v);
            }
            hint("Allow mouse hover, clicks and scroll wheel in the F1 settings menu, its Extras, and the startup screen "
                 "(off by default; touch input still works).");
            overrideNote("menu_mouse");
        }
        if (row("Mouse pointer", "menu_pointer")) {
            auto mode = skin::menuPointer();
            int chosen = choice("menu_pointer", skin::menuPointerNames, skin::MENU_POINTER_COUNT, mode);
            if (chosen != mode) skin::setMenuPointer(static_cast<skin::MenuPointer>(chosen));
            hint("Show or hide the pointer in F1, its Extras, and the startup screen. Automatic follows Mouse in F1 menu.");
            overrideNote("menu_pointer");
        }
        bool mouse = mouseGameEnabled() != 0;
        if (row("Mouse in the game", "mouse_game")) {
            if (offOnList("##mouse_game", &mouse)) {
                settingsSetInt("mouse_game", mouse ? 1 : 0);
                settingsSave();
            }
            hint("Left click confirms, right click cancels, the wheel moves the cursor, the side buttons are L1 and R1.");
            overrideNote("mouse_game");
        }
        if (row("Click menu entries", "mouse_point")) {
            bool v = mousePointEnabled() != 0;
            ImGui::BeginDisabled(!mouse);
            if (offOnList("##mouse_point", &v)) {
                settingsSetInt("mouse_point", v ? 1 : 0);
                settingsSave();
            }
            ImGui::EndDisabled();
            hint("A click on a main menu command or an item moves the game's cursor there and chooses it (an item: "
                 "click it again to use it).");
            overrideNote("mouse_point");
        }
        if (row("Click battle targets", "mouse_target")) {
            bool v = mouseTargetEnabled() != 0;
            ImGui::BeginDisabled(!mouse);
            if (offOnList("##mouse_target", &v)) {
                settingsSetInt("mouse_target", v ? 1 : 0);
                settingsSave();
            }
            ImGui::EndDisabled();
            hint("While the game asks for a target, a click on one chooses it. In an attack it aims; a click on "
                 "the aimed target is the confirm button.");
            overrideNote("mouse_target");
        }
        if (row("Drag to turn camera", "mouse_camera")) {
            bool v = mouseCameraEnabled() != 0;
            ImGui::BeginDisabled(!mouse);
            if (offOnList("##mouse_camera", &v)) {
                settingsSetInt("mouse_camera", v ? 1 : 0);
                settingsSave();
            }
            ImGui::EndDisabled();
            hint("Drag sideways with the right button in fields and on the world map, as L1 and R1 turn it.");
            overrideNote("mouse_camera");
        }
        opt::endSubmenu();
    }

    if (touchRowsWanted()) {
        static const char* const touchModeNames[] = {N_("Off"), N_("On"), N_("Automatic")};
        int tm = touchMode();
        if (opt::beginSubmenu("touch", N_("Touch pad"), tr(touchModeNames[tm >= 0 && tm < 3 ? tm : 0]),
                              N_("On-screen touch pad visibility, layout, opacity and size."))) {
            touchRows();
            opt::endSubmenu();
        }
    }
    opt::endPage();
    if (!opt::indexing()) capturePopup();
}

// ---- Camera -----------------------------------------------------------------------------------

void cameraSection() {
    opt::beginPage("camera", CAMERA);
    opt::group(NC_("camera", "View"));
    if (row("Free camera", "free_camera", opt::ENHANCED)) {
        bool on = pcFreeCameraEnabled() != 0;
        if (offOnList("##free_camera", &on)) pcFreeCameraSet(on);
        hint("%s", tr("Enhanced engine. Turn and tilt the camera around the party with the right stick; hold L2 and move "
                      "the stick up or down to zoom (keyboard: J/L turn, I/K tilt, U/O zoom). R3 or Home returns to the "
                      "game's view. Scenes and rooms with a fixed camera keep the game's."));
        if (touchRowsWanted()) hint("By touch: the touch pad's Buttons and sticks layout (Controls > Touch pad); its right stick is the camera's.");
        overrideNote("free_camera");
    }

    if (row("Wall transparency", "free_camera_wall_transparency", opt::ENHANCED)) {
        bool on = pcFreeCameraWallTransparency() != 0;
        if (offOnList("##free_camera_wall_transparency", &on)) pcFreeCameraSetWallTransparency(on);
        hint("Fade walls and scenery that hide the character while using the free camera.");
        overrideNote("free_camera_wall_transparency");
    }

    if (row("First-person look", "first_person_look", opt::ENHANCED)) {
        bool on = pcFirstPersonEnabled() != 0;
        if (offOnList("##first_person_look", &on)) pcFirstPersonSet(on);
        hint("%s", tr("Press V or hold L2 and click L3 to enter or leave. Look with the right stick, I/J/K/L, or a right mouse drag."));
        if (touchRowsWanted()) hint("By touch: the eye beside the touch pad's right stick (the Buttons and sticks layout).");
        overrideNote("first_person_look");
    }

    if (row("First-person move", "first_person_navigation", opt::ENHANCED)) {
        bool on = pcFirstPersonNavigation() != 0;
        if (offOnList("##first_person_navigation", &on)) pcFirstPersonNavigationSet(on);
        hint("%s", tr("With first-person look enabled, move relative to the view. When navigation is off, moving leaves first-person view."));
        overrideNote("first_person_navigation");
    }

    opt::group(N_("Camera stick"));
    if (row("Invert horizontal", "camera_invert_x", opt::ENHANCED)) {
        bool invertX = padCameraInvertX() != 0;
        if (offOnList("##camera_invert_x", &invertX)) {
            padSetCameraInvertX(invertX);
            settingsSave();
        }
        hint("Invert the right stick's horizontal turning for free camera, world map and first-person look.");
        overrideNote("camera_invert_x");
    }
    if (row("Invert vertical", "camera_invert_y", opt::ENHANCED)) {
        bool invertY = padCameraInvertY() != 0;
        if (offOnList("##camera_invert_y", &invertY)) {
            padSetCameraInvertY(invertY);
            settingsSave();
        }
        hint("Invert the right stick's vertical tilting for free camera, world map and first-person look.");
        overrideNote("camera_invert_y");
    }
    if (row("Horizontal speed", "camera_turn_speed", opt::ENHANCED)) {
        int turn = padCameraTurnSpeed();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##camera_turn_speed", &turn, 25, 300, "%d%%")) padSetCameraTurnSpeed(turn);
        if (ImGui::IsItemDeactivatedAfterEdit()) settingsSave();
        hint("Camera horizontal sensitivity for the right stick, camera keys and first-person mouse look. Default: 100%%.");
        overrideNote("camera_turn_speed");
    }
    if (row("Vertical speed", "camera_tilt_speed", opt::ENHANCED)) {
        int tilt = padCameraTiltSpeed();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##camera_tilt_speed", &tilt, 25, 300, "%d%%")) padSetCameraTiltSpeed(tilt);
        if (ImGui::IsItemDeactivatedAfterEdit()) settingsSave();
        hint("Camera vertical sensitivity for the right stick, camera keys and first-person mouse look. Default: 100%%.");
        overrideNote("camera_tilt_speed");
    }
    if (row("Right stick dead zone", "camera_stick_deadzone", opt::ENHANCED)) {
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
    const char* choose = skin::native() ? skin::actionGlyph(padConfirmButton()) : padActionLabel(padConfirmButton());
    const char* back = skin::native() ? skin::actionGlyph(padCancelButton()) : padActionLabel(padCancelButton());
    const char* start = skin::native() ? skin::actionGlyph("start") : padActionLabel("start");
    char chooseKeys[96], backKeys[96];
    snprintf(chooseKeys, sizeof(chooseKeys), "%s%sEnter", choose != NULL ? choose : "", choose != NULL ? "/" : "");
    snprintf(backKeys, sizeof(backKeys), "%s%sEsc%s%s", back != NULL ? back : "", back != NULL ? "/" : "",
             start != NULL ? "/" : "", start != NULL ? start : "");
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
    if (row("Menu controls")) {
        const char* const menuKeys[][2] = {
            {"F1", N_("this menu (the game pauses)")},
            {N_("Guide / both stick clicks"), N_("this menu")},
            {backKeys, N_("back; from the list, leave this menu")},
            {chooseKeys, N_("choose")},
            {N_("← at an option's start"), N_("back to the section list")},
            {"L1/R1", N_("the previous and next section")},
            {N_("Square / Delete"), N_("reset the setting the cursor is on (gold: changed)")},
            {"Ctrl+F", N_("search the settings")},
        };
        drawHotkeyTable("menu_hotkeys", menuKeys, IM_COUNTOF(menuKeys));
        hint("The keys and buttons that navigate this menu.");
    }
    opt::group(N_("In the game"));
    if (row("Shortcuts")) {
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

int cardSlot;
int cardPick[2] = {-1, -1};
char imagePath[2][1024];
char savePath[1024];
Message cardMsg;
char replaceFrom[1024]; // an import waiting for "replace?"
bool replaceAsk;        // ... its popup is still to be opened (outside the table)
CardBackup backups[CARD_BACKUPS];
int backupCount, backupPick = -1, backupSlot = -1;
char backupImage[1024], restoreName[32], restoreImage[1024];
int restoreSlot;
bool restoreAsk;

void importSave(int slot, const char* path, bool replace) {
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

void cardsSection() {
    cardImagesInit(); // read by now unless the game has not reached its card code yet
    static const char* const slots[] = {"Slot 1", "Slot 2"};
    opt::group(N_("Memory cards"));
    if (row("Card in")) {
        int s = choice("slot", slots, 2, cardSlot);
        if (s != cardSlot) {
            cardSlot = s;
            cardMsg.text[0] = '\0';
        }
        hint("The memory card slot the rows below show.");
    }
    Card* c = &cards[cardSlot];
    bool busy = cardBusy(cardSlot);
    char msg[1200];

    if (row("Image", cardSlot == 0 ? "card1" : "card2")) {
    pathText(c->present ? c->path : NULL, "No card in this slot");
    if (imagePath[cardSlot][0] == '\0' && c->present) {
        snprintf(imagePath[cardSlot], sizeof(imagePath[cardSlot]), "%s", c->path);
    }
    ImGui::BeginDisabled(busy);
    if (pathField("image", imagePath[cardSlot], sizeof(imagePath[cardSlot]), 10 + cardSlot, false, cardFilters, 2,
                  "Insert")) {
        if (cardSetSlot(cardSlot, imagePath[cardSlot], msg, sizeof(msg))) {
            cardMsg.set(false, "Inserted: %s", msg);
            cardPick[cardSlot] = -1;
        } else {
            cardMsg.set(true, "%s", msg);
        }
    }
    if (ImGui::Button(tr("Default image"))) {
        if (cardSetSlot(cardSlot, "", msg, sizeof(msg))) {
            cardMsg.set(false, "Inserted: %s", msg);
            snprintf(imagePath[cardSlot], sizeof(imagePath[cardSlot]), "%s", cards[cardSlot].path);
        } else {
            cardMsg.set(true, "%s", msg);
        }
    }
    sameLineFor("No card");
    if (ImGui::Button(tr("No card"))) {
        if (cardSetSlot(cardSlot, "none", msg, sizeof(msg))) {
            cardMsg.set(false, "Slot %d is empty", cardSlot + 1);
        } else {
            cardMsg.set(true, "%s", msg);
        }
    }
    ImGui::EndDisabled();
    hint("A missing file becomes a new formatted card, written when something is saved on it. The game sees "
         "the change as a card taken out and put in.");
    overrideNote(cardSlot == 0 ? "card1" : "card2");
    } // Image

    if (row("Backups")) {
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
    if (cardPick[cardSlot] >= n) {
        cardPick[cardSlot] = -1;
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
                if (skin::selectable(saves[i].name, cardPick[cardSlot] == i, ImGuiSelectableFlags_SpanAllColumns)) {
                    cardPick[cardSlot] = i;
                    char* pref = SDL_GetPrefPath(NULL, "xenogears");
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

    bool pick = n > 0 && cardPick[cardSlot] >= 0;
    if (row("Single save")) {
    ImGui::BeginDisabled(busy || !c->present || n < 0);
    // The field's own button imports from it; Export writes to it (or asks for a file).
    if (pathField("mcs", savePath, sizeof(savePath), 20, false, saveFilters, 1, "Import", false)) {
        importSave(cardSlot, savePath, false);
    }
    ImGui::BeginDisabled(!pick);
    if (ImGui::Button(tr("Export to this file")) && pick) {
        if (cardExportSave(c->data, saves[cardPick[cardSlot]].name, savePath, msg, sizeof(msg))) {
            cardMsg.set(false, "%s", msg);
        } else {
            cardMsg.set(true, "%s", msg);
        }
    }
    sameLineFor("Export to...");
    if (ImGui::Button(tr("Export to...")) && pick) {
        browse(21, true, saveFilters, 1, savePath[0] != '\0' ? savePath : NULL);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    hint("Choose a save above to export it as an .mcs file; Import puts an .mcs save from the file on this card.");
    if (busy) {
        warning("The game is using this card right now: go back to the game and try again in a moment.");
    }
    cardMsg.draw();
    } // Single save
    // An export chosen in the desktop's dialog (its answer may come later).
    if (opt::indexing()) return;
    if (browsed(21, savePath, sizeof(savePath)) && pick) {
        if (cardExportSave(c->data, saves[cardPick[cardSlot]].name, savePath, msg, sizeof(msg))) {
            cardMsg.set(false, "%s", msg);
        } else {
            cardMsg.set(true, "%s", msg);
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
                cardPick[restoreSlot] = -1;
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

// A 60 Hz mode's row: the Enhanced engine's switch, or why it is not here.
void hz60Row(const char* label, const char* key, int (*get)(void), void (*set)(int), const char* about,
             const char* original) {
    if (!row(label, key, opt::ENHANCED)) return;
    if (engineThis() == ENGINE_ENHANCED) {
        bool on = get() != 0;
        char id[40];
        snprintf(id, sizeof id, "##%s", key);
        if (offOnList(id, &on, N_("Off: 30 frames per second"), N_("On: 60 frames per second"))) set(on);
        hint("%s", tr(about));
        overrideNote(key);
    } else {
        ImGui::TextDisabled("%s", tr("Enhanced engine only (System > Engine)."));
        hint("%s", tr(original));
    }
}

void gameplaySection() {
    opt::beginPage("gameplay", GAMEPLAY);
    opt::group(N_("General"));
    bool speedup = speedupEnabled() != 0;
    if (row("Speedup", "speedup")) {
        if (offOnList("##speedup", &speedup)) speedupSetEnabled(speedup);
        hint("Reduces card/loading waits and field/battle stalls, and enables smooth field motion at 60 Hz by default. Gameplay, animation events, movies and audio stay at normal speed. Off keeps original timing and frame cadence.");
        overrideNote("speedup");
    }
    if (row("Battle speed", "battle_speed battle_speed_key")) {
        static const char* const battleSpeedNames[] = {N_("Off"), "1x", "2x", "4x"};
        static const int battleSpeeds[] = {0, 1, 2, 4};
        int chosen = battleSpeedChosen(), index = 0;
        for (int i = 1; i < 4; i++) if (chosen == battleSpeeds[i]) index = i;
        int picked = choice("##battle_speed", battleSpeedNames, 4, index);
        if (picked != index && picked >= 0) battleSpeedSetChosen(battleSpeeds[picked]);
        hint("Character and Gear battles at 2x or 4x: the game runs that many of its own frames per picture, so "
             "turns, damage and every random roll come as at 1x, only sooner. Music keeps its tempo; sound effects "
             "keep their pitch. Menus, target selection, dialogue and the first moments of each attack name run at "
             "1x. In a battle, Tab (or Select + R2 together on a gamepad) steps 1x, 2x, 4x. Off: the original "
             "speed, and the control does nothing.");
        overrideNote("battle_speed");
    }
    if (row("Field speed", "field_speed field_speed_key")) {
        static const char* const fieldSpeedNames[] = {N_("Off"), "1x", "2x", "4x"};
        static const int fieldSpeeds[] = {0, 1, 2, 4};
        int chosen = fieldSpeedChosen(), index = 0;
        for (int i = 1; i < 4; i++) if (chosen == fieldSpeeds[i]) index = i;
        int picked = choice("##field_speed", fieldSpeedNames, 4, index);
        if (picked != index && picked >= 0) fieldSpeedSetChosen(fieldSpeeds[picked]);
        hint("The field and the world map at 2x or 4x, their scenes and dialogue included: the game runs that many "
             "of its own frames per picture. Menus, movies and battles keep their own speed (Battle speed above "
             "is the battles'). On the field and the world map, Tab (or Select + R2 together on a gamepad) steps "
             "1x, 2x, 4x; while this is on, Select there does its own job (the area map, the minimap) as you let "
             "it go, and nothing when pressed with L1, R1, L2, R2 or Square. Off and 1x: the original speed; off, "
             "the control does nothing.");
        overrideNote("field_speed");
    }
    if (row("Speedup transitions", "speedup_transitions")) {
        bool transitions = transitionSpeedChosen() != 0;
        if (offOnList("##speedup_transitions", &transitions)) transitionSpeedSetChosen(transitions);
        hint("Opening the main menu from the field or the world map and closing it, and going from room to room on "
             "the field, at 4x: the fades, the loads and the menu's own animation pass in a quarter of the time "
             "(with Speedup as well, about half a second for the menu each way and a quarter of a second for a "
             "room change). The menu itself, the field and every other screen keep their speed; music keeps its "
             "tempo. Off: the original transitions.");
        overrideNote("speedup_transitions");
    }
    if (row("PS1 frame rate", "ps1_frame_rate")) {
        bool ps1Rate = ps1timeFrameRateOn() != 0;
        if (offOnList("##ps1_frame_rate", &ps1Rate)) ps1timeSetFrameRate(ps1Rate);
        hint("Draws heavy scenes as slowly as the PS1 did: each picture takes the vblanks the console's CPU "
             "needed for it, from a model of its time (an idle Gear battle shows a new picture every third vblank). "
             "The game keeps its speed. Original engine only; Speedup, Battle speed, Field speed and online play "
             "leave it off. Off: every picture the game asks for, as fast as the PC draws it.");
        overrideNote("ps1_frame_rate");
    }
    if (row("Original-game bug fixes", "original_bug_fixes")) {
        bool originalFixes = pcGameplayOriginalBugFixes() != 0;
        if (offOnList("##original_bug_fixes", &originalFixes)) pcGameplaySetOriginalBugFixes(originalFixes);
        hint("Fixes Gear-shop Ether amp, Billy's ammo elements on equipment/status refresh, "
             "missing/stray portrait pixels on the next portrait load, Def UP, a name's final 's' (US), the shop's "
             "Buy/Sell/Exit arrow (US), MP for EP in the party menu, field sound loops a menu cut off, and a jump "
             "pressed just as a random battle comes (the battle then starts when you land).");
        overrideNote("original_bug_fixes");
    }
    // Perfect Works Build on the disc (system/perfectworks.h, xg-mrj.4): its features as the port's own code.
    if (perfectWorksOnDisc()) {
        if (row("Perfect Works", "perfect_works")) {
            bool pw = perfectWorksSetting() != 0;
            if (offOnList("##perfect_works", &pw)) perfectWorksSetSetting(pw);
            // The parts in system/perfectworks_internal.h's order.
            static const char* const partNames[] = {
                N_("bug fixes"),         N_("battle rules"), N_("no battle flashes"), N_("Basic arena"),
                N_("arena names"),       N_("fast text"),    N_("Japanese controls"), N_("movie subtitles"),
                N_("half encounters"),   N_("story mode"),   N_("Drives"),            N_("Gear parts"),
                N_("Gear shop Ether amp"), N_("names' final s"), N_("battle dialogue"),
            };
            std::string parts;
            for (int p = 0; p < perfectWorksParts() && p < (int)IM_ARRAYSIZE(partNames); p++) {
                if (!perfectWorksPartOnDisc(p)) continue;
                if (!parts.empty()) parts += ", ";
                parts += tr(partNames[p]);
            }
            hint("Plays this Perfect Works Build disc as Perfect Works, its features as the port's own code. On "
                 "this disc: %s. Off: the disc's data on the original game's rules.",
                 parts.c_str());
            overrideNote("perfect_works");
        }
        if (row("Perfect Works fixes", "perfect_works_fixes")) {
            bool fixes = perfectWorksFixesSetting() != 0;
            if (offOnList("##perfect_works_fixes", &fixes)) perfectWorksSetFixes(fixes);
            hint("Where Perfect Works' own program does not do what its documents describe, plays it as they "
                 "describe. Off: as Perfect Works ships.");
            overrideNote("perfect_works_fixes");
        }
    }
    if (row("Boss camera fix", "deus_camera_fix")) {
        bool cameraFix = pcGameplayDeusCameraFix() != 0;
        if (offOnList("##deus_camera_fix", &cameraFix)) pcGameplaySetDeusCameraFix(cameraFix);
        hint("Prevents a camera stall during one late-game boss attack.");
        overrideNote("deus_camera_fix");
    }

    // ---- every 60 Hz mode together in a nested submenu
    opt::group(N_("Frame rate & motion"));
    char hzSummary[48];
    if (engineThis() == ENGINE_ENHANCED) {
        int n = (pcGameplayField60() != 0) + (pcGameplayWorldmap60() != 0) + (pcGameplayBattle60() != 0);
        if (n == 3) snprintf(hzSummary, sizeof hzSummary, "%s", tr("All 60 Hz"));
        else if (n > 0) snprintf(hzSummary, sizeof hzSummary, tr("%d of 3 on"), n);
        else snprintf(hzSummary, sizeof hzSummary, "%s", tr("30 Hz"));
    } else {
        snprintf(hzSummary, sizeof hzSummary, "%s", interpolationSetting() && speedupEnabled() ? tr("Smoothed") : tr("30 Hz"));
    }
    if (opt::beginSubmenu("hz60", N_("60 Hz & motion"), hzSummary,
                          N_("60 Hz fields, world map and battles (Enhanced engine), plus motion smoothing and high refresh rates."))) {
        opt::group(N_("60 Hz"));
        hz60Row("60 Hz fields", "field60", pcGameplayField60, pcGameplaySetField60,
                N_("Fields run their logic every vblank: input every vblank, the player, sprites and camera moving every "
                   "frame at their authored speed, scripts, dialogue, random encounters and effects at their authored "
                   "cadence. Fields authored at 20 or 15 frames per second keep that. Takes effect at once."),
                N_("The Original engine runs fields as the PlayStation did, at 30 frames per second."));
        if (row("20 and 15 fps rooms", "field60slow", opt::ENHANCED | opt::RESTART)) {
            bool slow = settingsBool("field60slow", 1) != 0;
            ImGui::BeginDisabled(engineThis() == ENGINE_ENHANCED && !pcGameplayField60());
            if (offOnList("##field60slow", &slow, N_("Authored rate"), N_("60 Hz"))) {
                settingsDescribe("field60slow", "field60slow: 1 (default) runs the fields authored at 20 or 15 frames per "
                                                "second at 60 Hz with 60 Hz fields, 0 keeps their own cadence");
                settingsSetInt("field60slow", slow ? 1 : 0);
                settingsSave();
            }
            ImGui::EndDisabled();
            hint("The few rooms the game draws at 20 or 15 frames per second (with 60 Hz fields): at 60 Hz too, exact "
                 "against the Original at every native frame (the default), or at their own rate, for a comparison.");
            overrideNote("field60slow");
        }
        hz60Row("60 Hz world map", "worldmap60", pcGameplayWorldmap60, pcGameplaySetWorldmap60,
                N_("The world map draws every vblank: the party, vehicles, camera, clouds and dust move every frame, "
                   "and the game itself (input, random encounters, the rest) runs at its authored cadence, exactly as "
                   "on the PlayStation. Story scenes on the world map keep 30 frames per second. Takes effect at once."),
                N_("The Original engine runs the world map as the PlayStation did, at 30 frames per second."));
        hz60Row("60 Hz battles", "battle60", pcGameplayBattle60, pcGameplaySetBattle60,
                N_("Battles move every vblank: the Gears' animation, which the game steps every other frame, and what "
                   "follows it, while the battle itself (turns, damage, random rolls) runs exactly as on the PlayStation. "
                   "Takes effect at once."),
                N_("The Original engine runs battles as the PlayStation did."));
        bool smoothing = interpolationSetting();
        if (row("Motion smoothing", "interpolation")) {
            ImGui::BeginDisabled(!speedupEnabled());
            if (offOnList("##interpolation", &smoothing)) interpolationSetEnabled(smoothing);
            ImGui::EndDisabled();
            hint("Smooths fields and the world map: models, Gears, terrain, character placement, camera motion, particles, clouds and screen effects. Gameplay, animation events and audio keep their original timing.");
            hint("Adds one game frame of display delay (usually 33 ms; up to 67 ms in slower scenes). Animation pictures, text and lighting retain their original timing.");
            hint("Available with Speedup. Supports wide/expanded framing, texture filters, packs and enhanced text. Scene cuts and unsafe state changes use the original picture.");
            if (smoothing && interpolationStandsAside())
                hint("Standing aside: the 60 Hz fields and world map already draw every vblank, so at 60 Hz or the native rate the game's own pictures are shown, with no added delay. Higher motion display rates still add pictures between.");
            overrideNote("interpolation");
        }
        if (row("Motion display rate", "interpolation_hz")) {
            static const char* const motionRates[] = {"Native (59.8 Hz)", "60 Hz", "120 Hz", "144 Hz", "240 Hz"};
            static const int motionHz[] = {0, 60, 120, 144, 240};
            int rate = presentationRate(), rateIndex = 0;
            for (int i = 1; i < 5; i++) if (rate == motionHz[i]) rateIndex = i;
            ImGui::BeginDisabled(!smoothing);
            int rateChoice = choice("interpolation_hz", motionRates, 5, rateIndex);
            if (rateChoice != rateIndex) presentationSetRate(motionHz[rateChoice]);
            ImGui::EndDisabled();
            hint("Speedup defaults to 60 Hz in supported fields. Higher rates add display samples. Shader presets and unsupported scenes use native presentation. Speedup off keeps authentic frame cadence.");
            hint("Rates above your monitor's refresh can be discarded. VRR availability depends on your display and desktop; submission rate does not measure visible refreshes.");
            char rateStatus[384]; presentationRateDescribe(rateStatus, sizeof(rateStatus)); hint("%s", rateStatus);
            overrideNote("interpolation_hz");
        }
        opt::endSubmenu();
    }
    opt::endPage();
}

// ---- Battles ------------------------------------------------------------------------------------

void battlesSection() {
    opt::beginPage("battles", BATTLES);
    opt::group(N_("Battles"));
    if (row("Difficulty", "difficulty")) {
        static const char* const modes[] = {"Normal", "Hard"};
        int hard = pcGameplayHardMode();
        int mode = choice("##difficulty", modes, 2, hard);
        if (mode != hard) pcGameplaySetHardMode(mode);
        hint("Hard usually uses 2x enemy HP and 1.5x attack and ether, with boss, story and support exceptions. Character starts and Gear equipment stay original. "
             "Battle changes apply when the next fight loads. Enemy stats & rewards below has a multiplier for each enemy stat.");
        overrideNote("difficulty");
    }
    if (row("Retry lost battles", "battle_retry")) {
        bool battleRetry = pcGameplayBattleRetry() != 0;
        if (offOnList("##battle_retry", &battleRetry)) pcGameplaySetBattleRetry(battleRetry);
        hint("When the party falls in a battle that would end the game, choose Retry to fight it again from its "
             "start, with the items, HP and Gears you had. Story battles you are meant to lose stay as they are. "
             "Difficulty changed here before you choose applies to the retry.");
        overrideNote("battle_retry");
    }
    if (row("Enemy info", "enemy_info")) {
        static const char* const enemyInfoNames[] = {"Off", "Always", "HP once beaten"};
        int enemyInfoChoice = pcGameplayEnemyInfoMode();
        int enemyInfoSelected = choice("##enemy_info", enemyInfoNames, 3, enemyInfoChoice);
        if (enemyInfoSelected != enemyInfoChoice && enemyInfoSelected >= 0) pcGameplaySetEnemyInfoMode(enemyInfoSelected);
        hint("Select, pressed and released on its own, opens and closes a window in the lower right of the battle "
             "with each enemy's name, HP and active statuses, named as the game names them; while you choose a "
             "target, only the enemy under the cursor. Hidden enemies are not listed; weaknesses stay hidden. HP "
             "once beaten: an enemy's HP appears only once you have defeated that kind of enemy before, as the "
             "extras' bestiary records it (kept with your settings, across games: a boss beaten in one game shows "
             "its HP in the next). Select with L1, R1, L2 or R2 is another control (Select + R2: battle speed).");
        overrideNote("enemy_info");
    }
    if (row("Random encounters", "encounter_rate")) {
        int rate = pcGameplayEncounterRate();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##encounter_rate", &rate, 0, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetEncounterRate(rate);
        }
        hint("Applies while walking in fields and on the world map. 0%% turns random encounters off; 100%% is the "
             "original rate. Story battles still occur.");
        overrideNote("encounter_rate");
    }
    if (row("Deathblow learning", "deathblow_learning")) {
        int practice = pcGameplayDeathblowLearning();
        ImGui::SetNextItemWidth(sliderWidth());
        if (skin::sliderInt("##deathblow_learning", &practice, 0, 1000, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            pcGameplaySetDeathblowLearning(practice);
        }
        hint("Practice each normal attack gives toward new deathblows. 100%% is original; 0%% adds none. "
             "Deathblows are still learned after a battle, at their original levels and in their original order.");
        overrideNote("deathblow_learning");
    }
    if (row("Uninterrupted combos", "uninterrupted_combos")) {
        bool uninterrupted = pcGameplayUninterruptedCombos() != 0;
        if (offOnList("##uninterrupted_combos", &uninterrupted)) pcGameplaySetUninterruptedCombos(uninterrupted);
        hint("A Combo's deathblows follow one another without a break: no charge-up pose before each one after "
             "the first, and the jump back into the ready stance only where a deathblow needs it (to start on the "
             "enemy's far side, or well away from where the last one ended). The moves, their damage, AP and "
             "deathblow learning stay the game's own. Off: the original.");
        overrideNote("uninterrupted_combos");
    }
    if (row("Disable battle flashes", "disable_battle_flashes")) {
        bool disableFlashes = pcGameplayDisableBattleFlashes() != 0;
        if (offOnList("##disable_battle_flashes", &disableFlashes)) pcGameplaySetDisableBattleFlashes(disableFlashes);
        hint("Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes "
             "when performing attacks. Fades to and from black stay as they are. Off: the original.");
        overrideNote("disable_battle_flashes");
    }

    opt::group(N_("More battles"));
    if (opt::beginSubmenu("multipliers", N_("Enemy stats & rewards"), nullptr,
                          N_("Per-stat enemy multipliers (HP, attack, ether, defence, agility) and EXP/gold multipliers."))) {
        opt::group(N_("Enemy stats"));
        static const char* const statNames[] = {
            "Enemy HP", "Enemy attack", "Enemy ether", "Enemy defence", "Enemy ether defence", "Enemy agility"
        };
        for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT; stat++) {
            if (!row(statNames[stat], pcGameplayEnemyKey(stat))) continue;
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

        opt::group(N_("Rewards"));
        static const char* const rewardNames[] = {"Random EXP", "Random gold", "Scripted EXP", "Scripted gold"};
        for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT; reward++) {
            if (!row(rewardNames[reward], pcGameplayRewardKey(reward))) continue;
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
        opt::endSubmenu();
    }

    opt::endPage();
}

// ---- Language and text --------------------------------------------------------------------------

void interfaceLanguageRow();
void translationReloadRow();

void subtitleRows() {
    bool captionText = regionalCaptionsAvailable() != 0;
    subtitleTrackRow(); // gametext.cpp: the caption tracks and the saved translations' movies
    captionLanguageRow();
    if (captionText && row("Sound captions", "cutscene_sound_captions")) {
        const char* levels[] = {"Off", "Voices", "All sounds"};
        int level = regionalSoundCaptions();
        int levelChoice = choice("soundcaptions", levels, 3, level);
        if (levelChoice != level) regionalSetSoundCaptions(levelChoice);
        hint("With subtitles on, also captions sounds, for players who can't hear them: Voices such as [screams], or "
             "all sounds such as [explosion] too.");
        overrideNote("cutscene_sound_captions");
    }
    if (captionText && row("Song lyrics", "cutscene_lyrics")) {
        const char* offOn[] = {"Off", "On"};
        int lyrics = regionalLyrics();
        int lyricsChoice = choice("lyrics", offOn, 2, lyrics);
        if (lyricsChoice != lyrics) regionalSetLyrics(lyricsChoice);
        hint("With subtitles on, shows the words of the songs in the movies.");
        overrideNote("cutscene_lyrics");
    }
    if (captionText && row("Invented language", "cutscene_invented_language")) {
        const char* spellings[] = {"Script spelling", "As spoken"};
        int spoken = regionalInventedSpoken();
        int spokenChoice = choice("invented", spellings, 2, spoken);
        if (spokenChoice != spoken) regionalSetInventedSpoken(spokenChoice);
        hint("Lines in the game's invented language: as the English script spells them, or as the Japanese voice "
             "says them (Japanese translation track).");
        overrideNote("cutscene_invented_language");
    }
}

void languageSection() {
    opt::beginPage("language", LANGUAGE);
    opt::group(N_("Language"));
    interfaceLanguageRow();
    translationReloadRow();
    gameTextRows(); // gametext.cpp: Game text language, plus collapsed Individual text settings & Translation sources

    opt::group(N_("Text"));
    if (row("Text speed", "text_speed")) {
        static const char* const speedNames[] = {NC_("speed", "Original"), N_("2x"), N_("3x"), N_("4x"), N_("8x"), N_("Instant")};
        static const int speeds[] = {1, 2, 3, 4, 8, 0};
        int textSpeed = pcGameplayTextSpeed();
        int speedChoice = -1;
        for (int i = 0; i < 6; i++) if (textSpeed == speeds[i]) speedChoice = i;
        int speedSelected = listChoice("##text_speed", speedNames, 6, speedChoice);
        if (speedSelected != speedChoice && speedSelected >= 0) pcGameplaySetTextSpeed(speeds[speedSelected]);
        hint("How fast dialogue appears. Pauses stay. Timed and slow text, such as lines that close by themselves "
             "or are cut off, keeps its original pace.");
        overrideNote("text_speed");
    }
    if (row("Hold to show text", "text_hold_fast")) {
        bool holdText = pcGameplayTextHold() != 0;
        if (offOnList("##text_hold_fast", &holdText)) pcGameplaySetTextHold(holdText);
        hint("Holding the confirm button shows the rest of a page at once. Pages still wait for a fresh press.");
        overrideNote("text_hold_fast");
    }
    if (row("Auto-advance text", "text_auto_advance")) {
        static const char* const autoNames[] = {"Off", "1 s", "2 s", "3 s", "5 s", "8 s"};
        static const int autoSeconds[] = {0, 1, 2, 3, 5, 8};
        int autoNow = pcGameplayTextAutoAdvance();
        int autoChoice = -1;
        for (int i = 0; i < 6; i++) if (autoNow == autoSeconds[i]) autoChoice = i;
        int autoSelected = listChoice("##text_auto_advance", autoNames, 6, autoChoice);
        if (autoSelected != autoChoice && autoSelected >= 0) pcGameplaySetTextAutoAdvance(autoSeconds[autoSelected]);
        hint("A finished page continues by itself after this long, in fields and battle. Choices always wait "
             "for you.");
        overrideNote("text_auto_advance");
    }
    if (row("Dialogue backlog", "dialogue_backlog")) {
        bool backlog = backlogChosen() != 0;
        if (offOnList("##dialogue_backlog", &backlog)) backlogSetChosen(backlog);
        hint("Keeps the text the game shows (the field's and the world map's windows, a battle's story lines and a "
             "movie's captions), so a line passed too soon can be read again: H, or Select + Square together on a "
             "gamepad, opens it over the paused game, in the game's own window and letters. Up and Down scroll, L1 "
             "and R1 a page; the cancel button, H or Select + Square closes it. While it is on, Select on the field, "
             "the world map and in battles does its own job as you let it go, and nothing when pressed with Square "
             "or a shoulder button. Off: nothing is kept.");
        overrideNote("dialogue_backlog");
    }

    opt::group(N_("Subtitles"));
    subtitleRows();
    opt::endPage();
}

// ---- System -------------------------------------------------------------------------------------

// The engine choice (system/engine.h): Original, the game as the PS1 ran it,
// or Enhanced, the port's own engine in xenogears-enhanced. A choice other
// than the running executable takes effect at the next launch, or now from
// the settings menu (the game ends and the other executable starts).
static const char* const engineNames[] = {N_("Original"), N_("Enhanced")};
void engineRow(int* engine, bool live) {
    if (!row("Engine", live ? "engine" : nullptr, live ? opt::RESTART : 0)) return;
    *engine = choice("engine", engineNames, 2, *engine);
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
const SDL_DialogFileFilter discFilters[] = {{"Disc images", "cue;bin"}, {"All files", "*"}};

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
    bool searched, valid;
    Message message, biosMessage;
    bool accepted, noDisc, startupMenu, withoutBios, biosOk, askBios;
    char chosen[4096];
    int engine; // system/engine.h: synced with engineSetting()
} setup;

void presetsSection() {
    opt::beginPage("presets", PRESETS);
    opt::group(N_("Presets"));
    opt::presetRows(false, setup.valid && !setup.accepted ? setup.first : nullptr);
    opt::group(N_("Reset"));
    opt::resetAllRow();
    opt::endPage();
}

// A path into one of the setup's 4096-byte fields (from another of them).
void copyPath(char* dst, const char* src) {
    size_t n = strlen(src);
    n = n < 4095 ? n : 4095;
    memmove(dst, src, n);
    dst[n] = '\0';
}

bool verifySetup() {
    char why[1024];
    char first[4096], other[4096];
    if (!cdSetupPath(setup.first, first, sizeof first) || !cdSetupPath(setup.other, other, sizeof other)) {
        setup.message.set(true, "Cannot resolve the image path. Use a complete path within 4095 bytes.");
        return setup.valid = false;
    }
    snprintf(setup.first, sizeof setup.first, "%s", first);
    snprintf(setup.other, sizeof setup.other, "%s", other);
    bool ok = cdVerifyPair(setup.first, setup.other, setup.region[0] ? setup.region : NULL,
                           setup.info, why, sizeof why) != 0;
    if (ok) setup.message.set(false, "Image identity and file-table checks passed%s", setup.other[0] ? tr(" for both discs") : "");
    else setup.message.set(true, "%s", why);
    return setup.valid = ok;
}

// The image folder searched: the release's starting disc and its other disc.
void searchImages() {
    char dir[4096];
    if (!cdSetupPath(setup.imageDir, dir, sizeof dir)) dir[0] = '\0';
    snprintf(setup.imageDir, sizeof setup.imageDir, "%s", dir);
    setup.foundCount = cdSetupFindImages(dir, setup.found, (int)IM_COUNTOF(setup.found));
    setup.searched = true;
    int first, other;
    if (cdSetupPick(setup.found, setup.foundCount, setup.region[0] ? setup.region : NULL, &first, &other)) {
        copyPath(setup.first, setup.found[first].path);
        copyPath(setup.other, other >= 0 ? setup.found[other].path : "");
        verifySetup();
    } else {
        setup.message.set(true, setup.foundCount > 0 ? "No %s Xenogears image in %s or the folders in it (only "
                                                       "another release's)."
                                                     : "No%s Xenogears image in %s or the folders in it.",
                          setup.region[0] && setup.foundCount > 0 ? setup.region : "", dir[0] ? dir : tr("that folder"));
    }
}

void checkBios() {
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
        settingsSet("disc2", setup.other);
    } else {
        if (!cdInsertDisc(setup.first)) {
            setup.message.set(true, "Cannot reopen the starting image. Check its files and try again.");
            return false;
        }
        cdSwapInit(setup.first);
        if (!cdSwapSetOther(setup.other)) {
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
void interfaceLanguageRow() {
    if (row("Interface language", "ui_language")) {
        int count = l10nLanguageCount(), now = l10nLanguage();
        bool automatic = l10nIsAutomatic();
        const char* preview = l10nLanguageName(now);
        char automaticPreview[160];
        if (automatic) {
            snprintf(automaticPreview, sizeof automaticPreview, tr("Automatic (%s)"), preview);
            preview = automaticPreview;
        }
        if (skin::beginCombo("##ui_language", preview, ImGuiComboFlags_HeightLarge)) {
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
    if (row("Translations")) {
        if (ImGui::Button(tr("Reload"))) l10nReload();
        hint("Your own translations: a gettext .po file in the save folder's lang folder (tools/l10n.py makes one). "
             "Reload reads them again after an edit.");
    }
}

// This menu's own look (skin.h; they were Display's).
void menuLookRows() {
    if (row("Menu size", "menu_scale")) {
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

    if (row("Menu font size", "menu_font_scale")) {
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

    if (row("Dark mode", "menu_dark")) {
        static const char* const offOnDark[] = {"Off", "On"};
        int dark = skin::darkWindows() ? 1 : 0;
        int v = choice("menudark", offOnDark, 2, dark);
        if (v != dark) {
            skin::setDarkWindows(v != 0);
        }
        hint(v ? "This menu's windows darker than the game's grey." : "This menu's windows in the game's own half-clear grey.");
        overrideNote("menu_dark");
    }

    if (row("Auto-scroll", "menu_desc_autoscroll")) {
        static const char* const offOnScroll[] = {"Off", "On"};
        int autoScroll = skin::descAutoScroll() ? 1 : 0;
        int v = choice("menudescscroll", offOnScroll, 2, autoScroll);
        if (v != autoScroll) {
            skin::setDescAutoScroll(v != 0);
        }
        hint("Long descriptions in the message box below scroll gently on their own after a brief pause. The right "
             "stick and mouse wheel scroll them at any time.");
        overrideNote("menu_desc_autoscroll");
    }

    if (row("Startup menu", "menu_on_startup")) {
        bool on = settingsBool("menu_on_startup", 0) != 0;
        if (offOnList("##menu_on_startup", &on)) {
            settingsDescribe("menu_on_startup",
                             "menu_on_startup: 1 opens the pre-game menu before the game starts (0, default: launch straight in)");
            settingsSetInt("menu_on_startup", on ? 1 : 0);
            settingsSave();
        }
        hint("On: opens the pre-game menu (Presets, Settings, Discs, BIOS, Start) before booting the game, so "
             "engine and restart-only settings apply immediately. Off (default): starts straight into the game after "
             "first-run setup (--menu opens it for one run).");
        overrideNote("menu_on_startup");
    }

    if (row("Menu opens", "menu_reopen")) {
        static const char* const places[] = {N_("On the section list"), N_("Where it was left")};
        int now = menuReopen() ? 1 : 0;
        int v = choice("menureopen", places, 2, now);
        if (v != now) {
            setMenuReopen(v != 0);
        }
        hint("Where it was left: F1 opens on the section and the row it was closed on, until the game is quit. On "
             "the section list: it always opens on the list of sections.");
        overrideNote("menu_reopen");
    }
}

void aboutRows(); // System's About group (below)

void systemSection() {
    opt::beginPage("system", SYSTEM);

    opt::group(N_("Engine"));
    int engine = engineSetting() >= 0 ? engineSetting() : engineThis();
    int chosenEngine = engine;
    engineRow(&chosenEngine, true);
    if (chosenEngine != engine) engineSetSetting(chosenEngine);

#ifdef XG_UPDATER
    updatesRows(); // updates.cpp: a newer version, the update check's setting, its last check
#endif

    opt::group(N_("This menu"));
    menuLookRows();

    opt::group(N_("More system"));
    if (opt::beginSubmenu("discs", N_("Discs and BIOS"), nullptr,
                          N_("Configure your PS1 BIOS image, current disc, other disc and automatic disc swap."))) {
        opt::group(N_("Discs and BIOS"));
#ifdef __ANDROID__
        androidDiscRow();
        // The activity holds the choice and opens the file (XgActivity: a file chosen here, else none
        // when so chosen, else the disc folder's), read where it is (system/android.c).
        if (row("BIOS (kanji)", "bios")) {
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
        if (row("BIOS (kanji)", "bios")) {
            pathText(kromPath(), "None read: the save titles on the memory card screens and the text that scrolls over some "
                                 "scenes are blank");
            if (pathField("bios", biosPath, sizeof(biosPath), 30, false, biosFilters, 2, "Use")) {
                if (kromSetBios(biosPath)) {
                    biosMsg.set(false, "Kanji glyphs from %s", biosPath);
                } else {
                    biosMsg.set(true, "%s is not a 512 KB PS1 BIOS image", biosPath);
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
                biosMsg.set(false, "No BIOS: the kanji glyphs are blank");
            }
            biosMsg.draw();
            hint("Only the font in the BIOS image is used (save titles, some text over movies). The image is read where it "
                 "is and never copied.");
            overrideNote("bios");
        }
#endif

        if (row("Current disc")) {
            pathText(cdSwapPath(0), "-");
            hint("The disc image in the drive now.");
            // A modified disc (system/gamedata.h, xg-mrj.4.11): what of its mod plays here.
            const PortDataReport* disc = portDataReport();
            if (disc->changes > 0) {
                bool code = false;
                for (int i = 0; i < disc->changes; i++) code |= disc->change[i].code != 0 || disc->change[i].grown != 0;
                char line[512];
                if (disc->mod[0]) snprintf(line, sizeof line, tr("Modified disc: %s."), disc->mod);
                else snprintf(line, sizeof line, "%s", tr("Modified disc."));
                size_t n = strlen(line);
                snprintf(line + n, sizeof line - n, " %s",
                         perfectWorksOnDisc() && perfectWorksSetting()
                             ? tr("It plays as Perfect Works: its data, and its features as the port's own code.")
                         : code ? tr("Its data plays as the mod made it; its changes to the game's program code do not "
                                     "apply here.")
                                : tr("Its changes are data and play as the mod made them."));
                warning("%s", line);
            }
        }
        if (row("Other disc", "disc2 disc_swap")) {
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
            hint("Swapping works while the game asks for a disc (\"insert disc\"); F2 does the same. The game asks for disc 2 "
                 "at the end of disc 1, and for the other disc when a save from it is loaded. A swap at any other time would "
                 "break the game, as opening the lid mid-game does on a PS1.");
#ifdef __ANDROID__
            hint("A file chosen here is read where it is and used again at the next starts; one in the disc folder "
                 "comes first.");
#endif
            overrideNote("disc2");
        }
        if (row("Automatic disc swap", "disc_swap")) {
            bool automatic = cdSwapAutomatic();
            if (offOnList("##disc_swap", &automatic)) {
                cdSwapSetAutomatic(automatic);
            }
            hint("Swap automatically when the game asks for the other disc.");
#ifdef __ANDROID__
            hint("The other disc is found in the disc folder whatever its file name; if it is not there, the game asks "
                 "you to choose it.");
#else
            hint("The other disc is found beside the first one whatever its file name; if none is, the game asks you "
                 "to choose it.");
#endif
            overrideNote("disc_swap");
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("advanced", N_("Advanced"), nullptr,
                          N_("Window minimisation behaviour and settings file path."))) {
        opt::group(N_("Advanced"));
        if (row("Pause when minimised", "pause_minimized")) {
            bool pause = settingsBool("pause_minimized", 0) != 0;
            if (offOnList("##pause_minimized", &pause)) {
                settingsDescribe("pause_minimized", "pause_minimized: 1 pauses the game while its window is minimised "
                                                    "(0, default: it plays on)");
                settingsSetInt("pause_minimized", pause ? 1 : 0);
                settingsSave();
            }
            hint("While the window is minimised the game waits as while this menu is open: its clock stands still and "
                 "the sound fades out and back. A handheld's suspend and an app switch always pause it.");
            overrideNote("pause_minimized");
        }
        if (row("Settings file")) {
            pathText(settingsPath(), "None (XG_SETTINGS=none): nothing is kept");
            hint("Every change here is written to it at once. XG_<KEY> in the environment overrides a key for one run.");
        }
        opt::endSubmenu();
    }

    if (opt::beginSubmenu("about", N_("About & licences"), nullptr,
                          N_("Build version, Vulkan/SDL info and open-source licences."))) {
        opt::group(N_("About"), opt::STACKED);
        aboutRows();
        opt::endSubmenu();
    }
    opt::endPage();
}

// ---- About (System's About group) ---------------------------------------------------------------

char deviceLine[256] = "-";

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
    if (row("This build")) {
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
    if (row("Licences")) {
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
    presentShowNote(disc == 2 ? "Disc 2 is in" : disc == 1 ? "Disc 1 is in" : "The other disc is in");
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
// folders directly in it), and in it goes: true when it went in.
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
    textLines("Choose its image (.cue or .bin), or a folder to search. It goes in at once and is used again at the "
              "next starts.");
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

void sectionsOpened(bool keepPlace) {
    opt::opened(keepPlace);
    setup.noDisc = cdDiscSectorCount() == 0;
    readWindowSize();
    cap.active = false;
    touchKeptOpen = false;
    backupSlot = -1;
    cardMsg.text[0] = biosMsg.text[0] = discMsg.text[0] = aspectMsg.text[0] = '\0';
}

void discSetupOpened(const char* region, bool noDisc, bool startupMenu) {
    setup = {};
    setup.noDisc = noDisc;
    setup.startupMenu = startupMenu;
    setup.engine = engineSetting() >= 0 ? engineSetting() : engineThis();
    const char* first = noDisc ? settingsGet("disc") : cdSwapPath(0);
    snprintf(setup.first, sizeof setup.first, "%s", first ? first : "");
    snprintf(setup.other, sizeof setup.other, "%s", !noDisc && cdSwapPath(1) ? cdSwapPath(1) : "");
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
        if (!setup.biosOk) setup.biosMessage.text[0] = '\0';
    }
    if (setup.first[0]) verifySetup();
    else if (setup.imageDir[0]) searchImages();
}
bool discSetupAccepted() { return setup.accepted; }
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
        searchImages();
        return false;
    }
    if (!strcmp(command, "setup-bios")) {
        snprintf(setup.biosDir, sizeof setup.biosDir, "%s", argument);
        searchBios();
        return false;
    }
    if (!strcmp(command, "setup-nobios")) {
        setup.withoutBios = true;
        setup.bios[0] = '\0';
        checkBios();
        return false;
    }
    return !strcmp(command, "setup-start") && acceptSetup();
}

const char* const setupSectionNames[SETUP_SECTIONS] = {N_("Disc images"), "BIOS", N_("Presets")};
const char* const wizardStepNames[WIZARD_STEPS] = {N_("Disc setup"), N_("Game setup")};

// What a missing BIOS takes away: what the game draws with the BIOS's own
// font (B(51h) Krom2RawAdd, port/src/system/krom.c): the save titles on the
// memory card screens (renderSaveTitleImage) and the text that scrolls over
// some scenes (the field's EX BEh lines, getScrollingTextGlyph).
const char* const biosFeatures[] = {N_("Save titles on the memory card screens"), N_("Text that scrolls over some scenes")};

void startupMenuRow(const char* id, bool wizard = false) {
    if (row("Startup menu", wizard ? nullptr : "menu_on_startup")) {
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

void setupStartingDisc() {
    char value[80];
    if (setup.valid) {
        snprintf(value, sizeof value, tr("%s Disc %d"), setup.info[0].region, setup.info[0].disc);
    } else {
        snprintf(value, sizeof value, "%s", setup.searched ? tr(NC_("starting disc", "Not found")) : tr(NC_("starting disc", "None")));
    }
    if (setup.foundCount == 0) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(value);
    } else if (skin::beginCombo("##starting-disc", value)) {
        for (int i = 0; i < setup.foundCount; i++) {
            const CdSetupImage& f = setup.found[i];
            const char* name = setupFileName(f.path);
            char label[600];
            bool wrongRegion = setup.region[0] && strcmp(f.info.region, setup.region) != 0;
            snprintf(label, sizeof label, tr("%s Disc %d: %s"), f.info.region, f.info.disc, name);
            bool selected = !strcmp(f.path, setup.first);
            ImGui::PushID(i);
            ImGui::BeginDisabled(wrongRegion);
            if (skin::comboItem(label, selected)) {
                copyPath(setup.first, f.path);
                setup.other[0] = '\0';
                for (int j = 0; j < setup.foundCount; j++)
                    if (!strcmp(setup.found[j].info.region, f.info.region) && setup.found[j].info.disc != f.info.disc)
                        copyPath(setup.other, setup.found[j].path);
                verifySetup();
            }
            if (selected) ImGui::SetItemDefaultFocus();
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    if (setup.valid && setup.info[1].disc) {
        hint("Disc %d is ready for swapping.", setup.info[1].disc);
    } else {
        hint("Choose which disc to start with.");
    }
}

bool wizardButton(const char* label) {
    const char* text = tr(label);
    float width = ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width));
    return ImGui::Button(text);
}

void setupWizardStep1() {
    opt::beginPage("setup-wiz-1", -1);
    interfaceLanguageRow();
    if (row("Disc folder")) {
        if (folderField("setup-folder", setup.imageDir, sizeof setup.imageDir, 42, nullptr, false, &setup.imageScroll)) {
            searchImages();
        }
        if (setup.message.error && setup.message.text[0]) hint("%s", setup.message.text);
        else hint("Browse or type a folder path and press Enter.");
    }
    if (row("Starting disc")) setupStartingDisc();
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
    startupMenuRow("##setup_wizard_menu_on_startup", true);
    opt::endPage();

    ImGui::Spacing();
    markBlock();
    ImGui::BeginDisabled(!setup.valid);
    if (wizardButton(NC_("setup wizard", "Next"))) {
        if (!setup.biosOk) setup.withoutBios = true;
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
// and images, so its answer is kept until the starting disc or a setting changes.
void movieLanguageRow(const char* startingImage) {
    if (!row("Movie language")) return;
    const bool us = !strcmp(gameTextOtherRegion(), "JP"); // the US discs run: Japanese voices are the other release's
    const bool captions = regionalCaptionsAvailable() != 0;
    static std::string checkedImage;
    static unsigned checkedRevision = ~0u;
    static bool japanese[2];
    if (us && (checkedRevision != settingsRevision() || checkedImage != startingImage)) {
        checkedRevision = settingsRevision();
        checkedImage = startingImage;
        for (int disc = 1; disc <= 2; ++disc) japanese[disc - 1] = regionalSourceFoundBeside(disc, startingImage) != 0;
    }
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
            ImGui::PushID((int)i);
            ImGui::BeginDisabled(c.needsDiscs && !discs);
            if (skin::comboItem(c.label, (int)i == now) && (int)i != now) {
                if (us) regionalSetMovie(c.voices);
                regionalSetSubtitles(c.track);
                if (c.track == 2) regionalSetCaptionLanguage("auto");
            }
            ImGui::EndDisabled();
            if ((int)i == now) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    hint("The movies' voices and subtitles. Subtitles with the Japanese voices are in this menu's language.");
    if (!us) return;
    if (!discs) {
        warning("Japanese voices need your Japanese discs: none was found beside your discs. Put them in the disc "
                "folder, or add them later under F1 > Audio > Japanese audio.");
    } else if (!japanese[0] || !japanese[1]) {
        // One disc of the two: said plainly, and as a warning once the Japanese voices are chosen.
        const char* missing = !japanese[0] ? "No Japanese Disc 1 image: Disc 1 keeps the US audio."
                                           : "No Japanese Disc 2 image: Disc 2 keeps the US audio.";
        if (voices) warning("%s", tr(missing));
        else hint("%s", tr(missing));
    } else {
        hint("Your Japanese discs were found.");
    }
}

void setupWizardStep2() {
    opt::beginPage("setup-wiz-2", -1);
    opt::presetRows(true, setup.first);
    movieLanguageRow(setup.first);
    fullscreenRow(window(), true);
    resolutionRow(true);
    if (row("Settings")) {
        if (ImGui::Button(tr("Configure"))) openPreGameSettings();
        hint("Open the full F1 settings menu.");
    }
    opt::endPage();

    ImGui::Spacing();
    markBlock();
    if (wizardButton(N_("Start Game"))) {
        if (!setup.biosOk) setup.withoutBios = true;
        if (setupStart()) {
            sfx::play(sfx::CHOOSE);
            closeMenu();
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
    if (folderField("setup-folder", setup.imageDir, sizeof setup.imageDir, 42, NC_("button", "Search"), true)) searchImages();
    hint("The folder your Xenogears images are in: it and the folders directly in it are searched (a folder for "
         "each disc is fine). Browse lists folders here; Search finds the images.");
    if (setup.searched) {
        row("Found");
        if (setup.foundCount == 0) ImGui::TextDisabled(tr(NC_("found images", "None")));
        for (int i = 0; i < setup.foundCount; i++) {
            const CdSetupImage& f = setup.found[i];
            const char* name = strrchr(f.path, '/');
            char label[600];
            bool wrongRegion = setup.region[0] && strcmp(f.info.region, setup.region) != 0;
            snprintf(label, sizeof label, "%s Disc %d: %s##found%d", f.info.region, f.info.disc, name ? name + 1 : f.path, i);
            ImGui::BeginDisabled(wrongRegion);
            if (skin::selectable(label, !strcmp(f.path, setup.first) || !strcmp(f.path, setup.other))) {
                copyPath(setup.first, f.path);
                setup.other[0] = '\0';
                for (int j = 0; j < setup.foundCount; j++)
                    if (!strcmp(setup.found[j].info.region, f.info.region) && setup.found[j].info.disc != f.info.disc)
                        copyPath(setup.other, setup.found[j].path);
                verifySetup();
            }
            ImGui::EndDisabled();
        }
        hint("Choose the disc to start on; the other disc of the same release goes with it.%s",
             setup.region[0] ? tr(" This build plays its own release's images only.") : "");
    }
    row("Starting image");
    if (pathField("setup-first", setup.first, sizeof setup.first, 40, false, discFilters, 2, "Verify", true, true)) {
        verifySetup();
    }
    hint("Your Disc 1 or Disc 2 .cue sheet (its BINARY files beside it), or a raw .bin image.");
    row("Other image");
    if (pathField("setup-other", setup.other, sizeof setup.other, 41, false, discFilters, 2, "Verify", true, true)) {
        verifySetup();
    }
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
        if (setup.withoutBios) setup.bios[0] = '\0';
        checkBios();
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

void drawSection(int section) {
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
    drawBrowser();
}

bool capturing() {
    return cap.active;
}

bool captureEvent(const SDL_Event* e) {
    if (cap.gamepad && cap.device != 0 && padProfileDevice(cap.profile) != cap.device) {
        cap.active = false;
        return false;
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        SDL_Scancode k = e->key.scancode;
        if (e->key.repeat) {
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
            snprintf(cap.note, sizeof(cap.note), "%s is a hotkey: choose another key.", SDL_GetScancodeName(k));
        } else {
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
        if (cap.gamepad && e->gaxis.value > 16000 &&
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

void sectionsVulkan(void* physical, void* getInstanceProcAddr, void* instance) {
    PFN_vkGetPhysicalDeviceProperties props = (PFN_vkGetPhysicalDeviceProperties)((PFN_vkGetInstanceProcAddr)
                                                                                     getInstanceProcAddr)(
        (VkInstance)instance, "vkGetPhysicalDeviceProperties");
    if (props == NULL) {
        return;
    }
    VkPhysicalDeviceProperties p;
    props((VkPhysicalDevice)physical, &p);
    snprintf(deviceLine, sizeof(deviceLine), "%.200s, Vulkan %u.%u.%u", p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion),
             VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));
}

} // namespace menu
