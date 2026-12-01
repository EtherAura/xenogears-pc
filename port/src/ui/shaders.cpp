// F1 > Display > Shaders (port/src/gpu/shaderchain.h, xg-htn.35.28 and
// 35.10): a .slangp preset or .slang shader over the picture, and one for the
// movies (the picture's, none, or their own), each typed or picked, its state
// or error, and its parameters' sliders.
//
// The shader folder (xg-cotq): every .slangp preset under it, listed by
// subfolder, chosen from the list or stepped through: in the menu, with the
// menu stepped aside for the picture ("See the picture"), or with the hotkeys
// while the game runs. Each preset keeps its own parameters and picture
// (shaderchain.c). Settings (settings.ini):
//   present_shader_dir       the folder; unset, an installed shaders_slang when one is found
//   present_shader_next_key  the next preset in it (default Shift+F5)
//   present_shader_prev_key  the previous one (default Ctrl+F5)
// No preset ships with the port: the presets are the player's.

#include <SDL3/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "hotkey.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "gpu/gpu.h"
#include "gpu/shaderchain.h"
#include "system/pad.h"
#include "system/settings.h"
}

namespace menu {

namespace {

// Per chain (0 the picture's, 1 the movies'): the path typed, and SDL's file
// dialog's answer (on its own thread: the pick waits here).
struct PathField {
    char path[1024];
    bool read;
    char seen[1024]; // the chain's path when last read (one chosen elsewhere is shown)
    char picked[1024];
    bool pickedReady, dialogOpen;
};
PathField fields[2];
SDL_Mutex* pickLock;

void SDLCALL onPick(void* user, const char* const* files, int filter) {
    (void)filter;
    PathField* f = (PathField*)user;
    SDL_LockMutex(pickLock);
    if (files != NULL && files[0] != NULL) {
        snprintf(f->picked, sizeof(f->picked), "%s", files[0]);
        f->pickedReady = true;
    }
    f->dialogOpen = false;
    SDL_UnlockMutex(pickLock);
}

const SDL_DialogFileFilter shaderFilters[] = {{"Shader presets (.slangp, .slang)", "slangp;slang"}, {"All files", "*"}};

// ---- the shader folder (xg-cotq) ----------------------------------------------------------

const char DIR_KEY[] = "present_shader_dir";
const char NEXT_KEY[] = "present_shader_next_key";
const char PREV_KEY[] = "present_shader_prev_key";
constexpr int MAX_PRESETS = 20000; // a full shaders_slang has some 1,800
constexpr int MAX_DEPTH = 12;      // its deepest is 7 folders down (a linked folder looping stops here)
constexpr int MAX_VISITS = 25000;  // files and folders looked at (the whole shaders_slang is some 4,400): a home folder chosen is not read to its end
constexpr int FOLDER_TAG = 910;    // folderPicker's tag (sections.cpp's fields use 21-908)

struct Preset {
    std::string path; // the folder's path and the names under it
    std::string name; // the file's name without .slangp
    int group;        // its subfolder (Library::groups)
};

struct Library {
    std::string folder;              // the folder read ("": none)
    bool read = false;
    std::vector<std::string> groups; // the subfolders holding presets ("": the folder itself), sorted
    std::vector<int> groupStart;     // each one's first preset, then the presets' count
    std::vector<Preset> presets;     // by subfolder, then name
    bool partial = false;            // the folder was too big to read to its end (MAX_VISITS, MAX_PRESETS)
    int lastFrame = -2;              // the last menu frame the rows showed (a gap: read again)
    std::string pathSeen;            // present_shader when index was found
    int index = -1;                  // its place in presets (-1: not among them)
    bool indexValid = false;
    int browseGroup = 0;             // the Subfolder row's choice
    int browseFor = -2;              // the index it last followed
};
Library lib;

struct Keys {
    unsigned revision = ~0u;
    Hotkey next, prev;
};
Keys keys;

void describe() {
    static bool done;
    if (done) return;
    done = true;
    settingsDescribe(DIR_KEY, "present_shader_dir: a folder of .slangp presets (a shaders_slang collection or your own), "
                              "listed in F1 > Display > Shaders; unset: an installed shaders_slang folder when one is found");
    settingsDescribe(NEXT_KEY, "present_shader_next_key: the next preset in the shader folder (default Shift+F5; "
                               "Shift+, Ctrl+, Alt+ or none)");
    settingsDescribe(PREV_KEY, "present_shader_prev_key: the previous preset in the shader folder (default Ctrl+F5)");
}

void readKeys() {
    if (keys.revision == settingsRevision()) return;
    keys.revision = settingsRevision();
    keys.next = parseHotkey(settingsGet(NEXT_KEY), "Shift+F5");
    keys.prev = parseHotkey(settingsGet(PREV_KEY), "Ctrl+F5");
}

bool isDirectory(const std::string& path) {
    SDL_PathInfo info;
    return !path.empty() && SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

// An installed shaders_slang folder, where the usual installs keep one: the folder
// while present_shader_dir is unset. Looked for once.
const std::string& foundFolder() {
    static bool looked;
    static std::string found;
    if (looked) return found;
    looked = true;
    std::vector<std::string> places;
    auto add = [&](const char* base, const char* rest) {
        if (base != nullptr && base[0] != '\0') places.push_back(std::string(base) + rest);
    };
    const char* home = SDL_getenv("HOME");
#if defined(_WIN32)
    add(SDL_getenv("APPDATA"), "\\RetroArch\\shaders\\shaders_slang");
    add("C:", "\\RetroArch-Win64\\shaders\\shaders_slang");
    add("C:", "\\RetroArch\\shaders\\shaders_slang");
#elif defined(__APPLE__)
    add(home, "/Library/Application Support/RetroArch/shaders/shaders_slang");
#elif !defined(__ANDROID__)
    add(SDL_getenv("XDG_CONFIG_HOME"), "/retroarch/shaders/shaders_slang");
    add(home, "/.config/retroarch/shaders/shaders_slang");
    add(home, "/.var/app/org.libretro.RetroArch/config/retroarch/shaders/shaders_slang"); // Flatpak
    add("/usr/share/libretro/shaders/shaders_slang", "");                                   // distribution packages
#endif
    (void)home;
    for (const std::string& p : places) {
        if (isDirectory(p)) {
            found = p;
            break;
        }
    }
    return found;
}

std::string folderSetting() {
    const char* v = settingsGet(DIR_KEY);
    return v != nullptr ? v : "";
}

std::string shaderFolder() {
    std::string v = folderSetting();
    return v.empty() ? foundFolder() : v;
}

struct Found {
    std::string group, name, path;
};
struct Walk {
    std::vector<Found>* out;
    std::string group;
    int depth;
    int* visits; // the whole walk's
};

SDL_EnumerationResult SDLCALL walkOne(void* user, const char* dirname, const char* fname) {
    Walk* w = (Walk*)user;
    if ((int)w->out->size() >= MAX_PRESETS || ++*w->visits > MAX_VISITS) return SDL_ENUM_SUCCESS;
    if (fname[0] == '.') return SDL_ENUM_CONTINUE; // hidden ones (.git)
    std::string path = dirname;
    if (!path.empty() && path.back() != '/' && path.back() != '\\') path += '/';
    path += fname;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return SDL_ENUM_CONTINUE;
    size_t n = strlen(fname);
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        if (w->depth < MAX_DEPTH) {
            Walk sub{w->out, w->group.empty() ? std::string(fname) : w->group + "/" + fname, w->depth + 1, w->visits};
            SDL_EnumerateDirectory(path.c_str(), walkOne, &sub);
        }
    } else if (info.type == SDL_PATHTYPE_FILE && n > 7 && SDL_strcasecmp(fname + n - 7, ".slangp") == 0) {
        w->out->push_back({w->group, std::string(fname, n - 7), path});
    }
    return SDL_ENUM_CONTINUE;
}

bool nameLess(const std::string& a, const std::string& b) {
    int c = SDL_strcasecmp(a.c_str(), b.c_str());
    return c != 0 ? c < 0 : a < b;
}

// The folder's presets read again (again: even when it is the folder read last).
void readFolder(bool again) {
    std::string folder = shaderFolder();
    if (lib.read && !again && folder == lib.folder) return;
    std::vector<Found> found;
    int visits = 0;
    if (!folder.empty()) {
        Walk w{&found, "", 0, &visits};
        SDL_EnumerateDirectory(folder.c_str(), walkOne, &w);
    }
    lib.partial = visits > MAX_VISITS || (int)found.size() >= MAX_PRESETS;
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.group != b.group ? nameLess(a.group, b.group) : nameLess(a.name, b.name);
    });
    bool sameFolder = lib.read && folder == lib.folder;
    std::string browsed = sameFolder && lib.browseGroup < (int)lib.groups.size() ? lib.groups[lib.browseGroup] : "";
    lib.folder = folder;
    lib.read = true;
    lib.groups.clear();
    lib.groupStart.clear();
    lib.presets.clear();
    for (size_t i = 0; i < found.size(); i++) {
        if (i == 0 || found[i].group != found[i - 1].group) {
            lib.groups.push_back(found[i].group);
            lib.groupStart.push_back((int)i);
        }
        lib.presets.push_back({found[i].path, found[i].name, (int)lib.groups.size() - 1});
    }
    lib.groupStart.push_back((int)lib.presets.size());
    lib.indexValid = false;
    lib.browseFor = -2;
    lib.browseGroup = 0;
    for (size_t g = 0; sameFolder && g < lib.groups.size(); g++) {
        if (lib.groups[g] == browsed) lib.browseGroup = (int)g;
    }
}

