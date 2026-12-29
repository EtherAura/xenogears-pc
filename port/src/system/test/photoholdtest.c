/* Real stack switches, VSync and interrupt queue. Compare every frame of
 * each run with the uninterrupted game, including 100 after the hold. */
#include <SDL3/SDL.h>
#include "pc_photo.h"
#include "../hw.c" /* observe pausedAt and the nesting of the clock scopes */
#include "../gamestack.h"
#include "../pad.h"
#include "../picturefile.h"
#include "../settings.h"
#include "../uihooks.h"
#include "statehostile.h" /* a small in-memory XgState, loaded unchanged */
#include "test/env.h"

enum { CONTROL, SCRIPT, REPEAT, BUSY, POLL, YIELD, WAIT, DEADLINE, MISSED, CLOSE, REAL, NO_SCREEN, SHUTTER, ONLINE, CONNECTING, MOVIE, CARD, MEMORY, SLOW };
static int which, at, checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "case %d, frame %d: ", which, at)
#include "test/check.h"

typedef struct {
    uint32_t seed, sum, count, sound, ticks;
} Game;

static Game game, original;
static struct {
    Game game;
    uint32_t local, vblank, points;
    double time;
} control[140];
static int parks, takes, putsBack, drops, draws, shown, repeats, steps, holds;
static int copied, cameraCalls, battleCalls, inputCalls;
static int sceneCalls, hiresCalls;
static int wideCalls, gp0Calls;
static int begun, ended, frames, results, reported;
static int muted, stops, closePending, closed, notices, spins, attempts;
static const char* note;
static double frozen;
static uint32_t frozenCount;
static uint64_t pauseStart;
static void* sp;
static unsigned char* low;

/* One confirmation. The screen is at 2x. Make the display copy, an
 * effect, the output allocation and the writer refuse in turn. */
enum {
    SCREEN, SHADER, DOUBLE, FOUR, SMALLER, WIDE_LOST, BLUR, LIGHT, LAST_EFFECT, NO_EFFECT, HALF, NO_RGB, FULL, ABANDON,
    BUSY_SCREEN, BUSY_LARGE
};
static int shotCase, scale, photoSetting, described, writes, selected, captures, saves, refused, restored, busyChecks;
static int larger(void) { return which == SHUTTER && shotCase >= DOUBLE && shotCase < BUSY_SCREEN; }
static int multiplier(void) { return shotCase == FOUR || shotCase == BUSY_LARGE ? 4 : 2; }

int settingsInt(const char* key, int def) {
    EXPECT(!strcmp(key, "photo_size") && def == 1);
    return photoSetting;
}
void settingsDescribe(const char* key, const char* desc) {
    if (!strcmp(key, "photo_size")) described = !!desc;
}
void settingsSetInt(const char* key, int value) {
    EXPECT(!strcmp(key, "photo_size") && described);
    photoSetting = value;
}
int settingsSave(void) { writes++; return 1; }
int shaderChainPictureActive(void) { return shotCase == SHADER; }

int hiresScaleNow(void) { return scale; }
int hiresPhoto(int times) {
    EXPECT(larger() && photoTaking() && !gameStackActive());
    if (times) {
        EXPECT(times == multiplier() && scale == 2 && repeats == 1 && putsBack == 1 && draws == 1);
        scale = shotCase == SMALLER ? 2 : times * scale;
    } else {
        EXPECT(!restored);
        scale = 2;
        restored++;
    }
    return scale;
}
int hiresPhotoSmaller(void) {
    EXPECT(photoTaking() && selected && !captures && !restored);
    scale = 2 * multiplier() - selected;
    return scale;
}
const char* sceneDofStatus(void) {
    return selected && (shotCase == NO_EFFECT || (shotCase == BLUR && selected == 1)) ? "no room" : NULL;
}
const char* sceneLightingStatus(void) {
    if (shotCase == LAST_EFFECT && selected && scale > 1) return "no room";
    return shotCase == LIGHT && selected == 1 ? "no room" : NULL;
}

void gpuSelectDrawn(DISPENV* shows) {
    EXPECT(larger() && photoTaking() && !gameStackActive() && !pcPhotoDrawing());
    EXPECT(shows->disp.y == 256 && shows->disp.w == 320);
    EXPECT(putsBack == draws && draws == selected + 2 && shown == 1 && !restored);
    selected++;
}

