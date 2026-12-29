/* Exercise the host queue through a real SDL conversion stream and exercise
 * stream reuse and shutdown on SDL's silent dummy device. */
#define _POSIX_C_SOURCE 200809L
#include <SDL3/SDL.h>
static int devicePaused, resumes;
static int inPhoto;
int photoActive(void) { return inPhoto; }
static float playbackRatio;
static SDL_Semaphore* underrunReady;
static Uint64 fakeTicks;
static int openAttempts;
static SDL_AudioStream* testOpen(SDL_AudioDeviceID id, const SDL_AudioSpec* spec,
                                 SDL_AudioStreamCallback callback, void* user) {
    if (++openAttempts == 1) {
        SDL_SetError("playback device temporarily unavailable");
        return NULL;
    }
    return SDL_OpenAudioDeviceStream(id, spec, callback, user);
}
/* One logical device whose hardware can change under the live stream. */
static int blockFrames;
static SDL_AudioSpec deviceSpec;
static SDL_AudioDeviceID testStreamDevice(SDL_AudioStream* s) {
    return blockFrames ? 1 : SDL_GetAudioStreamDevice(s);
}
static bool testDeviceFormat(SDL_AudioDeviceID id, SDL_AudioSpec* spec, int* frames) {
    if (!blockFrames) return SDL_GetAudioDeviceFormat(id, spec, frames);
    *spec = deviceSpec;
    *frames = blockFrames;
    return id == 1;
}
static void SDLCALL observeDeviceGet(void* user, SDL_AudioStream* s, int additional, int total);
static SDL_AudioStreamCallback deviceGet;
static void* deviceGetUser;
static bool testSetGetCallback(SDL_AudioStream* s, SDL_AudioStreamCallback callback, void* user) {
    if (underrunReady) {
        /* Observe the callback registered by openOutput without changing its work. */
        deviceGet = callback;
        deviceGetUser = user;
        return SDL_SetAudioStreamGetCallback(s, observeDeviceGet, user);
    }
    return SDL_SetAudioStreamGetCallback(s, callback, user);
}
static bool testPause(SDL_AudioStream* s) {
    if (underrunReady) return SDL_PauseAudioStreamDevice(s);
    devicePaused = 1;
    return true;
}
static bool testResume(SDL_AudioStream* s) {
    if (underrunReady) return SDL_ResumeAudioStreamDevice(s);
    devicePaused = 0;
    resumes++;
    return true;
}
/* Inspect queued PCM before the device's intentional drift resampling. */
static bool testRatio(SDL_AudioStream* s, float ratio) {
    if (underrunReady || blockFrames) return SDL_SetAudioStreamFrequencyRatio(s, ratio);
    playbackRatio = ratio;
    return true;
}
#define SDL_GetTicks() fakeTicks
#define SDL_OpenAudioDeviceStream testOpen
#define SDL_GetAudioStreamDevice testStreamDevice
#define SDL_GetAudioDeviceFormat testDeviceFormat
#define SDL_PauseAudioStreamDevice testPause
#define SDL_ResumeAudioStreamDevice testResume
#define SDL_SetAudioStreamFrequencyRatio testRatio
#define SDL_SetAudioStreamGetCallback testSetGetCallback
#include "../output.c"
#undef SDL_GetTicks
#undef SDL_OpenAudioDeviceStream
#undef SDL_GetAudioStreamDevice
#undef SDL_GetAudioDeviceFormat
#undef SDL_PauseAudioStreamDevice
#undef SDL_ResumeAudioStreamDevice
#undef SDL_SetAudioStreamFrequencyRatio
#undef SDL_SetAudioStreamGetCallback
#include "test/check.h"
static int checks;
#ifdef XG_STATE_SERVE_TEST
/* The real park and clock, with the state's file/stack work replaced by
 * device reads. The unbound stream calls onDeviceGet inside each read. */
#define SDL_GetTicksNS() SDL_MS_TO_NS(fakeTicks)
#include "../../system/hw.c"
#undef SDL_GetTicksNS
static int serveSave(void);
static void serveLoad(void);
static void serveRestart(void);
static void serveReturn(void);
#include "../../system/savestate.c"

void quitPoll(int pump) { (void)pump; }
void rewindSettle(void) {}
int stateHarnessReload(void) { return 0; }
void photoServe(void) { abort(); }
void stateAnchorTake(void) { abort(); }
void rewindServe(int what) { (void)what; abort(); }
void stateAnchorRewound(uint32_t now) { (void)now; abort(); }
const uint16_t* gvkLateWait(int set) { (void)set; abort(); }
void parCopy(const ParCopyJob* jobs, int count) { (void)jobs; (void)count; abort(); }

static int failures, deferSave, loadSucceeds, quickSave;

static void waitForState(int kind) {
    int16_t block[512 * 2];
    EXPECT(req.kind == kind);
    double before = hwNow();
    Uint64 start = fakeTicks;
    for (int i = 0; i < 6; i++) {
        fakeTicks = start + (i + 1) * 70 / 6;
        int bytes = SDL_GetAudioStreamData(stream, block, sizeof block);
        /* At 48 kHz the third block is partial. At 44.1 kHz with a
         * faster playback ratio the second one is already short. */
        if (blockFrames && i == (deviceSpec.freq == SPU_RATE ? 1 : 2)) {
            EXPECT(bytes > 0 && bytes < 512 * 4);
        } else {
            EXPECT(bytes == (i < 2 ? 512 * 4 : 0));
        }
        EXPECT(hwNow() == before);
    }
}