// The same file ('/' and '\' alike; on Windows any case).
bool samePath(const char* a, const char* b) {
    for (;; a++, b++) {
        int x = *a == '\\' ? '/' : (unsigned char)*a, y = *b == '\\' ? '/' : (unsigned char)*b;
#ifdef _WIN32
        x = tolower(x);
        y = tolower(y);
#endif
        if (x != y) return false;
        if (x == 0) return true;
    }
}

// present_shader's place in the folder's presets (-1: not among them).
int currentIndex() {
    shaderChainEdit(0);
    const char* path = shaderChainPath();
    if (lib.indexValid && lib.pathSeen == path) return lib.index;
    lib.pathSeen = path;
    lib.indexValid = true;
    lib.index = -1;
    for (size_t i = 0; path[0] != '\0' && i < lib.presets.size(); i++) {
        if (samePath(lib.presets[i].path.c_str(), path)) {
            lib.index = (int)i;
            break;
        }
    }
    return lib.index;
}

const char* groupName(int g) {
    return g >= 0 && g < (int)lib.groups.size() && !lib.groups[g].empty() ? lib.groups[g].c_str() : "/";
}

// Use the folder's preset i; note: say so in the window's corner (the hotkeys).
void choose(int i, bool note) {
    const Preset& p = lib.presets[i];
    shaderChainEdit(0);
    bool ok = shaderChainSetPath(p.path.c_str()) != 0;
    if (note) {
        char text[160];
        snprintf(text, sizeof(text), ok ? "Shader %d/%d: %s" : "Shader %d/%d failed: %s", i + 1,
                 (int)lib.presets.size(), p.name.c_str());
        presentShowNote(text);
    }
}