uint8_t* gpuPictureTake(int times, int* w, int* h) {
    EXPECT(!gameStackActive() && !pcPhotoDrawing() && shown == 1 && !restored);
    EXPECT(times == (larger() ? multiplier() : 1) && !captures++);
    EXPECT(photoTaking() == larger() && !!selected == larger());
    if (larger()) EXPECT(!photoTake()); /* even during readback */
    if (shotCase == NO_RGB) return NULL;
    if (shotCase == HALF) times /= 2;
    *w = times * 960;
    *h = times * 720;
    return malloc(1);
}
static int save(uint8_t* rgb, int w, int h, int sized) {
    EXPECT(which == SHUTTER && !saves++ && !restored && !gameStackActive());
    EXPECT((rgb == NULL) == (shotCase == NO_RGB || shotCase == ABANDON || shotCase == NO_EFFECT));
    if (rgb) {
        int times = larger() && shotCase != HALF ? multiplier() : 1;
        EXPECT(sized == larger() && w == times * 960 && h == times * 720);
    }
    refused = !rgb || shotCase == FULL;
    free(rgb);
    return !refused;
}
int pictureSave(uint8_t* rgb, int w, int h) { return save(rgb, w, h, 0); }
int pictureSaveSized(uint8_t* rgb, int w, int h) { return save(rgb, w, h, 1); }
int pictureBusy(void) {
    EXPECT(!gameStackActive() && !photoTaking() && !captures && !saves && !selected && !restored);
    busyChecks++;
    return shotCase == BUSY_SCREEN || shotCase == BUSY_LARGE;
}

/* No vblank or sound work may slip in, even between two different parks. */
static void checkPaused(void) {
    EXPECT(photoActive() && muted);
    EXPECT(pausedAt != 0 && pausedAt == pauseStart);
    EXPECT(hwNow() == frozen && hwVSyncCount() == frozenCount);
}

/* Each file keeps once after a successful copy, then puts back once
 * after each completed load, before drawing or dropping the copy. */
static void checkHold(int put, int* calls) {
    EXPECT(!gameStackActive() && copied && !drops);
    checkPaused();
    EXPECT(put == (putsBack != 0) && *calls == putsBack);
    (*calls)++;
}

void freecamHold(int put) {
    EXPECT(gp0Calls == cameraCalls);
    checkHold(put, &cameraCalls);
}
void battlecamHold(int put) {
    EXPECT(cameraCalls == battleCalls + 1);
    checkHold(put, &battleCalls);
}
void padCameraHold(int put) {
    EXPECT(battleCalls == inputCalls + 1);
    checkHold(put, &inputCalls);
}
void sceneHold(int put) {
    EXPECT(inputCalls == sceneCalls + 1);
    checkHold(put, &sceneCalls);
}
void hiresHold(int put) {
    EXPECT(sceneCalls == hiresCalls + 1);
    checkHold(put, &hiresCalls);
}
void wideHold(int put) {
    EXPECT(hiresCalls == wideCalls + 1);
    checkHold(put, &wideCalls);
}
void gp0Hold(int put) {
    EXPECT(wideCalls == gp0Calls + 1);
    checkHold(put, &gp0Calls);
}

/* The photo's own look ends once, just before the last put-back. */
static int forgot, forgotAt;
void sceneTryLevel(const char* key, int level) {
    EXPECT(!key && level == -1 && !gameStackActive());
    forgot++;
    forgotAt = putsBack;
}
void presentTry(int filter, int tvColor, int shader) {
    EXPECT(filter == -1 && tvColor == -1 && shader == -1 && forgotAt == putsBack);
    forgot++;
}
static void checkForgot(void) {
    EXPECT(forgot == 2 * copied && (!copied || forgotAt == putsBack - 1));
}

static void checkHolds(void) {
    EXPECT(battleCalls == copied + putsBack);
    EXPECT(cameraCalls == copied + putsBack && inputCalls == copied + putsBack);
    EXPECT(sceneCalls == copied + putsBack && hiresCalls == copied + putsBack);
    EXPECT(wideCalls == copied + putsBack && gp0Calls == copied + putsBack);
}

/* The small game's save state. Its volatile local really lives on the
 * stack, alongside the return address of the first park. */
static void machine(XgState* s) {
    XG_STATE_VAR(s, game);
    xgStateIo(s, "stack", low, (size_t)(gameStackBase() + gameStackSize() - low));
    hwStateIo(s);
    etcStateIo(s);
}

