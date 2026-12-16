/* Cutscene captions (cd/regional.c: the text pack's reader, clipOwnPictures, regionalSubtitle and the subtitle
 * settings' migration; xg-9t2ts), disc-free: the running disc's movie directory and every sector are synthetic,
 * built by this test.
 *
 * The running disc's tables come from a stub of driveImageIndex, its sectors from a stub of cdReadRawSector (Mode 2
 * user data: clip 0's first sector a picture sector, 60 01 01 80, the rest none). clipOwnPictures compares a clip
 * with the release's (releaseClips: its sector count and the CRC-32 of its sampled picture sectors); for the clip
 * that matches, this test sets the picture sector's last four bytes so its CRC-32 is the one releaseClips lists
 * (CRC-32 is linear: the four bytes follow from the CRC of the bytes before them). cdDiscSectorCount and
 * pwSubsMovie (weak in regional.c) are defined here: the first forgets clipOwnPictures' answers when it changes,
 * the second is switched between 0 and 1. backlogCaption (weak) records what regionalMovieFrame passes it.
 * regional.c is included whole (its statics checked directly); settings.c runs with XG_SETTINGS=none.
 *
 * Only the pack reader's results and NULL are asserted, never a built-in caption's text: the test passes with or
 * without subtitles.inc.
 *
 *   a  the pack reader gets {japanese, disc, clip, frame} from regionalMovieBegin and regionalMovieFrame (track 3,
 *      stored as 5), US Disc 1 and a Japanese Disc 2; no reader, or no movie, gives NULL
 *   b  regionalSubtitle gives NULL over a clip whose sector count or sampled CRC differs from releaseClips (the
 *      reader not called), or while pwSubsMovie returns 1; the clip that matches keeps its captions; the answer is
 *      remembered until the disc's sector count changes
 *   c  a clip not in releaseClips, or a failed read, gives ownPictures -1 and the captions stay on
 *   d  a legacy cutscene_subtitles of 3 or 4 reads as track 1 or 2 with sound level 2; regionalSetSoundCaptions
 *      rewrites it, regionalSetSubtitles keeps its sound level
 *   e  regionalSetSubtitles(3) stores 5 (read back as 3); out of range stores 0
 *
 * An argument of case letters runs only those (all of them without one). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../test/env.h"
#include "../regional.c"

static int failures, checks;
#define EXPECT(c, cond, ...)                                                                                          \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL (%c) %s:%d: %s: ", c, __FILE__, __LINE__, #cond);                                            \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

enum {
    HEADER = 200, /* the movie directory's header in the file table; its clips follow */
    CLIPS = 20,   /* more than Disc 1's 17, so clip 17 is in no release */
    BASE = 1000,
    STRIDE = 100000,
    MATCHED_SECTORS = 784,   /* the release's Disc 1 clip 0 (both releases) */
    MATCHED_CRC = 0xae6f30bd,
    OTHER_SECTORS = 100,     /* Disc 1 clip 1 is 3880 (US), 3848 (JP) */
};

struct CdDisc {
    int unused;
};
static uint8_t runTable[CD_FILE_TABLE_BYTES], runDirs[CD_DIRECTORY_BYTES];
static int clipSectors[CLIPS];
static int japaneseDisc, pwSubs, discSectors = 1, reads, failLba = -1, tweak;
static uint8_t picture[2048]; /* clip 0's first sector's user data */

/* ---- the stubs (cd_internal.h, cd.h, verify.h, setup.h, uihooks.h, savestate.h; the weak hooks) ---- */

