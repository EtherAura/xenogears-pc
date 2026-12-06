#ifndef PORT_UI_SHADER_PRESET_ACTION_H
#define PORT_UI_SHADER_PRESET_ACTION_H

#include <SDL3/SDL.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

extern "C" {
#include "gpu/shaderchain.h"
#include "system/settings.h"
}

namespace menu {

// The same file ('/' and '\' alike; on Windows any case).
inline bool samePath(const char* a, const char* b) {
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

// How many of the parameters in `list` (name=value;...) the picture's preset has
// otherwise (each as the preset clamps it); apply: set them.
inline int paramsDiffer(const char* list, bool apply) {
    int differ = 0;
    const char* next;
    for (const char* s = list; *s != '\0'; s = next) {
        const char* end = strchr(s, ';');
        if (end == nullptr) end = s + strlen(s);
        next = *end != '\0' ? end + 1 : end;
        const char* eq = (const char*)memchr(s, '=', (size_t)(end - s));
        if (eq != nullptr) {
            std::string name(s, (size_t)(eq - s));
            std::string value(eq + 1, end);
            char* tail;
            float v = strtof(value.c_str(), &tail);
            if (tail == value.c_str() || !std::isfinite(v)) continue;
            for (int i = 0; i < shaderChainParamCount(); i++) {
                const SlangParam* p = shaderChainParam(i);
                if (p == NULL || name != p->name) continue;
                float want = v < p->min ? p->min : v > p->max ? p->max : v;
                if (p->value != want) {
                    differ++;
                    if (apply) shaderChainSetParam(i, want);
                }
                break;
            }
        }
    }
    return differ;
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
    return settingsSave() ? SaveShaderResult::Saved : SaveShaderResult::WriteFailed;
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

inline bool savedShaderExists(const std::string& folder, const char* file) {
    if (folder.empty()) return false;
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
    if (error || root.empty()) return false;
    if (root.back() != '/') root += '/';
    std::string path = absolutePath(file);
    if (error || path.size() <= root.size()) return false;
#ifdef _WIN32
    if (!samePath(root.c_str(), path.substr(0, root.size()).c_str())) return false;
#else
    if (path.compare(0, root.size(), root) != 0) return false;
#endif
    SDL_PathInfo info;
    return SDL_GetPathInfo(file, &info) && info.type == SDL_PATHTYPE_FILE;
}

inline bool savedShaderInUse(const std::string& folder, const SettingsShaderPreset& preset) {
    return settingsShaderPresetSelected(preset.name) && pictureShaderInUse() &&
           samePath(preset.file, shaderChainPath()) && savedShaderExists(folder, preset.file);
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

} // namespace menu

#endif