int statePhotoTake(void) {
    EXPECT(!gameStackActive() && photoActive() && muted);
    EXPECT(++takes == 1 && stops == 1);
    if (which == MEMORY) return 0;
    original = game;
    frozen = hwNow();
    frozenCount = hwVSyncCount();
    pauseStart = pausedAt;
    checkPaused();
    sp = gameStackParkedSp();
    low = gameStackLowWater();
    hostileTake(machine);
    copied = 1;
    return 1;
}

void statePhotoPutBack(void) {
    EXPECT(!gameStackActive() && !drops);
    checkPaused();
    checkHolds();
    if (!hostileLoad(machine, 0)) abort();
    gameStackSetParkedSp(sp);
    gameStackSetLowWater(low);
    putsBack++;
}

void statePhotoDrop(void) {
    checkHolds();
    EXPECT(!gameStackActive() && ++drops == 1);
    checkPaused();
    EXPECT(!memcmp(&game, &original, sizeof game));
}

int statePhotoPark(void) {
    EXPECT(gameStackActive() && !photoActive());
    attempts++;
    if (which == BUSY && attempts == 1) return STATE_PHOTO_BUSY;
    if (which == CARD) return STATE_PHOTO_REFUSED;
    gameStackPark();
    return STATE_PHOTO_PARKED;
}

void stateServe(void) {
    EXPECT(!gameStackActive());
    if (parks++) checkPaused();
    photoServe();
    checkHolds();
    if (photoActive()) checkPaused();
    else hwPausedFrame();
}

/* Hardware and host boundaries. */
int cpuTimingOn;
int16_t musicStatusFlag;
void padInit(void) {}
void padVBlank(void) { EXPECT(!photoActive()); }
void quitInit(void) {}
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {}
void slowdownBoot(void) {}
void slowdownVSync(int32_t arg) { (void)arg; EXPECT(!pcPhotoDrawing()); }
void slowdownVSyncReturn(const void* site) { (void)site; }
int slowdownLogVBlank(int64_t* vblank) { (void)vblank; return 0; }
void ps1timeVSync(int32_t arg) { (void)arg; EXPECT(!pcPhotoDrawing()); }
void ps1timeVSyncDone(int32_t arg) { (void)arg; EXPECT(!pcPhotoDrawing()); }
int netplayActive(void) { return which == ONLINE; }
int netplayWaiting(void) { return which == CONNECTING; }
int settingsBool(const char* key, int def) { (void)key; return def; }
const char* portOption(const char* name) { (void)name; return NULL; }
int speedupEnabled(void) { return 0; }
void ExitCriticalSection(void) {}
int stateLogOn(void) { return 0; }
void stateLog(const char* fmt, ...) { (void)fmt; }
void presentNoticeText(const char* text, const char* reason) {
    EXPECT(!reason);
    notices++;
    note = text;
}
void spuSync(double now) {
    EXPECT(!photoActive() && !muted);
    game.sound = (uint32_t)(now * 44100);
}
void spuOutputPause(int on) {
    EXPECT(muted != on && pausedAt && !gameStackActive());
    muted = on;
}
void rumbleStopAll(void) { stops++; }
void gpuPresentDrawn(DISPENV* shows, const char* shot) {
    checkPaused();
    EXPECT(!gameStackActive() && !pcPhotoDrawing());
    EXPECT(shows->disp.y == 256 && shows->disp.w == 320);
    if (which == SCRIPT) {
        char name[32];
        snprintf(name, sizeof name, "photo_%04d", shown);
        EXPECT(shot && !strcmp(shot, name));
    } else EXPECT(!shot);
    if (which == SHUTTER) {
        EXPECT(scale == 2 && !photoTaking());
        if (shown) EXPECT(restored && saves == 1 && draws == selected + 2);
    }
    shown++;
}
void gpuPresentMenu(const char* shot) {
    checkPaused();
    EXPECT(!shot && !gameStackActive());
    if (which == SHUTTER) EXPECT(photoTaking() == larger() && scale == 2 && !restored);
    repeats++;
}
void gpuHoldDrawn(void) { holds++; }
int uiPhotoBegin(int kind) {
    checkPaused();
    EXPECT(!gameStackActive() && !begun && !ended);
    EXPECT(kind == (which == REAL ? PC_PHOTO_ROOM : at % 3));
    begun++;
    return which != NO_SCREEN;
}
const char* pictureResult(void) {
    checkPaused();
    EXPECT(begun && !ended);
    return ++results == 2 ? "Saved" : NULL;
}
void presentShowNote(const char* text) {
    checkPaused();
    EXPECT(begun && !ended && frames == 1 && !strcmp(text, "Saved"));
    reported++;
}
int uiPhotoFrame(void) {
    checkPaused();
    EXPECT(!gameStackActive() && begun && !ended && shown);
    frames++;
    EXPECT(results == frames && reported == (frames >= 2));
    return frames == 1 ? PHOTO_SAME : frames == 2 ? PHOTO_REDRAW : PHOTO_END;
}
void uiPhotoEnd(void) {
    checkPaused();
    EXPECT(!gameStackActive() && begun && !ended && !drops);
    ended++;
}
void padPumpEvents(void) {
    checkPaused();
    if (which == CLOSE) closePending = 1;
}
int quitRequested(void) { return closePending; }
void quitPoll(int pump) {
    (void)pump;
    if (closePending) {
        EXPECT(!photoActive() && !muted && !pausedAt && drops == 1);
        EXPECT(!memcmp(&game, &original, sizeof game));
        closePending = 0;
        closed++;
    }
}