static int serveSave(void) {
    if (quickSave) fakeTicks++;
    else waitForState(REQ_SAVE);
    return !deferSave;
}
static void serveRestart(void) { waitForState(REQ_RESTART); }
static void serveReturn(void) { waitForState(REQ_RETURN); }
static void serveLoad(void) {
    waitForState(REQ_LOAD);
    if (loadSucceeds) spuOutputStateLoaded(600);
}

static int statePause(int kind, const char* what, const int16_t* steady) {
    int16_t fresh[2048 * 2], got[2048 * 2];
    for (int i = 0; i < 2048; ++i) {
        fresh[2 * i] = (int16_t)(10000 + i);
        fresh[2 * i + 1] = (int16_t)(-10000 - i);
    }
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 512);
    spuOutputPush(steady, 512);
    CHECK(!devicePaused && !SDL_GetAtomicInt(&prefilling) && SDL_GetAudioStreamQueued(stream) == 1024 * 4);
    if (blockFrames) CHECK(SDL_GetAudioStreamFrequencyRatio(stream) > 1.0f);
    int before = spuOutputStarved();
    fakeTicks = 10000;
    hwSetSteppedClock(0, 2.5);
    req.kind = kind;
    stateServe();
    CHECK(fakeTicks == 10070 && hwNow() == 2.5);
    fakeTicks++;
    CHECK(hwNow() > 2.5);
    CHECK(req.kind == (deferSave ? REQ_SAVE : REQ_NONE));
    CHECK(!SDL_GetAtomicInt(&paused));
    int debt = SDL_GetAtomicInt(&owed);
    int shortReads = spuOutputStarved() - before;
    int refill = devicePaused && SDL_GetAtomicInt(&prefilling);
    /* Without a flush the resampler keeps input even when it has run dry. */
    int tail = SDL_GetAudioStreamQueued(stream) / 4;
    CHECK(SDL_GetAudioStreamAvailable(stream) == 0);
    CHECK(blockFrames ? tail > 0 : tail == 0);
    EXPECTF(refill && fadeIn == FADE_IN_FRAMES && !debt,
            "%s: %d input frames left, prefill %d, device paused %d, fade %d, owed %d",
            what, tail, SDL_GetAtomicInt(&prefilling), devicePaused, fadeIn, debt);
    uint32_t first = ringPos;
    spuOutputPush(fresh, 512);
    int held = devicePaused && SDL_GetAtomicInt(&prefilling);
    spuOutputPush(fresh + 1024, 1536);
    int queued = SDL_GetAudioStreamQueued(stream) / 4 - tail;
    EXPECTF(!debt && !shortReads && queued == 2048,
            "%s: %d owed, %d underruns, %d fresh frames retained", what, debt, shortReads, queued);
    if (queued != 2048) return 1;
    CHECK(refill && held && !devicePaused && !SDL_GetAtomicInt(&prefilling));
    if (blockFrames) {
        /* Compare the samples submitted to SDL before rate conversion. */
        for (int i = 0; i < 2048; ++i) memcpy(got + 2 * i, ring[(first + i) % RING_FRAMES], 4);
    } else {
        CHECK(SDL_GetAudioStreamData(stream, got, sizeof got) == sizeof got);
    }
    for (int i = 0; i < FADE_IN_FRAMES; ++i) {
        float gain = 1.0f - (float)(FADE_IN_FRAMES - i) / FADE_IN_FRAMES;
        CHECK(got[2 * i] == (int16_t)(fresh[2 * i] * gain));
        CHECK(got[2 * i + 1] == (int16_t)(fresh[2 * i + 1] * gain));
    }
    CHECK(!memcmp(got + 2 * FADE_IN_FRAMES, fresh + 2 * FADE_IN_FRAMES, (2048 - FADE_IN_FRAMES) * 4));
    /* Only the successful load rewinds the native dump. */
    long at = loadSucceeds ? 600 : 600 + 1024;
    CHECK(spuOutputDumpFrames() == (uint64_t)at + 2048);
    CHECK(fseek(dump, at * 4, SEEK_SET) == 0);
    CHECK(fread(got, 4, 2048, dump) == 2048 && !memcmp(fresh, got, sizeof got));
    CHECK(fgetc(dump) == EOF && fseek(dump, 0, SEEK_END) == 0);
    return 0;
}

