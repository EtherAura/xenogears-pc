// Drive the three Extras players with synthetic stereo samples and no device.
extern "C" {
#define _Static_assert static_assert
#include "main/sound.h"
#undef _Static_assert
#include "psyq/libspu.h"
#include "cd/regional.h"
#include "mdec/mdec.h"
#include "system/world.h"
#include "../gallery.h"
#include "../preview.h"
#include "../sandbox.h"
}

#include "../viewer.h"
#undef XG_EXTRAS_VIEWER
#define XG_EXTRAS_VIEWER(v) // Keep the player and pump, drop the UI.
#include "../jukebox.cpp"

static int checks, failures;
static const char* player;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", player)
#include "test/check.h"

static int failFirst, opens;
static SDL_AudioStream* output;

SDL_AudioStream* xgTapOpen(const SDL_AudioSpec* spec) {
    if (++opens <= failFirst) {
        SDL_SetError("test device unavailable");
        return nullptr;
    }
    EXPECT(!output);
    if (!output) output = SDL_CreateAudioStream(spec, spec);
    EXPECTF(output, "%s", SDL_GetError());
    return output;
}

static void beginCase(const char* name) {
    player = name;
    opens = 0;
    output = nullptr;
}

static void expectOpen(int request) {
    EXPECTF(opens == std::min(request, failFirst + 1), "request %d, %d opens", request, opens);
    EXPECT((output != nullptr) == (request > failFirst));
}

static void expectPcm(int request, int frames, int sample) {
    expectOpen(request);
    if (!output) return;
    std::vector<int16_t> pcm(2 * frames);
    int bytes = frames * 4;
    EXPECT(SDL_GetAudioStreamQueued(output) == bytes);
    EXPECT(SDL_GetAudioStreamData(output, pcm.data(), bytes) == bytes);
    for (int i = 0; i < frames; ++i) {
        if (pcm[2 * i] != sample || pcm[2 * i + 1] != -sample) {
            EXPECTF(false, "request %d frame %d: got %d,%d, expected %d,%d",
                    request, i, pcm[2 * i], pcm[2 * i + 1], sample, -sample);
            break;
        }
    }
    EXPECT(SDL_GetAudioStreamQueued(output) == 0);
}

static constexpr int chunks = 16;

static void previews() {
    beginCase("preview");
    for (int i = 1; i <= 3; ++i) {
        const int16_t pcm[] = {(int16_t)i, (int16_t)-i};
        if (i == 3) {
            xgPreviewStop(); // battle preview starts with Queue
            xgPreviewQueue(pcm, 1);
        } else {
            xgPreviewPlay(pcm, 1);
        }
        expectOpen(i);
        for (int n = 1; n < chunks; ++n) xgPreviewQueue(pcm, 1);
        expectPcm(i, chunks, i);
    }
    if (output) SDL_DestroyAudioStream(output);
}

// Stand in for the movie's sandbox and STR player. Each half blank delivers
// one stereo frame to the real sink installed by xgMovieRun.
extern "C" {
struct XgSandbox {};
struct HwWorld {};
struct CdWorld {};
struct MdecWorld {};
XgSandbox* xgSandboxCreate(const char* const*, size_t) { return new XgSandbox; }
void xgSandboxDestroy(XgSandbox* sb) { delete sb; }
void xgSandboxEnter(XgSandbox*) {}
void xgSandboxLeave(XgSandbox*) {}
void* xgSandboxCopy(const void*, size_t) { return nullptr; }
HwWorld* hwWorldCreate() { return new HwWorld; }
void hwWorldDestroy(HwWorld* w) { delete w; }
void hwWorldEnter(HwWorld*) {}
void hwWorldLeave(HwWorld*) {}
CdWorld* cdWorldCreate(const char*) { return new CdWorld; }
void cdWorldDestroy(CdWorld* w) { delete w; }
void cdWorldSwap(CdWorld*) {}
void cdWorldSpuInput() {}
MdecWorld* mdecWorldCreate() { return new MdecWorld; }
void mdecWorldDestroy(MdecWorld* w) { delete w; }
void mdecWorldSwap(MdecWorld*) {}
const char* xgDiscPath(const XgDisc*) { return "synthetic"; }
uint8_t* xgDiscReadTable(const XgDisc*) { return (uint8_t*)calloc(16, 2048); }
uint8_t* xgDiscReadSectors(XgDisc*, int, int n) { return (uint8_t*)calloc(n, 2048); }
u8* fatFileTableBuffer;
u16* fatDirectoryTableBuffer;
sptr cdromFnd;
SpuVolumes g_spuVolumes;
void interpolateAudioParam(AudioParam*) {}
void SpuSetCommonAttr(SpuCommonAttr*) {}
const char* regionalCaptionWith(int, int) { return nullptr; }
int regionalMovieIdentity(int*) { return 0; }
s32 setCurrentDirectory(s32, s32) { return 0; }
s8 strPlayerState;
s32 initStrPlayer(u16, u16, u16, u16, u16, u16, u16) { return 0; }
void freeStrPlayer() {}
void updateStrPlayer() {}
static int16_t moviePcm[2];
void startStrPlayback(s32 file, s32, u16, u16, u16, s32, u16, u16, u16, u16, u16, u16, void (*)(u16, u16, u16)) {
    moviePcm[0] = file - 2;
    moviePcm[1] = -moviePcm[0];
}
static HwWorldSink movieSink;
static void* movieUser;
void hwWorldSetSink(HwWorldSink sink, void* user) { movieSink = sink; movieUser = user; }
void hwWorldRun(double) { movieSink(movieUser, moviePcm, 1); }
}

