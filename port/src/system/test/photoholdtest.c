/* Real stack switches, VSync and interrupt queue. Compare every frame of
 * each run with the uninterrupted game, including 100 after the hold. */
#include <SDL3/SDL.h>
#include "pc_photo.h"
#include "../hw.c" /* observe pausedAt and the nesting of the clock scopes */
#include "../gamestack.h"
#include "../pad.h"
#include "statehostile.h" /* a small in-memory XgState, loaded unchanged */
#include "test/env.h"

enum { CONTROL, SCRIPT, REPEAT, BUSY, POLL, YIELD, WAIT, DEADLINE, MISSED, CLOSE, REAL, ONLINE, MOVIE, CARD, MEMORY, SLOW };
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
static int copied, cameraCalls, inputCalls;
static int sceneCalls, hiresCalls;
static int wideCalls, gp0Calls;
static int muted, stops, closePending, closed, notices, spins, attempts;
static const char* note;
static double frozen;
static uint32_t frozenCount;
static uint64_t pauseStart;
static void* sp;
static unsigned char* low;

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
void padCameraHold(int put) {
    EXPECT(cameraCalls == inputCalls + 1);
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

static void checkHolds(void) {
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
    shown++;
}
void gpuPresentMenu(const char* shot) {
    checkPaused();
    EXPECT(!shot && !gameStackActive());
    repeats++;
}
void gpuHoldDrawn(void) { holds++; }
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
    game = (Game){.seed = 12345};
    parks = takes = putsBack = drops = draws = shown = repeats = steps = holds = 0;
    copied = cameraCalls = inputCalls = 0;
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
        photoSetStep(NULL);
        gameStackRun(realFrame);
        EXPECT(takes == 1 && putsBack == 2 && drops == 1 && holds == 1 && shown == 1);
        photoSetStep(step);
        return;
    }
    gameStackRun(play);
    EXPECT(game.count == 140 && game.ticks == 210);
    EXPECT(!photoActive() && !muted && !pausedAt && !clockHold && !clockDefer);
    if (which == CONTROL || which >= ONLINE) {
        EXPECT(!cameraCalls && !inputCalls);
        EXPECT(!sceneCalls && !hiresCalls);
        EXPECT(!wideCalls && !gp0Calls);
        EXPECT(!draws && !shown && !drops && !holds);
        EXPECT(parks == (which == MEMORY) && takes == parks);
        EXPECT(notices == (which != CONTROL));
        if (which == ONLINE) EXPECT(!strcmp(note, "No photo in online play"));
        else if (which == MEMORY) EXPECT(!strcmp(note, "Not enough memory for a photo"));
        else if (which != CONTROL) EXPECT(!strcmp(note, "No photo here"));
        return;
    }
    EXPECT(takes == 1 && drops == 1 && stops == 1);
    EXPECT(parks == draws + 1 && putsBack == parks);
    EXPECT(closed == (which == CLOSE));
    EXPECT(attempts == 1 + (which == BUSY));
    if (which == SCRIPT || which == REPEAT || which == BUSY || which == CLOSE) {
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
    photoSetStep(step);
    run(CONTROL, 0);
    run(SCRIPT, 2);
    run(REPEAT, 0);
    run(REPEAT, 19);
    run(REPEAT, 38);
    for (int i = BUSY; i <= SLOW; i++) run(i, 7);
    printf("photoholdtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
