/* The machine's time, its pending interrupts (hw.c), the BIOS events and root counters (libapi.c) and VSync's place
 * (libetc.c) from a hostile state (statehostile.h).
 *
 * The three are taken as a game has them (situations), loaded with other numbers and used as a frame of the game uses
 * them. Whatever the state says, a vblank comes, every wait ends after the vblanks it asked for, a counter's
 * interrupts leave the game its time, and the game comes past the place where the next state can be loaded. Both
 * clocks, the real one on a made-up host clock. */
#include <SDL3/SDL.h>

static Uint64 hostNs = 1000000000;
static Uint64 testTicks(void) { return hostNs += 1000; }
static void testDelay(Uint64 ns) { hostNs += ns; }
#define SDL_GetTicksNS testTicks
#define SDL_DelayNS testDelay
#include "../hw.c"
#undef SDL_GetTicksNS
#undef SDL_DelayNS
#include "../libapi.c"
#include "../libetc.c"

#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- what the three call ------------------------------------------------------------------------------------------ */

int cpuTimingOn; /* (hw.c's weak data reference: PE links need a definition) */
int16_t musicStatusFlag;
void padInit(void) {}
void padVBlank(void) {}
void quitInit(void) {}
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {}
void slowdownBoot(void) {}
void slowdownVSync(int32_t arg) { (void)arg; }
void slowdownVSyncReturn(const void* site) { (void)site; }
int slowdownLogVBlank(int64_t* vblank) { return (void)vblank, 0; }
void ps1timeVSync(int32_t arg) { (void)arg; }
void ps1timeVSyncDone(int32_t arg) { (void)arg; }
int netplayActive(void) { return 0; }
int photoPoll(void) { return 0; }
int pcPhotoDrawing(void) { return 0; }
int settingsBool(const char* key, int def) { return (void)key, def; }
const char* portOption(const char* name) { return (void)name, NULL; }
static int speedup;
int speedupEnabled(void) { return speedup; }

/* Every safe point and every interrupt comes by here: a wait that never ends uses its share up. */
static long share;
static void spend(void) {
    if (--share >= 0) return;
    CHECK_CONTEXT;
    fprintf(stderr, "the game waits, or works off interrupts, for ever\n");
    exit(1);
}
void quitPoll(int pump) { (void)pump, spend(); }
void spuSync(double now) {
    spend();
    EXPECT(isfinite(now));
}

/* Where the next state can be loaded (savestate.c). */
static int parks;
void stateVBlankPoint(void) {
    parks++;
    EXPECT(!blocked());
}

/* ---- the game ------------------------------------------------------------------------------------------------------ */

static u32 soundEvent, cardEvent;
static int soundTicks, frames, answers;

static void soundTick(void) {
    soundTicks++;
    s32 count = GetRCnt(0xF2000002);
    EXPECT(count >= 0 && count <= 0xFFFF);
}

static void frame(void) {
    frames++;
    EXPECT(!hwInInterrupt() || deliveringFrame != NULL);
}

/* A device's answer: a number is its argument, as the CD's. */
static void device(void* arg) {
    (void)arg;
    answers++;
}
HW_EVENT_HANDLER(device)

enum {
    BOOT,     /* the vblank alone */
    MUSIC,    /* the sound driver's counter, the card's events polled, answers of devices due */
    BATTLE,   /* battle speed: the audio clock left the game's */
    PENDING,  /* a tick kept back by DisableEvent, delivered once it is enabled again */
    BETWEEN,  /* the 60 Hz world map's frame between: the tick's time is owed */
    PAL_MODE, /* the other video standard, 512 pixels, interlaced; a counter on the dot clock */
    SITUATIONS
};

static void start(void) {
    hwSetSteppedClock(1, situation == BOOT ? 0 : situation == MUSIC ? 100 : 5);
    queueCount = 0;
    maskDepth = clockDefer = critical = started = 0;
    clockDeferred = 0;
    gameSpeed = 1;
    audioBaseV = audioBaseA = 0;
    memset(events, 0, sizeof events);
    memset(counters, 0, sizeof counters);
    counters[1].mode = 0x100;
    hwSetDisplayTiming(0, 10);
    SetVideoMode(0);
    nextVBlank = hwNow() + hwVSyncPeriod();
    hwScheduleAt(nextVBlank, vblankInterrupt, NULL);
    ResetCallback();
    VSyncCallback(frame);
    soundEvent = (u32)OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)soundTick);
    cardEvent = (u32)OpenEvent(EV_CLASS_SWCARD, EV_SPEC_IOE, EVMD_NOINTR, NULL);
}