int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]) {
    memcpy(table, runTable, CD_FILE_TABLE_BYTES);
    memcpy(dirs, runDirs, CD_DIRECTORY_BYTES);
    return 1;
}
static int clipLba(int clip) { return BASE + STRIDE * clip; }
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    reads++;
    if (lba == failLba) return 0;
    memset(out, 0, CD_RAW_SECTOR);
    out[15] = 2;
    out[18] = out[22] = 0x08;
    if (lba == clipLba(0)) {
        memcpy(out + 24, picture, sizeof(picture));
        if (tweak) out[24 + 100] ^= 1;
    } else {
        for (int i = 0; i < 2048; i++) out[24 + i] = (uint8_t)(lba + i * 3 + 1); /* no picture header (01 ...) */
        out[24] = 0x01;
    }
    return 1;
}
int cdDiscSectorCount(void) { return discSectors; }
int pwSubsMovie(void) { return pwSubs; }
static const char* backlogLast;
static int backlogCalls;
void backlogCaption(const char* utf8) {
    backlogLast = utf8;
    backlogCalls++;
}
int cdDiscIsJapanese(void) { return japaneseDisc; }
CdDisc* discOpen(const char* path) {
    (void)path;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    (void)disc;
    (void)lba;
    (void)out;
    return 0;
}
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)path;
    (void)info;
    snprintf(why, size, "not in this test");
    return 0;
}
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image;
    (void)region;
    (void)disc;
    (void)out;
    (void)size;
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int cdSetupPath(const char* path, char* out, size_t size) { return snprintf(out, size, "%s", path) > 0; }
int l10nLanguage(void) { return 0; }
const char* l10nLanguageCode(int i) {
    (void)i;
    return "en";
}
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the pack reader ---- */

static const char packLine[] = "pack line";
static int packCalls, packArgs[4];
static const char* reader(int japanese, int disc, int clip, int frame) {
    packCalls++;
    packArgs[0] = japanese;
    packArgs[1] = disc;
    packArgs[2] = clip;
    packArgs[3] = frame;
    return packLine;
}

/* ---- the synthetic disc ---- */

static void entry(uint8_t* t, int index, int lba, uint32_t size) {
    uint8_t* e = t + 7 * index;
    e[0] = (uint8_t)lba;
    e[1] = (uint8_t)(lba >> 8);
    e[2] = (uint8_t)(lba >> 16);
    for (int i = 0; i < 4; i++) e[3 + i] = (uint8_t)(size >> (8 * i));
}
/* The running disc `disc`: its movie directory of CLIPS clips, clip 0 the release's, clip 1 of another length. */
static void running(int disc) {
    memset(runTable, 0, sizeof(runTable));
    memset(runDirs, 0xFF, sizeof(runDirs));
    entry(runTable, HEADER, 0, (uint32_t)-CLIPS);
    for (int k = 0; k < CLIPS; k++) {
        clipSectors[k] = k == 0 ? MATCHED_SECTORS : k == 1 ? OTHER_SECTORS : 50 + k;
        entry(runTable, HEADER + 1 + k, clipLba(k), (uint32_t)clipSectors[k] * 2336);
    }
    runDirs[2 * 0x19] = (uint8_t)(HEADER + 1);
    runDirs[2 * 0x19 + 1] = (uint8_t)((HEADER + 1) >> 8);
    runDirs[2 * 60] = (uint8_t)disc;
    runDirs[2 * 60 + 1] = 0;
}
/* clipOwnPictures' answers forgotten (the disc's sector count changed); every stub back to normal. */
static void fresh(int disc, int japanese) {
    regionalMovieEnd();
    running(disc);
    japaneseDisc = japanese;
    discSectors++;
    failLba = -1;
    tweak = 0;
    pwSubs = 0;
    reads = 0;
    packCalls = 0;
    memset(packArgs, 0xFF, sizeof(packArgs));
    regionalSetPackCaptionReader(reader);
    settingsSetInt("cutscene_subtitles", 5);
}
static void begin(int clip) { regionalMovieBegin(clipLba(clip) + 2); }

/* The picture sector: its header, filler, and four bytes that make its CRC-32 releaseClips' for Disc 1 clip 0. */
static void forgePicture(void) {
    uint32_t t[256];
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        t[n] = c;
    }
    picture[0] = 0x60;
    picture[1] = 0x01;
    picture[2] = 0x01;
    picture[3] = 0x80;
    for (int i = 4; i < 2044; i++) picture[i] = (uint8_t)(i * 7 + 3);
    uint32_t before = ~SDL_crc32(0, picture, 2044); /* the register after the first 2044 bytes */
    uint32_t r = ~(uint32_t)MATCHED_CRC;
    for (int step = 0; step < 4; step++) { /* four zero-byte steps undone */
        int k = 0;
        while (k < 256 && (t[k] >> 24) != (r >> 24)) k++;
        r = ((r ^ t[k]) << 8) | (uint32_t)k;
    }
    put32(picture + 2044, r ^ before);
    EXPECT('-', SDL_crc32(0, picture, 2048) == MATCHED_CRC, "the forged picture sector's CRC-32 is %08x",
           (unsigned)SDL_crc32(0, picture, 2048));
}

