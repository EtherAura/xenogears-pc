// What "All effects" sets, in F1 and for one photo (photo_look.cpp).
#pragma once

#include <algorithm>
#include <cstring>

inline constexpr const char* allEffects[] = {
    "depth_of_field", "tilt_shift",    "lighting",     "glow",         "lamp_halos", "shadows",     "lamp_shadows",
    "cloud_shadows",  "leaf_shadows",  "light_shafts", "sun_glare",    "fog",        "color_grade", "vignette",
    "contrast_keep",  "bokeh",         "metal_sheen",  "water_glints", "particles"};

// Medium restores the mix shared by the four Enhanced presets. The other
// looks take one step either side of it, within each effect's own range.
inline int allEffectsSets(const char* key, int level) {
    if (level == 0) return 0;
    int medium = 2;
    if (!std::strcmp(key, "depth_of_field") || !std::strcmp(key, "tilt_shift")) medium = 3;
    else if (!std::strcmp(key, "particles")) medium = 1;
    else if (!std::strcmp(key, "metal_sheen")) medium = 0;
    return std::clamp(medium + (level - 2), 0, 3);
}

// Both Medium and Strong use Strong depth of field. Match the whole mix.
template <class Of> int allEffectsLevel(Of of) {
    for (int level = 0; level <= 3; level++) {
        bool matches = true;
        for (const char* key : allEffects) {
            if (of(key) == allEffectsSets(key, level)) continue;
            matches = false;
            break;
        }
        if (matches) return level;
    }
    return -1;
}