static int statePauses(const int16_t* steady) {
    int failed = statePause(REQ_SAVE, "save", steady);
    deferSave = 1;
    failed |= statePause(REQ_SAVE, "save waiting for a safe point", steady);
    deferSave = 0;
    failed |= statePause(REQ_LOAD, "refused load", steady);
    failed |= statePause(REQ_RESTART, "refused restart", steady);
    failed |= statePause(REQ_RETURN, "refused return", steady);
    loadSucceeds = 1;
    failed |= statePause(REQ_LOAD, "load", steady);

    /* A quick save leaves playable audio and a partial batch in order.
     * An ordinary short read between saves is still owed afterwards. */
    int16_t got[544 * 2];
    quickSave = 1;
    spuOutputPush(steady, 512);
    spuOutputPush(steady, 17);
    req.kind = REQ_SAVE;
    stateServe();
    CHECK(!devicePaused && !fadeIn && pendingFrames == 17);
    CHECK(SDL_GetAudioStreamData(stream, got, sizeof got) == 512 * 4);
    CHECK(!memcmp(got, steady, 512 * 4) && SDL_GetAtomicInt(&owed) == 32);
    req.kind = REQ_SAVE;
    stateServe();
    CHECK(SDL_GetAtomicInt(&owed) == 32 && pendingFrames == 17);
    spuOutputPush(steady, 143); /* 17 pending + 143 fresh - 32 late = one batch */
    CHECK(!SDL_GetAtomicInt(&owed) && !pendingFrames && SDL_GetAudioStreamQueued(stream) == 128 * 4);
    return failed || failures;
}
#else
/* hw.c's virtual clock rate (the display lock's), which the stream follows. */
static double clockRate = 1;
double hwClockRate(void) { return clockRate; }
#endif

static bool changeDevice(int frames, int rate) {
    blockFrames = frames;
    deviceSpec = (SDL_AudioSpec){SDL_AUDIO_S16, 2, rate};
    return SDL_SetAudioStreamFormat(stream, NULL, &deviceSpec);
}

enum SwitchTiming { PLAYING, PAUSED_WITH_TAIL, PAUSED_DRAINED };
static int switchPlayback(enum SwitchTiming timing, int frames, int rate, const int16_t* pcm) {
    if (timing != PLAYING) spuOutputPause(1);
    if (timing == PAUSED_DRAINED) {
        int16_t tail[512 * 2];
        CHECK(SDL_FlushAudioStream(stream)); /* include the resampler's last few frames */
        CHECK(SDL_GetAudioStreamData(stream, tail, sizeof(tail)) > 0);
        CHECK(!SDL_GetAudioStreamQueued(stream));
    }
    CHECK(changeDevice(frames, rate));
    if (timing != PLAYING) spuOutputPause(0);
    else spuOutputPush(pcm, OUTPUT_FRAMES);
    return 0;
}

static int deviceRoundTrip(enum SwitchTiming timing, const int16_t* pcm) {
    int16_t got[4096 * 2];
    SpuOutputLevels levels;
    int before = spuOutputStarved();
    CHECK(changeDevice(512, SPU_RATE));
    spuOutputStateLoaded(0);
    spuOutputPush(pcm, 512);
    spuOutputPush(pcm, 384);
    spuOutputLevels(&levels);
    CHECK(!levels.prefilling && levels.base == 882 && levels.target == 882 && levels.max == 1764);
    CHECK(SDL_GetAudioStreamData(stream, got, 512 * 4) == 512 * 4);

    CHECK(switchPlayback(timing, 4096, 48000, pcm) == 0);
    spuOutputLevels(&levels);
    /* ceil(4096 * 44100 / 48000) plus one 128-frame input batch. */
    CHECK(levels.base >= 3892 && levels.target >= 3892 && levels.max >= 3892);
    if (timing == PAUSED_WITH_TAIL) {
        CHECK(!devicePaused && !levels.prefilling); /* filled behind the fade */
    } else {
        CHECK(devicePaused && levels.prefilling);
    }
    for (int i = 0; devicePaused && i < 32; i++) spuOutputPush(pcm, OUTPUT_FRAMES);
    spuOutputLevels(&levels);
    CHECK(!devicePaused && !levels.prefilling && !SDL_GetAtomicInt(&paused));
    CHECK(SDL_GetAudioStreamQueued(stream) >= 3892 * 4);
    CHECK(SDL_GetAudioStreamData(stream, got, 4096 * 4) == 4096 * 4);
    CHECK(!SDL_GetAtomicInt(&owed) && spuOutputStarved() == before);

    CHECK(switchPlayback(timing, 512, SPU_RATE, pcm) == 0);
    spuOutputLevels(&levels);
    CHECK(levels.base == 882 && levels.target == 882 && levels.max == 1764);
    for (int i = 0; devicePaused && i < 7; i++) spuOutputPush(pcm, OUTPUT_FRAMES);
    CHECK(!devicePaused && SDL_GetAudioStreamData(stream, got, 512 * 4) == 512 * 4);
    CHECK(!SDL_GetAtomicInt(&owed) && spuOutputStarved() == before);
    return 0;
}

static SDL_ThreadID outputOwner;
enum UnderrunPhase { NO_PHASE, MENU_PHASE, GAMEPLAY_PHASE };
static enum UnderrunPhase awaitingUnderrun;
static SDL_AtomicInt observedPhase, callbackActive, callbackFailed;

