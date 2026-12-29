/* The movies' video from another image (movievideo.c) from a hostile state (system/test/statehostile.h): the movie's
 * place on the running disc and in the source, the read run's.
 *
 * A movie of 20 frames plays, its source's 15 first (situations). Whatever the state's numbers say, each sector the
 * drive reads comes out whole, of one image or the other, and the movie begun after it plays from the source as it
 * should. */
#include "../movievideo.c"

#include "system/test/statehostile.h"
#include "statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- the two images ------------------------------------------------------------------------------------------ */

enum {
    DISC_SECTORS = 4000,
    RUN_BASE = 1000, /* the movie on the running disc */
    RUN_FRAMES = 20,
    RUN_PER = 6, /* sectors a frame */
    SRC_BASE = 3000, /* the source's */
    SRC_FRAMES = 15,
    SRC_PER = 5,
    TAG = 24 + 32, /* past the 32 bytes of a frame's sector header: the image's letter and the sector */
    DIRECTORY = 10,
    CLIPS = 3,
    CLIP = 1,
};
#define PLACES(n) ((n) + ((n)-1) / 7) /* the sectors of n of video: every eighth is audio */

struct CdDisc {
    int sectors;
};
static CdDisc source1 = {DISC_SECTORS};
static int reads;

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

/* A sector of an image whose movie of `frames` frames begins at `base`. */
static int made(uint8_t raw[RAW], char letter, int lba, int base, int frames, int per) {
    int t = lba + 150; /* (as the reader takes it: disc.c, from the image's first sector) */
    if (t < 150 || t >= DISC_SECTORS + 150) return 0;
    reads++;
    memset(raw, letter, RAW);
    raw[15] = 2;
    raw[18] = 0x08;
    raw[24] = 0;
    put32(raw + TAG + 1, (uint32_t)lba);
    int k = lba - base, v = k - k / 8;
    if (k < 0 || k >= PLACES(frames * per)) return 1;
    raw[18] = k % 8 == 7 ? 0x64 : 0x48;
    if (k % 8 == 7) return 1;
    uint8_t* h = raw + 24;
    memset(h, 0, 32);
    h[0] = 0x60, h[1] = 0x01;
    h[4] = (uint8_t)(v % per);
    h[6] = (uint8_t)per;
    put32(h + 8, (uint32_t)(v / per + 1));
    return 1;
}
int cdReadRawSector(int lba, uint8_t raw[CD_RAW_SECTOR]) { return made(raw, 'R', lba, RUN_BASE, RUN_FRAMES, RUN_PER); }
int discRead(CdDisc* disc, int lba, uint8_t* raw) {
    return disc != NULL && made(raw, 'S', lba, SRC_BASE, SRC_FRAMES, SRC_PER);
}
CdDisc* discOpen(const char* path) { return path[0] ? &source1 : NULL; }
void discClose(CdDisc* disc) { (void)disc; }

int cdReadImageIndex(CdDisc* disc, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size) {
    (void)disc, (void)textSource;
    snprintf(why, size, "%s", "");
    memset(info, 0, sizeof *info);
    memset(table, 0, CD_FILE_TABLE_BYTES);
    memset(dirs, 0, CD_DIRECTORY_BYTES);
    info->disc = 1;
    info->entries = DIRECTORY + 1 + CLIPS;
    snprintf(info->region, sizeof info->region, "US");
    dirs[2 * 0x19] = DIRECTORY + 1;
    put32(table + 7 * DIRECTORY + 3, (uint32_t)-CLIPS);
    for (int i = 0; i < CLIPS; i++) {
        uint8_t* e = table + 7 * (DIRECTORY + 1 + i);
        put32(e, (uint32_t)(i == CLIP ? SRC_BASE : 100 * i));
        put32(e + 3, (uint32_t)(i == CLIP ? PLACES(SRC_FRAMES * SRC_PER) : 50) * XA_FORM2);
    }
    return 1;
}

static const char *lastSetKey, *lastSetValue;
static int saveCalls;
const char* settingsGet(const char* key) {
    return !strcmp(key, "movie_video") ? "image" : !strcmp(key, "movie_image1") ? "another image" : NULL;
}
void settingsSet(const char* key, const char* value) { lastSetKey = key, lastSetValue = value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { saveCalls++; return 1; }
int cdDiscIsJapanese(void) { return 0; }
int regionalSubtitlesEnabled(void) { return 0; }
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)path, (void)info;
    snprintf(why, size, "not here");
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}

/* ---- the drive's reads --------------------------------------------------------------------------------------- */

static int head; /* the sector that comes next */

static char letterOf(const uint8_t* raw) { return (char)raw[TAG]; }
static int placeOf(const uint8_t* raw) { return (int)le32(raw + TAG + 1); }

static void seek(int lba) {
    int was = reads;
    movieVideoSeek(lba);
    EXPECT(reads - was <= FIND_SPAN * 32);
    head = lba;
}

/* n sectors: each comes whole, from the source or as the running disc has it (there or further on). */
static void readOn(int n) {
    for (; n > 0; n--, head++) {
        uint8_t raw[RAW], own[RAW], from[RAW];
        if (!cdReadRawSector(head, own)) return;
        memcpy(raw, own, RAW);
        movieVideoSector(head, raw);
        EXPECT(!memcmp(raw, own, 16));
        EXPECT(letterOf(raw) == 'S' ? discRead(&source1, placeOf(raw), from) : cdReadRawSector(placeOf(raw), from));
        EXPECT(!memcmp(raw + 16, from + 16, RAW - 16));
    }
}