static void play(void) {
    share = 1000000;
    start();
    if (situation == BOOT) return;
    SetRCnt(0xF2000002, 0x44E8, 0x1000); /* as the sound driver sets it: 240 Hz */
    StartRCnt(0xF2000002);
    EnableEvent(soundEvent);
    EnableEvent(cardEvent);
    if (situation == PAL_MODE) {
        SetVideoMode(1);
        hwSetDisplayTiming(1, 5);
        SetRCnt(0xF2000000, 40000, 0x1000); /* an interrupt every 40000 pixels */
        StartRCnt(0xF2000000);
    }
    if (situation == BATTLE) hwSetGameSpeed(2);
    for (int i = 0; i < 5; i++) VSync(i == 3 ? 2 : 0);
    if (situation == BATTLE) hwSetGameSpeed(4);
    VSync(0);
    if (situation == PENDING) {
        DisableEvent(soundEvent);
        VSync(0);
    }
    if (situation == BETWEEN) {
        hwClockDefer(1);
        for (int i = 0; i < 200; i++) hwSafePoint();
        hwClockDefer(0);
    }
    for (uintptr_t i = 0; i < 6; i++) hwScheduleAt(hwNow() + 0.004 * (double)i, device, (void*)(i * 77));
    for (int i = 0; i < 5; i++) TestEvent(cardEvent);
    EXPECT(soundTicks > 0 && frames > 0);
}

static void io(XgState* s) {
    hwStateIo(s);
    apiStateIo(s);
    etcStateIo(s);
}

/* ---- the checks ----------------------------------------------------------------------------------------------------- */

/* Every entry one of a handler and near the present, the whole a heap; of the vblank just the one at nextVBlank. */
static int queueSound(double now) {
    int blanks = 0;
    for (int i = 0; i < queueCount; i++) {
        if (!isHandler(queue[i].fn) || !(fabs(queue[i].at - now) <= 61)) return 0;
        if (i > 0 && before(&queue[i], &queue[(i - 1) / 2])) return 0;
        if (queue[i].fn == vblankInterrupt && (blanks++ || queue[i].at != nextVBlank)) return 0;
    }
    return blanks;
}

static void ranges(double now) {
    EXPECT(now >= 0 && now <= 1e9 + 1);
    EXPECT(clockDeferred >= 0 && clockDeferred <= 60);
    EXPECT(nextVBlank >= now - 61 && nextVBlank <= now + 1);
    EXPECT(dotClocks >= 4 && dotClocks <= 10);
    EXPECT(maskDepth == 0 && delivering == 0);
    EXPECT(gameSpeed >= 1 && gameSpeed <= HW_GAME_SPEED_MAX);
    EXPECT(audioBaseV >= 0 && audioBaseV <= now + 60);
    EXPECT(audioBaseA >= 0 && audioBaseA <= now + 60);
    EXPECT(queueCount >= 1 && queueCount <= 65537 && queueCount <= queueCap && queueSound(now));
    EXPECT(testMisses >= 0 && testMisses < 64);
    for (int i = 0; i < 3; i++) {
        EXPECT(counters[i].base <= counterNow(i) && counters[i].base >= -61); /* (the audio clock's may be below 0) */
        EXPECT(counters[i].nextIrq >= 0 && counters[i].nextIrq <= counterNow(i) + 60);
        EXPECT(!(counters[i].mode & 0x10) || counterPeriod(i) / counterRate(i) >= 1e-4);
    }
    EXPECT((int32_t)(hwVSyncCount() - lastVSync) >= 0);
    EXPECT(lastVSyncTime >= now - 100001 && lastVSyncTime <= now + 60);
}

/* A wait of the game's: how many vblanks it took. */
static uint32_t waited(uint32_t from) { return hwVSyncCount() - from; }

