#include "ui/sfx.h"

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

#include "spu/menusfx.h"
#include "ui/assets.h"

extern "C" {
#include "system/settings.h"
}

namespace {

int discReads = 0;

void require(bool good, const char* message) {
    if (good) return;
    std::fprintf(stderr, "ui_sfxtest: %s\n", message);
    std::exit(EXIT_FAILURE);
}

void expectPlay(sfx::Sound sound) {
    const unsigned before = sfx::plays();
    sfx::play(sound);
    const unsigned after = sfx::plays();
    if (after == before + 1) return;
    std::fprintf(stderr, "ui_sfxtest: play(%#x) changed the count from %u to %u, expected %u\n",
                 static_cast<unsigned>(sound), before, after, before + 1);
    std::exit(EXIT_FAILURE);
}

} // namespace

namespace assets {

uint8_t* readDiscFile(int, int, int* size) {
    ++discReads;
    *size = 0;
    return nullptr;
}

} // namespace assets

int menuSfxRender(const uint8_t*, int, const uint8_t*, int, int, int16_t*, int) {
    std::fputs("ui_sfxtest: renderer called without disc data\n", stderr);
    std::exit(EXIT_FAILURE);
}

int settingsInt(const char*, int def) {
    return def;
}

int main() {
    for (int opening = 0; opening < 2; ++opening) {
        const unsigned before = sfx::plays();
        const int readsBefore = discReads;
        sfx::opened();
        require(sfx::plays() == before, "opened() changed the request count");
        require(discReads > readsBefore, "opened() did not try to read disc data");
        require(SDL_WasInit(SDL_INIT_AUDIO) == 0, "opened() initialized SDL audio");
    }

    const sfx::Sound sounds[] = {sfx::MOVE, sfx::CHOOSE, sfx::BACK, sfx::BUZZ, sfx::OPEN, sfx::CLOSE};
    for (sfx::Sound sound : sounds) expectPlay(sound);
    expectPlay(sfx::MOVE);
    expectPlay(sfx::MOVE);
    require(SDL_WasInit(SDL_INIT_AUDIO) == 0, "play() initialized SDL audio");

    std::puts("ui_sfxtest: sound requests count without disc data");
    return 0;
}
