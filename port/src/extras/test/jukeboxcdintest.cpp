// Switch tracks while the previous movie still has audio in both SDL and the player's SPU.
#include <array>

extern "C" {
#define _Static_assert static_assert
#include "main/sound.h"
#undef _Static_assert
#include "spu/spu.h"
#include "../sandbox.h"
}

#include "../viewer.h"
#undef XG_EXTRAS_VIEWER
#define XG_EXTRAS_VIEWER(v) // No viewer registration or display.
#include "../jukebox.cpp"

static int checks, failures;
#include "test/check.h"

constexpr int sectors = 6, frames = 6615; // one full pump at 44.1 kHz
using Block = std::array<int16_t, 2 * frames>;

// Two 37.8 kHz stereo movies. The second has zero residuals and uses prediction,
// so it is silent only if the XA decoder starts with a clean history too.
int xgDiscNumber(const XgDisc*) { return 1; }
int xgDiscReadRaw(XgDisc*, int lba, uint8_t* raw) {
    if (lba < 0 || lba >= 2 * sectors) return 0;
    memset(raw, 0, CD_RAW_SECTOR);
    raw[16] = raw[17] = 1;
    raw[18] = 0x64;
    raw[19] = 1;
    memcpy(raw + 20, raw + 16, 4);
    for (int i = 0; i < 18; ++i) {
        auto* group = raw + 24 + i * 128;
        if (lba < sectors) memset(group + 16, 0x21, 112);
        else memset(group, 0x10, 16);
    }
    return 1;
}

// Empty resident banks and a score with one track and no notes.
uint8_t* xgDiscReadFile(XgDisc*, int dir, int file, int, int* size) {
    *size = 0x30;
    auto* data = (uint8_t*)calloc(1, *size);
    if (!data) return nullptr;
    if (dir == MUSIC_DIR) {
        memcpy(data, "smds", 4);
        data[8] = *size;
        data[0x14] = 1;
    } else {
        memcpy(data, "wds ", 4);
        data[0x10] = data[0x18] = *size;
        data[0x20] = file;
    }
    return data;
}

namespace extras {
void status(const char*, ...) {}
void error(const char*, ...) { EXPECT(false); }
const JukeboxTitle* jukeboxTitle(uint64_t, int) { return nullptr; }
ExportSource exportSource(XgDisc*, int, int, const char*, int, int, std::vector<int>) { return {}; }
} // namespace extras

extern "C" {
// Stand in for the sandbox and sound driver. Enable CD mixing as initSoundSystem
// does, leaving the real world's clock, XA decoding, SPU and sink in place.
struct XgSandbox {};
XgSandbox* xgSandboxCreate(const char* const*, size_t) { return new XgSandbox; }
void xgSandboxDestroy(XgSandbox* sb) { delete sb; }
void xgSandboxEnter(XgSandbox*) {}
void xgSandboxLeave(XgSandbox*) {}
void* xgSandboxCopy(const void* data, size_t size) {
    void* copy = malloc(size);
    return copy ? memcpy(copy, data, size) : nullptr;
}
s32 freeHeap(void* p) { free(p); return 0; }
extern SpuRegs portSpuRegisters;
void initSoundSystem(u16) {
    portSpuRegisters.m180_mainVolL = portSpuRegisters.m182_mainVolR = 0x3fff;
    portSpuRegisters.m1B0_cdVolL = portSpuRegisters.m1B2_cdVolR = 0x7fff;
    portSpuRegisters.m1AA_control |= 1;
    spuLatch(&portSpuRegisters);
}
void shutdownSoundSystem() {}
::Wds* pLoadedWdsLinkedList;
::Wds* loadWds(::Wds* w, s32) { return w; }
void unloadWds(::Wds*) {}
s32 waitForMusic(s32) { return 0; }
void stopAllSounds() {}
SoundInstance* createMusicInstance(void*) { return new SoundInstance{}; }
void freeSoundInstance(SoundInstance* inst) { delete inst; }
void startMusicInstance(SoundInstance* inst, s32, s32) { inst->m10_flags = 0x8000; }
void setMusicInstanceTrackMuteMask(SoundInstance*, u32) {}
s16* getMusicInstanceLoopCount(SoundInstance* inst) { return &inst->m30_minLoopCount; }

void cdGetAudioMix(uint8_t mix[4]) {
    mix[0] = mix[2] = 0x80;
    mix[1] = mix[3] = 0;
}
SDL_AudioStream* xgTapOpen(const SDL_AudioSpec* spec) { return SDL_CreateAudioStream(spec, spec); }
void spuOutputPush(const int16_t*, uint32_t) { EXPECT(false); } // never send the player to the game's output
void rumbleGameKeyOn(unsigned) {}
int cpuTimingOn;
void cpuTimeBegin(int) {}
void cpuTimeEnd(int) {}
void quitPoll(int) {}
void slowdownSafePoint() {}
}