static void run(void) {
    share = 3000000;
    if (hostileBelow(2)) hwClockSettle();
    GetRCnt(0xF2000000);
    GetRCnt(0xF2000001);
    GetRCnt(0xF2000002);
    VSync(1);
    uint32_t from = hwVSyncCount();
    double at = hwNow();
    if (hostileBelow(2)) VSync(3);
    int was = parks;
    speedup = (int)hostileBelow(2);
    pcBattleVSync();
    VSync(0);
    EXPECT(parks > was);
    EXPECT(waited(from) >= 1 && waited(from) <= 80); /* (it may have been a second behind, at 4 times the speed) */
    EXPECT(hwNow() - at < 1.2);

    /* From here on the game is on time: a wait takes the vblanks it asks for. */
    from = hwVSyncCount();
    VSync(0);
    EXPECT(waited(from) == 1);
    from = hwVSyncCount();
    VSync(2);
    EXPECT(waited(from) <= 2);
    from = hwVSyncCount();
    for (s32 count = VSync(-1); VSync(-1) == count;) hwYield(); /* the field's last wait */
    EXPECT(waited(from) == 1);

    /* The game's own use of the rest. */
    EnterCriticalSection();
    EnableEvent(soundEvent);
    ExitCriticalSection();
    for (int i = 0; i < 100; i++) TestEvent(cardEvent);
    UnDeliverEvent(EV_CLASS_SWCARD, EV_SPEC_IOE);
    StopRCnt(0xF2000002); /* (it starts again from the state's own base) */
    StartRCnt(0xF2000002);
    VSync(0);
    hwSetGameSpeed(1 + (int)hostileBelow(HW_GAME_SPEED_MAX));
    hwSetDisplayTiming(0, 8);
    /* The counter set anew, as the sound driver does: 240 ticks a second of the audio clock, whatever was before. */
    CloseEvent(soundEvent);
    soundEvent = (u32)OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)soundTick);
    if (soundEvent == (u32)-1) return; /* (the state has all 32 taken) */
    EnableEvent(soundEvent);
    ResetRCnt(0xF2000002);
    StopRCnt(0xF2000002);
    SetRCnt(0xF2000002, 0x44E8, 0x1000);
    StartRCnt(0xF2000002);
    int ticks = soundTicks;
    double audio = hwAudioTime(hwNow());
    for (int i = 0; i < 6; i++) VSync(0);
    audio = hwAudioTime(hwNow()) - audio;
    EXPECT(audio > 0 && audio < 0.2);
    /* (a tick the state had queued may hold the new count's number: it comes once, on top) */
    EXPECTF(fabs((soundTicks - ticks) - audio * 240) <= 6, "%d ticks in %f s", soundTicks - ticks, audio);
}

/* A load, on the stepped clock or on the real one. */
static void loaded(int in) {
    if (!in) return;
    ranges(hwNow());
    run();
}

static void clockOf(int real) {
    clockHold = clockDefer = 0;
    share = 3000000;
    maskDepth = delivering = critical = 0;
    hwSetSteppedClock(!real, 1);
}

/* The queue of a state, each entry any handler at any time with any argument: more of them than a game has, none, the
 * vblank not among them or many times. */
static int queueWith(int count) {
    size_t at = 0, len = 0;
    for (int i = 0; i < hostileCount; i++) {
        if (strcmp(hostileSaved[i].tag, "queue") == 0) at = (size_t)i;
        if (strcmp(hostileSaved[i].tag, "queueCount") == 0) len = (size_t)i;
    }
    HostileChunk was = hostileSaved[at];
    uint64_t lenWas, n = (uint64_t)count;
    memcpy(&lenWas, hostileSaved[len].data, 8);
    double now;
    memcpy(&now, hostileSaved[0].data, 8);
    Pending* made = calloc((size_t)count + 1, sizeof *made);
    if (!made) abort();
    for (int i = 0; i < count; i++) {
        Pending p = {now + (double)hostileBelow(200) * 0.0005, hostileBelow(50), handlers[hostileBelow((size_t)handlerCount)],
                     (struct HwEventArg*)(uintptr_t)hostileNumber()};
        if (p.fn == counterInterrupt && hostileBelow(4)) { /* one of a counter that runs */
            int c = (int)hostileBelow(4);
            p.arg = (struct HwEventArg*)(((uintptr_t)counters[c & 3 ? 2 : c].generation << 2) | (uintptr_t)c);
        }
        if (p.fn == deliverPending) p.arg = (struct HwEventArg*)((uintptr_t)events + hostileBelow(sizeof events + 100));
        if (hostileBelow(6) == 0) {
            uint64_t bits = hostileNumber();
            memcpy(&p.at, &bits, sizeof p.at);
        }
        made[i] = p;
    }
    hostileSaved[at].data = (uint8_t*)made;
    hostileSaved[at].size = (size_t)count * sizeof *made;
    memcpy(hostileSaved[len].data, &n, 8);
    int in = hostileLoad(io, 0);
    hostileChanged = "the whole queue";
    free(made);
    hostileSaved[at] = was;
    memcpy(hostileSaved[len].data, &lenWas, 8);
    return in;
}

/* A game's own states, whatever it does between two of them: they go in as they are. */
static void sound(void) {
    situation = MUSIC;
    play();
    for (int i = 0; i < 4000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 991 + 3;
        share = 1000000;
        switch (hostileBelow(12)) {
        case 0: hwSetGameSpeed(1 + (int)hostileBelow(HW_GAME_SPEED_MAX)); break;
        case 1: hwBusy((double)hostileBelow(3000) * 0.0001); break; /* (a long frame) */
        case 2: hwSetDisplayTiming((int)hostileBelow(2), (int[]){4, 5, 7, 8, 10}[hostileBelow(5)]); break;
        case 3: SetVideoMode((s32)hostileBelow(2)); break;
        case 4: hostileBelow(2) ? DisableEvent(soundEvent) : EnableEvent(soundEvent); break;
        case 5: hwScheduleAt(hwNow() + (double)hostileBelow(13), device, (void*)(uintptr_t)i); break;
        case 6: VSync((s32)hostileBelow(4)); break;
        case 7: TestEvent(cardEvent); break;
        case 8:
            hwClockDefer(1);
            for (size_t k = hostileBelow(5000); k; k--) hwSafePoint();
            hwClockDefer(0);
            if (hostileBelow(2)) hwClockSettle();
            break;
        case 9: hostileBelow(2) ? StopRCnt(0xF2000002) : StartRCnt(0xF2000002); break;
        case 10: SetRCnt(0xF2000000 | (u32)hostileBelow(2), (u16)hostileRandom(), 0); break;
        default: VSync(0);
        }
        hwWaitVSync();
        EXPECT(stateSame(io));
    }
}