static void SDLCALL observeDeviceGet(void* user, SDL_AudioStream* s, int additional, int total) {
    SDL_SetAtomicInt(&callbackActive, 1);
    /* SDL holds the stream lock from before callback entry through return. */
    enum UnderrunPhase phase = NO_PHASE;
    if (additional >= OUTPUT_FRAMES * 4) {
        phase = awaitingUnderrun;
        awaitingUnderrun = NO_PHASE;
    }
    int before = spuOutputStarved();
    int debt = SDL_GetAtomicInt(&owed);
    if (deviceGet == onDeviceGet && user == NULL && SDL_GetCurrentThreadID() != outputOwner) {
        deviceGet(user, s, additional, total);
    } else {
        SDL_SetAtomicInt(&callbackFailed, 1);
    }
    if (phase != NO_PHASE) {
        if (spuOutputStarved() != before + 1 || SDL_GetAtomicInt(&owed) != debt + additional / 4) {
            SDL_SetAtomicInt(&callbackFailed, 1);
        }
        SDL_SetAtomicInt(&observedPhase, phase);
        SDL_SignalSemaphore(underrunReady);
    }
    SDL_SetAtomicInt(&callbackActive, 0);
}

static int dummyStreamHandoff(void) {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_setenv_unsafe("XG_AUDIO_DUMP", "", 1) == 0);
    CHECK(SDL_InitSubSystem(SDL_INIT_AUDIO));
    underrunReady = SDL_CreateSemaphore(0);
    CHECK(underrunReady);
    outputOwner = SDL_GetCurrentThreadID();
    awaitingUnderrun = MENU_PHASE;

    /* Audio is initialized but the first open fails. Tiny pushes, a pause
     * and a state load must all respect the one-second retry interval. */
    int16_t pcm[OUTPUT_FRAMES * 2] = {100, -100};
    SpuOutputLevels levels;
    fakeTicks = 5000;
    spuOutputPush(pcm, OUTPUT_FRAMES);
    spuOutputLevels(&levels);
    CHECK(openAttempts == 1 && !levels.open);
    spuOutputPause(1);
    spuOutputPause(0);
    spuOutputStateLoaded(0);
    for (int ms = 0; ms < 1000; ++ms) {
        spuOutputPush(pcm, 1);
        ++fakeTicks;
    }
    CHECK(openAttempts == 1 && !stream);

    /* Only fresh audio fills the recovered device, up to the full reserve
     * before the dummy device can take its first block. */
    spuOutputPush(pcm, OUTPUT_FRAMES);
    spuOutputLevels(&levels);
    CHECK(openAttempts == 2 && levels.open && levels.prefilling && levels.queued == OUTPUT_FRAMES);
    CHECK(stream && deviceGet == onDeviceGet && deviceGetUser == NULL);
    CHECK(!strcmp(SDL_GetCurrentAudioDriver(), "dummy"));
    SDL_AudioStream* menuStream = stream;
    for (int frames = OUTPUT_FRAMES; frames < targetFrames; frames += OUTPUT_FRAMES) {
        CHECK(SDL_AudioStreamDevicePaused(stream) && SDL_GetAudioStreamQueued(stream) == frames * 4);
        spuOutputPush(pcm, OUTPUT_FRAMES);
    }
    CHECK(!SDL_GetAtomicInt(&prefilling) && !SDL_AudioStreamDevicePaused(stream));
    CHECK(SDL_WaitSemaphoreTimeout(underrunReady, 3000));
    CHECK(SDL_GetAtomicInt(&observedPhase) == MENU_PHASE);
    CHECK(!SDL_GetAtomicInt(&callbackFailed));

    /* A boot mode change keeps the host stream. Model a gameplay safe point
     * paying the debt recorded while the menu owned the game loop. */
    CHECK(SDL_GetAtomicInt(&owed) >= OUTPUT_FRAMES && !pendingFrames);
    /* The whole block is owed, so the push only debits debt. The queue
     * queries can take the recursive stream lock and need no device lock. */
    CHECK(SDL_LockAudioStream(menuStream));
    int debt = SDL_GetAtomicInt(&owed);
    int queued = SDL_GetAudioStreamQueued(menuStream);
    uint64_t submitted = pushed;
    fakeTicks += 30000;
    spuOutputPush(pcm, OUTPUT_FRAMES);
    int remainingDebt = SDL_GetAtomicInt(&owed);
    int queuedAfterPush = SDL_GetAudioStreamQueued(menuStream);
    awaitingUnderrun = GAMEPLAY_PHASE;
    CHECK(SDL_UnlockAudioStream(menuStream));
    CHECK(remainingDebt == debt - OUTPUT_FRAMES);
    CHECK(queued >= 0 && queuedAfterPush == queued);
    CHECK(openAttempts == 2 && stream == menuStream && !pendingFrames && pushed == submitted);
    CHECK(SDL_WaitSemaphoreTimeout(underrunReady, 3000));
    CHECK(SDL_GetAtomicInt(&observedPhase) == GAMEPLAY_PHASE);
    CHECK(!SDL_GetAtomicInt(&callbackFailed));

    /* The host retires the device at SDL shutdown. Keep the observation
     * state live until the audio thread has stopped. */
    SDL_Quit();
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_GetAtomicInt(&callbackActive));
    CHECK(!SDL_GetAtomicInt(&callbackFailed));
    SDL_DestroySemaphore(underrunReady);
    underrunReady = NULL;
    puts("spu_outputtest: dummy stream handoff and shutdown passed (menu and gameplay underruns)");
    return 0;
}

