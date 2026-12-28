#ifndef PORT_UI_SHADER_PRESET_ACTION_H
#define PORT_UI_SHADER_PRESET_ACTION_H

#include <SDL3/SDL.h>

/* The chain's settings lists and the menu compare the same file names. List
 * entries are bounded by their delimiters and need not be nul-terminated. */
static inline int presetPathChar(unsigned char c) {
#ifdef _WIN32
    return c == '\\' ? '/' : SDL_tolower(c);
#else
    return c;
#endif
}

/* Only at a component boundary. Consume all separators after the dot so
 * that .//a stays relative. Leave the root, '..' and dots in names alone. */
static inline const char* skipPresetDots(const char* p, const char* end) {
    while (end - p >= 2 && p[0] == '.' && presetPathChar(p[1]) == '/') {
        p += 2;
        while (p < end && presetPathChar(*p) == '/') p++;
    }
    return p;
}

static inline int presetPathMatches(const char* a, size_t aLen, const char* b, size_t bLen) {
    if (!aLen || !bLen) return aLen == bLen; /* "" means Off */
    const char *aEnd = a + aLen, *bEnd = b + bLen;
    int previous = '/';
    for (;;) {
        if (previous == '/') {
            a = skipPresetDots(a, aEnd);
            b = skipPresetDots(b, bEnd);
        }
        if (a == aEnd || b == bEnd) return a == aEnd && b == bEnd;
        previous = presetPathChar(*a++);
        if (previous != presetPathChar(*b++)) return 0;
    }
}

#ifdef __cplusplus

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

extern "C" {
#include "gpu/shaderchain.h"
#include "system/settings.h"
}

