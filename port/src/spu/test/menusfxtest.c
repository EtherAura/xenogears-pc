/* The settings menu's sounds (spu/menusfx.c) on a synthetic bank: a plain
 * note, loops and their breaks, loops in loops, a loop broken before any end
 * of it was reached (refused: menuSfxRender returns 0), a track that ends with
 * the bank, and a note whose data byte is past the driver's tables (refused).
 * Each bank is placed so that it ends where an unreadable page begins (POSIX;
 * elsewhere in a buffer of exactly its size), so a read past it stops the
 * test. A case that hangs is ended by an alarm (POSIX). Every value here is
 * made up for the test, the driver's tables and its pitch function too: no
 * game data. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "spu/menusfx.h"
#include "spu/spu_internal.h"

static int checks;
#include "test/check.h"

/* ---- what menusfx.c and the core take from the game and the CD layer ---- */

/* A note's data byte, 0 to 0xE3: all but 1 take their length from the byte after them. */
u8 noteDeltaTimeTable[12 * 19] = {0, 5, 0};
u8 noteKeyTable[12 * 19] = {3, 7, 10};

/* The opcodes the tracks below use, with their arguments (menusfx.c opcode()). */
u8 opcodeSizes[0x80] = {
    [0x01] = 2, /* 0x81: hold, its length */
    [0x10] = 1, /* 0x90: end */
    [0x18] = 2, /* 0x98: loop start, its count */
    [0x19] = 1, /* 0x99: loop end */
    [0x1A] = 1, /* 0x9A: loop break on the last pass */
};

s16 musicStatusFlag;

s16 computeSampleRate(s16 pitch) {
    return (s16)(0x400 + pitch / 16);
}

void spuCdNext(int32_t out[2]) {
    out[0] = out[1] = 0;
}

/* ---- the bank ---- */

#define VOLUMES_AT 0x24 /* after the header and the one effect's two track offsets */
#define TRACK_AT 0x28
#define MAX_FRAMES 16384 /* longer than any sound here that ends */
#define CASE_SECONDS 10  /* far longer than any case takes */

#define NOTE_A(length) 0x60, 0, length
#define NOTE_B(length) 0x60, 2, length
#define NOTE_C 0x60, 1
#define HOLD(length) 0x81, length
#define LOOP(count) 0x98, count
#define LOOP_END 0x99
#define LOOP_BREAK 0x9A
#define END 0x90, 0, 0 /* the reader wants three bytes at every event */

static uint8_t wds[0x50];
static int16_t pcm[MAX_FRAMES * 2], expected[MAX_FRAMES * 2];
static SpuState before;
static int spuKept; /* the last render left the SPU as it was */

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* One instrument on one looped block: a square wave, quick to start and to fade. */
static void makeWds(void) {
    static const uint8_t adsr[4] = {0, 0xF0, 0x7F, 6};
    memcpy(wds, "wds ", 4);
    put16(wds + 0x14, 0x10);   /* the samples' size */
    put16(wds + 0x18, 0x40);   /* and where they are */
    put16(wds + 0x28, 0x2000); /* and go in SPU RAM */
    memcpy(wds + 0x38, adsr, sizeof(adsr));
    wds[0x41] = 7; /* loop start, loop end, repeat */
    memset(wds + 0x42, 0x77, 7);
    memset(wds + 0x49, 0x99, 7);
}

/* `size` bytes that end where the readable memory does. */
static uint8_t* bankMemory(int size) {
#ifndef _WIN32
    static uint8_t* page;
    static size_t pageSize;
    if (page == NULL) {
        pageSize = (size_t)sysconf(_SC_PAGESIZE);
        void* m = mmap(NULL, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED || mprotect((uint8_t*)m + pageSize, pageSize, PROT_NONE) != 0) {
            perror("spu_menusfxtest: the page after the bank");
            exit(1);
        }
        page = m;
    }
    return page + pageSize - size;
#else
    static uint8_t* bank;
    free(bank);
    bank = malloc((size_t)size);
    if (bank == NULL) {
        exit(1);
    }
    return bank;
#endif
}

