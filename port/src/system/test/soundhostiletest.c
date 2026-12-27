/* The sound chip (spu.c with spu/core.c, voice.c, reverb.c and binaural.c) from a hostile state (statehostile.h): each
 * voice's place in its block, the levels, the capture buffers' place, the headphones' history, the last sync.
 *
 * The chip is taken in the middle of what a game plays (situations), loaded with other numbers and played on, a frame
 * and the sound driver's register writes at a time. It may touch no memory but its own, no sum may leave its type, and
 * the sound goes on. */
#include "../spu.c"

#include "../../../third_party/mit-kemar/horizontal.h"
#include "spu/spu_internal.h"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- what the chip's files call -------------------------------------------------------------------------------- */

static double now; /* the clock, hw.c's part of the state: the game's own here */
static struct {
    HwEvent fn;
    void* arg;
} events[64];
static int eventCount;

double hwNow(void) { return now; }
double hwAudioTime(double t) { return t; }
void hwSafePoint(void) { spuSync(now); }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    EXPECT(at >= now && at < now + 1);
    if (eventCount == 64) return;
    events[eventCount].fn = fn;
    events[eventCount++].arg = arg;
}
void hwEventHandler(HwEvent fn) { (void)fn; }
s32 OpenEvent(u32 cls, s32 spec, s32 mode, void* func) { return (void)cls, (void)spec, (void)mode, (void)func, 1; }
s32 CloseEvent(u32 ev) { return (void)ev, 1; }
s32 EnableEvent(u32 ev) { return (void)ev, 1; }
void DeliverEvent(uint32_t ev, int32_t spec) { (void)ev, (void)spec; }
void ResetCallback(void) {}
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
static int phonesSetting;
int settingsBool(const char* key, int def) { return (void)key, (void)def, phonesSetting; }
void settingsSetInt(const char* key, int value) { (void)key, phonesSetting = value; }
int settingsSave(void) { return 1; }
int cpuTimingOn;
void cpuTimeBegin(int kind) { (void)kind; }
void cpuTimeEnd(int kind) { (void)kind; }
static uint64_t pushed;
void spuOutputPush(const int16_t* frames, uint32_t count) { (void)frames, pushed += count; }
static unsigned int keyOns, lastKeys;
void rumbleGameKeyOn(unsigned int voices) {
    keyOns++;
    lastKeys = voices;
}
void spuCdQueue(const int16_t* lr, int frames, int rate) { (void)lr, (void)frames, (void)rate; }
void spuCdNext(int32_t out[2]) { /* the movie's sound */
    out[0] = (int16_t)(spu.clock * 977);
    out[1] = -out[0] / 2;
}

/* ---- the game ---------------------------------------------------------------------------------------------------- */

static int irqs, transfers;
static void onIrq(void) { irqs++; }
static void onTransfer(void) { transfers++; }

/* The interrupts of a moment: their callbacks run. */
static void deliver(void) {
    int count = eventCount;
    eventCount = 0;
    for (int i = 0; i < count; i++) events[i].fn(events[i].arg);
}

enum {
    MUSIC,  /* every voice with an envelope of its own, the reverb on */
    SWEEPS, /* the volumes as sweeps, noise and pitch modulation */
    MOVIE,  /* the CD's sound, the capture buffers' interrupt */
    LOUD,   /* every voice at its loudest, on headphones */
    FADING, /* the headphones switched off a moment ago */
    SILENT, /* the chip as SpuInit leaves it */
    SITUATIONS
};

static u16 any16(void) { return (u16)hostileRandom(); }

/* The sound driver's writes of one tick. */
static void driver(void) {
    SpuRegs* r = &portSpuRegisters;
    SpuVoiceRegs* v = &r->m0_voice[hostileBelow(24)];
    switch (hostileBelow(10)) {
    case 0:
        v->m0_volL = situation == SWEEPS ? (u16)(any16() | 0x8000) : any16() & 0x3FFF;
        v->m2_volR = situation == SWEEPS ? (u16)(any16() | 0x8000) : any16() & 0x3FFF;
        break;
    case 1: v->m4_pitch = any16() & 0x3FFF; break;
    case 2: v->m8_adsr1 = any16(), v->mA_adsr2 = any16(); break;
    case 3:
    case 4:
        v->m6_addr = (u16)(0x200 + hostileBelow(0x4000) * 2);
        r->m188_keyOn[(v - r->m0_voice) >> 4] = (u16)(1u << ((v - r->m0_voice) & 15));
        break;
    case 5: r->m18C_keyOff[(v - r->m0_voice) >> 4] = (u16)(1u << ((v - r->m0_voice) & 15)); break;
    case 6: v->mC_envx = any16(); break; /* (the game may write the envelope itself: any 16 bits) */
    case 7: v->mE_loopAddr = (u16)(any16() & ~1u); break;
    case 8:
        if (situation == SWEEPS) r->m180_mainVolL = any16(), r->m182_mainVolR = any16();
        if (situation == SWEEPS) SpuSetNoiseClock((s32)hostileBelow(64));
        break;
    default: SpuSetIRQ((s32)hostileBelow(2)); break;
    }
}