namespace menu {

// Portable paths accept either slash. Preset files use the host's separators.
enum class PathStyle { Portable, Native };

inline bool samePath(const char* a, const char* b, PathStyle style = PathStyle::Portable) {
    if (style == PathStyle::Native) return presetPathMatches(a, strlen(a), b, strlen(b));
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

// take(name, value, number) for each parameter in `list` (name=value;...) whose value is a number.
template <typename Take>
void eachParam(const char* list, Take take) {
    const char* next;
    for (const char* s = list; *s != '\0'; s = next) {
        const char* end = strchr(s, ';');
        if (end == nullptr) end = s + strlen(s);
        next = *end != '\0' ? end + 1 : end;
        const char* eq = (const char*)memchr(s, '=', (size_t)(end - s));
        if (eq == nullptr) continue;
        const std::string name(s, (size_t)(eq - s)), value(eq + 1, end);
        char* tail;
        const float v = strtof(value.c_str(), &tail);
        if (tail != value.c_str() && std::isfinite(v)) take(name, value, v);
    }
}

// The value a parameter gets for v: v, or the end of its range that v is beyond.
inline float paramInRange(const SlangParam& p, float v) {
    return v < p.min ? p.min : v > p.max ? p.max : v;
}

// How many of the parameters in `list` (name=value;...) the picture's preset has
// otherwise (each as the preset clamps it); apply: set them.
inline int paramsDiffer(const char* list, bool apply) {
    int differ = 0;
    eachParam(list, [&](const std::string& name, const std::string&, float v) {
        for (int i = 0; i < shaderChainParamCount(); i++) {
            const SlangParam* p = shaderChainParam(i);
            if (p == NULL || name != p->name) continue;
            float want = paramInRange(*p, v);
            if (p->value != want) {
                differ++;
                if (apply) shaderChainSetParam(i, want);
            }
            break;
        }
    });
    return differ;
}

// A parameter's text: the preset's description, or its name without one.
inline const char* paramText(const SlangParam& p) {
    return p.desc[0] != '\0' ? p.desc : p.name;
}

// Whether the text goes above the slider: ImGui prints a slider's text and value into 64 bytes.
inline bool paramTextAbove(const SlangParam& p) {
    return strlen(paramText(p)) > 48;
}

// The printf format of a parameter's slider: its text (unless that goes above), then its value
// with the digits its range and step need.
inline std::string paramFormat(const SlangParam& p) {
    int digits = 3;
    if (p.step > 0) {
        int whole = 1, decimals = 0;
        for (double top = std::fmax(std::fabs(p.min), std::fabs(p.max)); top >= 10 && whole < 7; top /= 10) whole++;
        // A float step is a little off its decimal: 0.05f is 0.0500000007.
        for (double step = p.step; std::fabs(step - std::round(step)) > step * 1e-6 && decimals < 7; step *= 10) {
            decimals++;
        }
        digits = std::clamp(whole + decimals, 3, 7);
    }
    std::string format;
    if (!paramTextAbove(p)) {
        for (const char* s = paramText(p); *s != '\0'; s++) format.append(*s == '%' ? 2 : 1, *s);
        format += ": ";
    }
    return format + "%." + std::to_string(digits) + "g";
}

// The value to set for a slider moved to v: the parameter's nearest step, or its maximum where that is
// nearer (a range need not be a whole number of steps).
inline float paramStepped(const SlangParam& p, float v) {
    if (!(p.step > 0)) return v;
    const double steps = std::round(((double)v - p.min) / p.step);
    if (steps <= 0) return p.min;
    double stepped = p.min + steps * p.step;
    // A float step is a little off its decimal, and so is a sum of them: back to the decimal a file gives.
    if (p.step >= 0.00001f) stepped = std::round(stepped * 1e6) / 1e6;
    if (stepped > p.max || std::fabs(p.max - (double)v) < std::fabs(stepped - v)) return p.max;
    return (float)(stepped + 0.0); // + 0.0: never -0
}

enum class SavedShaderResult { Missing, LoadFailed, Loaded };

enum class SaveShaderResult { NoPicture, Rejected, WriteFailed, Saved };

enum class DeleteShaderResult { Rejected, WriteFailed, Deleted };

inline DeleteShaderResult deleteSavedShader(const char* name) {
    int result = settingsShaderPresetDeleteAndSave(name);
    if (result < 0) return DeleteShaderResult::WriteFailed;
    return result ? DeleteShaderResult::Deleted : DeleteShaderResult::Rejected;
}

inline bool pictureShaderInUse() {
    shaderChainEdit(0);
    return shaderChainPath()[0] != '\0' && shaderChainPasses() > 0;
}

inline const char* pictureShaderOverrides() {
    const char* params = settingsGet("present_shader_params");
    return params ? params : "";
}

inline SaveShaderResult savePictureShader(const char* name) {
    if (!pictureShaderInUse()) return SaveShaderResult::NoPicture;
    if (!settingsShaderPresetAdd(name, shaderChainPath(), pictureShaderOverrides(), shaderChainNative())) {
        return SaveShaderResult::Rejected;
    }
    if (settingsSave()) return SaveShaderResult::Saved;

    // Take the new row back so the list is as it was and the same name can be saved again.
    settingsShaderPresetDelete(name);
    return SaveShaderResult::WriteFailed;
}

inline SaveShaderResult modifyPictureShader(const SettingsShaderPreset& original, const char* name) {
    if (!pictureShaderInUse()) return SaveShaderResult::NoPicture;
    if (!settingsShaderPresetUpdate(original.name, name, shaderChainPath(), pictureShaderOverrides(),
                                    shaderChainNative())) {
        return SaveShaderResult::Rejected;
    }
    bool renameSelection = settingsShaderPresetSelected(original.name) && strcmp(original.name, name) != 0;
    if (renameSelection) settingsShaderPresetSelect(name);
    if (settingsSave()) return SaveShaderResult::Saved;

    // Restore the row in memory so a failed rename can be retried under its original name.
    settingsShaderPresetUpdate(name, original.name, original.file, original.params, original.native);
    if (renameSelection) settingsShaderPresetSelect(original.name);
    return SaveShaderResult::WriteFailed;
}

// The file's path from the folder it is in, with '/' on every system; "" when it is not in it.
inline std::string pathInFolder(const std::string& folder, const char* file) {
    if (folder.empty()) return "";
    namespace fs = std::filesystem;
    std::error_code error;
    auto absolutePath = [&](const char* utf8) {
#ifdef __cpp_char8_t
        fs::path input(reinterpret_cast<const char8_t*>(utf8));
#else
        fs::path input = fs::u8path(utf8);
#endif
        auto path = fs::absolute(input, error).lexically_normal().generic_u8string();
        return std::string(path.begin(), path.end());
    };
    std::string root = absolutePath(folder.c_str());
    if (error || root.empty()) return "";
    if (root.back() != '/') root += '/';
    std::string path = absolutePath(file);
    if (error || path.size() <= root.size()) return "";
#ifdef _WIN32
    if (!samePath(root.c_str(), path.substr(0, root.size()).c_str())) return "";
#else
    if (path.compare(0, root.size(), root) != 0) return "";
#endif
    return path.substr(root.size());
}

inline bool savedShaderExists(const std::string& folder, const char* file) {
    if (pathInFolder(folder, file).empty()) return false;
    SDL_PathInfo info;
    return SDL_GetPathInfo(file, &info) && info.type == SDL_PATHTYPE_FILE;
}

inline bool savedShaderInUse(const std::string& folder, const SettingsShaderPreset& preset) {
    return settingsShaderPresetSelected(preset.name) && pictureShaderInUse() &&
           samePath(preset.file, shaderChainPath(), PathStyle::Native) && savedShaderExists(folder, preset.file);
}

inline SavedShaderResult chooseSavedShader(const std::string& folder, const SettingsShaderPreset& preset) {
    // Check membership without changing the exact identifier passed to the picture loader.
    if (!savedShaderExists(folder, preset.file)) return SavedShaderResult::Missing;
    settingsShaderPresetSelect(nullptr);
    shaderChainEdit(0);
    if (!shaderChainSetPath(preset.file)) return SavedShaderResult::LoadFailed;
    shaderChainResetParams();
    paramsDiffer(preset.params, true);
    shaderChainSetNative(preset.native);
    settingsShaderPresetSelect(preset.name);
    return SavedShaderResult::Loaded;
}

// ---- a saved preset as a .slangp file for another program -----------------------------------
// The file is for a folder of its own at the top of the shader collection, as the port's own are
// (tools/shader_presets.py): its paths start with ../

// Missing: the original is not in the shader folder. NotHeld: the format has no way to write its path or a
// parameter. NoFolder: no save folder, or one inside the shader folder, where the port writes nothing.
enum class ExportShaderResult { Missing, NotHeld, NoFolder, WriteFailed, Exported };

// Where the files go, with the separator at its end ("": no save folder).
inline std::string shaderExportFolder() {
    char* saves = userFolder();
    std::string folder = saves != nullptr ? saves : "";
    SDL_free(saves);
    if (!folder.empty()) folder += std::string("slang-presets") + folder.back();
    return folder;
}

// The file's text, from the original's path in the shader folder, that file and the entry's parameters; "": NotHeld.
// It has every parameter of the original, with the value the picture gets when the entry is chosen. An original that
// does not load has values nobody knows here: then the entry's own parameters only, as they were saved.
// tools/mister_filters.py --preset reads this form, and its test writes it: change them together.
inline std::string exportedShaderText(const std::string& original, const char* file, const char* params) {
    // Text in quotes ends at the next quote or line, and a path's '\' separates names as '/' does.
    if (original.find_first_of("\"\\\r\n") != std::string::npos || strpbrk(params, "\"\r\n") != nullptr) return "";
    const auto endsIn = [&](const char* type) {
        const size_t n = strlen(type);
        return original.size() >= n && SDL_strcasecmp(original.c_str() + original.size() - n, type) == 0;
    };
    std::string text;
    if (endsIn(".slangp")) {
        text = "#reference \"../" + original + "\"\n";
    } else if (endsIn(".slang")) {
        // As the port runs a shader by itself: one pass, all of its settings unset. The port does not smooth the
        // picture for such a pass; another program may, so the file says it.
        text = "shaders = \"1\"\nshader0 = \"../" + original + "\"\nfilter_linear0 = \"false\"\n";
    } else {
        return "";
    }
    const auto line = [](const std::string& name, const std::string& value) { return name + " = \"" + value + "\"\n"; };
    const auto preset = std::make_unique<SlangPreset>(); // (too big for the stack)
    const bool loaded = slangLoad(preset.get(), file);
    slangFree(preset.get()); // (the shaders' sources: the parameters stay)
    bool held = true;
    std::string saved;
    // Not slangApplyParams: it takes an item that is no number for 0, and choosing the entry passes over it.
    eachParam(params, [&](const std::string& name, const std::string& value, float v) {
        if (name.empty()) return;
        held = held && name[0] != '#'; // (its line would be a comment)
        saved += line(name, value);
        for (int i = 0; i < preset->params; i++) {
            SlangParam& p = preset->param[i];
            if (name != p.name) continue;
            p.value = paramInRange(p, v);
            break;
        }
    });
    if (!held) return "";
    if (!loaded) return text + saved;
    for (int i = 0; i < preset->params; i++) {
        const SlangParam& p = preset->param[i];
        // One the format cannot hold needs no line: it has the original's own value here, and the file names that.
        if (p.name[0] == '#' || strpbrk(p.name, "\"=") != nullptr || !std::isfinite(p.value)) continue;
        char value[SLANG_VALUE_TEXT];
        slangValueText(p.value, value, sizeof value);
        text += line(p.name, value);
    }
    return text;
}

// A name the player typed as a file name without its type, for Windows, Linux and Android alike: characters
// one of them refuses are '_', and no dot or space is at either end.
inline std::string safeFileName(const std::string& name) {
    constexpr size_t LONGEST = 120; // bytes: room for exportedShaderFile's mark and types on every system
    std::string safe;
    const char* next = name.c_str();
    while (const Uint32 c = SDL_StepUTF8(&next, nullptr)) { // (U+FFFD for a byte that is not UTF-8)
        if (safe.empty() && (c == ' ' || c == '.')) continue;
        char text[4];
        size_t size = (size_t)(SDL_UCS4ToUTF8(c, text) - text);
        if (c < 0x20 || (c >= 0x7F && c < 0xA0) || (c < 0x7F && strchr("<>:\"/\\|?*", (int)c) != nullptr)) {
            text[0] = '_';
            size = 1;
        }
        if (safe.size() + size > LONGEST) break;
        safe.append(text, size);
    }
    while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) safe.pop_back();
    if (safe.empty()) return "preset";

    // Windows takes these for devices, whatever follows a dot.
    std::string base = safe.substr(0, safe.find('.'));
    while (!base.empty() && base.back() == ' ') base.pop_back();
    bool device = false;
    for (const char* reserved : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}) {
        device |= SDL_strcasecmp(base.c_str(), reserved) == 0;
    }
    for (const char* port : {"COM", "LPT"}) {
        for (const char* digit : {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "\xC2\xB9", "\xC2\xB2", "\xC2\xB3"}) {
            device |= SDL_strcasecmp(base.c_str(), (std::string(port) + digit).c_str()) == 0;
        }
    }
    return device ? "_" + safe : safe;
}

