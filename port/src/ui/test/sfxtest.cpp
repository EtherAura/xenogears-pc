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

bool haveDisc;
int discReads, renders, openAttempts, resumes;
SDL_AudioStream* playback;

void require(bool good, const char* message) {
    if (good) return;
    std::fprintf(stderr, "ui_sfxtest: %s\n", message);
    std::exit(EXIT_FAILURE);
}

// Leave the recovered stream unbound so the test can read exactly what
// would have reached the device.
SDL_AudioStream* testOpen(SDL_AudioDeviceID id, const SDL_AudioSpec* spec, SDL_AudioStreamCallback, void*) {
    require(SDL_WasInit(SDL_INIT_AUDIO) && id == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "unexpected audio device");
    if (++openAttempts == 1) return nullptr;
    require(!playback, "opened another working stream");
    playback = SDL_CreateAudioStream(spec, spec);
    require(playback != nullptr, SDL_GetError());
    return playback;
}

bool testResume(SDL_AudioStream* stream) {
    require(stream && stream == playback, "resumed the wrong stream");
    ++resumes;
    return true;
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

#define SDL_OpenAudioDeviceStream testOpen
#define SDL_ResumeAudioStreamDevice testResume
#include "../sfx.cpp"
#undef SDL_OpenAudioDeviceStream
#undef SDL_ResumeAudioStreamDevice

namespace assets {

uint8_t* readDiscFile(int, int, int* size) {
    ++discReads;
    *size = haveDisc ? 1 : 0;
    return haveDisc ? static_cast<uint8_t*>(std::calloc(1, 1)) : nullptr;
}

} // namespace assets

int menuSfxRender(const uint8_t* seds, int, const uint8_t* wds, int, int effect, int16_t* out, int maxFrames) {
    require(haveDisc && seds && wds && maxFrames > 0, "renderer called without disc data or output space");
    ++renders;
    out[0] = static_cast<int16_t>(effect);
    out[1] = static_cast<int16_t>(-effect);
    return 1;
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

    require(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE), "cannot select dummy audio");
    require(SDL_InitSubSystem(SDL_INIT_AUDIO), "cannot initialize dummy audio");
    haveDisc = true;
    const int before = discReads;
    sfx::opened();
    require(discReads == before + 2 && renders == 6, "did not cache all six effects");
    for (sfx::Sound sound : sounds) expectPlay(sound);
    require(openAttempts == 1 && !playback && !resumes, "retried before F1 reopened");

    for (int opening = 0; opening < 4; ++opening) {
        sfx::opened();
        require(openAttempts == 2 && playback && resumes == 1, "expected one working stream after retry");
        for (sfx::Sound sound : sounds) {
            expectPlay(sound);
            int16_t pcm[2];
            require(SDL_GetAudioStreamData(playback, pcm, sizeof(pcm)) == sizeof(pcm), "missing menu PCM");
            require(pcm[0] == sound && pcm[1] == -sound, "wrong menu PCM");
        }
        require(discReads == before + 2 && renders == 6, "reread or rerendered cached effects");
    }
    SDL_DestroyAudioStream(playback);
    SDL_Quit();
    std::puts("ui_sfxtest: requests without disc data and cached PCM after a playback retry passed");
    return 0;
}