static void tick(void) {
    driver();
    now += 1.0 / 240;
    spuSync(now);
    deliver();
}

/* The latch consumes a write just once, even with no time between safe
 * points. A private world's keys (e.g. the jukebox) stay in that world. */
static void rumbleKeys(void) {
    SpuInit();
    keyOns = 0;
    REGS->m188_keyOn[0] = 1u << 9;
    REGS->m188_keyOn[1] = 1u << 7;
    spuSync(now);
    spuSync(now);
    EXPECT(keyOns == 1 && lastKeys == ((1u << 9) | (1u << 23)));
    toDevice = 0;
    REGS->m188_keyOn[1] = 1u << 7;
    spuSync(now);
    toDevice = 1;
    spuSync(now);
    EXPECT(keyOns == 1);
}

static void play(void) {
    SpuRegs* r = &portSpuRegisters;
    /* A game's samples: blocks of 28, a loop's start and end here and there; or as loud as they come. */
    hostileState = (uint64_t)situation + 100;
    for (int i = 0; i < SPU_RAM_HALFWORDS; i++) {
        if (situation == LOUD) spu.ram[i] = i & 7 ? 0x7777 : 0;
        else spu.ram[i] = i & 7 ? any16() : (u16)(hostileBelow(13) | hostileBelow(5) << 4 | (hostileBelow(12) ? 0 : hostileBelow(8)) << 8);
    }
    phonesSetting = 0;
    binauralEnabled = -1;
    eventCount = 0;
    now = 0.01; /* (early in a run: what a wrong last sync makes the chip catch up is short) */
    lastSample = -1;
    SpuInit();
    SpuSetTransferCallback(onTransfer);
    SpuSetIRQCallback(onIrq);
    if (situation == SILENT) {
        now += 0.01;
        spuSync(now);
        return;
    }
    r->m180_mainVolL = r->m182_mainVolR = 0x3FFF;
    SpuSetReverbModeType(situation == MOVIE ? 7 : 4);
    SpuSetReverbModeDepth(0x2000, -0x2000);
    SpuSetReverb(1);
    r->m198_reverbOn[0] = 0x0FF0;
    for (int i = 0; i < 24; i++) {
        SpuVoiceRegs* v = &r->m0_voice[i];
        int sweep = situation == SWEEPS;
        v->m0_volL = situation == LOUD ? 0x3FFF : sweep ? (u16)(0x8000 | (i & 7) << 12 | (i * 5)) : (u16)(0x3FFF - i * 500);
        v->m2_volR = situation == LOUD ? (i & 1 ? 0x3FFF : 0x4000) : sweep ? (u16)(0x8000 | (i & 3) << 13 | (i * 3)) : (u16)(i * 600);
        v->m4_pitch = (u16)(0x400 + i * 0x200);
        v->m6_addr = (u16)(0x200 + i * 0x100);
        v->m8_adsr1 = situation == LOUD ? 0x00FF : (u16)(0x0F0F + i * 0x111);
        v->mA_adsr2 = situation == LOUD ? 0x1FC0 : (u16)(i * 0x203);
    }
    if (situation == SWEEPS) {
        r->m180_mainVolL = 0xA020, r->m182_mainVolR = 0x9030;
        r->m194_noise[0] = 0x0808;
        r->m190_fm[0] = 0x1554;
        SpuSetNoiseClock(0x2A);
    }
    if (situation == MOVIE) {
        r->m1B0_cdVolL = r->m1B2_cdVolR = 0x7FFF;
        r->m1AA_control |= 5;
        SpuSetIRQAddr(0x400);
        SpuSetIRQ(1);
    }
    if (situation == LOUD || situation == FADING) spuHeadphonesSet(1);
    r->m188_keyOn[0] = 0xFFFF;
    r->m188_keyOn[1] = 0xFF;
    int ticks = situation == LOUD ? 120 : 30;
    for (int i = 0; i < ticks; i++) {
        now += 1.0 / 240;
        spuSync(now);
        deliver();
        if (situation == MUSIC && i == 20) r->m18C_keyOff[0] = 0x00F0;
    }
    if (situation == FADING) {
        spuHeadphonesSet(0);
        now += 0.002;
        spuSync(now);
        EXPECT(headphones.blend > 0 && headphones.blend < BINAURAL_FADE);
    }
    if (situation == LOUD) EXPECT(headphones.blend == BINAURAL_FADE);
}