/* The movie from its first sector: the source's sectors in order, then the running disc's from frame 16 on. */
static void whole(void) {
    movieVideoBegin(1, CLIP, RUN_BASE, PLACES(RUN_FRAMES * RUN_PER), CLIPS);
    seek(RUN_BASE);
    int source = PLACES(SRC_FRAMES * SRC_PER), rest = -1, wrong = 0;
    for (int k = 0; k < source + 20; k++) {
        uint8_t raw[RAW];
        cdReadRawSector(RUN_BASE + k, raw);
        movieVideoSector(RUN_BASE + k, raw);
        if (k < source) {
            wrong += letterOf(raw) != 'S' || placeOf(raw) != SRC_BASE + k;
            continue;
        }
        int frame, part;
        if (rest < 0) rest = placeOf(raw), wrong += !strSector(raw, &frame, &part) || frame != 16 || part != 0;
        wrong += letterOf(raw) != 'R' || placeOf(raw) != rest + k - source;
    }
    EXPECT(wrong == 0);
}

enum {
    NONE,   /* no movie */
    BEGUN,  /* nothing read yet */
    START,  /* a run from its first sector */
    INSIDE, /* from a frame inside it */
    PAST,   /* past the source's end */
    SITUATIONS
};

static void play(void) {
    movieVideoEnd();
    head = RUN_BASE;
    if (situation == NONE) return;
    movieVideoBegin(1, CLIP, RUN_BASE, PLACES(RUN_FRAMES * RUN_PER), CLIPS);
    EXPECT(mv.active && mv.fallback > RUN_BASE);
    if (situation == BEGUN) return;
    seek(situation == INSIDE ? RUN_BASE + 33 : RUN_BASE);
    EXPECT(mv.runLba == head && mv.runSrc >= SRC_BASE);
    readOn(situation == PAST ? PLACES(SRC_FRAMES * SRC_PER) + 7 : 25);
}

static void ranges(void) {
    EXPECT(mv.base >= 0 && mv.base <= 0xFFFFFF && mv.sectors >= 0 && mv.sectors <= INT_MAX / XA_FORM2);
    EXPECT(mv.srcBegin >= 0 && mv.srcBegin <= 0xFFFFFF && mv.srcSectors >= 0 && mv.srcSectors <= INT_MAX / XA_FORM2);
    EXPECT(mv.fallback >= 0 && mv.fallback <= STATE_PLACE && mv.runLba >= -1 && mv.runLba <= STATE_PLACE);
    EXPECT(mv.runSrc >= 0 && mv.runSrc <= STATE_PLACE && mv.lastLba >= -1 && mv.lastLba <= STATE_PLACE);
}

static void run(int from) {
    static const int places[] = {-150,          0,              RUN_BASE - 1,     RUN_BASE, RUN_BASE + 1,
                                 RUN_BASE + 50, RUN_BASE + 130, DISC_SECTORS - 9, 0xFFFFFF};
    head = from;
    readOn(3);
    if (mv.base >= 0) seek(mv.base); /* checks mv.base + mv.sectors arithmetic without UB */
    seek(hostileBelow(2) ? head : from + (int)hostileBelow(4)); /* a pause: the run goes on, or from a little before */
    readOn(12);
    for (int i = 0; i < 4; i++) {
        seek(hostileBelow(3) ? RUN_BASE + (int)hostileBelow(200)
                             : places[hostileBelow(sizeof places / sizeof places[0])]);
        readOn(4);
    }
    if (hostileBelow(4) == 0) whole();
}

/* A game's own states, a movie, a seek or some sectors after another: they go in as they are. */
static void sound(void) {
    situation = NONE;
    play();
    for (int i = 0; i < 4000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        size_t what = hostileBelow(20);
        if (what == 0) movieVideoEnd();
        else if (what < 3) movieVideoBegin(1, CLIP, RUN_BASE, PLACES(RUN_FRAMES * RUN_PER), CLIPS);
        else if (what < 9) seek(hostileBelow(4) ? RUN_BASE - 5 + (int)hostileBelow(170) : RUN_BASE);
        else readOn(1 + (int)hostileBelow(60));
        EXPECT(stateSame(movieVideoStateIo));
    }
}

int main(void) {
    static const int32_t numbers[] = {INT_MIN,      INT_MIN + 1, -2,             0,           RUN_BASE + 8,
                                      SRC_BASE + 8, 0xFFFFFF,    INT_MAX - 1000, INT_MAX - 1, INT_MAX};
    enum { NUMBERS = sizeof numbers / sizeof numbers[0], FIELDS = sizeof(MovieVideo) / sizeof(int32_t) };
    sound();
    whole();
    saveCalls = 0;
    movieVideoStageMode(MOVIE_VIDEO_ORIGINAL);
    EXPECT(saveCalls == 0 && !strcmp(lastSetKey, "movie_video") && !strcmp(lastSetValue, "original"));
    movieVideoSetMode(MOVIE_VIDEO_LANGUAGE);
    EXPECT(saveCalls == 1 && !strcmp(lastSetKey, "movie_video") && !strcmp(lastSetValue, "language"));
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        int from = head;
        hostileTake(movieVideoStateIo);
        EXPECT(hostileLoad(movieVideoStateIo, 0));
        for (int i = 0; i < 1200 + NUMBERS * FIELDS; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            int one = i - 1200; /* (after the random ones, each number at each place) */
            int in = one < 0 ? hostileLoad(movieVideoStateIo, seed)
                             : stateWith(movieVideoStateIo, "movie", (size_t)(one % FIELDS) * sizeof(int32_t),
                                         &numbers[one / FIELDS], sizeof(int32_t));
            if (!in) continue;
            hostileState = seed;
            ranges();
            run(from);
        }
    }
    printf("movievideohostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
