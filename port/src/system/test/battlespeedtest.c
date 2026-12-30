/* Battle speed (xg-mrj.2): hw.c's game clock against the audio clock, the
 * sound driver's root counter on the audio clock (libapi.c) and the
 * controller's decisions (battlespeed.c), linked whole with their callees
 * outside the clock stubbed.
 *
 *   - until the factor first changes the audio clock is the game's time, to
 *     the bit (a run without battle speed is the same as before);
 *   - root counter 2 ticks at 240 Hz of the audio clock at every factor, its
 *     phase kept across a change; the game's vblanks keep their period, so at
 *     4x a vblank has a quarter of the ticks; the SPU's samples follow;
 *   - counter 2 from a state at 2x, including a disabled tick and its masked delivery;
 *   - on the real clock the vblanks come `factor` times as often;
 *   - the controller: off changes nothing; on, battle frames run at the
 *     chosen factor with N-1 of N pictures withheld, 1x while the battle
 *     waits for the player and for the first frames of a new name, and when
 *     the battle frames stop; the control steps 1, 2, 4 and only in a battle;
 *   - a soft reset forgets a pending roll, a retry and a name still at 1x;
 *   - on the world map, a load cancels an old Select tap and a save keeps it;
 *   - hw.c's event queue from a state (xg-89ft.88): the handlers are known
 *     before main (HW_EVENT_HANDLER), and an entry naming another function
 *     (a crafted or converted state's) is dropped, the rest a heap still.
 */
#include <math.h>
#include <SDL3/SDL.h>

/* A controllable host clock for the catch-up test. Advance one microsecond
 * per read so the real wait's final spin also terminates. */
static Uint64 fakeNs, pauseUntil;
static int fakePads, fakeShown;
static Uint64 testTicks(void) {
    if (!fakeNs) return SDL_GetTicksNS();
    fakeNs += 1000;
    return fakeNs;
}
static void testDelay(Uint64 duration) {
    if (fakeNs) fakeNs += duration;
    else SDL_DelayNS(duration);
}
#define SDL_GetTicksNS testTicks
#define SDL_DelayNS testDelay

#include "../hw.c"
#include "../libapi.c"
#include "../battlespeed.c"
#include "../fieldspeed.c"
#include "../selectchord.c"
#include "../reset.c"
#include "../gameplay.h"
#include "pc_gameplay.h"
static int checks;
#include "test/check.h"

/* hw.c's callees outside the clock: nothing of theirs is under test. */
int cpuTimingOn; /* (hw.c's weak data reference: PE links need a definition) */
int16_t musicStatusFlag;
void etcVBlank(void) {}
int pcPhotoDrawing(void) { return 0; }
int photoActive(void) { return 0; }
static int waitOwner;
int photoHoldsSelect(void) { return waitOwner == 1; }
unsigned secondTextSwapButton(void) { return waitOwner == 2 ? 0x110u : 0u; }
void padInit(void) {}
void padVBlank(void) {
    if (fakeNs) {
        fakePads++;
        fakeShown += !battleSpeedHidden();
    }
}
void quitInit(void) {}
void quitPoll(int pump) { (void)pump; }
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {
    if (pauseUntil) {
        fakeNs = pauseUntil;
        pauseUntil = 0;
    }
}
int slowdownLogVBlank(int64_t* vblank) { (void)vblank; return 0; }
int netplayActive(void) { return 0; }
int pcWideGetMode(void) { return battleSpeedInBattle() ? PC_WIDE_BATTLE : PC_WIDE_WORLDMAP; }
static uint32_t cdQueued;
uint32_t spuCdQueued(void) { return cdQueued; }

/* reset.c's hooks outside the clock and the speed controls. */
void regionalMovieEnd(void) {}
void portClearModuleBss(const char* name) { (void)name; }
void portResetModule(const char* name) { (void)name; }
void memorySoftReset(void) {}
void etcSoftReset(void) {}
int pcWideSetMode(int kind) { (void)kind; return pcWideGetMode(); }
void portStartPrepare(void) {}

/* The SPU: how far its samples went (spu.c runs to floor(hwAudioTime * rate)). */
static double spuAudio;
void spuSync(double now) {
    double a = hwAudioTime(now);
    if (a > spuAudio) spuAudio = a;
}

/* The sound driver's tick: each one's audio time. */
static int ticks, recorded;
static double tickAt[16384];
static void audioTick(void) {
    if (recorded < (int)SDL_arraysize(tickAt)) tickAt[recorded++] = hwAudioTime(hwNow());
    ticks++;
}