// The entry's file in the export folder: its name where that is a safe file name as it stands. Any other gets a
// mark made from the whole name, so that two entries never share a file and each finds its own again.
inline std::string exportedShaderFile(const std::string& exports, const std::string& name) {
    const std::string safe = safeFileName(name);
    char mark[16];
    SDL_snprintf(mark, sizeof mark, "-%08x", (unsigned)SDL_crc32(0, name.data(), name.size()));
    const size_t n = strlen(mark);
    const bool likeMarked = safe.size() > n && safe[safe.size() - n] == '-' &&
                            safe.find_first_not_of("0123456789abcdefABCDEF", safe.size() - n + 1) == std::string::npos;
    const std::string marked = safe + mark + ".slangp", plain = safe + ".slangp";
    if (safe != name || likeMarked) return marked;

    // Names that differ in case only are one file on Windows and Android: the later one gets the mark.
    struct Search {
        const char* name;
        bool taken;
    } search{plain.c_str(), false};
    SDL_EnumerateDirectory(
        exports.c_str(),
        [](void* user, const char*, const char* file) {
            Search* s = (Search*)user;
            s->taken = SDL_strcasecmp(file, s->name) == 0 && strcmp(file, s->name) != 0;
            return s->taken ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
        },
        &search);
    return search.taken ? marked : plain;
}