// The next (dir 1) or previous (-1) preset after the one in use, across the
// subfolders; with none of the folder's in use, from the start (or the end)
// of subfolder `group` (-1: of the list).
void step(int dir, int group, bool note) {
    int n = (int)lib.presets.size();
    if (n == 0) return;
    int i = currentIndex(), next;
    if (i >= 0) {
        next = (i + dir + n) % n;
    } else if (group >= 0 && group + 1 < (int)lib.groupStart.size()) {
        next = dir > 0 ? lib.groupStart[group] : lib.groupStart[group + 1] - 1;
    } else {
        next = dir > 0 ? 0 : n - 1;
    }
    choose(next, note);
}

// The keys and buttons that bring the menu back from the picture alone.
const char* backKeysText() {
    static char text[96];
    const char* back = skin::native() ? skin::actionGlyph(padCancelButton()) : padActionLabel(padCancelButton());
    snprintf(text, sizeof(text), "%s%sEsc", back != nullptr ? back : "", back != nullptr ? "/" : "");
    return text;
}

// Shader folder, Subfolder and Shader preset (the picture's chain).
void folderRows(bool available) {
    describe();
    readKeys();
    if (!opt::indexing()) {
        // shown again (the submenu opened again, the menu reopened): the folder read again
        int frame = ImGui::GetFrameCount();
        readFolder(frame - lib.lastFrame > 1);
        lib.lastFrame = frame;
    }
    static char dirText[1024];
    static std::string dirSeen = "\x01"; // the setting when dirText was filled
    std::string set = folderSetting();
    if (set != dirSeen) {
        snprintf(dirText, sizeof(dirText), "%s", set.c_str());
        dirSeen = set;
    }
    if (opt::row("Shader folder", DIR_KEY)) {
        ImGui::BeginDisabled(!available);
        if (folderPicker("shader_dir", dirText, sizeof(dirText), FOLDER_TAG, N_("Use"))) {
            settingsSet(DIR_KEY, dirText);
            settingsSave();
            dirSeen = dirText;
            readFolder(true);
        }
        ImGui::EndDisabled();
        hint("A folder of .slangp presets, a shaders_slang collection or your own: Shader preset lists every one "
             "under it, by subfolder.");
        if (set.empty() && !lib.folder.empty()) {
            hint("Not set: the shader folder found at %s is used.", lib.folder.c_str());
        } else if (lib.folder.empty()) {
            hint("Not set, and no installed shader folder was found.");
        }
        if (!lib.folder.empty()) {
            if (lib.presets.empty()) hint("No .slangp presets under this folder.");
            else hint("Presets found: %d.", (int)lib.presets.size());
            if (lib.partial) hint("This folder is too big to read to its end: choose the one that holds the presets.");
        }
        overrideNote(DIR_KEY);
    }
    if (lib.presets.empty()) {
        return;
    }
    int cur = currentIndex();
    if (cur != lib.browseFor) {
        lib.browseFor = cur;
        if (cur >= 0) lib.browseGroup = lib.presets[cur].group;
    }
    if (lib.browseGroup < 0 || lib.browseGroup >= (int)lib.groups.size()) lib.browseGroup = 0;
    int g = lib.browseGroup;
    if (lib.groups.size() > 1 && opt::row("Subfolder")) {
        ImGui::BeginDisabled(!available);
        if (skin::beginCombo("##shader_group", groupName(g), ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < (int)lib.groups.size(); i++) {
                ImGui::PushID(i);
                if (skin::comboItem(groupName(i), i == g)) lib.browseGroup = i;
                if (i == g) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        ImGui::EndDisabled();
        hint("The shader folder's subfolders that hold presets (/ is the folder itself): Shader preset lists "
             "this one's.");
    }
    if (opt::row("Shader preset")) {
        ImGui::BeginDisabled(!available);
        int first = lib.groupStart[g], end = lib.groupStart[g + 1];
        const char* preview = cur >= first && cur < end ? lib.presets[cur].name.c_str() : tr(NC_("shader preset", "None chosen"));
        if (skin::beginCombo("##shader_preset", preview, ImGuiComboFlags_HeightLarge)) {
            for (int i = first; i < end; i++) {
                ImGui::PushID(i);
                if (skin::comboItem(lib.presets[i].name.c_str(), i == cur) && i != cur) choose(i, false);
                if (i == cur) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        if (ImGui::Button("\u2190")) step(-1, g, false);
        ImGui::SameLine();
        if (ImGui::Button("\u2192")) step(1, g, false);
        if (lookAvailable()) {
            const char* look = tr("See the picture");
            ImGui::SameLine();
            if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(look).x + ImGui::GetStyle().FramePadding.x * 2) {
                ImGui::NewLine(); // (a narrow window: on a line of its own)
            }
            static bool looked; // back from the picture: the cursor on this button again
            if (ImGui::Button(look)) {
                lookAtPicture();
                looked = true;
            } else if (looked) {
                ImGui::FocusItem();
                looked = false;
            }
        }
        ImGui::EndDisabled();
        if (cur >= 0) hint("Preset %d of %d in the folder.", cur + 1, (int)lib.presets.size());
        hint("← and → go to the previous and next preset in the folder, subfolder after subfolder. See the "
             "picture: the menu steps aside for the picture, where ← and → do the same and %s brings the menu "
             "back.",
             backKeysText());
        hint("While the game runs, %s goes to the next preset and %s to the previous (present_shader_next_key, "
             "present_shader_prev_key).", keys.next.text, keys.prev.text);
    }
}

// ---- the preset in use --------------------------------------------------------------------

// The path, Browse..., Use and (off) buttons of chain `which` (offLabel: an
// N_() text); the path to use when one was chosen (NULL: none).
const char* pathRow(int which, const char* offLabel) {
    PathField* f = &fields[which];
    shaderChainEdit(which);
    const char* p = shaderChainPath();
    if (!f->read || strcmp(p, f->seen) != 0) {
        snprintf(f->path, sizeof(f->path), "%s", p);
        snprintf(f->seen, sizeof(f->seen), "%s", p);
        f->read = true;
    }
    const char* browseLabel = tr("Browse...");
    const char* useLabel = tr("Use");
    offLabel = tr(offLabel);
    float buttons = ImGui::CalcTextSize(browseLabel).x + ImGui::CalcTextSize(useLabel).x +
                    ImGui::CalcTextSize(offLabel).x + ImGui::GetStyle().FramePadding.x * 6 +
                    ImGui::GetStyle().ItemSpacing.x * 3;
    ImGui::SetNextItemWidth(-buttons);
    bool use = ImGui::InputText("##path", f->path, sizeof(f->path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    SDL_LockMutex(pickLock);
    bool open = f->dialogOpen;
    if (f->pickedReady) {
        memcpy(f->path, f->picked, sizeof(f->path)); /* same size, terminated */
        f->pickedReady = false;
        use = true;
    }
    SDL_UnlockMutex(pickLock);
    ImGui::BeginDisabled(open);
    if (ImGui::Button(browseLabel)) {
        f->dialogOpen = true;
        SDL_ShowOpenFileDialog(onPick, f, window(), shaderFilters, 2, f->path[0] != '\0' ? f->path : NULL, false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    use |= ImGui::Button(useLabel);
    ImGui::SameLine();
    if (ImGui::Button(offLabel)) {
        f->path[0] = '\0';
        use = true;
    }
    return use ? f->path : NULL;
}

// Which picture the picture's preset is given (xg-6hu2), kept for each preset
// (present_shader_native): the upscaled one, or the PS1's resolution.
void pictureRow() {
    shaderChainEdit(0);
    if (shaderChainPasses() == 0 || !opt::row("Shader picture", "present_shader_native")) {
        return;
    }
    ImGui::PushID("shaderpicture");
    static const char* const pictures[2] = {N_("Upscaled"), N_("PS1 resolution")};
    int native = shaderChainNative();
    for (int i = 0; i < 2; i++) {
        if (i > 0) {
            ImGui::SameLine();
        }
        if (ImGui::RadioButton(tr(pictures[i]), native == i) && native != i) {
            shaderChainEdit(0);
            shaderChainSetNative(i);
        }
    }
    hint("What this preset is given: the picture at the Resolution setting, or that picture averaged down to "
         "the PlayStation's own resolution. CRT presets draw a scanline for each of its lines; scalers and "
         "sharpeners usually suit the upscaled picture. Kept for each preset.");
    ImGui::PopID();
}

// The state of chain `which` (shaderChainEdit chosen), the picture's choice of
// input (pictureRow) and the chain's parameters' row.
void stateAndParams(int which, bool rowShown) {
    shaderChainEdit(which);
    if (!rowShown) {
        // (its state belongs to the chain's row, not shown)
    } else if (shaderChainError()[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
        textLines(shaderChainError());
        ImGui::PopStyleColor();
    } else if (shaderChainPasses() > 0) {
        hint("%d pass%s. Takes .slangp presets and .slang shaders (not .glslp or .cgp).", shaderChainPasses(),
             shaderChainPasses() == 1 ? "" : "es");
    }
    if (which == 0) {
        pictureRow();
        shaderChainEdit(which);
    }
    int n = shaderChainParamCount();
    if (n == 0) {
        return;
    }
    if (!opt::row(which ? "Movie parameters" : "Parameters", which ? "present_movie_shader_params" : "present_shader_params")) {
        return;
    }
    hint("The preset's own parameters, as its author named them. Defaults puts them all back.");
    if (which == 0) hint("Kept for each preset.");
    ImGui::PushID(which ? "movieparams" : "shaderparams");
    for (int i = 0; i < n; i++) {
        const SlangParam* p = shaderChainParam(i);
        if (p == NULL || p->min >= p->max) {
            continue; /* a heading: presets use 0-range ones as labels */
        }
        ImGui::PushID(i);
        float v = p->value;
        ImGui::SetNextItemWidth(-1);
        char format[160];
        snprintf(format, sizeof(format), "%s: %%.3g", p->desc[0] != '\0' ? p->desc : p->name);
        float step = p->step > 0 ? p->step : (p->max - p->min) / 100;
        if (skin::sliderFloat("##p", &v, p->min, p->max, format, step)) {
            if (p->step > 0) {
                v = p->min + p->step * (float)(int)((v - p->min) / p->step + 0.5f);
            }
            shaderChainSetParam(i, v);
        }
        ImGui::PopID();
    }
    if (ImGui::Button(tr("Defaults"))) {
        shaderChainResetParams();
    }
    ImGui::PopID();
}

} // namespace

// The picture alone (lookAtPicture): a bar at the window's foot with the
// preset in use; ← and → (the D-pad, L1 and R1) step, back (or confirm) ends it.
bool shaderLookFrame() {
    auto pressed = [](ImGuiKey k, bool repeat) { return ImGui::IsKeyPressed(k, repeat); };
    int dir = pressed(ImGuiKey_LeftArrow, true) || pressed(ImGuiKey_GamepadDpadLeft, true) ||
                      pressed(ImGuiKey_GamepadL1, true)
                  ? -1
              : pressed(ImGuiKey_RightArrow, true) || pressed(ImGuiKey_GamepadDpadRight, true) ||
                      pressed(ImGuiKey_GamepadR1, true)
                  ? 1
                  : 0;
    bool leave = pressed(ImGuiKey_Escape, false) || pressed(ImGuiKey_Enter, false) ||
                 pressed(ImGuiKey_KeypadEnter, false) || pressed(ImGuiKey_GamepadFaceRight, false) ||
                 pressed(ImGuiKey_GamepadFaceDown, false);
    ImGuiIO& io = ImGui::GetIO();
    float u = scale();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 16 * u), ImGuiCond_Always,
                            ImVec2(0.5f, 1.0f));
    float width = std::min(io.DisplaySize.x - 32 * u, 560 * u); // as wide as the menu's panel at most
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, io.DisplaySize.y));
    ImGui::Begin("##shaderlook", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoFocusOnAppearing);
    skin::frameWindow();
    ImGui::PushTextWrapPos(0.0f); // the window's width
    int cur = currentIndex();
    shaderChainEdit(0);
    if (cur >= 0) {
        const Preset& p = lib.presets[cur];
        std::string name = lib.groups[p.group].empty() ? p.name : lib.groups[p.group] + "/" + p.name;
        ImGui::TextWrapped("%s", name.c_str());
    } else {
        ImGui::TextWrapped("%s", shaderChainPath()[0] != '\0' ? shaderChainPath() : tr(NC_("shader preset", "None chosen")));
    }
    dir = ImGui::Button("\u2190") ? -1 : dir;
    ImGui::SameLine();
    dir = ImGui::Button("\u2192") ? 1 : dir;
    ImGui::SameLine();
    leave |= ImGui::Button(tr("Back"));
    if (shaderChainError()[0] != '\0') {
        const char* error = shaderChainError();
        const char* end = strchr(error, '\n'); // its first line (a compiler's log runs on)
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
        ImGui::TextUnformatted(error, end);
        ImGui::PopStyleColor();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    if (cur >= 0) {
        ImGui::TextWrapped(tr("Preset %d of %d. ← →: the previous and next. %s: the menu."), cur + 1,
                           (int)lib.presets.size(), backKeysText());
    } else {
        ImGui::TextWrapped(tr("← →: the folder's presets. %s: the menu."), backKeysText());
    }
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::End();
    if (dir != 0 && !lib.presets.empty()) {
        sfx::play(sfx::MOVE);
        step(dir, -1, false);
    }
    if (leave) sfx::play(sfx::BACK);
    return !leave;
}

// While the game runs (pad.c's keys, the menu's too): the next or the previous
// preset in the shader folder, said in the window's corner.
extern "C" int shaderPresetHotkey(int scancode, int mod) {
    describe();
    readKeys();
    int dir = hotkeyMatches(keys.next, scancode, mod) ? 1 : hotkeyMatches(keys.prev, scancode, mod) ? -1 : 0;
    if (dir == 0) {
        return 0;
    }
    if (!shaderChainAvailable()) {
        presentShowNote("Shaders: not in this build");
        return 1;
    }
    readFolder(false);
    if (lib.presets.empty()) {
        presentShowNote(lib.folder.empty() ? "Shaders: no shader folder (F1 > Display > Shaders)"
                                           : "Shaders: no .slangp presets in the shader folder");
        return 1;
    }
    step(dir, -1, true);
    return 1;
}

// The Display section's rows (options.h).
void shaderPresetRows() {
    if (pickLock == NULL) {
        pickLock = SDL_CreateMutex();
    }
    bool available = shaderChainAvailable() != 0;
    folderRows(available);

    bool shaderShown = opt::row("Shader", "present_shader");
    if (shaderShown) {
    ImGui::PushID("shader");
    ImGui::BeginDisabled(!available);
    const char* chosen = pathRow(0, N_("Off"));
    if (chosen != NULL) {
        shaderChainEdit(0);
        shaderChainSetPath(chosen);
    }
    ImGui::EndDisabled();
    if (!available) {
        hint("This build has no shader compiler (Khronos glslang): presets cannot be used.");
    } else {
        shaderChainEdit(0);
        if (shaderChainPasses() == 0 && shaderChainError()[0] == '\0') {
            hint("A .slangp preset or .slang shader over the picture (CRT, scalers, sharpening). Off: the picture "
                 "as it is.");
        }
    }
    ImGui::PopID();
    } // Shader
    if (available) {
        stateAndParams(0, shaderShown);
    }

    static bool ownChosen; // "Its own" picked, its preset not chosen yet
    static const char builtin[] = "builtin:movie-smooth.slangp";
    int shown = 0;
    bool movieShown = opt::row("Movie shader", "present_movie_shader");
    if (movieShown) {
    ImGui::PushID("movieshader");
    ImGui::BeginDisabled(!available);
    shaderChainEdit(1);
    int mode = shaderChainMovieMode();
    bool smooth = mode == 2 && strcmp(shaderChainPath(), builtin) == 0;
    shown = smooth ? 3 : mode == 2 || ownChosen ? 2 : mode;
    // A drop-down, as every setting's choices are (four on one line run off a 960-wide window)
    static const char* const modes[4] = {N_("As the picture"), NC_("movie shader", "None"),
                                         N_("Smooth (built in)"), N_("Its own")};
    static const int modeOf[4] = {0, 1, 3, 2}; // `shown` for each, in the list's order
    int at = 0;
    for (int k = 0; k < 4; k++) {
        at = modeOf[k] == shown ? k : at;
    }
    int picked = at;
    if (skin::beginCombo("##movie_shader", tr(modes[at]))) {
        for (int k = 0; k < 4; k++) {
            if (skin::comboItem(tr(modes[k]), k == at)) picked = k;
            if (k == at) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    if (picked != at) {
        int i = modeOf[picked];
        shaderChainEdit(1);
        ownChosen = i == 2;
        if (i < 2) {
            shaderChainSetPath(i == 0 ? "same" : "none");
        } else if (i == 3) {
            shaderChainSetPath(builtin);
        } else if (fields[1].path[0] != '\0' && strcmp(fields[1].path, builtin) != 0) {
            shaderChainSetPath(fields[1].path);
        } else {
            fields[1].path[0] = '\0';
            fields[1].read = true;
        }
        shown = i;
    }
    if (shown == 2) {
        const char* movie = pathRow(1, N_("Clear"));
        if (movie != NULL) {
            shaderChainEdit(1);
            shaderChainSetPath(movie[0] != '\0' ? movie : "none");
        }
    }
    ImGui::EndDisabled();
    hint("The movies (24-bit pictures; a pack's movie pictures too): the picture's shader, none, a preset of their "
         "own, or the built-in smoothing (the MDEC's block edges softened, a sharp Catmull-Rom upscale).");
    if (smooth) hint("Smooth gives way to the picture's shader while one is in use: the movies then get it too.");
    ImGui::PopID();
    } // Movie shader
    shaderChainEdit(1);
    if (available && shaderChainMovieMode() == 2) {
        stateAndParams(1, movieShown);
    }
}

} // namespace menu