/* A state in memory, each chunk's place kept by its tag (savestate.c's format aside). */
struct XgState {
    int loading;
    size_t at;
    unsigned char bytes[1 << 16];
    struct {
        char tag[32];
        size_t at, n;
    } chunks[64];
    int count;
};
int xgStateLoading(const XgState* s) { return s->loading; }
int xgStateSaving(const XgState* s) { return !s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (s->at + n > sizeof s->bytes || s->count == 64) abort();
    if (s->loading) {
        memcpy(p, s->bytes + s->at, n);
    } else {
        snprintf(s->chunks[s->count].tag, sizeof s->chunks[0].tag, "%s", tag);
        s->chunks[s->count].at = s->at;
        s->chunks[s->count++].n = n;
        memcpy(s->bytes + s->at, p, n);
    }
    s->at += n;
}
size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    size_t v = n;
    xgStateIo(s, tag, &v, sizeof v);
    return v;
}
static void stateSave(XgState* s) {
    memset(s, 0, sizeof *s);
    hwStateIo(s);
}
static void stateLoad(XgState* s) {
    s->loading = 1;
    s->at = 0;
    hwStateIo(s);
}
static Pending* stateQueue(XgState* s, int* n) {
    for (int i = 0; i < s->count; i++) {
        if (strcmp(s->chunks[i].tag, "queue") == 0) {
            *n = (int)(s->chunks[i].n / sizeof(Pending));
            return (Pending*)(s->bytes + s->chunks[i].at);
        }
    }
    *n = 0;
    return NULL;
}

/* A function of the handlers' type that queues nothing: a crafted state's. */
static int strangerRan;
static void stranger(void* arg) {
    (void)arg;
    strangerRan++;
}

/* The queue of a state that names `stranger` and no function at all: those
 * two entries dropped on load, the rest delivered in their order; a state of
 * handlers alone loads as it was. The queue as it was after. */
static int queueFromState(void) {
    static XgState was, crafted;
    stateSave(&was);
    int n0;
    Pending* q0 = stateQueue(&was, &n0);
    CHECK(q0 != NULL && n0 == queueCount && n0 >= 1);
    double t = hwNow() + 100; /* (nothing of these runs: the queue goes back before the clock moves) */
    for (int i = 0; i < 6; i++) {
        hwScheduleAt(t + (i % 3), i % 2 ? counterInterrupt : deliverPending, NULL);
    }
    stateSave(&crafted);
    int n;
    Pending* q = stateQueue(&crafted, &n);
    CHECK(q != NULL && n == n0 + 6);
    int strangers = 0;
    for (int i = 0; i < n; i++) {
        if (q[i].at >= t && strangers < 2) {
            q[i].fn = strangers++ ? NULL : stranger;
        }
    }
    CHECK(strangers == 2 && !isHandler(stranger) && !isHandler(NULL));
    stateLoad(&crafted);
    CHECK(queueCount == n - 2);
    Pending last = {-INFINITY, 0, NULL, NULL}, e;
    int popped = 0;
    while (popDue(INFINITY, &e)) {
        CHECK(isHandler(e.fn) && e.fn != stranger && !before(&e, &last));
        last = e;
        popped++;
    }
    CHECK(popped == n - 2 && strangerRan == 0);
    stateLoad(&was);
    CHECK(queueCount == n0 && memcmp(queue, q0, (size_t)n0 * sizeof *queue) == 0);
    return 0;
}

/* The two sound ticks after the speed change, in game time. Count any extras too. */
typedef struct {
    int count;
    double at[2];
    s32 startCount, endCount;
} CounterTrace;
static CounterTrace trace;
static void counterTick(void) {
    if (trace.count < 2) trace.at[trace.count] = hwNow();
    trace.count++;
}

static void saveCounterState(XgState* s) {
    stateSave(s);
    apiStateIo(s);
}

/* The uninterrupted run, then the rest of it from each state it left.
 * P is one audio period. At V half of one remains, a whole P of game time
 * at 2x. Allow 1e-12 s for rounding, well below one stepped safe point. */