static PhotoStep step(int kind) {
    checkPaused();
    if (which == SHUTTER) {
        EXPECT(!photoTaking());
        if (++steps == 1) {
            if (shotCase == BUSY_SCREEN || shotCase == BUSY_LARGE) {
                EXPECT(!photoTake() && !photoTaking() && busyChecks == 1 && !captures && !saves);
                return PHOTO_END;
            }
            EXPECT(photoTake());
            EXPECT(photoTaking() == larger());
            if (larger()) EXPECT(!photoTake() && !captures);
            return PHOTO_SAME;
        }
        EXPECT(saves == 1 && restored == larger());
        return PHOTO_END;
    }
    EXPECT(which == REPEAT || which == BUSY);
    EXPECT(kind == (at + (which == BUSY)) % 3 && !gameStackActive());
    photoWant(); /* neither replaces the copy nor queues another wish */
    steps++;
    if (steps == 1) return PHOTO_SAME;
    return steps < 4 ? PHOTO_REDRAW : PHOTO_END;
}

static void tick(void) { game.ticks++; }

static void ask(void) {
    if (which == CONTROL) return;
    if (which == SCRIPT) {
        photoTick();
        return;
    }
    photoWant();
    if (which == MOVIE) {
        /* No frame points in a movie. The event pump expires the wish. */
        SDL_Delay(1010);
        photoTick();
        EXPECT(notices == 1);
    }
}

static void picture(void) {
    checkPaused();
    EXPECT(gameStackActive() && pcPhotoDrawing());
    EXPECT(!memcmp(&game, &original, sizeof game));
    EXPECT(clockHold == 1 && clockDefer == 1);
    draws++;
    if (which == SHUTTER) {
        if (draws == 1) {
            photoSetView(&(PhotoView){.turn = 37});
            photoSetHide(PHOTO_HIDE_PARTY);
        } else {
            EXPECT(photoTaking() && !photoTake());
            EXPECT(photoView()->turn == 37 && photoHide() == PHOTO_HIDE_PARTY);
            EXPECT(putsBack == draws && shown == 1 && steps == 1);
            if (restored) EXPECT(scale == 2 && saves == 1);
            else {
                EXPECT(scale == (shotCase == SMALLER ? 2 : 2 * multiplier() - selected));
                if (shotCase == WIDE_LOST && !selected) scale = 1;
                if (shotCase == ABANDON) pcPhotoPoint(PC_PHOTO_ROOM);
            }
        }
    }
    photoWant();
    /* Even an abandoned picture can have nested both clock scopes. */
    hwClockHold(1);
    hwClockDefer(1);
    if (which >= POLL && which <= MISSED) game.seed++; /* undo partial work too */
    if (which == MISSED) {
        pcPhotoPoint(PC_PHOTO_BATTLE);
        abort();
    }
    if (which == DEADLINE) {
        SDL_Delay(510);
        hwYield();
        abort();
    }
    if (which == POLL || which == YIELD || which == WAIT) {
        while (++spins <= 10000) {
            if (which == POLL) VSync(-1);
            if (which == YIELD) hwYield();
            if (which == WAIT) hwWaitVSync();
        }
        abort();
    }
    EXPECT(VSync(0) == 0 && VSync(2) == 0);
    EXPECT((uint32_t)VSync(-1) == frozenCount);
    EXPECT((uint32_t)VSync(-1) == frozenCount);
    EXPECT(hwWaitVSync() == frozenCount && hwWaitVSyncSince(0) == frozenCount);
    hwYield();
    hwBusy(0.01);
    hwSafePoint();
    checkPaused();
}