/* ---- the cases ---- */

static void caseA(void) {
    fresh(1, 0);
    EXPECT('a', regionalSubtitlesEnabled() == REGIONAL_PACK_SUBTITLES, "stored 5 reads as %d",
           regionalSubtitlesEnabled());
    EXPECT('a', regionalSubtitle() == NULL && packCalls == 0, "no movie: a caption, or the reader called %d times",
           packCalls);
    begin(17);
    EXPECT('a', movie.active && movie.disc == 1 && movie.clip == 17 && movie.japanese == 0,
           "US Disc 1 clip 17: active %d, disc %d, clip %d, japanese %d", movie.active, movie.disc, movie.clip,
           movie.japanese);
    backlogCalls = 0;
    regionalMovieFrame(42);
    EXPECT('a', packCalls == 1 && packArgs[0] == 0 && packArgs[1] == 1 && packArgs[2] == 17 && packArgs[3] == 42,
           "the reader got %d calls, {%d, %d, %d, %d}, not {0, 1, 17, 42}", packCalls, packArgs[0], packArgs[1],
           packArgs[2], packArgs[3]);
    EXPECT('a', backlogCalls == 1 && backlogLast == packLine, "the backlog got %d calls, not the reader's line",
           backlogCalls);
    EXPECT('a', regionalSubtitle() == packLine && packCalls == 2, "regionalSubtitle: not the reader's line");
    regionalSetPackCaptionReader(NULL);
    EXPECT('a', regionalSubtitle() == NULL, "no reader: a caption");
    backlogCalls = 0;
    regionalMovieFrame(43);
    EXPECT('a', backlogCalls == 1 && backlogLast == NULL, "no reader: the backlog got a caption");

    /* A Japanese Disc 2, clip 12 (in no release: its captions not suppressed). */
    fresh(2, 1);
    begin(12);
    regionalMovieFrame(7);
    EXPECT('a', packCalls == 1 && packArgs[0] == 1 && packArgs[1] == 2 && packArgs[2] == 12 && packArgs[3] == 7,
           "the reader got %d calls, {%d, %d, %d, %d}, not {1, 2, 12, 7}", packCalls, packArgs[0], packArgs[1],
           packArgs[2], packArgs[3]);
    /* Ended: nothing. */
    regionalMovieEnd();
    packCalls = 0;
    regionalMovieFrame(8);
    EXPECT('a', regionalSubtitle() == NULL && packCalls == 0, "after the movie: a caption");
}