static int counterFromState(int disable) {
    static XgState atV, pending, masked;
    const double p = 1.0 / 240, v = nextVBlank, t = v + 1.5 * p;
    trace = (CounterTrace){0};
    s32 ev = OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)counterTick);
    CHECK(ev != -1);
    stepNow = v - 1.5 * p - STEP_SAFE_POINT_COST; /* SetRCnt takes the last step */
    CHECK(SetRCnt(2, 0x44E8, 0x1000) && StartRCnt(2) && EnableEvent((u32)ev));
    CHECK(hwWaitVSync() == 1 && hwNow() == v && hwGameSpeed() == 1);
    CHECK(trace.count == 1 && fabs(trace.at[0] - (v - 0.5 * p)) < 1e-12);
    hwSetGameSpeed(2);
    saveCounterState(&atV);

    CounterTrace uninterrupted = {0};
    XgState* from[] = {NULL, &atV, &pending, &masked};
    for (int i = 0; i < (disable ? 4 : 2); i++) {
        XgState* s = from[i];
        trace = (CounterTrace){0};
        if (s) {
            /* The queue has run on. Leave it a stopped generation and a closed slot. */
            CHECK(StopRCnt(2) && CloseEvent((u32)ev));
            hwSetGameSpeed(1);
            stateLoad(s);
            apiStateIo(s);
        }
        CHECK(hwGameSpeed() == 2);
        if (!s || s == &atV) {
            CHECK(hwNow() == v);
            trace.startCount = GetRCnt(2);
            CHECK(trace.startCount == 8822);
            if (s) CHECK(trace.startCount == uninterrupted.startCount);
            hwBusy(v + 0.5 * p - hwNow()); /* the old generation's target */
            CHECK(trace.count == 0);
            if (disable) {
                CHECK(DisableEvent((u32)ev));
                hwBusy(t - hwNow());
                if (!s) saveCounterState(&pending);
            }
        }
        if (disable) {
            if (s != &masked) {
                CHECK(fabs(hwNow() - t) < 1e-12 && trace.count == 0);
                EnterCriticalSection();
                CHECK(EnableEvent((u32)ev));
                if (!s) saveCounterState(&masked);
            }
            /* Enter costs one step, Enable two with a pending tick. The
             * unmask delivers it on the fourth, before Exit's own step. */
            CHECK(critical && maskDepth == 1 && trace.count == 0);
            CHECK(fabs(hwNow() - (t + 3e-6)) < 1e-12);
            ExitCriticalSection();
            CHECK(trace.count == 1 && fabs(trace.at[0] - (t + 4e-6)) < 1e-12);
        }
        hwBusy(v + 3.5 * p - hwNow());
        CHECK(trace.count == 2);
        if (!disable) CHECK(fabs(trace.at[0] - (v + p)) < 1e-12);
        CHECK(fabs(trace.at[1] - (v + 3 * p)) < 1e-12);
        trace.endCount = GetRCnt(2);
        CHECK(trace.endCount == 4412 && trace.count == 2);
        if (!s) {
            uninterrupted = trace;
        } else {
            CHECK(trace.count == uninterrupted.count && trace.endCount == uninterrupted.endCount);
            CHECK(trace.at[0] == uninterrupted.at[0] && trace.at[1] == uninterrupted.at[1]);
        }
    }
    return 0;
}

/* Two handlers that only record who ran (xg-ts64): events due at the same
 * time run in the order they were queued (hw.h), checked by identity through
 * deliverDue, not by the heap's own comparator. */
static char fifoWho[8];
static intptr_t fifoTag[8];
static int fifoLogged;
static void fifoRecord(char who, void* arg) {
    if (fifoLogged < 8) {
        fifoWho[fifoLogged] = who;
        fifoTag[fifoLogged] = (intptr_t)arg;
    }
    fifoLogged++;
}
static void recordA(void* arg) { fifoRecord('A', arg); }
HW_EVENT_HANDLER(recordA)
static void recordB(void* arg) { fifoRecord('B', arg); }
HW_EVENT_HANDLER(recordB)

/* Two events queued for one time T (`first`'s, then `second`'s) before the
 * queued vblank: none runs before T, both at T in the order queued, none again. */
static int equalTimeFifo(double t, HwEvent first, intptr_t firstTag, char firstWho, HwEvent second,
                         intptr_t secondTag, char secondWho) {
    int logged = fifoLogged;
    CHECK(queueCount == 1 && queue[0].fn == vblankInterrupt && t < nextVBlank && hwNow() < t);
    hwScheduleAt(t, first, (void*)firstTag);
    CHECK(queueCount == 2);
    hwScheduleAt(t, second, (void*)secondTag);
    CHECK(queueCount == 3);
    CHECK(deliverDue(nextafter(t, -INFINITY)) == 0 && fifoLogged == logged && queueCount == 3);
    CHECK(deliverDue(t) == 2 && fifoLogged == logged + 2);
    CHECK(fifoWho[logged] == firstWho && fifoTag[logged] == firstTag);
    CHECK(fifoWho[logged + 1] == secondWho && fifoTag[logged + 1] == secondTag);
    CHECK(deliverDue(t) == 0 && fifoLogged == logged + 2);
    CHECK(queueCount == 1 && queue[0].fn == vblankInterrupt && queue[0].at == nextVBlank);
    return 0;
}

static int vblanks(int n) {
    for (int i = 0; i < n; i++) hwWaitVSync();
    return n;
}

static unsigned selectSample(unsigned live) {
    hwWaitVSync();
    return selectChordFilter(live);
}

/* Field speed owns Select on the world map. A load can come after the
 * vblank's pad sample, before Select is released or partway through a tap. */
static int selectAcrossLoad(void) {
    vblanks(BATTLE_GAP + 1);
    fieldSpeedSetChosen(1);
    CHECK(stepClock && pcWideGetMode() == PC_WIDE_WORLDMAP && speedControlHoldsSelect());
    CHECK(selectSample(0) == 0);
    XgState snapshot = {0};
    battleSpeedStateIo(&snapshot);

    const struct {
        const char* name;
        int loads, released, heldAfter;
    } cases[] = {
        {"pending", 1, 0, 0},
        {"two loads", 2, 0, 0},
        {"tap in progress", 1, 1, 0},
        {"still held", 1, 0, 3},
    };
    int failures = 0;
    for (int i = 0; i < (int)SDL_arraysize(cases); i++) {
        CHECK(selectSample(0x100) == 0);
        if (cases[i].released) CHECK(selectSample(0) == 0x100);
        for (int n = 0; n < cases[i].loads; n++) {
            snapshot.loading = 1;
            snapshot.at = 0;
            battleSpeedStateIo(&snapshot);
        }
        /* heldAfterMenu supplies zeros. Even with live samples, the old
         * press must stay hidden through its release. */
        for (int v = 1; v <= cases[i].heldAfter + 7; v++) {
            unsigned out = selectSample(v <= cases[i].heldAfter ? 0x100 : 0);
            EXPECTF(out == 0, "%s, vblank %d got %#x", cases[i].name, v, out);
        }
    }

    /* A fresh press gives all six samples, even across a save. */
    for (int save = 0; save <= 1; save++) {
        CHECK(selectSample(0x100) == 0);
        if (save) {
            memset(&snapshot, 0, sizeof snapshot);
            battleSpeedStateIo(&snapshot);
        }
        for (int v = 1; v <= 6; v++) CHECK(selectSample(0) == 0x100);
        CHECK(selectSample(0) == 0);
    }
    settingsUnset("field_speed");
    return failures != 0;
}