int main(void) {
    SDL_setenv_unsafe("XG_SETTINGS", "none", 1);
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, SPU_RATE};
    stream = SDL_CreateAudioStream(&spec, &spec);
    CHECK(stream);
    targetFrames = 512;
    deviceFrames = 256;
    dump = tmpfile();
    CHECK(dump);
    prefillOutput();
    int16_t source[1152 * 2], got[1152 * 2];
    for (int i = 0; i < 1152 * 2; i++) source[i] = (int16_t)(i * 17 - 20000);
    for (int i = 0; i < 511; i++) spuOutputPush(source + 2 * i, 1);
    CHECK(devicePaused && !resumes && SDL_GetAtomicInt(&prefilling));
    CHECK(SDL_GetAudioStreamQueued(stream) == 384 * 4);
    spuOutputPush(source + 1022, 1);
    CHECK(!devicePaused && resumes == 1 && !SDL_GetAtomicInt(&prefilling));
    CHECK(SDL_GetAudioStreamData(stream, got, 512 * 4) == 512 * 4);
    CHECK(!memcmp(source, got, 512 * 4));

    /* A large arrival and its small tail preserve order and every sample. */
    spuOutputPush(source + 1024, 549);
    CHECK(SDL_GetAudioStreamQueued(stream) == 512 * 4 && pendingFrames == 37);
    spuOutputPush(source + 2122, 91);
    CHECK(SDL_GetAudioStreamData(stream, got, 640 * 4) == 640 * 4);
    CHECK(!memcmp(source + 1024, got, 640 * 4));
    CHECK(dumped == 1152 && !pendingFrames);
    CHECK(playbackRatio >= 0.995f && playbackRatio <= 1.005f);

    /* Loading drops an incomplete host block and cuts the raw dump at the
     * saved native sample, then fades only playback, never the dump. */
    spuOutputPush(source, 47);
    CHECK(pendingFrames == 47);
    spuOutputStateLoaded(600);
    CHECK(!pendingFrames && !SDL_GetAudioStreamQueued(stream));
    CHECK(devicePaused && SDL_GetAtomicInt(&prefilling) && dumped == 600);
    int16_t steady[512 * 2];
    for (int i = 0; i < 512 * 2; i++) steady[i] = 10000;
    spuOutputPush(steady, 512);
    CHECK(SDL_GetAudioStreamData(stream, got, 512 * 4) == 512 * 4);
    CHECK(got[0] == 0 && got[880] > 9900 && got[882] == 10000 && got[1023] == 10000);
    fflush(dump);
    CHECK(ftell(dump) == 1112 * 4);
    rewind(dump);
    CHECK(fread(got, 4, 600, dump) == 600 && !memcmp(got, source, 600 * 4));
    CHECK(fread(got, 4, 512, dump) == 512 && !memcmp(got, steady, 512 * 4));
    CHECK(fgetc(dump) == EOF);
    fseek(dump, 0, SEEK_END);

    /* A pause includes the unsubmitted tail in its fade, and resume fills
     * the reserve again rather than playing each tiny arrival immediately. */
    spuOutputPush(steady, 17);
    spuOutputPause(1);
    CHECK(!pendingFrames && SDL_GetAtomicInt(&paused));
    CHECK(SDL_GetAudioStreamData(stream, got, 17 * 4) == 17 * 4);
    CHECK(got[0] > got[16] && got[16] > got[32] && got[32] == 0);
    spuOutputPause(0);
    CHECK(devicePaused && SDL_GetAtomicInt(&prefilling) && fadeIn == FADE_IN_FRAMES);
    spuOutputPush(steady, 127);
    CHECK(devicePaused && pendingFrames == 127 && !SDL_GetAudioStreamQueued(stream));
    spuOutputStateLoaded(600);
    CHECK(!pendingFrames && dumped == 600);

    /* A latency shorter than the device's block still reserves that block.
     * Pausing during prefill must not leave old sound to play on resume. */
    deviceFrames = 1024;
    settingsSetInt("audio_latency", 1);
    settingsSetInt("audio_latency_max", 1); /* no growth in these scenarios */
    spuOutputApplySettings();
    CHECK(targetFrames == 1024);
    spuOutputPush(steady, 512);
    CHECK(devicePaused && SDL_GetAtomicInt(&prefilling));
    spuOutputPush(steady, 512);
    CHECK(!devicePaused && !SDL_GetAtomicInt(&prefilling));
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 17);
    spuOutputPause(1);
    CHECK(!pendingFrames && !SDL_GetAudioStreamQueued(stream) && devicePaused);
    spuOutputPause(0);
    CHECK(SDL_GetAtomicInt(&prefilling) && !SDL_GetAtomicInt(&paused));

    /* A pause shorter than the queue: the device is still playing the faded
     * tail at resume. It must not be paused under it (a click); the reserve
     * is silence behind the tail, then the fade-in, all in order. */
    static int16_t played[2048 * 2];
    spuOutputPush(steady, 512); spuOutputPush(steady, 512);
    CHECK(!devicePaused && !SDL_GetAtomicInt(&prefilling) && SDL_GetAudioStreamQueued(stream) == 1024 * 4);
    CHECK(SDL_GetAudioStreamData(stream, played, 724 * 4) == 724 * 4); /* the device took most */
    int pausedEarly = resumes;
    spuOutputPause(1);
    CHECK(SDL_GetAudioStreamQueued(stream) == 300 * 4);
    CHECK(SDL_GetAudioStreamData(stream, played, 100 * 4) == 100 * 4); /* 100 of the tail played */
    /* Photo mode restores the same frame before each picture and on exit.
     * The remaining 200 frames of the fade still belong to this pause. */
    inPhoto = 1;
    uint64_t atPhoto = dumped;
    spuOutputStateLoaded(atPhoto);
    spuOutputPush(steady, 17);
    CHECK(dumped == atPhoto && !pendingFrames);
    spuOutputStateLoaded(atPhoto);
    CHECK(!devicePaused && SDL_GetAudioStreamQueued(stream) == 200 * 4);
    inPhoto = 0;
    spuOutputPause(0);
    CHECK(!devicePaused && !SDL_GetAtomicInt(&prefilling) && !SDL_GetAtomicInt(&paused) && fadeIn == FADE_IN_FRAMES && resumes == pausedEarly);
    CHECK(SDL_GetAudioStreamQueued(stream) == 1024 * 4); /* tail + silence: the full reserve */
    spuOutputPush(steady, 512);
    CHECK(!devicePaused && !pendingFrames && SDL_GetAudioStreamQueued(stream) == 1536 * 4);
    CHECK(SDL_GetAudioStreamData(stream, played, 100 * 4) == 100 * 4);
    for (int i = 1; i < 100; i++) CHECK(played[i * 2] < played[i * 2 - 2]); /* still fading */
    CHECK(played[99 * 2] > 0);
    /* A second pause right away fades what the stream holds (the faded tail
     * and the silence), continuing from the sample that played last. */
    int16_t last = played[99 * 2];
    spuOutputPause(1);
    int left = SDL_GetAudioStreamQueued(stream) / 4;
    CHECK(left == 1436 && SDL_GetAudioStreamData(stream, played, left * 4) == left * 4);
    CHECK(played[0] < last && last - played[0] < 100);
    for (int i = 100; i < 924; i++) CHECK(played[i * 2] == 0 && played[i * 2 + 1] == 0);
    CHECK(played[(left - 1) * 2] == 0);
    spuOutputPause(0);
    CHECK(devicePaused && SDL_GetAtomicInt(&prefilling)); /* drained: an ordinary refill */
    /* Undisturbed, the same resume plays the whole tail, silence, then the
     * fade-in: none of the frames is lost or reordered. */
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 512); spuOutputPush(steady, 512);
    CHECK(SDL_GetAudioStreamData(stream, played, 724 * 4) == 724 * 4);
    spuOutputPause(1); spuOutputPause(0);
    spuOutputPush(steady, 512);
    CHECK(SDL_GetAudioStreamData(stream, played, 1536 * 4) == 1536 * 4);
    for (int i = 1; i < 300; i++) CHECK(played[i * 2] <= played[i * 2 - 2]);
    CHECK(played[299 * 2] == 0);
    for (int i = 300; i < 1024; i++) CHECK(played[i * 2] == 0);
    CHECK(played[1024 * 2] == 0 && played[(1024 + FADE_IN_FRAMES) * 2] == 10000);

    /* A match starts: the sound fades out, what the SPU makes meanwhile is
     * dropped (the dump has it), and after silence the first frame plays as
     * it is, behind a full reserve. */
    static const int16_t silence[512 * 2];
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 512); spuOutputPush(steady, 512); spuOutputPush(steady, 17);
    spuOutputHold(1);
    CHECK(!pendingFrames && SDL_GetAudioStreamData(stream, played, 1041 * 4) == 1041 * 4);
    for (int i = 442; i < 1041; i++) CHECK(played[i * 2] <= played[i * 2 - 2]);
    CHECK(played[442 * 2] > 5000 && played[1040 * 2] == 0);
    int cutsBefore = cuts;
    for (int i = 0; i < 40; i++) spuOutputPush(steady, 512);
    spuOutputPush(silence, 512);
    CHECK(!pendingFrames && !SDL_GetAudioStreamQueued(stream) && cuts == cutsBefore);
    CHECK(dumped == 600 + 1041 + 41 * 512);
    spuOutputHold(0);
    CHECK(!SDL_GetAtomicInt(&paused) && devicePaused && SDL_GetAtomicInt(&prefilling) && !fadeIn);
    spuOutputPush(steady, 512);
    CHECK(devicePaused);
    spuOutputPush(steady, 512);
    CHECK(!devicePaused && SDL_GetAudioStreamData(stream, played, 1024 * 4) == 1024 * 4);
    CHECK(played[0] == 10000 && played[1023 * 2 + 1] == 10000);
    /* Over in the middle of a sound, or before any came: it fades in. */
    for (int loud = 0; loud < 2; loud++) {
        spuOutputHold(1);
        if (loud) {
            spuOutputPush(silence, 512);
            spuOutputPush(steady, 512);
        }
        spuOutputHold(0);
        CHECK(!SDL_GetAtomicInt(&paused) && fadeIn == FADE_IN_FRAMES);
    }
    /* Asked for in the menu: heard once neither the menu nor the match's
     * start keeps the game quiet, whichever ends last. */
    for (int menuLast = 0; menuLast < 2; menuLast++) {
        spuOutputPause(1);
        spuOutputHold(1);
        if (menuLast) spuOutputHold(0);
        else spuOutputPause(0);
        CHECK(SDL_GetAtomicInt(&paused));
        if (!menuLast) {
            spuOutputPush(steady, 512);
            CHECK(!pendingFrames && !SDL_GetAudioStreamQueued(stream));
            spuOutputHold(0);
        } else {
            spuOutputPause(0);
        }
        CHECK(!SDL_GetAtomicInt(&paused) && SDL_GetAtomicInt(&prefilling) && fadeIn == FADE_IN_FRAMES);
    }

    /* An underrun: the device asked for 300 frames more than the stream had
     * (SDL pads them with silence). The next 300 frames are that late and
     * skipped, the oldest first (the batch not yet in the stream), and what
     * is kept fades in from the silence. */
    SDL_SetAudioStreamGetCallback(stream, onDeviceGet, NULL);
    logStats = 1;
    uint64_t produced = producedFrames, requested = requestedFrames, missing = shortFrames;
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 512); spuOutputPush(steady, 512);
    CHECK(!SDL_GetAtomicInt(&prefilling) && SDL_GetAudioStreamQueued(stream) == 1024 * 4 && !SDL_GetAtomicInt(&owed));
    spuOutputPush(steady, 50);
    CHECK(pendingFrames == 50);
    int starvedBefore = SDL_GetAtomicInt(&starved);
    CHECK(SDL_GetAudioStreamData(stream, played, 1324 * 4) == 1024 * 4);
    CHECK(SDL_GetAtomicInt(&starved) == starvedBefore + 1 && SDL_GetAtomicInt(&owed) == 300);
    static int16_t ramp[512 * 2];
    for (int i = 0; i < 512; i++) ramp[i * 2] = ramp[i * 2 + 1] = (int16_t)(i + 1);
    spuOutputPush(ramp, 512);
    CHECK(!SDL_GetAtomicInt(&owed) && pendingFrames == 6 && SDL_GetAudioStreamQueued(stream) == 256 * 4);
    CHECK(SDL_GetAudioStreamData(stream, played, 256 * 4) == 256 * 4);
    CHECK(played[0] == 0 && played[1] == 0);
    CHECK(producedFrames - produced == 1024 + 50 + 512);
    CHECK(requestedFrames - requested == 1324 + 256 && shortFrames - missing == 300);
    for (int i = 1; i < 256; i++) {
        float g = 1.0f - (float)(FADE_IN_FRAMES - i) / FADE_IN_FRAMES;
        CHECK(played[i * 2] == (int16_t)((int16_t)(251 + i) * g)); /* frames 251.. of the ramp */
    }
    /* Neither a prefill nor a pause carries a debt: their reserve starts the
     * sound's time again. */
    CHECK(SDL_GetAudioStreamData(stream, played, 100 * 4) == 0 && SDL_GetAtomicInt(&owed) == 100);
    spuOutputPause(1);
    CHECK(!SDL_GetAtomicInt(&owed));
    requested = requestedFrames;
    missing = shortFrames;

    /* The unbound stream calls onDeviceGet synchronously for each short read.
     * Pause flushes the six pending frames. Resume then starts an empty prefill. */
    CHECK(SDL_GetAtomicInt(&paused) && !SDL_GetAtomicInt(&prefilling));
    starvedBefore = SDL_GetAtomicInt(&starved);
    int owedBefore = SDL_GetAtomicInt(&owed);
    CHECK(SDL_GetAudioStreamData(stream, played, 100 * 4) == 6 * 4);
    CHECK(SDL_GetAtomicInt(&starved) == starvedBefore && SDL_GetAtomicInt(&owed) == owedBefore);

    spuOutputPause(0);
    CHECK(!SDL_GetAtomicInt(&paused) && SDL_GetAtomicInt(&prefilling));
    starvedBefore = SDL_GetAtomicInt(&starved);
    owedBefore = SDL_GetAtomicInt(&owed);
    CHECK(SDL_GetAudioStreamData(stream, played, 100 * 4) == 0);
    CHECK(SDL_GetAtomicInt(&starved) == starvedBefore && SDL_GetAtomicInt(&owed) == owedBefore);

    CHECK(requestedFrames == requested && shortFrames == missing);
    logStats = 0;
    spuOutputStateLoaded(600);

    /* A stall hw.c took out of the clock: nothing comes late, and the queue
     * the device played through it is put back in silence before the sound
     * fades in again. */
    spuOutputPush(steady, 512); spuOutputPush(steady, 512); spuOutputPush(steady, 50);
    CHECK(SDL_GetAudioStreamData(stream, played, 1100 * 4) == 1024 * 4 && SDL_GetAtomicInt(&owed) == 76);
    CHECK(pendingFrames == 50);
    spuOutputClockGap();
    CHECK(!SDL_GetAtomicInt(&owed) && !pendingFrames && fadeIn == FADE_IN_FRAMES);
    CHECK(SDL_GetAudioStreamQueued(stream) == 1024 * 4);
    spuOutputPush(steady, 128);
    CHECK(SDL_GetAudioStreamData(stream, played, 1152 * 4) == 1152 * 4);
    for (int i = 0; i < 1024; i++) CHECK(played[i * 2] == 0);
    CHECK(played[1025 * 2] > 0 && played[1151 * 2] < 10000);

    /* If the empty device keeps asking one block ahead, skipping every
     * arrival to repay it would leave the stream silent indefinitely. */
    for (int i = 0; i < 24 && !SDL_GetAtomicInt(&prefilling); i++) {
        CHECK(SDL_GetAudioStreamData(stream, played, 512 * 4) == 0);
        spuOutputPush(steady, 512);
        if (i < 20) CHECK(!SDL_GetAtomicInt(&prefilling));
    }
    CHECK(SDL_GetAtomicInt(&prefilling) && !SDL_GetAtomicInt(&owed));
    CHECK(SDL_GetAudioStreamData(stream, played, 512 * 4) == 0 && !SDL_GetAtomicInt(&owed));
    spuOutputPush(steady, 512);
    spuOutputPush(steady, 512);
    CHECK(!SDL_GetAtomicInt(&prefilling));
    CHECK(SDL_GetAudioStreamData(stream, played, 1024 * 4) == 1024 * 4);
    CHECK(played[0] == 0 && played[511 * 2] == 10000);

    /* A small batch between short reads still cannot fill one request.
     * It must not reset the recovery threshold on every push. */
    spuOutputPush(steady, 128);
    for (int i = 0; i < 32 && !SDL_GetAtomicInt(&prefilling); i++) {
        CHECK(SDL_GetAudioStreamData(stream, played, 512 * 4) == 128 * 4);
        spuOutputPush(steady, 512);
    }
    CHECK(SDL_GetAtomicInt(&prefilling) && !SDL_GetAtomicInt(&owed));

    /* The stream plays at the virtual clock's rate (the display lock's), the
     * drift correction on top: at the target it adds nothing. */
    clockRate = 1.00291;
    spuOutputStateLoaded(600);
    spuOutputPush(steady, 896);
    smoothed = targetFrames;
    spuOutputPush(steady, 128);
    CHECK(playbackRatio == (float)1.00291);
    clockRate = 1;

