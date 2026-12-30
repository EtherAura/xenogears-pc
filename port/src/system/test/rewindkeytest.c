/* Rewind's keyboard poll and the key reported to Shortcuts, with no devices or disc. */
#include "system/pad.h"
#include "system/rewind.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static SDL_Scancode bindings[PAD_BUTTONS][PAD_KEYS];
static bool keys[SDL_SCANCODE_COUNT];

SDL_Scancode padKey(int button, int slot) {
    return bindings[button][slot];
}

static int held(void) {
    return rewindKeyHeld(keys);
}

int main(void) {
    CHECK(!testSetEnv("XG_SETTINGS", "none"));
    enum { CROSS = 4, SELECT = 13 };
    bindings[SELECT][1] = SDL_SCANCODE_RSHIFT;
    CHECK(rewindKey() == SDL_SCANCODE_R);
    CHECK(!held());
    keys[SDL_SCANCODE_R] = true;
    CHECK(held());
    keys[SDL_SCANCODE_RSHIFT] = true;
    CHECK(held());
    keys[SDL_SCANCODE_LSHIFT] = true; /* only the bound side is exempt */
    CHECK(!held());
    keys[SDL_SCANCODE_LSHIFT] = keys[SDL_SCANCODE_RSHIFT] = false;
    CHECK(!held()); /* adding a modifier ended this hold */
    keys[SDL_SCANCODE_R] = false;
    CHECK(!held());

    bindings[CROSS][1] = SDL_SCANCODE_R;
    CHECK(rewindKey() == SDL_SCANCODE_END);
    keys[SDL_SCANCODE_F10] = true;
    CHECK(!held());
    keys[SDL_SCANCODE_LSHIFT] = true;
    CHECK(!held());
    keys[SDL_SCANCODE_LSHIFT] = keys[SDL_SCANCODE_F10] = false;
    keys[SDL_SCANCODE_R] = true;
    CHECK(!held());
    keys[SDL_SCANCODE_R] = false;
    keys[SDL_SCANCODE_END] = true;
    CHECK(held());
    keys[SDL_SCANCODE_END] = false;
    CHECK(!held());

    bindings[CROSS][0] = SDL_SCANCODE_END;
    CHECK(rewindKey() == SDL_SCANCODE_UNKNOWN);
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++) {
        keys[i] = true;
        CHECK(!held());
        keys[i] = false;
    }
    bindings[CROSS][0] = SDL_SCANCODE_UNKNOWN;

    const char* const shortcuts[] = {
        "perf_overlay_key", "perf_log_key", "replacements_ab_key", "effects_compare_key",
        "present_shader_next_key", "present_shader_prev_key", "speed_key", "battle_speed_key",
        "field_speed_key", "text_second_key", "text_swap_key",
    };
    for (size_t i = 0; i < SDL_arraysize(shortcuts); i++) {
        settingsSet(shortcuts[i], "End");
        CHECK(rewindKey() == SDL_SCANCODE_UNKNOWN);
        keys[SDL_SCANCODE_END] = true;
        CHECK(!held());
        keys[SDL_SCANCODE_END] = false;
        settingsSet(shortcuts[i], "none");
        CHECK(rewindKey() == SDL_SCANCODE_END);
    }
    settingsSet("perf_log_key", "Shift+End");
    CHECK(rewindKey() == SDL_SCANCODE_END);
    /* The event stream saw Shift+End, but the first device poll sees only End. */
    const bool chord[SDL_SCANCODE_COUNT] = {[SDL_SCANCODE_LSHIFT] = true, [SDL_SCANCODE_END] = true};
    CHECK(!rewindKeyHeld(chord));
    keys[SDL_SCANCODE_END] = true;
    CHECK(!held());
    keys[SDL_SCANCODE_END] = false;
    CHECK(!held());
    keys[SDL_SCANCODE_END] = true;
    CHECK(held());
    keys[SDL_SCANCODE_END] = false;
    CHECK(!held());

    bindings[CROSS][1] = bindings[SELECT][1] = SDL_SCANCODE_UNKNOWN;
    settingsSet("perf_overlay_key", "R");
    CHECK(rewindKey() == SDL_SCANCODE_END);
    settingsSet("perf_overlay_key", "Control+R");
    CHECK(rewindKey() == SDL_SCANCODE_R);
    const SDL_Scancode modifiers[] = {
        SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL,
        SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, SDL_SCANCODE_LGUI, SDL_SCANCODE_RGUI,
    };
    for (size_t i = 0; i < SDL_arraysize(modifiers); i++) {
        keys[modifiers[i]] = keys[SDL_SCANCODE_R] = true;
        CHECK(!held());
        keys[modifiers[i]] = false;
        CHECK(!held());
        keys[SDL_SCANCODE_R] = false;
        CHECK(!held());
        keys[SDL_SCANCODE_R] = true;
        CHECK(held());
        keys[SDL_SCANCODE_R] = false;
        CHECK(!held());
    }
    printf("rewindkeytest: %d checks passed\n", checks);
    return 0;
}