int main(void) {
    static const double times[] = {0, -1, 1e9, 1e300, -1e300, INFINITY, -INFINITY, NAN, 1e-300};
    static const int numbers[] = {0, 1, -1, 2, 3, 11, 64, INT32_MAX, INT32_MIN, 0x40000000};
    static const struct {
        const char* tag;
        size_t at;
    } clocks[] = {{"now", 0}, {"clockDeferred", 0}, {"nextVBlank", 0}, {"audioBaseV", 0}, {"audioBaseA", 0},
                  {"lastVSyncTime", 0}, {"queue", offsetof(Pending, at)}, {"queue", sizeof(Pending)},
                  {"queue", 3 * sizeof(Pending)}, {"counters", offsetof(RootCounter, base)},
                  {"counters", sizeof(RootCounter) + offsetof(RootCounter, base)},
                  {"counters", 2 * sizeof(RootCounter) + offsetof(RootCounter, base)},
                  {"counters", 2 * sizeof(RootCounter) + offsetof(RootCounter, nextIrq)}},
      ints[] = {{"dotClocks", 0}, {"maskDepth", 0}, {"delivering", 0}, {"gameSpeed", 0}, {"testMisses", 0},
                {"lastVSync", 0}, {"counters", 2 * sizeof(RootCounter)}, {"vblankCount", 0}, {"critical", 0}, {"started", 0}};

    hwInit();
    /* The queue's functions stay, or are none (dropped); its arguments are any numbers, as the guard leaves them. */
    hostileFunction("queue", offsetof(Pending, fn), sizeof(Pending));
    hostileFunction("events", offsetof(Event, func), sizeof(Event));
    hostileFunction("callbacks", 0, 8);
    static uint8_t stack[64];
    hostileMemory(stack, sizeof stack);
    hostilePointer("deliveringFrame", 0, 0);

    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(io);
        EXPECT(hostileLoad(io, 0));
        loaded(1);
        for (int i = 0; i < 250; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            clockOf(i & 1);
            loaded(hostileLoad(io, seed));
        }
        /* One number at a time: most of the loads above change several. */
        for (size_t k = 0; k < sizeof clocks / sizeof clocks[0]; k++) {
            if (situation == BOOT && strcmp(clocks[k].tag, "queue") == 0 && clocks[k].at >= sizeof(Pending)) continue;
            for (size_t i = 0; i < 2 * sizeof times / sizeof times[0]; i++) {
                seed = 1000000 + k * 100 + i;
                clockOf(i & 1);
                int in = stateWith(io, clocks[k].tag, clocks[k].at, &times[i / 2], sizeof times[0]);
                hostileState = seed;
                loaded(in);
            }
        }
        for (size_t k = 0; k < sizeof ints / sizeof ints[0]; k++) {
            for (size_t i = 0; i < 2 * sizeof numbers / sizeof numbers[0]; i++) {
                seed = 2000000 + k * 100 + i;
                clockOf(i & 1);
                int in = stateWith(io, ints[k].tag, ints[k].at, &numbers[i / 2], sizeof numbers[0]);
                hostileState = seed;
                loaded(in);
            }
        }
        /* The sound driver's counter with a target of a few ticks (its mode as it was). */
        for (uint16_t target = 0; target < 8; target++) {
            seed = 3000000 + target;
            clockOf(target & 1);
            int in = stateWith(io, "counters", 2 * sizeof(RootCounter) + offsetof(RootCounter, target), &target, sizeof target);
            hostileState = seed;
            loaded(in);
        }
        for (int i = 0; i < 200; i++) {
            seed = 4000000 + (uint64_t)i;
            hostileState = seed * 7;
            clockOf(i & 1);
            loaded(queueWith(i % 10 == 9 ? 1000 : (int)hostileBelow(20)));
        }
    }
    situation = MUSIC;
    play();
    hostileTake(io);
    clockOf(0);
    EXPECT(queueWith(65536) && queueCount <= 65537);
    EXPECT(!queueWith(65537)); /* (refused before anything of it is in place) */

    printf("clockhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