/* Count the gaps since `from`, each 1/240 s of the audio clock to its
 * rounding. A short trace or an uneven gap fails the whole window. */
static int evenTicks(int from, int report) {
    if (from < 0) return 0;
    if (ticks > recorded) {
        if (report) fprintf(stderr, "recorded %d of %d sound ticks\n", recorded, ticks);
        return 0;
    }
    double period = 0x44E8 / (HW_CPU_HZ / 8);
    int compared = 0;
    for (int i = from + 1; i < ticks; i++) {
        double gap = tickAt[i] - tickAt[i - 1];
        if (fabs(gap - period) > 2e-6) {
            if (report) fprintf(stderr, "tick %d: %.9f after the last (%.9f)\n", i, gap, period);
            return 0;
        }
        compared++;
    }
    return compared;
}

/* A battle frame each vblank for n vblanks; the factors and pictures seen. */
static int frames(int n, int wait, unsigned text, int* fourx, int* shown) {
    *fourx = *shown = 0;
    for (int i = 0; i < n; i++) {
        battleSpeedBattleFrame(wait, text);
        hwWaitVSync();
        *fourx += hwGameSpeed() == 4;
        *shown += !battleSpeedHidden();
    }
    return n;
}

/* The extras' battleMain and first frame, in a world with no vblank. */
static void previewBattle(void) {
    HwPart hw;
    hwWorldPartInit(&hw);
    hwWorldPartSwap(&hw);
    pcGameplayBattleStart(0, 1);
    pcTransitionBattle(0);
    battleSpeedBattleFrame(1, 6);
    hwWorldPartSwap(&hw);
    hwWorldPartFree(&hw);
}

static int previewIsolation(void) {
    /* A random battle paused one vblank into a group of four pictures. */
    CHECK(hwGameSpeed() == 1 && !battleSpeedHidden());
    battleSpeedSetChosen(4);
    pcGameplayRandomBattle(3);
    pcGameplayBattleStart(3, 0);
    battleSpeedBattleFrame(0, 0);
    uint32_t n = hwWaitVSync();
    CHECK(hwGameSpeed() == 4 && battleSpeedHidden());
    previewBattle();
    CHECK(hwVSyncCount() == n);
    CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
    for (uint32_t i = 1; i <= 3; i++) {
        battleSpeedBattleFrame(0, 0);
        CHECK(hwWaitVSync() == n + i);
        CHECK(hwGameSpeed() == 4 && battleSpeedHidden() == (i < 3));
    }

    /* Between the next roll and its loader: keep both the transition and the roll. */
    vblanks(BATTLE_GAP + 1);
    CHECK(!battleSpeedInBattle() && hwGameSpeed() == 1 && !battleSpeedHidden());
    transitionSpeedSetChosen(1);
    pcGameplayRandomBattle(3);
    pcTransitionBattle(1);
    n = hwVSyncCount();
    previewBattle();
    CHECK(hwWaitVSync() == n + 1);
    CHECK(hwGameSpeed() == 4 && !battleSpeedInBattle());
    pcGameplayBattleStart(3, 0);
    CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
    pcTransitionBattle(0);
    battleSpeedSetChosen(0);
    hwWaitVSync();
    CHECK(hwGameSpeed() == 1 && !battleSpeedHidden());
    settingsUnset("speedup_transitions");
    return 0;
}

