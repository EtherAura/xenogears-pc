// What "All effects" sets, in F1 and for one photo (photo_look.cpp).
#pragma once

#include <cstring>

inline constexpr const char* allEffects[] = {
    "depth_of_field", "tilt_shift",    "lighting",     "glow",         "lamp_halos", "shadows",     "lamp_shadows",
    "cloud_shadows",  "leaf_shadows",  "light_shafts", "sun_glare",    "fog",        "color_grade", "vignette",
    "contrast_keep",  "bokeh",         "metal_sheen",  "water_glints", "particles"};

// The vignette is a step lighter than the others at Medium and Strong.
inline int allEffectsSets(const char* key, int level) {
    return level > 1 && !std::strcmp(key, "vignette") ? level - 1 : level;
}

// The level they stand at together, or -1. `of` gives the level of one.
template <class Of> int allEffectsLevel(Of of) {
    const int level = of(allEffects[0]);
    for (const char* key : allEffects)
        if (of(key) != allEffectsSets(key, level)) return -1;
    return level;
}
