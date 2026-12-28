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
// Recommended (xg-zcfn) lists some well-known CRT presets found in the folder,
// crisp to blurred, each in three variants with the port's settings (only those
// numbers ship).

#include <SDL3/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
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
#include "shader_preset_action.h"
#include "sfx.h"
#include "skin.h"
#include "wrapped.h"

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
        const size_t length = strlen(files[0]);
        if (length < sizeof(f->picked)) {
            memcpy(f->picked, files[0], length + 1);
            f->pickedReady = true;
        } else {
            fprintf(stderr, "ui: file dialog: path too long\n");
        }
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
    bool menuOpened = false;         // the menu opened since (shadersOpened): read again without a gap too
    std::string pathSeen;            // present_shader when index was found
    int index = -1;                  // its place in presets (-1: not among them)
    bool indexValid = false;
    int browseGroup = 0;             // the Subfolder row's choice
    int browseFor = -2;              // the index it last followed
};
Library lib;
std::string missingEntry; // the saved entry chosen last whose file was not in the shader folder ("": none)

// What Export slang preset did last, said while the saved entry stays chosen and as it was.
struct ExportNote {
    std::string entry; // the entry's fields ("": nothing to say)
    std::string file;
    ExportShaderResult result;
};
ExportNote exportNote;

void clearSavedSelection() {
    settingsShaderPresetSelect(nullptr);
    missingEntry.clear();
    exportNote.entry.clear();
}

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