/* A new boot takes many vblanks but no battle frames. */
static int battleReset(void) {
    int failures = 0;
    CHECK(stepClock && hwGameSpeed() == 1 && !battleSpeedInBattle());
    battleSpeedSetChosen(4);

    /* Reset during the music wait. A script (op 0x71) asks for the same config. */
    pcGameplayRandomBattle(3);
    portSoftReset();
    vblanks(600);
    pcGameplayBattleStart(3, 0);
    battleSpeedBattleFrame(0, 0);
    hwWaitVSync();
    EXPECT(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
    EXPECT(hwGameSpeed() == 1 && !battleSpeedHidden());

    /* Reset in bootGame before a scripted retry reaches battleMain. */
    pcGameplayBattleStart(7, 0);
    pcGameplayBattleRetryClass();
    portSoftReset();
    vblanks(600);
    pcGameplayRandomBattle(3);
    pcGameplayBattleStart(3, 0);
    battleSpeedBattleFrame(0, 0);
    hwWaitVSync();
    EXPECT(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
    EXPECT(hwGameSpeed() == 4 && battleSpeedHidden());

    /* Reset with the monster's name up (window 5 and label 0). */
    pcGameplayRandomBattle(3);
    pcGameplayBattleStart(3, 0);
    battleSpeedBattleFrame(0, 6);
    hwWaitVSync();
    CHECK(hwGameSpeed() == 1 && !battleSpeedHidden());
    portSoftReset();
    EXPECT(!battleSpeedInBattle() && battleText == 0);
    vblanks(600);
    pcGameplayRandomBattle(3);
    pcGameplayBattleStart(3, 0);
    CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
    for (int i = 1; i <= 4; i++) {
        battleSpeedBattleFrame(0, 0);
        hwWaitVSync();
        EXPECTF(hwGameSpeed() == 4 && battleSpeedHidden() == (i < 4),
                "frame %d got %dx hidden %d", i, hwGameSpeed(), battleSpeedHidden());
    }

    /* The same name bits in the new battle still get exactly 45 frames. */
    for (int i = 1; i <= 46; i++) {
        battleSpeedBattleFrame(0, 6);
        hwWaitVSync();
        CHECK(hwGameSpeed() == (i <= 45 ? 1 : 4) && battleSpeedHidden() == (i > 45));
    }

    /* Reset on a hidden picture. The next vblank shows the kernel's first. */
    double audio = hwAudioTime(hwNow());
    portSoftReset();
    CHECK(battleSpeedChosen() == 4 && hwAudioTime(hwNow()) == audio);
    CHECK(battleSpeedHidden() && sinceShown == 1);
    hwWaitVSync();
    CHECK(hwGameSpeed() == 1 && !battleSpeedHidden() && !battleSpeedInBattle());
    battleSpeedSetChosen(0);
    return failures != 0;
}

/* Preempt the game thread just after the first safe point samples its
 * clock. A refresh may cross several hidden ticks. The main flip must
 * account for them once, without waiting for another deadline. */
static int catchUp(void) {
    double period = hwVSyncPeriod();
    fakeNs = 1000000000;
    hwSetSteppedClock(0, stepNow);
    battleSpeedSetChosen(4);
    battleSpeedBattleFrame(0, 0);
    hwWaitVSync();
    CHECK(hwGameSpeed() == 4 && battleSpeedHidden());
    uint64_t begin = fakeNs;
    double audio = hwAudioTime(hwNow());
    fakePads = fakeShown = 0;
    for (int i = 0; i < 12; ++i) {
        uint32_t previous = hwVSyncCount();
        int due = i % 3 == 0 ? 4 : i % 3 == 1 ? 1 : 3;
        battleSpeedBattleFrame(0, 0);
        uint64_t resume = begin + (uint64_t)((fakePads + due) * period * 0.25e9) + 50000;
        pauseUntil = resume;
        CHECK(hwWaitVSyncSince(previous) - previous == (uint32_t)due);
        CHECK(fakeNs - resume < 100000); /* no extra accelerated tick */
        CHECK(battleSpeedHidden() == ((fakePads + 1) % 4 != 0));
    }
    CHECK(fakePads == 32 && fakeShown == 8);
    CHECK(fabs((fakeNs - begin) * 1e-9 - 8 * period) < 0.0002);
    CHECK(fabs(hwAudioTime(hwNow()) - audio - 8 * period) < 0.0002);
    int fast, shown;
    frames(2, 1, 0, &fast, &shown);
    CHECK(fast == 0 && shown == 2);
    frames(TEXT_HOLD, 0, 1, &fast, &shown);
    CHECK(fast == 0 && shown == TEXT_HOLD);
    frames(4, 0, 1, &fast, &shown);
    CHECK(fast == 4 && shown == 1);
    battleSpeedSetChosen(0);
    frames(1, 0, 0, &fast, &shown);
    CHECK(!fast && shown == 1);
    hwSetSteppedClock(1, hwNow());
    fakeNs = 0;
    return 0;
}

/* The C runtime's environment too: on Windows getenv does not see SDL's. */
static void setEnv(const char* key, const char* value) {
#ifdef _WIN32
    _putenv_s(key, value);
#endif
    if (value[0] != '\0') SDL_setenv_unsafe(key, value, 1);
    else SDL_unsetenv_unsafe(key);
}

int main(void) {
    /* the queue's handlers, named before main (HW_EVENT_HANDLER): none of libapi.c's is queued yet */
    CHECK(isHandler(counterInterrupt) && isHandler(deliverPending));
    setEnv("XG_CLOCK", "step");
    setEnv("XG_SETTINGS", "none");
    setEnv("XG_BATTLE_SPEED", "");
    setEnv("XG_FIELD_SPEED", "");
    setEnv("XG_SPEEDUP_TRANSITIONS", "");
    CHECK(SDL_Init(0));
    CHECK(hwInit() && stepClock && isHandler(vblankInterrupt)); /* (hw.c's own, named there) */
    /* Equal-time events in the order queued (xg-ts64), at explicit times before the one queued vblank. */
    CHECK(queueCount == 1 && queue[0].fn == vblankInterrupt && queue[0].at == nextVBlank && nextVBlank > hwNow());
    double fifoT = hwNow() + hwVSyncPeriod() / 2, fifoT2 = hwNow() + hwVSyncPeriod() * 3 / 4;
    CHECK(fifoT < fifoT2 && fifoT2 < nextVBlank);
    if (equalTimeFifo(fifoT, recordA, 0x11, 'A', recordB, 0x22, 'B')) return 1;
    if (equalTimeFifo(fifoT2, recordB, 0x22, 'B', recordA, 0x11, 'A')) return 1;
    CHECK(fifoLogged == 4);
    /* The battle of these checks is a random one, the saved speed's (xg-mrj.7:
     * a scripted one keeps a speed of its own, storyspeedtest.c). */
    pcGameplaySetBattleClass(GAMEPLAY_BATTLE_RANDOM);

    /* The audio clock is the game's time until the factor changes. */
    for (double t = 0; t < 100; t += 0.37) {
        CHECK(hwAudioTime(t) == t && hwAudioToGame(t) == t);
    }
    CHECK(hwGameSpeed() == 1);

    /* The sound driver's set-up (src/main/sound.c initSoundSystem). */
    s32 ev = OpenEvent(0xF2000002, 2, 0x1000, (void*)audioTick);
    CHECK(SetRCnt(0xF2000002, 0x44E8, 0x1000) && StartRCnt(0xF2000002));
    CHECK(EnableEvent((u32)ev));
    if (queueFromState()) return 1;

    /* Off: battle frames change nothing (no factor, no picture withheld). */
    int fourx, shown;
    frames(240, 0, 0, &fourx, &shown);
    CHECK(fourx == 0 && shown == 240 && hwGameSpeed() == 1);
    CHECK(hwAudioTime(hwNow()) == hwNow());
    CHECK(battleSpeedStep() == 0 && battleSpeedChosen() == 0); /* the control does nothing either */

    /* 1x: 240 ticks a second of the game's time, 4.01 a vblank. */
    vblanks(60);
    int t0 = ticks;
    double g0 = hwNow(), a0 = spuAudio;
    vblanks(600);
    double seconds = hwNow() - g0;
    CHECK(fabs((ticks - t0) - 240 * seconds) <= 1);
    CHECK(fabs((spuAudio - a0) - seconds) < 1e-3);

    /* 4x (the controller, battle frames coming): the vblanks keep their
     * period on the game's clock, the ticks and the SPU a quarter of the rate
     * there: 240 Hz of audio time still, with no jump in the ticks' phase at
     * the change. */
    int before = ticks;
    battleSpeedSetChosen(4);
    frames(1, 0, 0, &fourx, &shown);
    CHECK(hwGameSpeed() == 4 && fourx == 1);
    double now = hwNow();
    CHECK(fabs(hwAudioToGame(hwAudioTime(now + 1.5)) - (now + 1.5)) < 1e-9);
    t0 = ticks;
    g0 = hwNow();
    a0 = spuAudio;
    double v0 = hwVSyncPeriod();
    uint32_t c0 = hwVSyncCount();
    frames(600, 0, 0, &fourx, &shown);
    seconds = hwNow() - g0;
    CHECK(fourx == 600 && shown == 150);
    CHECK(hwVSyncCount() - c0 == 600 && fabs(seconds - 600 * v0) < 2 * v0);
    CHECK(fabs((ticks - t0) - 240 * seconds / 4) <= 1);
    CHECK(fabs((spuAudio - a0) - seconds / 4) < 1e-3);
    int gaps = evenTicks(before - 1, 1);
    CHECK(gaps == ticks - before && gaps == 606);

    /* GetRCnt counts on the audio clock: within one tick, from 0 to 0x44E7. */
    s32 r = GetRCnt(0xF2000002);
    CHECK(r >= 0 && r < 0x44E8);

    /* 2x, then off (1x): the audio clock goes on from where it was. */
    before = ticks;
    battleSpeedSetChosen(2);
    frames(300, 0, 0, &fourx, &shown);
    CHECK(hwGameSpeed() == 2 && shown == 150);
    battleSpeedSetChosen(0);
    frames(1, 0, 0, &fourx, &shown);
    CHECK(hwGameSpeed() == 1);
    double a1 = hwAudioTime(hwNow()), g1 = hwNow();
    t0 = ticks;
    vblanks(300);
    CHECK(fabs((hwAudioTime(hwNow()) - a1) - (hwNow() - g1)) < 1e-9); /* an audio second a game second again */
    CHECK(fabs((ticks - t0) - 240 * (hwNow() - g1)) <= 1);
    gaps = evenTicks(before - 1, 1);
    CHECK(gaps == ticks - before && gaps == 1806);

    /* Reject a missing last tick and a 10 us shift of the first tick back at 1x. */
    recorded--;
    CHECK(!evenTicks(before - 1, 0));
    recorded++;
    CHECK(t0 > 4096 && t0 >= before && t0 < ticks);
    double saved = tickAt[t0];
    tickAt[t0] += 10e-6;
    CHECK(!evenTicks(before - 1, 0));
    tickAt[t0] = saved;
    CHECK(evenTicks(before - 1, 1) == gaps);

    hwSetGameSpeed(9);
    CHECK(hwGameSpeed() == HW_GAME_SPEED_MAX);
    hwSetGameSpeed(1);

    /* The controller, on at 4x. */
    battleSpeedSetChosen(4);
    CHECK(battleSpeedChosen() == 4);
    frames(8, 0, 0, &fourx, &shown); /* the first frame's vblank sets the factor */
    CHECK(fourx == 8);
    frames(400, 0, 0, &fourx, &shown);
    CHECK(fourx == 400 && shown == 100); /* one picture in four */
    /* Waiting for the player: 1x, every picture. */
    frames(100, 1, 0, &fourx, &shown);
    CHECK(fourx == 0 && shown == 100);
    /* A new name: TEXT_HOLD frames at 1x, then 4x with the name still up. */
    frames(TEXT_HOLD, 0, 0x4, &fourx, &shown);
    CHECK(fourx == 0);
    frames(100, 0, 0x4, &fourx, &shown);
    CHECK(fourx == 100);
    /* Another name besides it: held again (TEXT_HOLD from its start); the
     * first one going away holds nothing. */
    frames(10, 0, 0x6, &fourx, &shown);
    CHECK(fourx == 0);
    frames(TEXT_HOLD - 10, 0, 0x2, &fourx, &shown);
    CHECK(fourx == 0);
    frames(100, 0, 0x2, &fourx, &shown);
    CHECK(fourx == 100);
    /* CD audio streaming: 1x until CD_AUDIO_HOLD vblanks after it stops. */
    cdQueued = 100;
    frames(50, 0, 0x2, &fourx, &shown);
    CHECK(fourx == 0);
    cdQueued = 0;
    frames(CD_AUDIO_HOLD, 0, 0x2, &fourx, &shown);
    CHECK(fourx == 0);
    frames(50, 0, 0x2, &fourx, &shown);
    CHECK(fourx == 50);
    /* The battle's frames stop (its end, a load): 1x once BATTLE_GAP vblanks pass. */
    vblanks(BATTLE_GAP + 1);
    CHECK(hwGameSpeed() == 1 && !battleSpeedInBattle() && !battleSpeedHidden());
    CHECK(battleSpeedStep() == 0); /* outside a battle the control does nothing */

    /* The control steps 4 -> 1 -> 2 -> 4, from the key and from the pad's
     * chord, Select+R2 by default: it acts when the chord completes (all of
     * it held, one of it down now), in either order or together. */
    frames(2, 0, 0, &fourx, &shown);
    CHECK(battleSpeedStep() == 1 && battleSpeedChosen() == 1);
    CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 1 && battleSpeedChosen() == 2);
    CHECK(battleSpeedKey(SDL_SCANCODE_TAB, SDL_KMOD_LSHIFT) == 0 && battleSpeedChosen() == 2);
    battleSpeedPad(0x0002); /* R2 alone: nothing */
    CHECK(battleSpeedChosen() == 2);
    battleSpeedPad(0);
    battleSpeedPad(0x0100); /* Select alone: nothing */
    CHECK(battleSpeedChosen() == 2);
    CHECK(battleSpeedPad(0x0102) == 0x0102); /* Select held, then R2: the chord */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0x0102); /* held on: once */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0x0100); /* R2 let go and pressed again under Select: again */
    battleSpeedPad(0x0102);
    CHECK(battleSpeedChosen() == 1);
    battleSpeedPad(0);
    battleSpeedPad(0x0002); /* R2 held, then Select */
    battleSpeedPad(0x0102);
    CHECK(battleSpeedChosen() == 2);
    battleSpeedPad(0);
    battleSpeedPad(0x0102); /* both at once */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0);
    battleSpeedPad(0x0102 | 0x0800 | 0x000C); /* inside the soft reset's L1+R1+Select+Start: not the control */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0);
    battleSpeedPad(0x0101); /* rewind's Select+L2: not this chord */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0);
    frames(4, 0, 0, &fourx, &shown);
    CHECK(hwGameSpeed() == 4);

    /* The speed chord must never reach the enemy or turn display as a lone Select tap. */
    for (waitOwner = 0; waitOwner <= 2; ++waitOwner) {
        int previous = 0, combined = 0, taps = 0;
        /* R2 can go down and up between battle frames. */
        const unsigned sequence[] = {0, 0x100, 0x102, 0x100, 0, 0, 0, 0, 0, 0, 0, 0};
        battleSpeedSetChosen(1);
        for (int t = 0; t < (int)SDL_arraysize(sequence); ++t) {
            battleSpeedPad(sequence[t]);
            int delivered = selectChordFilter(sequence[t]);
            if (!(t & 1)) continue; /* the battle reads every other vblank */
            taps += pcGameplaySelectTap(previous, delivered, &combined);
            previous = delivered;
        }
        CHECK(battleSpeedChosen() == 2);
        CHECK(taps == 0);
    }
    waitOwner = 0;
    battleSpeedSetChosen(4);

    /* battle_speed_button: a button, a chord in either order, none; a name it
     * does not know is the default chord. */
    CHECK(parseButton(NULL, DEFAULT_CHORD) == 0x0102 && parseButton("", DEFAULT_CHORD) == 0x0102);
    CHECK(parseButton("select+r2", DEFAULT_CHORD) == 0x0102 && parseButton("R2+Select", DEFAULT_CHORD) == 0x0102);
    CHECK(parseButton("r2", DEFAULT_CHORD) == 0x0002 && parseButton("l1+r1", DEFAULT_CHORD) == 0x000C &&
          parseButton(" select + l2 ", DEFAULT_CHORD) == 0x0101);
    CHECK(parseButton("none", DEFAULT_CHORD) == 0 && parseButton("triangle", DEFAULT_CHORD) == 0x0102 &&
          parseButton("select+", DEFAULT_CHORD) == 0x0102);
    settingsSet("battle_speed_button", "r1");
    battleSpeedPad(0x0102); /* the default chord no longer acts */
    CHECK(battleSpeedChosen() == 4);
    battleSpeedPad(0x0008);
    CHECK(battleSpeedChosen() == 1);
    battleSpeedPad(0);
    settingsSet("battle_speed_button", "none");
    battleSpeedPad(0x010F);
    CHECK(battleSpeedChosen() == 1);
    battleSpeedPad(0);
    settingsUnset("battle_speed_button");
    battleSpeedSetChosen(4);

    /* The enemy info window's Select (gameplay.c): a lone Select toggles it on
     * its release; with a shoulder button it is a chord and toggles nothing. */
    int chord = 0;
    CHECK(!pcGameplaySelectTap(0, 0x0100, &chord) && pcGameplaySelectTap(0x0100, 0, &chord));
    CHECK(!pcGameplaySelectTap(0, 0x0100, &chord) && !pcGameplaySelectTap(0x0100, 0x0102, &chord) &&
          !pcGameplaySelectTap(0x0102, 0x0100, &chord) && !pcGameplaySelectTap(0x0100, 0, &chord));
    CHECK(!pcGameplaySelectTap(0, 0x0002, &chord) && !pcGameplaySelectTap(0x0002, 0x0102, &chord) &&
          !pcGameplaySelectTap(0x0102, 0x0002, &chord) && !pcGameplaySelectTap(0x0002, 0, &chord));
    CHECK(!pcGameplaySelectTap(0, 0x0101, &chord) && !pcGameplaySelectTap(0x0101, 0, &chord)); /* rewind's */
    CHECK(!pcGameplaySelectTap(0, 0x0100, &chord) && pcGameplaySelectTap(0x0100, 0, &chord)); /* lone again */
    CHECK(!pcGameplaySelectTap(0, 0x0140, &chord) && !pcGameplaySelectTap(0x0140, 0x0040, &chord)); /* face */

    /* Off again: 1x at the next vblank. */
    battleSpeedSetChosen(0);
    frames(4, 0, 0, &fourx, &shown);
    CHECK(fourx == 0 && hwGameSpeed() == 1);

    if (previewIsolation()) return 1;
    CHECK(catchUp() == 0);
    if (selectAcrossLoad()) return 1;
    if (battleReset()) return 1;

    /* The real clock: at 4x the game's time runs four times real time. */
    double was = hwNow();
    stepClock = 0;
    startNs = SDL_GetTicksNS();
    startAt = was;
    hwSetGameSpeed(4);
    uint64_t r0 = SDL_GetTicksNS();
    double h0 = hwNow();
    SDL_DelayNS(50000000);
    double ratio = (hwNow() - h0) / ((double)(SDL_GetTicksNS() - r0) * 1e-9);
    CHECK(fabs(ratio - 4) < 0.02);
    hwSetGameSpeed(1);
    r0 = SDL_GetTicksNS();
    h0 = hwNow();
    SDL_DelayNS(20000000);
    ratio = (hwNow() - h0) / ((double)(SDL_GetTicksNS() - r0) * 1e-9);
    CHECK(fabs(ratio - 1) < 0.02);

    /* Last, with a fresh stepped clock, queue and API for each branch. */
    for (int disable = 0; disable <= 1; disable++) {
        HwPart hw = {.stepClock = 1, .gameSpeed = 1};
        ApiPart api;
        hwWorldPartSwap(&hw);
        apiWorldPartInit(&api);
        apiWorldPartSwap(&api);
        spuAudio = 0;
        vblankCount = 0;
        nextVBlank = hwVSyncPeriod();
        hwScheduleAt(nextVBlank, vblankInterrupt, NULL);
        int failed = counterFromState(disable);
        apiWorldPartSwap(&api);
        hwWorldPartSwap(&hw);
        hwWorldPartFree(&hw);
        if (failed) return 1;
    }

    SDL_Quit();
    printf("Battle speed: %d checks passed (%d sound ticks)\n", checks, ticks);
    return 0;
}
