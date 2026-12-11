#include "ui/menu_sounds.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>

namespace {

std::vector<sfx::Sound> requests;
unsigned requestCount;

void require(bool good, const char* message) {
    if (good) return;
    std::fprintf(stderr, "ui_menu_soundstest: %s\n", message);
    std::exit(EXIT_FAILURE);
}

struct State {
    unsigned lastNav = 1;
    unsigned playsSeen = sfx::plays();
    unsigned long quietUntil = 0;

    void frame(unsigned long number, unsigned nav, bool activated, menu::SoundDirections directions) {
        menu::requestMenuSounds(number, nav, true, activated, true, [directions] { return directions; },
                                lastNav, playsSeen, quietUntil);
    }
};

void expect(std::initializer_list<sfx::Sound> sounds, const char* message) {
    require(requests == std::vector<sfx::Sound>(sounds), message);
    requests.clear();
}

void checkExplicitSound(sfx::Sound sound, const char* message) {
    State state;
    sfx::play(sound);
    state.frame(10, 2, true, {true, false});
    require(state.lastNav == 2 && state.playsSeen == sfx::plays() && state.quietUntil == 14,
            "explicit sound should update focus, request count and quiet deadline");
    expect({sound}, message);

    state.frame(13, 3, true, {});
    expect({}, "focus and activation should remain quiet on the last quiet frame");
    require(state.quietUntil == 14, "a quiet frame should keep the original deadline");
    state.frame(14, 4, true, {});
    expect({sfx::MOVE, sfx::CHOOSE}, "focus and activation should resume in MOVE, CHOOSE order at the deadline");
}

} // namespace

namespace sfx {

void play(Sound sound) {
    requests.push_back(sound);
    ++requestCount;
}

unsigned plays() {
    return requestCount;
}

} // namespace sfx

int main() {
    State direction;
    direction.frame(10, 1, false, {true, true});
    expect({sfx::MOVE}, "a direction step alone should request exactly one MOVE");

    State activation;
    activation.frame(10, 1, true, {});
    expect({sfx::CHOOSE}, "activation alone should request exactly one CHOOSE");

    checkExplicitSound(sfx::BUZZ, "BUZZ should suppress both automatic requests");
    checkExplicitSound(sfx::BACK, "BACK should suppress both automatic requests");
    return 0;
}