// The folder's presets read again (again: even when it is the folder read last). stay: the Subfolder row
// keeps its choice, if that subfolder is still there, until another preset is in use.
void readFolder(bool again, bool stay = false) {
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
    std::string followed = lib.browseFor >= 0 ? lib.presets[lib.browseFor].path : "";
    stay = stay && sameFolder && lib.browseFor != -2;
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
        if (lib.groups[g] != browsed) continue;
        lib.browseGroup = (int)g;
        if (stay) lib.browseFor = -1;
    }
    for (size_t i = 0; lib.browseFor == -1 && i < lib.presets.size(); i++) {
        if (lib.presets[i].path == followed) lib.browseFor = (int)i; // its place may have moved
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
        if (samePath(lib.presets[i].path.c_str(), path, PathStyle::Native)) {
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
    clearSavedSelection();
    shaderChainEdit(0);
    bool ok = shaderChainSetPath(p.path.c_str()) != 0;
    if (note) {
        if (ok) presentNotice(N_("Shader: %s\n%d of %d"), p.name.c_str(), i + 1, (int)lib.presets.size());
        else presentNoticeWhy(N_("It did not start"), N_("Shader: %s"), p.name.c_str());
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
    static std::string text;
    const char* back = skin::native() ? skin::actionGlyph(padCancelButton()) : padActionLabel(padCancelButton());
    if (back != nullptr && !skin::native()) back = trc("pad", back); // pad.c's label in the menu's language
    text = back != nullptr ? std::string(back) + "/" : "";
    text += tr(NC_("key", "Esc"));
    return text.c_str();
}

// ---- recommended presets (xg-zcfn) -----------------------------------------------------------

// Some well-known CRT presets, from the crispest to the most blurred, each in
// three variants (Sharp, Standard, Soft), with the port's settings: flat (no
// curvature), no tube border, the picture at the PS1's resolution. Standard is
// the look of the port's CRT Shorts (xg-4vy1.15), made sharper;
// Soft keeps the earlier, softer numbers. Guest's own colour stage is left off
// (CP -1, WP 0): TV colour (Display > TV colour) gives a set's colours before
// the preset. Royale's simulated CRT gamma is 2.0 against the display's 2.2:
// at its own 2.5 the extra contrast deepened warm colours and shadows to red. Found in the shader
// folder by file name; only the parameters are the port's. tools/shader_presets.py makes the slang preset files for
// other programs from this table, and tools/mister_filters.py the MiSTer FPGA filters: run both after a change.
struct RecommendedShader {
    const char* file;        // the preset's file name
    const char* name;        // as listed (its author's name for it)
    const char* about;       // N_()
    const char* common;      // name=value;... in every variant
    const char* variants[3]; // Sharp, Standard, Soft: the rest (each variant names the same parameters)
};
const RecommendedShader shaders[] = {
    {"crt-geom.slangp", "CRT-Geom", N_("The classic CRT shader: round beams and a dot mask."),
     "CURVATURE=0;cornersize=0.001;interlace_detect=0;scanline_weight=0.3;DOTMASK=0.3",
     {"SHARPER=3", "SHARPER=2", "SHARPER=1"}},
    {"crt-easymode.slangp", "CRT-Easymode", N_("Fine scanlines and a faint mask over clean pixels."),
     "SHARPNESS_V=1.0;MASK_STRENGTH=0.3;SCANLINE_STRENGTH=1.0;BRIGHT_BOOST=1.25",
     {"SHARPNESS_H=1.0", "SHARPNESS_H=0.8", "SHARPNESS_H=0.5"}},
    {"crt-hyllian.slangp", "CRT-Hyllian", N_("A broadcast monitor's aperture grille."), "h_curvature=0;GLOW_ENABLE=0",
     {"SHARPNESS_HACK=3;SCANLINES_SHAPE=0", "SHARPNESS_HACK=2;SCANLINES_SHAPE=1", "SHARPNESS_HACK=1;SCANLINES_SHAPE=1"}},
    {"crt-lottes.slangp", "CRT-Lottes", N_("Hard scanlines and a shadow mask."),
     "warpX=0;warpY=0;maskDark=0.4;maskLight=1.5;shadowMask=2",
     {"hardScan=-16;hardPix=-6;bloomAmount=0;brightBoost=1.3",
      "hardScan=-14;hardPix=-5;bloomAmount=0.05;brightBoost=1.25",
      "hardScan=-12;hardPix=-3;bloomAmount=0.15;brightBoost=1.15"}},
    {"crt-royale.slangp", "CRT-Royale", N_("An RGB monitor: a slot mask, little halation."),
     "geom_mode_runtime=0;border_size=0.0000001;border_darkness=0;border_compress=1;mask_type=1;"
     "mask_triad_size_desired=3;beam_min_sigma=0.02;crt_gamma=2.0;levels_contrast=1.0;interlace_detect_toggle=0",
     {"halation_weight=0;bloom_excess=0;diffusion_weight=0;beam_max_sigma=0.2;beam_horiz_sigma=0.18",
      "halation_weight=0.02;bloom_excess=0;diffusion_weight=0.02;beam_max_sigma=0.24;beam_horiz_sigma=0.25",
      "halation_weight=0.1;bloom_excess=0.08;diffusion_weight=0.08;beam_max_sigma=0.3;beam_horiz_sigma=0.35"}},
    {"crt-guest-advanced.slangp", "CRT-Guest-Advanced", N_("An RGB monitor with halation and bloom: wide, glowing beams."),
     "CP=-1;WP=0;warpX=0;warpY=0;csize=0;bsize1=0;interm=0;maskstr=0.5",
     {"h_sharp=9;s_sharp=1.0;halation=0;bloom=0;glow=0", "h_sharp=6.5;s_sharp=0.7;halation=0.05;bloom=0.05;glow=0.03",
      "h_sharp=5.2;s_sharp=0.5;halation=0.15;bloom=0.2;glow=0.08"}},
    {"crt-consumer.slangp", "CRT-Consumer",
     N_("A consumer TV over RGB: soft beams, a slight convergence error, some glow."),
     "warpx=0;warpy=0;corner=0;inter=0;nois=0",
     {"PRE_SCALE=3.0;blurx=0;blury=0;glow_str=0.1", "PRE_SCALE=2.0;blurx=0.25;blury=-0.1;glow_str=0.3",
      "PRE_SCALE=1.5;blurx=0.5;blury=-0.2;glow_str=0.5"}},
    {"crt-guest-advanced-ntsc.slangp", "CRT-Guest-Advanced NTSC",
     N_("A consumer TV over composite video: colour bleeding into its neighbours, soft scanlines."),
     "CP=-1;WP=0;wp_saturation=1.0;warpX=0;warpY=0;csize=0;bsize1=0;scanline1=6;scanline2=8;beam_min=1.3;"
     "beam_max=1.0;maskstr=0.5;shadowMask=0;interm=0",
     {"cust_artifacting=0.3;cust_fringing=0.3;h_sharp=8;s_sharp=1.0;halation=0;bloom=0;glow=0",
      "cust_artifacting=0.5;cust_fringing=0.5;h_sharp=7;s_sharp=1.0;halation=0.05;bloom=0.05;glow=0.02",
      "cust_artifacting=1.0;cust_fringing=1.0;h_sharp=5.2;s_sharp=0.5;halation=0.15;bloom=0.2;glow=0.08"}},
    {"newpixie-crt.slangp", "NewPixie", N_("The blurriest: soft focus and ghosting, a worn set on a poor cable."),
     "curvature=0.0001;vignette=0;scanroll=0;wiggle_toggle=0;use_frame=0",
     {"blur_x=0.5;blur_y=0.5;ghosting=0.5", "blur_x=1;blur_y=1;ghosting=1", "blur_x=2;blur_y=2;ghosting=1.5"}},
};
constexpr int VARIANTS = 3;
const char* const variantNames[VARIANTS] = {NC_("shader variant", "Sharp"), NC_("shader variant", "Standard"),
                                            NC_("shader variant", "Soft")};
// recommended[r]: shader r / VARIANTS, variant r % VARIANTS.
constexpr int RECOMMENDED = (int)(sizeof(shaders) / sizeof(shaders[0])) * VARIANTS;
const RecommendedShader& recommendedShader(int r) { return shaders[r / VARIANTS]; }

// The folder's preset for recommended[r] (-1: not there), one in a crt subfolder first.
int recommendedIndex(int r) {
    int found = -1;
    for (size_t i = 0; i < lib.presets.size(); i++) {
        const Preset& p = lib.presets[i];
        if (SDL_strcasecmp((p.name + ".slangp").c_str(), recommendedShader(r).file) != 0) continue;
        if (found < 0 || SDL_strcasecmp(lib.groups[p.group].c_str(), "crt") == 0) found = (int)i;
    }
    return found;
}

// How many of recommended[r]'s parameters the picture's preset has otherwise; apply: set them.
int recommendedParams(int r, bool apply) {
    shaderChainEdit(0);
    const RecommendedShader& sh = recommendedShader(r);
    return paramsDiffer(sh.common, apply) + paramsDiffer(sh.variants[r % VARIANTS], apply);
}

// Which of them the picture's preset is (-1: none, or it did not load): by its
// file name, then the variant whose parameters it has, or the nearest one when
// it was changed since.
int recommendedInUse() {
    shaderChainEdit(0);
    if (shaderChainPasses() == 0) return -1; // no parameters to tell the variants by
    const char* path = shaderChainPath();
    const char* base = path;
    for (const char* c = path; *c != '\0'; c++) {
        if (*c == '/' || *c == '\\') base = c + 1;
    }
    int best = -1, bestDiffer = 0;
    for (int r = 0; r < RECOMMENDED; r++) {
        if (SDL_strcasecmp(base, recommendedShader(r).file) != 0) continue;
        int differ = recommendedParams(r, false);
        if (best < 0 || differ < bestDiffer) {
            best = r;
            bestDiffer = differ;
        }
    }
    return best;
}

// The preset in use is recommended[r] as recommended: its parameters, the PS1's resolution.
bool recommendedAsSet(int r) {
    shaderChainEdit(0);
    return shaderChainNative() == 1 && recommendedParams(r, false) == 0;
}

void useRecommended(int r) {
    shaderChainEdit(0);
    if (shaderChainPasses() == 0) return; // it failed to load: its error shows
    shaderChainSetNative(1);
    recommendedParams(r, true);
}

// "CRT-Lottes (Sharp)": recommended[r] as the row shows it.
const char* recommendedLabel(int r) {
    static char text[128];
    snprintf(text, sizeof text, "%s (%s)", recommendedShader(r).name, tr(variantNames[r % VARIANTS]));
    return text;
}

// The line of exportNote, until another entry is chosen or this one changes.
void exportNoteLine(const std::string& entry) {
    if (exportNote.entry != entry) exportNote.entry.clear();
    if (exportNote.entry.empty()) return;
    if (exportNote.result == ExportShaderResult::Exported) {
        wrappedText(tr("Exported %s"), exportNote.file.c_str());
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
    textLines(exportNote.result == ExportShaderResult::Missing
                  ? N_("The saved slang preset's file is missing from the shader folder.")
              : exportNote.result == ExportShaderResult::NotHeld
                  ? N_("A slang preset file cannot hold this preset's path or settings.")
              : exportNote.result == ExportShaderResult::NoFolder
                  ? N_("There is no folder for the file: the save folder cannot be used or is inside the shader folder.")
                  : N_("Could not write the slang preset file."));
    ImGui::PopStyleColor();
}

// Escape or the gamepad's cancel button in a box: its Cancel (ImGui leaves a modal box open on them, and the menu's
// own back is off while one is open).
bool cancelKeyPressed() {
    if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        return false;
    }
    sfx::play(sfx::BACK);
    return true;
}

void savedShaderControls(bool canSave, const std::string& folder, const SettingsShaderPreset* selected) {
    if (opt::indexing()) return;
    static std::vector<char> name;
    static std::string originalName;
    static bool rejected, writeFailed;
    const char* popup = "##save-slang-preset";
    const int clicked = selected != nullptr
                            ? opt::actionRow({{tr("Save slang preset"), !canSave},
                                              {tr("Modify slang preset"), !canSave},
                                              {tr("Export slang preset")}})
                            : opt::actionRow({{tr("Save slang preset"), !canSave}});
    std::string entry; // the chosen one's fields, as settings.ini parts them
    if (selected != nullptr) {
        entry = std::string(selected->name) + '\t' + selected->file + '\t' + selected->params + '\t' +
                std::to_string(selected->native);
    }
    if (clicked == 2) {
        exportNote.result = exportSavedShader(folder, *selected, exportNote.file);
        exportNote.entry = entry;
    }
    bool save = clicked == 0;
    bool modify = clicked == 1;
    if (save || modify) {
        originalName = modify ? selected->name : "";
        name.assign(std::max(size_t{256}, originalName.size() + 1), '\0');
        std::copy(originalName.begin(), originalName.end(), name.begin());
        rejected = false;
        ImGui::OpenPopup(popup);
    }
    if (writeFailed) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
        textLines(N_("Could not write the slang preset to the settings file."));
        ImGui::PopStyleColor();
    }
    exportNoteLine(entry);
    nextModal();
    bool open = ImGui::BeginPopupModal(popup, nullptr,
                                      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoTitleBar);
    modalStyleEnd();
    if (!open) return;
    skin::frameWindow(true);
    bool modifying = !originalName.empty();
    textLines(modifying
                  ? N_("Update this slang preset with the picture's current settings. You can change its name. The shader folder stays unchanged.")
                  : N_("Name this slang preset. It is saved in the port's settings, leaving the shader folder unchanged."));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool submit = ImGui::InputText("##name", name.data(), name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    bool canSubmit = canSave && (!modifying || (selected != nullptr && originalName == selected->name));
    const int pick = dialogButtons({{tr("Save"), !canSubmit}, {tr("Cancel")}});
    submit = (pick == 0) || submit;
    if (pick == 1 || cancelKeyPressed()) {
        ImGui::CloseCurrentPopup();
    } else if (submit && canSubmit) {
        SaveShaderResult result = modifying ? modifyPictureShader(*selected, name.data())
                                            : savePictureShader(name.data());
        rejected = result == SaveShaderResult::Rejected;
        if (modifying && result == SaveShaderResult::Saved) exportNote.entry.clear();
        if (result == SaveShaderResult::Saved || result == SaveShaderResult::WriteFailed) {
            writeFailed = result == SaveShaderResult::WriteFailed;
            ImGui::CloseCurrentPopup();
        }
    }
    if (rejected) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
        textLines(N_("Could not save the slang preset. Enter a valid name that is not already in use."));
        ImGui::PopStyleColor();
    }
    ImGui::EndPopup();
}

void savedShaderDeleteDialog(const std::string& requested) {
    if (opt::indexing()) return;
    static std::string name;
    static DeleteShaderResult result;
    const char* popup = "##delete-slang-preset";
    if (!requested.empty()) {
        name = requested;
        result = DeleteShaderResult::Deleted;
        ImGui::OpenPopup(popup);
    }
    nextModal();
    bool open = ImGui::BeginPopupModal(popup, nullptr,
                                      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoTitleBar);
    modalStyleEnd();
    if (!open) return;
    skin::frameWindow(true);
    textLines(N_("Delete this saved slang preset? The shader folder stays unchanged."));
    ImGui::TextUnformatted(name.c_str());
    const int pick = dialogButtons({{tr("Cancel")}, {tr("Delete")}});
    if (pick == 0 || cancelKeyPressed()) {
        ImGui::CloseCurrentPopup();
    } else if (pick == 1) {
        bool deletingSelection = settingsShaderPresetSelected(name.c_str());
        result = deleteSavedShader(name.c_str());
        if (result == DeleteShaderResult::Deleted) {
            if (deletingSelection) exportNote.entry.clear();
            ImGui::CloseCurrentPopup();
        }
    }
    if (result != DeleteShaderResult::Deleted) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
        textLines(result == DeleteShaderResult::WriteFailed
                      ? N_("Could not write the slang preset to the settings file.")
                      : N_("Could not delete the saved slang preset."));
        ImGui::PopStyleColor();
    }
    ImGui::EndPopup();
}

