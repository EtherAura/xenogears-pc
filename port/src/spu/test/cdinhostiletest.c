/* The SPU's CD input (cdin.c) from a hostile state (system/test/statehostile.h): the queue's head and count, the
 * resampler's place in its ring.
 *
 * The input is taken as a movie or a CD track leaves it (situations), loaded with other numbers and played on. It may
 * read no memory but its own; what the state had queued is played within the queue's own length, and the next sector
 * is heard. */
#include "../cdin.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static uint8_t mix[4] = {0x80, 0, 0x80, 0}; /* the CD's volumes: left to left, right to right */

void cdGetAudioMix(uint8_t atv[4]) { memcpy(atv, mix, 4); }

enum { SECTOR = 2016 }; /* an XA sector's stereo frames at 37.8 kHz */

/* A sector's worth of samples, loud. */
static void sector(int rate, int frames) {
    static int16_t lr[2 * SECTOR];
    for (int i = 0; i < 2 * frames; i++) lr[i] = (int16_t)((i / 2 * 977 + i % 2 * 5000) % 60000 - 30000);
    spuCdQueue(lr, frames, rate);
}

/* `frames` of the output: how many of them are not silent. */
static int listen(int frames) {
    int heard = 0, wide = 0;
    for (int i = 0; i < frames; i++) {
        int32_t out[2];
        spuCdNext(out);
        heard += out[0] != 0 || out[1] != 0;
        wide += out[0] != (int16_t)out[0] || out[1] != (int16_t)out[1];
    }
    EXPECT(wide == 0);
    return heard;
}

enum {
    MOVIE,   /* 37.8 kHz, two sectors waiting */
    STARVED, /* the same, all of it played: the next sector is late */
    SLOW,    /* 18.9 kHz */
    FULL,    /* more than the queue holds: the oldest dropped, its head inside */
    TRACK,   /* CD-DA: no resampling */
    CHANGED, /* a track's samples behind a movie's */
    SITUATIONS
};

static void play(void) {
    spuCdReset();
    switch (situation) {
    case MOVIE:
        sector(37800, SECTOR);
        listen(500);
        sector(37800, SECTOR);
        break;
    case STARVED:
        sector(37800, SECTOR);
        listen(3000);
        EXPECT(queueCount < 8);
        break;
    case SLOW:
        for (int i = 0; i < 3; i++) sector(18900, SECTOR);
        listen(1001);
        break;
    case FULL:
        for (int i = 0; i < 12; i++) sector(37800, SECTOR);
        listen(77);
        EXPECT(queueHead != 0 && queueCount > QUEUE_FRAMES - 100);
        break;
    case TRACK:
        for (int i = 0; i < 10; i++) sector(44100, 588);
        listen(700);
        break;
    default: /* CHANGED */
        sector(37800, SECTOR);
        listen(300);
        for (int i = 0; i < 4; i++) sector(44100, 588);
    }
}

static void ranges(void) {
    EXPECT(queueHead < QUEUE_FRAMES && queueCount <= QUEUE_FRAMES);
    EXPECT(lead >= -RING && lead <= RING && frac < 7);
}

static void run(void) {
    for (int i = 0; i < 4; i++) mix[i] = (uint8_t)(hostileBelow(2) ? 0x80 : hostileRandom());
    listen(300);
    sector(hostileBelow(2) ? 37800 : 18900, 200);
    listen(100);
    if (hostileBelow(8)) return;
    /* The slowest input takes 7 outputs for 3 samples; a few may stay for the next one's place. */
    listen(QUEUE_FRAMES * 7 / 3 + 7 * RING);
    EXPECT(spuCdQueued() < 8);
    mix[0] = mix[2] = 0x80;
    sector(37800, SECTOR);
    EXPECT(listen(1000) > 900);
}

/* A game's own states, a sector or some frames of sound after another: they go in as they are. */
static void sound(void) {
    static const int rates[] = {37800, 37800, 18900, 44100};
    situation = -1;
    spuCdReset();
    for (int i = 0; i < 2500; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        if (hostileBelow(40) == 0) spuCdReset();
        if (hostileBelow(4)) listen((int)hostileBelow(900));
        else sector(rates[hostileBelow(4)], 1 + (int)hostileBelow(SECTOR));
        EXPECT(stateSame(spuCdStateIo));
        EXPECT(lead >= -4 && lead <= 2);
    }
}

int main(void) {
    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(spuCdStateIo);
        EXPECT(hostileLoad(spuCdStateIo, 0));
        for (int i = 0; i < 700; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            if (!hostileLoad(spuCdStateIo, seed)) continue;
            ranges();
            run();
        }
    }
    printf("cdinhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