static void caseB(void) {
    /* The release's clip: captions on. */
    fresh(1, 0);
    begin(0);
    EXPECT('b', movie.ownPictures == 0 && reads == (MATCHED_SECTORS + 31) / 32,
           "the release's clip 0: ownPictures %d after %d reads", movie.ownPictures, reads);
    EXPECT('b', regionalSubtitle() == packLine && packCalls == 1, "the release's clip 0: no caption");
    /* pwSubsMovie 1: none, the reader not asked; 0 again: on. */
    pwSubs = 1;
    packCalls = 0;
    EXPECT('b', regionalSubtitle() == NULL && packCalls == 0, "pwSubsMovie 1: a caption");
    pwSubs = 0;
    EXPECT('b', regionalSubtitle() == packLine, "pwSubsMovie 0 again: no caption");
    /* The same clip again (the disc unchanged): remembered, not read, even if its sectors changed. */
    tweak = 1;
    reads = 0;
    begin(0);
    EXPECT('b', movie.ownPictures == 0 && reads == 0, "remembered: ownPictures %d after %d reads", movie.ownPictures,
           reads);

    /* A sampled CRC that differs: its own pictures, no caption. */
    fresh(1, 0);
    tweak = 1;
    begin(0);
    EXPECT('b', movie.ownPictures == 1 && reads == (MATCHED_SECTORS + 31) / 32,
           "a different CRC: ownPictures %d after %d reads", movie.ownPictures, reads);
    EXPECT('b', regionalSubtitle() == NULL && packCalls == 0, "a different CRC: a caption");
    backlogCalls = 0;
    regionalMovieFrame(10);
    EXPECT('b', backlogCalls == 1 && backlogLast == NULL && packCalls == 0, "a different CRC: the backlog's caption");
    /* Remembered as its own until the disc's sector count changes. */
    tweak = 0;
    reads = 0;
    begin(0);
    EXPECT('b', movie.ownPictures == 1 && reads == 0, "remembered: ownPictures %d after %d reads", movie.ownPictures,
           reads);
    discSectors++;
    begin(0);
    EXPECT('b', movie.ownPictures == 0, "another disc: ownPictures %d, not 0", movie.ownPictures);

    /* A sector count that differs: its own pictures without a read. */
    fresh(1, 0);
    begin(1);
    EXPECT('b', movie.ownPictures == 1 && reads == 0, "clip 1 of %d sectors: ownPictures %d after %d reads",
           OTHER_SECTORS, movie.ownPictures, reads);
    EXPECT('b', regionalSubtitle() == NULL && packCalls == 0, "clip 1: a caption");

    /* The Japanese release's Disc 1 clip 0 (784 sectors, the same CRC): its captions on too. */
    fresh(1, 1);
    begin(0);
    EXPECT('b', movie.japanese == 1 && movie.ownPictures == 0, "Japanese clip 0: ownPictures %d", movie.ownPictures);
    EXPECT('b', regionalSubtitle() == packLine, "Japanese clip 0: no caption");
}

static void caseC(void) {
    /* No such release clip: not known, no read, captions on. */
    fresh(1, 0);
    begin(17);
    EXPECT('c', movie.ownPictures == -1 && reads == 0, "clip 17: ownPictures %d after %d reads", movie.ownPictures,
           reads);
    EXPECT('c', regionalSubtitle() == packLine && packCalls == 1, "clip 17: no caption");
    /* Disc 2's clip 12 (US Disc 2 has 0-11). */
    fresh(2, 0);
    begin(12);
    EXPECT('c', movie.ownPictures == -1 && reads == 0, "Disc 2 clip 12: ownPictures %d after %d reads",
           movie.ownPictures, reads);
    EXPECT('c', regionalSubtitle() == packLine, "Disc 2 clip 12: no caption");
    /* A failed read: not known, captions on. */
    fresh(1, 0);
    failLba = clipLba(0) + 64;
    begin(0);
    EXPECT('c', movie.ownPictures == -1 && reads == 3, "a failed read: ownPictures %d after %d reads",
           movie.ownPictures, reads);
    EXPECT('c', regionalSubtitle() == packLine && packCalls == 1, "a failed read: no caption");
    /* Remembered as not known too: no read until the disc changes. */
    failLba = -1;
    reads = 0;
    begin(0);
    EXPECT('c', movie.ownPictures == -1 && reads == 0, "after the failed read: ownPictures %d after %d reads",
           movie.ownPictures, reads);
}