// Write the entry as it was saved, over its own earlier file; file: where it is ("" unless Exported).
inline ExportShaderResult exportSavedShader(const std::string& folder, const SettingsShaderPreset& preset,
                                            std::string& file) {
    file.clear();
    if (!savedShaderExists(folder, preset.file)) return ExportShaderResult::Missing;
    const std::string text = exportedShaderText(pathInFolder(folder, preset.file), preset.file, preset.params);
    if (text.empty()) return ExportShaderResult::NotHeld;
    const std::string exports = shaderExportFolder();
    if (exports.empty()) return ExportShaderResult::NoFolder;
    const std::string path = exports + exportedShaderFile(exports, preset.name), temp = path + ".tmp";
    if (!pathInFolder(folder, path.c_str()).empty()) return ExportShaderResult::NoFolder;
    // Replaced in one step: a write that fails leaves the earlier file.
    if (!SDL_CreateDirectory(exports.c_str()) || !SDL_SaveFile(temp.c_str(), text.data(), text.size()) ||
        !SDL_RenamePath(temp.c_str(), path.c_str())) {
        SDL_RemovePath(temp.c_str());
        return ExportShaderResult::WriteFailed;
    }
    file = path;
    return ExportShaderResult::Exported;
}

} // namespace menu

#endif // __cplusplus
#endif