/* The parts in the game's order. */
static void io(XgState* s) {
    spuStateIo(s);
    spuCoreStateIo(s);
}

static int within(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v <= hi; }

static void ranges(void) {
    int in = 1;
    for (int i = 0; i < 24; i++) {
        const SpuVoice* v = &spu.voices[i];
        in &= v->counter < SPU_BLOCK_SAMPLES << 12 && within(v->level, -0x8000, 0x7FFF) &&
              within(v->volume[0].level, -0x8000, 0x7FFF) && within(v->volume[1].level, -0x8000, 0x7FFF);
    }
    EXPECT(in);
    EXPECT(within(spu.mainVolume[0].level, -0x8000, 0x7FFF) && within(spu.mainVolume[1].level, -0x8000, 0x7FFF));
    EXPECT(spu.captureIndex < 0x200);
    EXPECT(within(spu.noiseTimer, 0, 0x20000));
    EXPECT(within(headphones.blend, 0, BINAURAL_FADE));
    in = 1;
    for (int i = 0; i < 2 * BINAURAL_TAPS; i++) {
        in &= within(headphones.front[i], -(1 << 22), 1 << 22) && within(headphones.sum[i], -(1 << 22), 1 << 22) &&
              within(headphones.difference[i], -(1 << 22), 1 << 22);
    }
    EXPECT(in);
    EXPECT(lastSample <= (int64_t)(now * SPU_RATE) + MAX_ADVANCE);
}

/* What the game does with the chip after the load: a frame of it, and now and then a call of the library's. */
static void run(void) {
    static u8 bytes[0x1000];
    s32 word;
    s16 level;
    /* It plays: at once, or for a last sync the state has ahead within the time a stall may last. */
    uint64_t was = spu.clock;
    for (int i = 0; spu.clock == was && i < 500; i++) now += 1.0 / 240, spuSync(now);
    EXPECT(spu.clock != was);
    for (int i = 0; i < 2; i++) tick();
    switch (hostileBelow(12)) {
    case 0: SpuWrite(bytes, sizeof bytes); break;
    case 1: SpuRead(bytes, sizeof bytes); break;
    case 2: SpuReadDecodedData(bytes, (s32)hostileBelow(7)); break;
    case 3: SpuSetReverbModeDelayTime(64), SpuSetReverbModeFeedback(64); break;
    case 4: SpuGetVoiceEnvelopeAttr((s32)hostileBelow(24), &word, &level); break;
    case 5: spuRegsKeep(), portSpuRegisters.m0_voice[3].m0_volL ^= 0x100, spuRegsPutBack(); break;
    case 6: SpuSetReverbModeType(4), SpuSetReverbModeDepth(0x1000, 0x1000); break;
    default: break;
    }
    tick();
    if (!phonesSetting && headphones.blend) { /* the way back to plain stereo has an end */
        now += (BINAURAL_FADE + 1) / (double)SPU_RATE;
        spuSync(now);
        EXPECT(headphones.blend == 0);
    }
}

/* One number of the chip that is held, or any other of its registers and voices, made any at all. (Its RAM, half a
 * megabyte before them, is only ever played.) */
static int change(void) {
    size_t voice = offsetof(SpuState, voices) + hostileBelow(24) * sizeof(SpuVoice);
    const size_t places[] = {
        voice + offsetof(SpuVoice, counter),
        voice + offsetof(SpuVoice, level),
        voice + offsetof(SpuVoice, volume[0].level),
        voice + offsetof(SpuVoice, volume[1].level),
        offsetof(SpuState, mainVolume[0].level),
        offsetof(SpuState, mainVolume[1].level),
        offsetof(SpuState, captureIndex),
        offsetof(SpuState, noiseTimer),
        offsetof(SpuState, regs) + hostileBelow((sizeof(SpuState) - offsetof(SpuState, regs)) / 4) * 4,
        voice + hostileBelow(sizeof(SpuVoice) / 4) * 4,
    };
    uint32_t v = (uint32_t)hostileNumber();
    size_t i = hostileBelow(sizeof places / sizeof places[0] + 1);
    if (i == sizeof places / sizeof places[0]) return stateWith(io, "headphones", offsetof(SpuHeadphones, blend), &v, sizeof v);
    return stateWith(io, "spu", places[i], &v, sizeof v);
}