// Start the game mid-resample, with history and a fractional position to preserve.
static void primeGame() {
    int16_t samples[128 * 2];
    for (int i = 0; i < 256; ++i) samples[i] = (int16_t)(i * 101 - 8000);
    spuCdReset();
    spuCdQueue(samples, 128, 37800);
    int32_t lr[2];
    for (int i = 0; i < 37; ++i) spuCdNext(lr);
}

static void render(Block& block) {
    feedMovie(S->player, S->movie, 12000);
    EXPECT(xgJbRender(S->player, block.data(), frames, 0, 0) == frames);
}

int main() {
    int32_t expected[64][2];
    primeGame();
    for (auto& lr : expected) spuCdNext(lr);
    primeGame();
    const uint32_t queued = spuCdQueued();
    CHECK(queued > 0 && expected[0][0] != 0 && expected[0][1] != 0);

    State state;
    S = &state;
    S->discs.push_back(nullptr);
    S->movies = {{0, 2, 0, sectors}, {0, 3, sectors, sectors}};
    Song& song = S->songs.emplace_back();
    song.at = {0, MUSIC_DIR, FIRST_SCORE};
    song.ids.push_back(0);

    Block fresh[2] = {};
    S->player = xgJbCreate();
    CHECK(S->player && playMovie(1) && S->stream);
    for (auto& block : fresh) {
        render(block);
        EXPECT(block == Block{});
    }
    EXPECT(S->movie.sector == sectors);
    xgJbDestroy(S->player);

    for (bool score : {false, true}) {
        S->player = xgJbCreate();
        CHECK(S->player && playMovie(0));
        Block pcm{};
        feedMovie(S->player, S->movie, 12000);
        CHECK(S->movie.sector == sectors && xgJbCdQueued(S->player) == sectors * 2016);
        CHECK(xgJbRender(S->player, pcm.data(), frames, 0, 0) == frames);
        CHECK(xgJbCdQueued(S->player) > 0);
        CHECK(pcm[2 * frames - 2] != 0 && pcm[2 * frames - 1] != 0);
        CHECK(SDL_PutAudioStreamData(S->stream, pcm.data(), sizeof(pcm)));

        CHECK(score ? startSong(0) : playMovie(1));
        EXPECT(SDL_GetAudioStreamQueued(S->stream) == 0);
        const char* selection = score ? "score" : "movie";
        int left = xgJbCdQueued(S->player);
        EXPECTF(left == 0, "%s inherited %d input frames", selection, left);
        for (int i = 0; i < 2; ++i) {
            render(pcm);
            EXPECTF(pcm == fresh[i], "%s block %d", selection, i + 1);
        }
        EXPECT(score ? S->movie.done() && S->musicRun : S->movie.sector == sectors);
        stop();
        xgJbDestroy(S->player);
        EXPECT(spuCdQueued() == queued);
    }
    SDL_DestroyAudioStream(S->stream);
    for (auto& lr : expected) {
        int32_t got[2];
        spuCdNext(got);
        EXPECT(got[0] == lr[0] && got[1] == lr[1]);
    }
    printf("jukeboxcdintest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