static void movies() {
    beginCase("Gallery");
    char why[128] = {};
    XgMovie* m = xgMovieCreate(nullptr, why, sizeof(why));
    EXPECTF(m, "%s", why);
    if (!m) return;
    for (int i = 1; i <= 3; ++i) {
        xgMovieAudioStop();
        EXPECT(xgMovieStart(m, i, 0, 1, 100, 320, 224));
        xgMovieRun(m, 1, 0); // a silent step does not need a device
        EXPECT(opens == std::min(i - 1, failFirst + 1));
        xgMovieRecord(m, 1);
        xgMovieRun(m, 1, 1);
        expectOpen(i);
        if (!output) xgMovieAudioStop(); // pause and resume the same movie
        for (int n = 1; n < chunks; ++n) xgMovieRun(m, 1, 1);
        expectPcm(i, chunks * 2, i);
        int frames;
        const int16_t* recording = xgMovieRecorded(m, &frames);
        EXPECT(frames == chunks * 2 && recording[0] == i && recording[1] == -i);
    }
    xgMovieDestroy(m);
    if (output) SDL_DestroyAudioStream(output);
}

// A one-byte score, effect or movie identifies its sound. Effects mix over
// any score still in the engine, even one that has yet to render a sample.
namespace extras {
void status(const char*, ...) {}
void error(const char*, ...) { EXPECT(false); }
const JukeboxTitle* jukeboxTitle(uint64_t, int) { return nullptr; }
ExportSource exportSource(XgDisc*, int, int, const char*, int, int, std::vector<int>) { return {}; }
} // namespace extras

int settingsInt(const char*, int def) { return def; }
const char* settingsGet(const char*) { return nullptr; }
int xgDiscNumber(const XgDisc*) { return 1; }
uint8_t* xgDiscReadFile(XgDisc*, int, int file, int, int* size) {
    auto* data = (uint8_t*)malloc(1);
    *size = 1;
    if (data) *data = file;
    return data;
}
int xgDiscReadRaw(XgDisc*, int lba, uint8_t* raw) {
    memset(raw, 0, CD_RAW_SECTOR);
    raw[16] = raw[17] = 1;
    raw[18] = 4;
    raw[24] = lba;
    return 1;
}
struct XgJbEngine { int sample; };
int xgJbLoadBank(XgJbEngine*, const uint8_t*, int) { return 1; }
int xgJbHasBank(XgJbEngine*, int, uint32_t, uint32_t) { return 1; }
int xgJbEffectBanks(const uint8_t*, int, int, int*, int) { return 0; }
void xgJbStop(XgJbEngine* e) { e->sample = 0; }
void xgJbStopVoices(XgJbEngine* e) { e->sample = 0; }
void xgJbMute(XgJbEngine*, uint32_t) {}
void xgJbFade(XgJbEngine*, double) {}
int xgJbCdQueued(XgJbEngine*) { return 0; }
void xgJbXa(XgJbEngine* e, const uint8_t* raw, int) { e->sample = raw[24]; }
int xgJbPlay(XgJbEngine* e, const uint8_t* data, int) { e->sample = *data; return 1; }
int xgJbEffect(XgJbEngine* e, const uint8_t* data, int, int) { e->sample += *data; return 1; }
void xgJbStatus(XgJbEngine* e, XgJbStatus* st) { st->music = e->sample != 0; }
int xgJbRender(XgJbEngine* e, int16_t* out, int frames, int, int) {
    for (int i = 0; i < frames; ++i) {
        out[2 * i] = e->sample;
        out[2 * i + 1] = -e->sample;
    }
    return frames;
}

static void jukebox(const char* name, bool (*second)(), int mixed = 2) {
    beginCase(name);
    XgJbEngine engine{};
    State state;
    S = &state;
    S->player = &engine;
    S->volume = 100;
    S->discs.push_back(nullptr);
    S->movies.push_back({0, 2, 2, 1});
    EffectBank& bank = S->effectBanks.emplace_back();
    bank.at = {0, 4, 2};
    bank.count = 1;
    for (int i = 1; i <= 3; ++i) {
        Song& song = S->songs.emplace_back();
        song.at = {0, MUSIC_DIR, i};
        song.ids.push_back(i);
    }
    for (int i = 1; i <= 3; ++i) {
        EXPECT(i == 2 ? second() : playSong(i - 1));
        expectOpen(i);
        for (int n = 0; n < chunks; ++n) pump();
        expectPcm(i, (int)(QUEUE_AHEAD * XG_JB_RATE), i == 2 && !failFirst ? mixed : i);
    }
    if (output) SDL_DestroyAudioStream(output);
    S = nullptr;
}

int main(int argc, char** argv) {
    player = "setup";
    CHECK(argc == 2);
    failFirst = atoi(argv[1]);
    previews();
    movies();
    jukebox("Jukebox score", [] { return playSong(1); });
    jukebox("Jukebox movie", [] { return playMovie(0); });
    jukebox("Jukebox effect", [] { return playEffect(0, 0); }, 3);
    printf("audio retries: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
