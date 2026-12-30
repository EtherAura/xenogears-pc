/* The game thread asks for the same key at the rewind poll and in Shortcuts. */
#include "rewind.h"

#include "battlespeed.h"
#include "pad.h"
#include "settings.h"

static int playsButton(SDL_Scancode key) {
    for (int b = 0; b < PAD_BUTTONS; b++) {
        for (int k = 0; k < PAD_KEYS; k++) {
            if (padKey(b, k) == key) return 1;
        }
    }
    return 0;
}

/* None of the configurable shortcuts defaults to R or End. Only explicit,
 * unmodified bindings take a key. Avoid parsing settings on every vblank. */
static struct {
    unsigned revision;
    int valid, r, end;
} hotkeys;

SDL_Scancode rewindKey(void) {
    if (!hotkeys.valid || hotkeys.revision != settingsRevision()) {
        static const char* const names[] = {
            "perf_overlay_key", "perf_log_key", "replacements_ab_key", "effects_compare_key",
            "present_shader_next_key", "present_shader_prev_key", "speed_key", "battle_speed_key",
            "field_speed_key", "text_second_key", "text_swap_key",
        };
        hotkeys.r = hotkeys.end = 0;
        for (size_t i = 0; i < SDL_arraysize(names); i++) {
            const char* value = settingsGet(names[i]);
            if (value == NULL) continue;
            GameControl c = gameControlParse(value, NULL, "none", 0);
            if (c.mods) continue;
            if (c.key == SDL_SCANCODE_R) hotkeys.r = 1;
            if (c.key == SDL_SCANCODE_END) hotkeys.end = 1;
        }
        hotkeys.revision = settingsRevision();
        hotkeys.valid = 1;
    }
    if (!hotkeys.r && !playsButton(SDL_SCANCODE_R)) return SDL_SCANCODE_R;
    if (!hotkeys.end && !playsButton(SDL_SCANCODE_END)) return SDL_SCANCODE_END;
    return SDL_SCANCODE_UNKNOWN;
}

int rewindKeyHeld(const bool* keys) {
    static int waitKeyRelease; /* independent of Select+L2 and rewind.c's wait while unavailable */
    static const SDL_Scancode modifiers[] = {
        SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL,
        SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, SDL_SCANCODE_LGUI, SDL_SCANCODE_RGUI,
    };
    SDL_Scancode key = rewindKey();
    if (keys == NULL || key == SDL_SCANCODE_UNKNOWN || !keys[key]) {
        waitKeyRelease = 0;
        return 0;
    }
    /* A chord cancels the whole press, even if its modifier comes up first.
     * Check each side separately: Right Shift normally plays Select. */
    for (size_t i = 0; i < SDL_arraysize(modifiers); i++) {
        if (keys[modifiers[i]] && !playsButton(modifiers[i])) {
            waitKeyRelease = 1;
            break;
        }
    }
    return !waitKeyRelease;
}