/* The frames menuSfxRender gives for a bank of one effect with this one track. */
static int render(const uint8_t* track, int trackSize, int16_t* out, int maxFrames) {
    int size = TRACK_AT + trackSize;
    uint8_t* seds = bankMemory(size);
    memset(seds, 0, TRACK_AT);
    memcpy(seds, "seds", 4);
    put16(seds + 0x12, 1); /* effects */
    put16(seds + 0x18, VOLUMES_AT);
    put16(seds + 0x20, TRACK_AT); /* the second track: none */
    seds[VOLUMES_AT] = 0x40;
    memcpy(seds + TRACK_AT, track, (size_t)trackSize);

    memcpy(&before, &spu, sizeof(spu));
    int frames = menuSfxRender(seds, size, wds, sizeof(wds), 0, out, maxFrames);
    spuKept = memcmp(&before, &spu, sizeof(spu)) == 0;
    return frames;
}

/* ---- the cases ---- */

static int plainNote(void) {
    static const uint8_t track[] = {NOTE_A(8), END};
    int frames = render(track, sizeof(track), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    return 0;
}

/* A loop of one pass, broken in it: no end to go on from. */
static int breakBeforeEnd(void) {
    static const uint8_t track[] = {LOOP(1), LOOP_BREAK, END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* The same break, met first by the look at what follows the note. */
static int breakAfterNote(void) {
    static const uint8_t track[] = {LOOP(1), NOTE_A(4), LOOP_BREAK, NOTE_B(4), LOOP_END, END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* A loop of one pass after a finished loop: its break must not go to the
 * earlier loop's end, which would play what is between them forever (a note
 * is there, so that maxFrames would stop it). */
static int breakAfterEarlierLoop(void) {
    static const uint8_t track[] = {LOOP(2), NOTE_A(4), LOOP_END, NOTE_B(4), LOOP(1), LOOP_BREAK, END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* And met first by the look at what follows a note. */
static int breakAfterEarlierLoopAndNote(void) {
    static const uint8_t track[] = {LOOP(2), NOTE_A(4), LOOP_END, LOOP(1), NOTE_B(4), LOOP_BREAK, NOTE_C, LOOP_END, END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* The bank ends with a note. The note plays as one with an end after it,
 * and the sound is refused once the track runs out of events. */
static int noteEndsBank(void) {
    static const uint8_t track[] = {NOTE_A(8)};
    static const uint8_t ended[] = {NOTE_A(8), END};
    int part = 1000; /* less than the note */
    int frames = render(track, sizeof(track), pcm, part);
    CHECK(frames > 0);
    CHECK(spuKept);
    CHECK(render(ended, sizeof(ended), expected, part) == frames);
    CHECK(memcmp(pcm, expected, (size_t)frames * 4) == 0);
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* A break on the last of two passes: the same samples as its notes written out. */
static int breakOnLastPass(void) {
    static const uint8_t track[] = {LOOP(2), NOTE_A(4), LOOP_BREAK, NOTE_B(6), LOOP_END, NOTE_C, END};
    static const uint8_t flat[] = {NOTE_A(4), NOTE_B(6), NOTE_A(4), NOTE_C, END};
    int frames = render(track, sizeof(track), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    CHECK(render(flat, sizeof(flat), expected, MAX_FRAMES) == frames);
    CHECK(memcmp(pcm, expected, (size_t)frames * 4) == 0);
    return 0;
}

/* An inner loop with no note, rest or hold in it, before a note: the look at
 * what follows that note goes back to the outer start, and must not take the
 * inner loop's end for the outer one's (it went back for ever). */
static int innerLoopWithoutEvent(void) {
    static const uint8_t track[] = {LOOP(2), LOOP(2), LOOP_END, NOTE_A(4), LOOP_END, END};
    static const uint8_t flat[] = {NOTE_A(4), NOTE_A(4), END};
    int frames = render(track, sizeof(track), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    CHECK(render(flat, sizeof(flat), expected, MAX_FRAMES) == frames);
    CHECK(memcmp(pcm, expected, (size_t)frames * 4) == 0);
    return 0;
}

/* An inner loop broken on its second pass, in a loop of one pass: the break
 * after note A is the inner loop's, which has an end to come. */
static int breakInInnerLoop(void) {
    static const uint8_t track[] = {LOOP(1), NOTE_A(4), LOOP(2), LOOP_BREAK, NOTE_B(4), LOOP_END, LOOP_END, END};
    static const uint8_t flat[] = {NOTE_A(4), NOTE_B(4), END};
    int frames = render(track, sizeof(track), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    CHECK(render(flat, sizeof(flat), expected, MAX_FRAMES) == frames);
    CHECK(memcmp(pcm, expected, (size_t)frames * 4) == 0);
    return 0;
}

/* A hold after an inner loop: the look must find it past the inner end, or
 * the note is let go before the hold. */
static int holdAfterInnerLoop(void) {
    static const uint8_t track[] = {LOOP(2), NOTE_A(4), LOOP(2), LOOP_END, HOLD(4), LOOP_END, END};
    static const uint8_t flat[] = {NOTE_A(4), HOLD(4), NOTE_A(4), HOLD(4), END};
    int frames = render(track, sizeof(track), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    CHECK(render(flat, sizeof(flat), expected, MAX_FRAMES) == frames);
    CHECK(memcmp(pcm, expected, (size_t)frames * 4) == 0);
    return 0;
}

/* An inner loop of one pass, broken in it, met by the look after a note. */
static int breakInInnerLoopBeforeEnd(void) {
    static const uint8_t track[] = {LOOP(2), NOTE_A(4), LOOP(1), LOOP_BREAK, NOTE_B(4), LOOP_END, LOOP_END, END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* A fifth loop in four: refused, also when the look after a note meets it first. */
static int loopsTooDeep(void) {
    static const uint8_t track[] = {LOOP(2),  LOOP(2),  LOOP(2),  LOOP(2),  NOTE_A(4), LOOP(2), NOTE_B(4),
                                    LOOP_END, LOOP_END, LOOP_END, LOOP_END, LOOP_END,  END};
    CHECK(render(track, sizeof(track), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

/* The last data byte the driver's note tables have, and the first they do not. */
static int noteDataPastTables(void) {
    static const uint8_t last[] = {0x60, 0xE3, 8, END};
    static const uint8_t past[] = {0x60, 0xE4, 8, END};
    int frames = render(last, sizeof(last), pcm, MAX_FRAMES);
    CHECK(frames > 0 && frames < MAX_FRAMES);
    CHECK(spuKept);
    CHECK(render(past, sizeof(past), pcm, MAX_FRAMES) == 0);
    CHECK(spuKept);
    return 0;
}

static const struct {
    const char* name;
    int (*run)(void);
} cases[] = {
    {"plain-note", plainNote},
    {"break-on-last-pass", breakOnLastPass},
    {"break-before-end", breakBeforeEnd},
    {"break-after-note", breakAfterNote},
    {"break-after-earlier-loop", breakAfterEarlierLoop},
    {"break-after-earlier-loop-and-note", breakAfterEarlierLoopAndNote},
    {"note-ends-bank", noteEndsBank},
    {"inner-loop-without-event", innerLoopWithoutEvent},
    {"break-in-inner-loop", breakInInnerLoop},
    {"hold-after-inner-loop", holdAfterInnerLoop},
    {"break-in-inner-loop-before-end", breakInInnerLoopBeforeEnd},
    {"loops-too-deep", loopsTooDeep},
    {"note-data-past-tables", noteDataPastTables},
};

int main(void) {
    makeWds();
    /* The game's SPU, in the middle of something. */
    for (size_t i = 0; i < sizeof(spu); i++) {
        ((uint8_t*)&spu)[i] = (uint8_t)(i * 31 + 7);
    }
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        printf("spu_menusfxtest: %s\n", cases[i].name); /* first: a crash leaves no other word of it */
        fflush(stdout);
#ifndef _WIN32
        alarm(CASE_SECONDS); /* a render that never ends dies here, by SIGALRM */
#endif
        if (cases[i].run() != 0) {
            return 1;
        }
    }
    printf("spu_menusfxtest: %d checks, 0 failures\n", checks);
    return 0;
}