static void play(void) {
    volatile uint32_t local = 927;
    ResetCallback();
    VSyncCallback(tick);
    for (int i = 0; i < 140; i++) {
        if (i == at) ask();
        hwClockHold(1);
        hwClockDefer(1);
        int drawing = pcPhotoPoint(i % 3);
        EXPECT(drawing == pcPhotoDrawing());
        if (drawing) {
            EXPECT(i == at + (which == BUSY));
            picture();
        } else {
            EXPECT(!photoActive() && !pausedAt && !muted);
            EXPECT(clockHold == 1 && clockDefer == 1);
        }
        hwClockHold(0);
        hwClockDefer(0);
        game.seed = game.seed * 1664525u + 1013904223u;
        local = local * 69069u + game.seed;
        game.sum ^= local;
        game.count++;
        VSync(i % 2 ? 0 : 2);
        VSync(-1);
        if (which != CONTROL) {
            EXPECT(game.seed == control[i].game.seed && local == control[i].local);
            EXPECT(game.sum == control[i].game.sum);
        }
        DISPENV shows = {.disp = {0, 256, 320, 240}};
        pcPhotoDrawn(&shows);
        EXPECT(!drawing);
        if (which == CONTROL) {
            control[i].game = game;
            control[i].local = local;
            control[i].vblank = hwVSyncCount();
            control[i].points = hwGameSafePoints;
            control[i].time = hwNow();
        } else {
            EXPECT(!memcmp(&game, &control[i].game, sizeof game));
            EXPECT(hwVSyncCount() == control[i].vblank && hwNow() == control[i].time);
            EXPECT(hwGameSafePoints == control[i].points);
        }
    }
}

/* The real clock must stay anchored throughout a hold as well. Here the
 * original stack owns neither clock scope, and there is no step function. */
static void realFrame(void) {
    photoWant();
    if (pcPhotoPoint(PC_PHOTO_ROOM)) {
        checkPaused();
        hwClockHold(1);
        hwClockDefer(1);
        SDL_Delay(2);
        hwSafePoint();
        hwWaitVSyncSince(0);
        checkPaused();
        DISPENV shows = {.disp = {0, 256, 320, 240}};
        pcPhotoDrawn(&shows);
        abort();
    }
    EXPECT(!pausedAt && !muted && !clockHold && !clockDefer);
    double now = hwNow();
    SDL_Delay(2);
    EXPECT(hwNow() > now);
}