/* One of the headphones' three histories as large as its filter's sum may be before what the voices play is taken from
 * it, each number with the filter's own sign and the other two silent: with the voices against it the difference leaves
 * its type. */
static void loudest(int which, int sign) {
    static const int32_t* const filters[] = {kemarFront, kemarSum, kemarDifference};
    const int32_t* filter = filters[which];
    SpuHeadphones h = {.cursor = headphones.cursor, .blend = BINAURAL_FADE, .enabled = 1}, was;
    int32_t* history = which == 0 ? h.front : which == 1 ? h.sum : h.difference;
    unsigned at = (h.cursor - 1) & (BINAURAL_TAPS - 1); /* (the next sample's place) */
    int64_t all = 0;
    for (int k = 1; k < BINAURAL_TAPS; k++) all += abs(filter[k]);
    int32_t each = (int32_t)(((((int64_t)1 << 31) - (1 << 18)) << 16) / all);
    for (int k = 1; k < BINAURAL_TAPS; k++) history[at + (unsigned)k] = filter[k] < 0 ? -sign * each : sign * each;
    statePut("headphones", 0, &h, &was, sizeof h);
    EXPECT(hostileLoad(io, 0));
    ranges();
    run();
    statePut("headphones", 0, &was, NULL, sizeof was);
}

/* A game's own states, a tick of the driver after another: they go in as they are, and its loudest sound stays far
 * inside what the headphones' history may hold. */
static void sound(void) {
    int32_t most = 0;
    seed = 0;
    for (int i = 0; i < 600; i++) {
        if (i % 100 == 0) situation = i / 100, play();
        hostileState = (uint64_t)i * 977 + 5;
        if (hostileBelow(30) == 0) spuHeadphonesSet(!phonesSetting);
        tick();
        EXPECT(stateSame(io));
        ranges();
        for (int k = 0; k < 2 * BINAURAL_TAPS; k++) {
            most = abs(headphones.sum[k]) > most ? abs(headphones.sum[k]) : most;
            most = abs(headphones.front[k]) > most ? abs(headphones.front[k]) : most;
            most = abs(headphones.difference[k]) > most ? abs(headphones.difference[k]) : most;
        }
    }
    EXPECTF(most > 400000 && most < 1 << 21, "the headphones' history: %d at the most", most);
}

int main(void) {
    static u8 game[4096];
    hostileMemory(game, sizeof game);
    hostileFunction("transferCallback", 0, 0);
    hostileFunction("irqCallback", 0, 0);
    hostilePointer("mallocTable", 0, 0);

    rumbleKeys();
    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        ranges();
        int phones = phonesSetting;
        double then = now;
        hostileTake(io);
        for (int i = 0; i < 280; i++) {
            seed = (uint64_t)situation * 1000 + (uint64_t)i;
            now = then;
            eventCount = 0;
            if (situation != FADING) spuHeadphonesSet(i % 50 == 7 ? !phones : phones);
            hostileState = seed * UINT64_C(0xD1342543DE82EF95) + 1;
            int in = i % 4 ? change() : hostileLoad(io, seed);
            EXPECT(in);
            if (!in) continue;
            ranges();
            run();
        }
    }
    EXPECT(irqs > 0 && transfers > 0 && pushed > 0);

    situation = LOUD;
    play();
    hostileTake(io);
    double loud = now;
    for (int i = 0; i < 6; i++) {
        EXPECT(hostileLoad(io, 0)); /* (the history's place) */
        now = loud;
        loudest(i / 2, i & 1 ? -1 : 1);
    }

    /* A last sync years ahead leaves the sound going; the noise's timer at its type's end counts on. */
    situation = MUSIC;
    play();
    hostileTake(io);
    double then = now;
    static const struct {
        const char* tag;
        size_t off, n;
        int64_t v;
    } ends[] = {{"lastSample", 0, 8, INT64_MAX}, {"lastSample", 0, 8, INT64_MIN}, {"lastSample", 0, 8, 1}, {"lastSample", 0, 8, -2},
                {"lastSample", 0, 8, (int64_t)1 << 40}, {"spu", offsetof(SpuState, noiseTimer), 4, INT32_MIN},
                {"spu", offsetof(SpuState, noiseTimer), 4, INT32_MAX}};
    for (seed = 0; seed < sizeof ends / sizeof ends[0]; seed++) {
        now = then;
        EXPECT(stateWith(io, ends[seed].tag, ends[seed].off, &ends[seed].v, ends[seed].n));
        ranges();
        run();
    }

    printf("soundhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