// The line of missingEntry, until the entry leaves the list, its file is in the folder or another preset is chosen.
// The file is looked for only while the line stands.
void missingEntryLine(const std::string& folder, const std::vector<SettingsShaderPreset>& entries) {
    if (missingEntry.empty()) return;
    const bool missing = std::any_of(entries.begin(), entries.end(), [&](const SettingsShaderPreset& entry) {
        return missingEntry == entry.name && !savedShaderExists(folder, entry.file);
    });
    if (!missing) {
        missingEntry.clear();
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
    textLines(N_("The saved slang preset's file is missing from the shader folder."));
    ImGui::PopStyleColor();
}

void recommendedRow(bool available) {
    int found = 0;
    for (int r = 0; r < RECOMMENDED; r += VARIANTS) found += recommendedIndex(r) >= 0;
    struct SavedEntries {
        std::vector<SettingsShaderPreset> entries;
        ~SavedEntries() {
            for (auto& entry : entries) settingsShaderPresetFree(&entry);
        }
    } saved;
    for (unsigned i = 0;; i++) {
        SettingsShaderPreset entry{};
        int status = settingsShaderPresetGet(i, &entry);
        if (status == 0) break;
        if (status == 1) saved.entries.push_back(entry);
    }
    bool canSave = available && pictureShaderInUse();
    if ((!canSave && found == 0 && saved.entries.empty()) || !opt::row("Recommended", nullptr, opt::SIMPLE)) return;
    shaderChainEdit(0);
    const std::string folder = shaderFolder();
    const SettingsShaderPreset* selected = nullptr;
    for (const auto& entry : saved.entries) {
        if (savedShaderInUse(folder, entry)) {
            selected = &entry;
            break;
        }
    }
    int inUse = selected != nullptr ? -1 : recommendedInUse();
    skin::setRowChanged(inUse >= 0); // (the row of no setting shows Shader's)
    for (const RecommendedShader& sh : shaders) opt::offers(sh.name, sh.about);
    ImGui::BeginDisabled(!available && saved.entries.empty());
    std::string deleteName;
    const char* preview = inUse >= 0 ? recommendedLabel(inUse) : tr(NC_("shader preset", "None chosen"));
    ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGuiWindow* rowWindow = ImGui::GetCurrentWindow();
    float width = skin::valueWidth();
    if (selected != nullptr) preview = opt::reading() ? selected->name : ""; // (drawn below: a name may have "##")
    bool open = skin::beginCombo("##shader_recommended", preview);
    if (selected != nullptr && !rowWindow->SkipItems) {
        ImVec2 min(pos.x + style.FramePadding.x, pos.y + style.FramePadding.y);
        ImVec2 max(pos.x + width - ImGui::GetFrameHeight() - style.FramePadding.x,
                   pos.y + ImGui::GetFrameHeight());
        skin::pushOptionText(true);
        ImGui::RenderTextClippedEx(rowWindow->DrawList, min, max, selected->name, nullptr, nullptr, ImVec2(1, 0));
        skin::popOptionText();
    }
    if (open) {
        for (int r = 0; r < RECOMMENDED; r++) {
            int at = recommendedIndex(r);
            if (r % VARIANTS == 0) ImGui::SeparatorText(recommendedShader(r).name); // each shader's variants under it
            ImGui::PushID(r);
            ImGui::BeginDisabled(!available || at < 0);
            // (the full page of the help names them in a row: with their shader)
            const char* variant = opt::reading() ? recommendedLabel(r) : tr(variantNames[r % VARIANTS]);
            if (skin::comboItem(variant, r == inUse) && available && at >= 0) {
                choose(at, false);
                useRecommended(r);
                selected = nullptr;
            }
            if (r == inUse) ImGui::SetItemDefaultFocus(); // the list opens on the one in use
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::PushID("saved");
        // Saved names stay out of the help page's choices.
        for (int i = 0; !opt::reading() && i < (int)saved.entries.size(); ++i) {
            const auto& entry = saved.entries[i];
            bool entrySelected = selected == &entry;
            ImGui::PushID(i);
            if (skin::comboButton(tr("Delete"))) {
                deleteName = entry.name;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::BeginDisabled(!available);
            if (skin::comboItemName(entry.name, i, entrySelected) && available) {
                SavedShaderResult result = chooseSavedShader(folder, entry);
                if (result != SavedShaderResult::Missing) {
                    missingEntry.clear();
                    inUse = -1;
                    selected = result == SavedShaderResult::Loaded && savedShaderInUse(folder, entry) ? &entry : nullptr;
                } else {
                    missingEntry = entry.name;
                }
            }
            if (entrySelected) ImGui::SetItemDefaultFocus();
            ImGui::EndDisabled();
        }
        ImGui::PopID();
        skin::endCombo();
    }
    ImGui::EndDisabled();
    if (inUse >= 0 && !recommendedAsSet(inUse)) {
        if (opt::actionRow({{tr("Use its settings"), !available}}) == 0) useRecommended(inUse); // (its own line, as the preset row's buttons)
    }
    savedShaderControls(available && pictureShaderInUse(), folder, selected);
    savedShaderDeleteDialog(deleteName);
    missingEntryLine(folder, saved.entries);
    if (inUse >= 0) hint("%s", tr(recommendedShader(inUse).about));
    if (inUse >= 0 && !recommendedAsSet(inUse)) {
        hint("Its parameters or picture differ from the recommended ones: Use its settings puts them back.");
    }
    if (selected != nullptr) {
        hint("Export slang preset writes the chosen preset, as it was saved, to a .slangp file in the save folder, "
             "for another program that loads slang presets. Put the file in a folder of its own at the top of the "
             "shader collection, beside crt. The PS1's resolution is not in the file: set it in the other program.");
    }
    hint("CRT presets from crisp to blurred, each sharp, standard or soft, with Xenogears' settings: flat, no tube "
         "border, the PS1's resolution. With TV colour on (Display > TV colour) they show a set's colours too.");
}

// Shader folder, Recommended, Subfolder and Shader preset (the picture's chain).
void folderRows(bool available) {
    describe();
    readKeys();
    if (!opt::indexing() || opt::reading()) {
        // shown again (the submenu opened again, the menu reopened): the folder read again. A menu reopened on
        // this page leaves no gap, as no frame runs while it is closed: its Subfolder row stays as it was left.
        int frame = ImGui::GetFrameCount();
        bool gap = frame - lib.lastFrame > 1;
        readFolder(gap || lib.menuOpened, !gap);
        lib.menuOpened = false;
        lib.lastFrame = frame;
    }
    static char dirText[1024];
    static std::string dirSeen = "\x01"; // the setting when dirText was filled
    std::string set = folderSetting();
    if (set != dirSeen) {
        snprintf(dirText, sizeof(dirText), "%s", set.c_str());
        dirSeen = set;
    }
    // Both Shader folder and Shader (in Advanced settings) share Browse..., Use and Off's third column
    // so their input fields end at the same place; Simple omits Shader, so no third column is reserved there.
    opt::setPathCols(opt::pathCols(N_("Browse..."), {N_("Use")}, simpleSettings() ? nullptr : N_("Off")));
    if (opt::settingRow(DIR_KEY)) {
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
    if (opt::previewing()) return; // (the rows below are of no setting: the folder's presets are not gone through)
    recommendedRow(available);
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
    if (lib.groups.size() > 1 && opt::row("Subfolder", nullptr, opt::SIMPLE)) {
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
    if (opt::row("Shader preset", nullptr, opt::SIMPLE)) {
        ImGui::BeginDisabled(!available);
        int first = lib.groupStart[g], end = lib.groupStart[g + 1];
        const char* preview = cur >= first && cur < end ? lib.presets[cur].name.c_str() : tr(NC_("shader preset", "None chosen"));
        skin::setRowChanged(cur >= first && cur < end);
        if (skin::beginCombo("##shader_preset", preview, ImGuiComboFlags_HeightLarge)) {
            for (int i = first; i < end; i++) {
                ImGui::PushID(i);
                if (skin::comboItem(lib.presets[i].name.c_str(), i == cur) && i != cur) choose(i, false);
                if (i == cur) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        if (lookAvailable()) {
            static bool looked; // back from the picture: the cursor on this button again
            const int pick = opt::actionRow({{"\u2190"}, {"\u2192"}, {tr("See the picture")}});
            if (pick == 0) step(-1, g, false);
            else if (pick == 1) step(1, g, false);
            else if (pick == 2) {
                lookAtPicture();
                looked = true;
            } else if (looked) {
                ImGui::FocusItem();
                looked = false;
            }
        } else {
            const int pick = opt::actionRow({{"\u2190"}, {"\u2192"}});
            if (pick == 0) step(-1, g, false);
            else if (pick == 1) step(1, g, false);
        }
        ImGui::EndDisabled();
        if (cur >= 0) hint("Preset %d of %d in the folder.", cur + 1, (int)lib.presets.size());
        hint("← and → go to the previous and next preset in the folder, subfolder after subfolder. See the "
             "picture: the menu steps aside for the picture, where ← and → do the same and %s brings the menu "
             "back.",
             backKeysText());
        hint("While the game runs, %s goes to the next preset and %s to the previous (present_shader_next_key, "
             "present_shader_prev_key).", hotkeyLabel(keys.next).text, hotkeyLabel(keys.prev).text);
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
    SDL_LockMutex(pickLock);
    bool open = f->dialogOpen;
    bool use = false;
    if (f->pickedReady) {
        memcpy(f->path, f->picked, sizeof(f->path)); /* same size, terminated */
        f->pickedReady = false;
        use = true;
    }
    SDL_UnlockMutex(pickLock);
    const opt::PathLineResult line = opt::pathLine("##path", f->path, sizeof(f->path),
                                                   ImGuiInputTextFlags_EnterReturnsTrue, N_("Browse..."), open,
                                                   N_("Use"), offLabel, false, true);
    if (line.browse) {
        SDL_LockMutex(pickLock);
        f->dialogOpen = true;
        SDL_UnlockMutex(pickLock);
        SDL_ShowOpenFileDialog(onPick, f, window(), shaderFilters, 2, f->path[0] != '\0' ? f->path : NULL, false);
    }
    use |= line.enter || line.use;
    if (line.extra) {
        f->path[0] = '\0';
        use = true;
    }
    return use ? f->path : NULL;
}

// Which picture the picture's preset is given (xg-6hu2), kept for each preset
// (present_shader_native): the upscaled one, or the PS1's resolution. The
// options table's row (its values, its description).
void pictureRow() {
    shaderChainEdit(0);
    if (shaderChainPasses() > 0) {
        opt::specRow("present_shader_native");
    }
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
    if (!opt::settingRow(which ? "present_movie_shader_params" : "present_shader_params")) {
        return;
    }
    hint("The preset's own parameters, as its author named them. Defaults puts them all back.");
    if (which == 0) hint("Kept for each preset.");
    opt::fullWidth(); // the sliders across the page, below the row's label: their names are long
    ImGui::PushID(which ? "movieparams" : "shaderparams");
    for (int i = 0; i < n; i++) {
        const SlangParam* p = shaderChainParam(i);
        if (p == NULL || p->min >= p->max) {
            continue; /* a heading: presets use 0-range ones as labels */
        }
        ImGui::PushID(i);
        float v = p->value;
        if (paramTextAbove(*p)) textLines(paramText(*p));
        ImGui::SetNextItemWidth(-1);
        const std::string format = paramFormat(*p);
        float step = p->step > 0 ? p->step : (p->max - p->min) / 100;
        if (skin::sliderFloat("##p", &v, p->min, p->max, format.c_str(), step)) {
            shaderChainSetParam(i, paramStepped(*p, v));
        }
        ImGui::PopID();
    }
    if (opt::actionRow({{tr("Defaults")}}) == 0) {
        shaderChainResetParams();
    }
    ImGui::PopID();
}

// present_movie_shader as it is now: same, none or a preset's path.
const char* movieSetting() {
    shaderChainEdit(1);
    int mode = shaderChainMovieMode();
    return mode == 2 ? shaderChainPath() : mode == 1 ? "none" : "same";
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
        step(dir, lib.browseGroup, false); // as the Shader preset row's arrows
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
        presentNoticeWhy(N_("Not in this build"), N_("No shaders"));
        return 1;
    }
    readFolder(false);
    if (lib.presets.empty()) {
        presentNoticeWhy(lib.folder.empty() ? N_("Choose a folder in F1 > Display > Shaders")
                                            : N_("No .slangp presets in the shader folder"),
                         N_("No shaders"));
        return 1;
    }
    step(dir, -1, true);
    return 1;
}

// The shader over the picture by its name: a saved preset's, a recommended one's or its file's; Off without one.
std::string shaderInUseName() {
    shaderChainEdit(0);
    const std::string path = shaderChainPath(), folder = shaderFolder();
    if (path.empty()) return tr("Off");
    std::string saved;
    SettingsShaderPreset entry{};
    int status;
    for (unsigned i = 0; saved.empty() && (status = settingsShaderPresetGet(i, &entry)) != 0; i++) {
        if (status != 1) continue;
        if (savedShaderInUse(folder, entry)) saved = entry.name;
        settingsShaderPresetFree(&entry);
    }
    if (!saved.empty()) return saved;
    const int inUse = recommendedInUse();
    if (inUse >= 0) return recommendedLabel(inUse);
    const std::string file = path.substr(path.find_last_of("/\\") + 1);
    return file.substr(0, file.rfind('.'));
}

void shadersOpened() {
    lib.menuOpened = true;
}

// The Display section's Shaders rows: the folder, Recommended, the presets, Shader and its parameters.
void shaderPresetRows() {
    if (pickLock == NULL) {
        pickLock = SDL_CreateMutex();
    }
    bool available = shaderChainAvailable() != 0;
    folderRows(available);

    bool shaderShown = opt::settingRow("present_shader");
    if (shaderShown) {
    ImGui::PushID("shader");
    ImGui::BeginDisabled(!available);
    const char* chosen = pathRow(0, N_("Off"));
    if (chosen != NULL) {
        clearSavedSelection();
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
}

// The Display section's Movies rows: Movie shader and its parameters (options.h).
void movieShaderRows() {
    if (pickLock == NULL) {
        pickLock = SDL_CreateMutex();
    }
    bool available = shaderChainAvailable() != 0;
    // "Its own" picked in the list: the setting as that pick, or Use or Clear after it, left it (empty: not
    // picked). Any other value was set elsewhere: it ends the pick, the row shown or not.
    static std::string ownPicked;
    static const char builtin[] = "builtin:movie-smooth.slangp";
    int shown = 0;
    bool movieShown = opt::settingRow("present_movie_shader");
    if (ownPicked != movieSetting()) ownPicked.clear();
    if (movieShown) {
    ImGui::PushID("movieshader");
    ImGui::BeginDisabled(!available);
    shaderChainEdit(1);
    int mode = shaderChainMovieMode();
    bool smooth = mode == 2 && strcmp(shaderChainPath(), builtin) == 0;
    shown = !ownPicked.empty() ? 2 : smooth ? 3 : mode;
    // A drop-down, as every setting's choices are (four on one line run off a 960-wide window): the
    // options table's names of same, none and the built-in smoothing (tools/test_options_table.py
    // holds them to that order), then a preset of their own.
    const char* const* names = opt::namesOf("present_movie_shader", nullptr);
    const char* const modes[4] = {names[0], names[1], names[2], N_("Its own")};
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
        if (i < 2) {
            shaderChainSetPath(i == 0 ? "same" : "none");
        } else if (i == 3) {
            shaderChainSetPath(builtin);
        } else if (fields[1].path[0] != '\0' && strcmp(fields[1].path, builtin) != 0) {
            shaderChainSetPath(fields[1].path);
        } else {
            fields[1].path[0] = '\0';
            snprintf(fields[1].seen, sizeof(fields[1].seen), "%s", shaderChainPath()); // Smooth's name stays out of it
            fields[1].read = true;
        }
        ownPicked = i == 2 ? movieSetting() : "";
        shown = i;
    }
    if (shown == 2) {
        opt::setPathCols(opt::pathCols(N_("Browse..."), {N_("Use")}, N_("Clear")));
        const char* movie = pathRow(1, N_("Clear"));
        if (movie != NULL) {
            shaderChainEdit(1);
            shaderChainSetPath(movie[0] != '\0' ? movie : "none");
            if (!ownPicked.empty()) ownPicked = strcmp(movieSetting(), builtin) != 0 ? movieSetting() : "";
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