#ifdef XG_STATE_SERVE_TEST
    CHECK(statePauses(steady) == 0);
#endif

    /* Underruns grow the target by 20 ms each up to audio_latency_max; half a
     * minute without one gives 10 ms back. */
    settingsSetInt("audio_latency_max", 100);
    spuOutputApplySettings();
    CHECK(targetFrames == 1024 && maxFrames == SPU_RATE / 10);
    spuOutputStateLoaded(600);
    int base = targetFrames;
    SDL_AddAtomicInt(&starved, 1); spuOutputPush(steady, 128);
    CHECK(targetFrames == base + SPU_RATE * 20 / 1000);
    SDL_AddAtomicInt(&starved, 1); spuOutputPush(steady, 128);
    CHECK(targetFrames == base + SPU_RATE * 40 / 1000);
    quietSince = pushed - (uint64_t)SPU_RATE * 31; spuOutputPush(steady, 128);
    CHECK(targetFrames == base + SPU_RATE * 30 / 1000);
    settingsSetInt("audio_latency_max", 1);
    spuOutputApplySettings();
    CHECK(targetFrames == 1024);

#ifdef XG_STATE_SERVE_TEST
    /* Pass the real drift ratio through testRatio, also at the native rate. */
    quickSave = loadSucceeds = 0;
    clockRate = 1.00291;
    CHECK(changeDevice(512, 48000));
    int failed = statePause(REQ_SAVE, "48 kHz save", steady);
    failed |= statePause(REQ_LOAD, "48 kHz refused load", steady);
    CHECK(changeDevice(512, SPU_RATE));
    failed |= statePause(REQ_SAVE, "44.1 kHz save with drift", steady);
    failed |= statePause(REQ_LOAD, "44.1 kHz refused load with drift", steady);
    CHECK(!failed && !failures);
    clockRate = 1;
#endif

    fclose(dump);
    dump = NULL;
    settingsSetInt("audio_latency", 20);
    settingsSetInt("audio_latency_max", 40);
    spuOutputApplySettings();
    CHECK(deviceRoundTrip(PLAYING, steady) == 0);
    CHECK(deviceRoundTrip(PAUSED_WITH_TAIL, steady) == 0);
    CHECK(deviceRoundTrip(PAUSED_DRAINED, steady) == 0);
    /* A change in either device answer alone also updates the reserve. */
    CHECK(switchPlayback(PLAYING, 4096, SPU_RATE, steady) == 0);
    CHECK(baseFrames == 4096 + OUTPUT_FRAMES);
    CHECK(switchPlayback(PLAYING, 4096, 48000, steady) == 0);
    CHECK(baseFrames == 3892);
    blockFrames = 0;
    SDL_DestroyAudioStream(stream);
    stream = NULL;
    deviceFrames = 0;
    CHECK(dummyStreamHandoff() == 0);
    printf("spu_outputtest: %d checks, 0 failures\n", checks);
    return 0;
}
