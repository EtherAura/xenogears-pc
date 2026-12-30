// A volume slider's sample over the paused game. The menu thread owns the
// player and feeds its stream, whether or not it has opened the jukebox.
#include "volume_sample.h"

#include <map>
#include <vector>

#include "audiotap.h"
#include "disc.h"
#include "extras.h"
#include "jukebox.h"
#include "viewer.h"

extern "C" {
#include "system/hw.h"
#include "system/settings.h"
}

namespace {

constexpr int fileCap = 1 << 20; // one score, effect file or instrument bank
constexpr int ahead = XG_JB_RATE * 15 / 100; // 0.15 s, as in the jukebox

struct Player {
    std::vector<XgDisc*> discs;
    XgJbEngine* engine = nullptr;
    SDL_AudioStream* stream = nullptr;
    XgSampleState state = {};
    int percent = 0;
    bool failed[XG_SAMPLE_COUNT] = {};
    // The hit and cry share a file. Keep the bytes for the next play.
    std::map<std::pair<int, int>, std::vector<uint8_t>> files;
    int nextLba = 0, endLba = 0;
    std::vector<uint8_t> xa;
    size_t offset = 0;
    int16_t pcm[ahead * 2];

    Player();
    ~Player();
    bool start(const XgSample& sample);
    bool feedMovie();
    void step(int moved);
    void silence();
    void fail();
};

Player* player;

Player::Player() {
    discs = extras::openDriveDiscs(extras::DISCS_AS_IN_DRIVE);
    if (!discs.empty()) engine = xgJbCreate();
    if (!engine) {
        extras::logEvent("Volume sample: %s", discs.empty() ? "no disc" : "cannot open sound driver");
        return;
    }
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, XG_JB_RATE};
    stream = xgTapOpen(&spec);
    if (!stream) {
        extras::logEvent("Volume sample: cannot open audio stream: %s", SDL_GetError());
        return;
    }
    // All three banks fit together in the player's SPU. A missing bank
    // leaves just that slider quiet for this opening of the menu.
    for (const XgSample& s : xgSamples) {
        if (!s.bankFile) continue;
        auto bank = extras::readDiscFile(discs.front(), s.bankDir, s.bankFile, fileCap);
        if (bank.empty() || !xgJbLoadBank(engine, bank.data(), (int)bank.size())) {
            failed[s.kind] = true;
            extras::logEvent("Volume sample: cannot load bank %02X/%02X", s.bankDir, s.bankFile);
        }
    }
}

Player::~Player() {
    xgTapClose(stream);
    xgJbDestroy(engine);
    for (XgDisc* d : discs) xgDiscClose(d);
}

bool Player::start(const XgSample& s) {
    XgDisc* d = discs.front();
    if (s.kind == XG_SAMPLE_MOVIE) {
        if (!endLba) {
            XgEntry e = xgDiscEntry(d, xgDiscFileEntry(d, s.dir, s.file));
            // The stream counts 2336 bytes per Mode 2 sector, 150 a second.
            int sectors = s.lengthMs * 150 / 1000;
            if (e.size % 2336 || e.size / 2336 < s.sector + sectors) return false;
            nextLba = e.lba + s.sector;
            endLba = nextLba + sectors;
        }
        offset = 0;
        return true;
    }
    auto [it, first] = files.try_emplace({s.dir, s.file});
    auto& data = it->second;
    if (first) data = extras::readDiscFile(d, s.dir, s.file, fileCap);
    if (data.empty()) {
        // A shared file that could not be read gets just one log line.
        for (const XgSample& other : xgSamples) {
            if (other.dir == s.dir && other.file == s.file) failed[other.kind] = true;
        }
        return false;
    }
    if (s.effect >= 0) return xgJbEffect(engine, data.data(), (int)data.size(), s.effect);
    return xgJbPlay(engine, data.data(), (int)data.size());
}

// Read only as far as needed. Keep just file 1, channel 1 audio, looping
// the excerpt if the slider is still moving when we reach its end.
bool Player::feedMovie() {
    uint8_t raw[2352];
    int queued = xgJbCdQueued(engine);
    while (queued < 12000) {
        // Enter the player's world once for a run of sectors, as in feedMovie in the jukebox.
        size_t first = offset;
        while (queued < 12000 && (offset < xa.size() || nextLba < endLba)) {
            if (offset == xa.size()) {
                if (!xgDiscReadRaw(discs.front(), nextLba++, raw)) return false;
                if (!(raw[18] & 4) || raw[16] != 1 || raw[17] != 1) continue;
                xa.insert(xa.end(), raw, raw + sizeof raw);
            }
            queued += (xa[offset + 19] & 1) ? 2016 : 4032; // stereo or mono input frames
            offset += sizeof raw;
        }
        if (xa.empty()) return false;
        if (offset > first) xgJbXa(engine, xa.data() + first, (int)((offset - first) / sizeof raw));
        if (offset == xa.size() && nextLba == endLba) offset = 0;
    }
    return true;
}

void Player::silence() {
    SDL_ClearAudioStream(stream);
    xgJbStop(engine);
}

void Player::fail() {
    const XgSample& s = *state.playing;
    extras::logEvent("Volume sample: cannot play %02X/%02X", s.dir, s.file);
    failed[s.kind] = true;
    state = {};
    silence();
}

void Player::step(int moved) {
    if (!stream) return;
    if (moved >= 0 && failed[moved]) moved = XG_SAMPLE_END;
    // An unbound stream is a recording, drained on the extras' frame clock.
    uint64_t now = SDL_GetAudioStreamDevice(stream) ? SDL_GetTicks()
        : (uint64_t)(extras::frameNumber() * hwVSyncPeriod() * 1000);
    bool playing = state.playing != nullptr;
    XgSampleAction action = xgSampleStep(&state, now, moved);
    if (playing && action != XG_SAMPLE_CONTINUE) silence();
    if (action == XG_SAMPLE_STOP) return;
    if (action == XG_SAMPLE_START && !start(*state.playing)) {
        fail();
        return;
    }
    SDL_SetAudioStreamGain(stream, state.fade * xgSampleGain(percent, settingsInt("volume", 100)));
}

} // namespace

extern "C" void extrasVolumeSample(int kind, int percent) {
    if (kind < 0 || kind >= XG_SAMPLE_COUNT) {
        if (player && player->state.playing) player->step(XG_SAMPLE_END);
        return;
    }
    if (!player) player = new Player;
    player->percent = percent;
    player->step(kind);
}

bool extras::volumeSampleTick() {
    if (!player || !player->state.playing) return false;
    Player& p = *player;
    p.step(XG_SAMPLE_TICK);
    if (!p.state.playing) return false;
    int queued = SDL_GetAudioStreamQueued(p.stream);
    if (queued >= ahead * 4) return true;
    int n = ahead - queued / 4;
    if (queued < 0 || (p.state.playing->kind == XG_SAMPLE_MOVIE && !p.feedMovie()) ||
        xgJbRender(p.engine, p.pcm, n, 0, 0) != n || !SDL_PutAudioStreamData(p.stream, p.pcm, n * 4)) {
        p.fail();
        return false;
    }
    return true;
}

void extras::volumeSampleEnd() {
    delete player;
    player = nullptr;
}