static void caseD(void) {
    regionalMovieEnd();
    static const struct { int stored, track; } legacy[] = {{3, 1}, {4, 2}};
    for (int i = 0; i < 2; i++) {
        settingsUnset("cutscene_sound_captions");
        settingsSetInt("cutscene_subtitles", legacy[i].stored);
        EXPECT('d', regionalSubtitlesEnabled() == legacy[i].track && regionalSoundCaptions() == 2,
               "legacy %d: track %d, sounds %d, not %d and 2", legacy[i].stored, regionalSubtitlesEnabled(),
               regionalSoundCaptions(), legacy[i].track);
        /* regionalSetSoundCaptions: the level, and the track rewritten as 1 or 2. */
        regionalSetSoundCaptions(1);
        EXPECT('d', settingsInt("cutscene_subtitles", -1) == legacy[i].track && regionalSoundCaptions() == 1 &&
                        regionalSubtitlesEnabled() == legacy[i].track,
               "legacy %d after regionalSetSoundCaptions(1): stored %d, sounds %d", legacy[i].stored,
               settingsInt("cutscene_subtitles", -1), regionalSoundCaptions());
        /* regionalSetSubtitles over a legacy value with no sound level: all sounds kept. */
        settingsUnset("cutscene_sound_captions");
        settingsSetInt("cutscene_subtitles", legacy[i].stored);
        regionalSetSubtitles(legacy[i].track);
        EXPECT('d', settingsInt("cutscene_subtitles", -1) == legacy[i].track &&
                        settingsInt("cutscene_sound_captions", -1) == 2,
               "legacy %d after regionalSetSubtitles(%d): stored %d, sounds %d", legacy[i].stored, legacy[i].track,
               settingsInt("cutscene_subtitles", -1), settingsInt("cutscene_sound_captions", -1));
        /* A sound level already chosen is kept. */
        settingsSetInt("cutscene_sound_captions", 0);
        settingsSetInt("cutscene_subtitles", legacy[i].stored);
        regionalSetSubtitles(legacy[i].track);
        EXPECT('d', settingsInt("cutscene_sound_captions", -1) == 0, "legacy %d: the chosen level 0 became %d",
               legacy[i].stored, settingsInt("cutscene_sound_captions", -1));
    }
    /* Not legacy: 1 and 2 have no sounds unless chosen. */
    settingsUnset("cutscene_sound_captions");
    for (int n = 0; n <= 2; n++) {
        settingsSetInt("cutscene_subtitles", n);
        EXPECT('d', regionalSubtitlesEnabled() == n && regionalSoundCaptions() == 0, "stored %d: track %d, sounds %d",
               n, regionalSubtitlesEnabled(), regionalSoundCaptions());
    }
    /* Out of range: off. */
    settingsSetInt("cutscene_subtitles", 6);
    EXPECT('d', regionalSubtitlesEnabled() == 0 && regionalSoundCaptions() == 0, "stored 6: track %d, sounds %d",
           regionalSubtitlesEnabled(), regionalSoundCaptions());
}

static void caseE(void) {
    regionalMovieEnd();
    regionalSetSubtitles(REGIONAL_PACK_SUBTITLES);
    EXPECT('e', settingsInt("cutscene_subtitles", -1) == 5 && regionalSubtitlesEnabled() == REGIONAL_PACK_SUBTITLES,
           "the pack: stored %d, read %d", settingsInt("cutscene_subtitles", -1), regionalSubtitlesEnabled());
    for (int track = 0; track <= 2; track++) {
        regionalSetSubtitles(track);
        EXPECT('e', settingsInt("cutscene_subtitles", -1) == track, "track %d stored as %d", track,
               settingsInt("cutscene_subtitles", -1));
    }
    static const int bad[] = {-1, 4, 5};
    for (int i = 0; i < 3; i++) {
        regionalSetSubtitles(bad[i]);
        EXPECT('e', settingsInt("cutscene_subtitles", -1) == 0, "track %d stored as %d, not 0", bad[i],
               settingsInt("cutscene_subtitles", -1));
    }
    /* The pack kept through regionalSetSoundCaptions. */
    regionalSetSubtitles(REGIONAL_PACK_SUBTITLES);
    regionalSetSoundCaptions(2);
    EXPECT('e', settingsInt("cutscene_subtitles", -1) == 5, "the pack after regionalSetSoundCaptions: stored %d",
           settingsInt("cutscene_subtitles", -1));
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "abcde";
    setvbuf(stdout, NULL, _IONBF, 0);
    testSetEnv("XG_SETTINGS", "none");
    forgePicture();
    static const struct { char letter; void (*run)(void); } cases[] = {
        {'a', caseA}, {'b', caseB}, {'c', caseC}, {'d', caseD}, {'e', caseE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (strchr(only, cases[i].letter)) cases[i].run();
    regionalMovieEnd();
    printf("regionalcaptiontest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