static void run(int scenario, int frame) {
    which = scenario;
    at = frame;
    begun = ended = frames = results = reported = 0;
    photoSetStep(which == REPEAT || which == BUSY || which == SHUTTER ? step : NULL);
    game = (Game){.seed = 12345};
    parks = takes = putsBack = drops = draws = shown = repeats = steps = holds = 0;
    copied = cameraCalls = battleCalls = inputCalls = forgot = 0;
    sceneCalls = hiresCalls = 0;
    wideCalls = gp0Calls = 0;
    stops = closed = notices = spins = attempts = 0;
    note = "";
    queueCount = queueSeq = vblankCount = hwGameSafePoints = 0;
    etcSoftReset();
    EXPECT(!testSetEnv("XG_SLOWDOWN", which == SLOW ? "1" : ""));
    EXPECT(hwInit());
    if (which == REAL) {
        hwSetSteppedClock(0, 0);
        gameStackRun(realFrame);
        checkForgot();
        EXPECT(takes == 1 && putsBack == 3 && drops == 1 && holds == 1 && shown == 2);
        EXPECT(begun == 1 && ended == 1 && frames == 3 && repeats == 1);
        EXPECT(results == 3 && reported == 1);
        return;
    }
    gameStackRun(play);
    checkForgot();
    EXPECT(game.count == 140 && game.ticks == 210);
    EXPECT(!photoActive() && !muted && !pausedAt && !clockHold && !clockDefer);
    int screen = which >= POLL && which <= NO_SCREEN;
    EXPECT(begun == screen && ended == screen && !frames);
    if (which == NO_SCREEN) {
        EXPECT(!draws && !shown && !holds && takes == 1 && drops == 1 && putsBack == 1);
        EXPECT(notices == 1 && !strcmp(note, "No photo here"));
        return;
    }
    if (which == CONTROL || which >= ONLINE) {
        EXPECT(!cameraCalls && !battleCalls && !inputCalls);
        EXPECT(!sceneCalls && !hiresCalls);
        EXPECT(!wideCalls && !gp0Calls);
        EXPECT(!draws && !shown && !drops && !holds);
        EXPECT(parks == (which == MEMORY) && takes == parks);
        EXPECT(notices == (which != CONTROL));
        if (which == ONLINE || which == CONNECTING) EXPECT(!strcmp(note, "No photo in online play"));
        else if (which == MEMORY) EXPECT(!strcmp(note, "Not enough memory for a photo"));
        else if (which != CONTROL) EXPECT(!strcmp(note, "No photo here"));
        return;
    }
    EXPECT(takes == 1 && drops == 1 && stops == 1);
    EXPECT(parks == draws + 1 && putsBack == parks);
    EXPECT(closed == (which == CLOSE));
    EXPECT(attempts == 1 + (which == BUSY));
    if (which == SHUTTER) {
        if (shotCase == BUSY_SCREEN || shotCase == BUSY_LARGE) {
            EXPECT(!photoTaking() && scale == 2 && !restored && !saves && !captures && !selected);
            EXPECT(busyChecks == 1 && draws == 1 && shown == 1 && !repeats && holds == 1 && steps == 1 && !notices);
        } else {
            EXPECT(!photoTaking() && scale == 2 && restored == larger() && busyChecks == 1);
            EXPECT(shown == 1 + (larger() && shotCase != ABANDON) && repeats == 1 && holds == 1);
            EXPECT(steps == 2 - (shotCase == ABANDON) && notices == (shotCase == ABANDON));
            EXPECT(saves == 1 && captures == (shotCase != ABANDON && shotCase != NO_EFFECT));
            EXPECT(refused == (shotCase == NO_RGB || shotCase == FULL || shotCase == NO_EFFECT || shotCase == ABANDON));
            int retries = shotCase == NO_EFFECT || shotCase == LAST_EFFECT ? 3 :
                          shotCase == BLUR || shotCase == LIGHT || shotCase == WIDE_LOST;
            EXPECT(selected == (larger() && shotCase != ABANDON) + retries);
        }
    } else if (which == SCRIPT || which == REPEAT || which == BUSY || which == CLOSE) {
        EXPECT(!notices && holds == 1 && draws == shown);
        EXPECT(shown == (which == CLOSE ? 1 : 3));
        int interactive = which == REPEAT || which == BUSY;
        EXPECT(steps == (interactive ? 4 : 0) && repeats == interactive);
    } else {
        EXPECT(draws == 1 && !shown && !holds);
        EXPECT(notices == 1 && !strcmp(note, "No photo here"));
        if (which == POLL || which == YIELD || which == WAIT) EXPECT(spins == 10000);
    }
}

int main(void) {
    CHECK(gameStackBase() != NULL);
    CHECK(!testSetEnv("XG_CLOCK", "step"));
    CHECK(!testSetEnv("XG_PHOTO_AT", "3:3"));
    run(CONTROL, 0);
    run(SCRIPT, 2);
    run(REPEAT, 0);
    run(REPEAT, 19);
    run(REPEAT, 38);
    for (int i = BUSY; i <= SLOW; i++) if (i != SHUTTER) run(i, 7);
    photoSetting = 3;
    CHECK(photoSize() == 1);
    for (shotCase = SCREEN; shotCase <= BUSY_LARGE; shotCase++) {
        scale = 2;
        selected = captures = saves = refused = restored = writes = described = busyChecks = 0;
        int times = shotCase == SCREEN || shotCase == BUSY_SCREEN ? 1 : multiplier();
        photoSetSize(times);
        CHECK(photoSize() == times && writes == 1);
        run(SHUTTER, 7);
        CHECK(photoSize() == times && writes == 1);
    }
    printf("photoholdtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
