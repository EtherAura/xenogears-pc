/* The movie being shown, as the Japanese cutscene audio and the captions know it (regional.c), from a hostile state
 * (system/test/statehostile.h): where it begins on the running disc and in the Japanese one.
 *
 * A movie plays with the audio of the player's Japanese disc (situations). Whatever the state's numbers say, an audio
 * sector keeps its identity and gets a Japanese one's sound or silence, any other sector stays, and the captions are
 * looked up for any movie and frame. */
#include "../regional.c"

#include "system/test/statehostile.h"
#include "statesame.h"

#include <limits.h>

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- the discs ----------------------------------------------------------------------------------------------- */

enum {
    HEADER = 200, /* the movie directory's in the file table; its clips follow */
    RUN_SECTORS = 400,
    SOURCE_SECTORS = 40000,
    CODING = 0x01,
};
static int runClip(int clip) { return 1000 + 500 * clip; }
static int sourceClip(int clip) { return 100000 + 50000 * clip; }

struct CdDisc {
    int disc;
};
static CdDisc japanese[2] = {{1}, {2}};
static int running, runningJapanese; /* the disc in the drive */

/* Disc `disc`'s file table and directories: its movies. */
static void discIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES], int disc, int source) {
    int clips = disc == 1 ? 17 : source ? 8 : 12;
    memset(table, 0, CD_FILE_TABLE_BYTES);
    memset(dirs, 0xFF, CD_DIRECTORY_BYTES);
    put32(table + 7 * HEADER + 3, (unsigned)-clips);
    for (int k = 0; k < clips; k++) {
        uint8_t* e = table + 7 * (HEADER + 1 + k);
        put32(e, (unsigned)(source ? sourceClip(k) : runClip(k)));
        put32(e + 3, (unsigned)(source ? SOURCE_SECTORS : RUN_SECTORS) * 2336);
    }
    dirs[2 * 0x19] = HEADER + 1, dirs[2 * 0x19 + 1] = 0;
    dirs[2 * 60] = (uint8_t)disc, dirs[2 * 60 + 1] = 0;
}
int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]) {
    discIndex(table, dirs, running, runningJapanese);
    return 1;
}

static void audioSector(int tag, int lba, uint8_t out[2352]) {
    unsigned at = (unsigned)lba * 131 + ((unsigned)lba >> 8) * 17 + (unsigned)tag * 29 + 1;
    for (unsigned i = 0; i < 2352; i++) out[i] = (uint8_t)(at + i * 7);
    out[15] = 2;
    out[18] = out[22] = 0x64;
    out[19] = out[23] = CODING;
}
/* A Japanese disc: its index at sectors 24 and 40, audio at every other. */
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    static uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES];
    int t = lba + 150; /* (as the reader takes it: disc.c, from the image's first sector) */
    if (disc == NULL || t < 150 || t >= 1000000) return 0;
    audioSector(disc->disc, lba, out);
    if (lba < 24 || lba > 40) return 1;
    discIndex(table, dirs, disc->disc, 1);
    out[18] = 0x08;
    memcpy(out + 24, lba < 40 ? table + 2048 * (lba - 24) : dirs, 2048);
    return 1;
}
CdDisc* discOpen(const char* path) { return &japanese[path[2] - '1']; }
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    (void)lba, (void)out;
    return 0;
}
int cdDiscIsJapanese(void) { return runningJapanese; }
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    memset(info, 0, sizeof *info);
    snprintf(info->region, sizeof info->region, "JP");
    snprintf(why, size, "%s", "");
    info->disc = path[2] - '0';
    return 1;
}
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image, (void)region, (void)disc, (void)out, (void)size;
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int cdSetupPath(const char* path, char* out, size_t size) { return snprintf(out, size, "%s", path) > 0; }
int l10nLanguage(void) { return 0; }
const char* l10nLanguageCode(int i) { return i ? "de" : "en"; }

/* The settings: Japanese audio on, the captions of `track`, their sounds and songs. */
static int track, saveCalls, lastSetInt;
static const char *lastSetKey, *lastSetValue;
const char* settingsGet(const char* key) {
    return !strcmp(key, "japanese_disc1") ? "jp1" : !strcmp(key, "japanese_disc2") ? "jp2" : NULL;
}
void settingsSet(const char* key, const char* value) { lastSetKey = key, lastSetValue = value; }
void settingsSetInt(const char* key, int value) { lastSetKey = key, lastSetInt = value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { saveCalls++; return 1; }
int settingsBool(const char* key, int def) { return !strcmp(key, "japanese_cutscene_audio") ? 1 : def; }
int settingsInt(const char* key, int def) {
    return !strcmp(key, "cutscene_subtitles") ? track : !strcmp(key, "cutscene_sound_captions") ? 2
         : !strcmp(key, "cutscene_lyrics") ? 1 : def;
}

/* ---- a movie ------------------------------------------------------------------------------------------------- */

enum {
    NONE,
    DISC1, /* clip 2 with the same clip's audio */
    DISC2, /* clip 9 with clip 6's, 2000 frames on */
    REEL,  /* the Japanese Disc 2's clip 6, with songs of its own */
    SITUATIONS
};

static void play(void) {
    running = situation == DISC1 ? 1 : 2;
    runningJapanese = situation == REEL;
    regionalMovieEnd();
    if (situation == NONE) return;
    int clip = situation == DISC1 ? 2 : situation == DISC2 ? 9 : 6;
    regionalMovieBegin((situation == REEL ? sourceClip(clip) : runClip(clip)) + 5);
    EXPECT(movie.active && movie.clip == clip);
#if VERSION_JP /* (this build's own movies speak Japanese: as the other one leaves it) */
    movie.audio = 1;
    movie.sourceLba = sourceClip(movie.sourceClip);
    movie.sourceSectors = SOURCE_SECTORS;
#endif
    if (situation == REEL) movie.audio = 0;
    else EXPECT(movie.audio && movie.sourceLba == sourceClip(situation == DISC1 ? 2 : 6));
    regionalMovieFrame(37);
}

static void sector(int lba) {
    uint8_t raw[2352], was[2352];
    audioSector(9, lba, raw);
    if (hostileBelow(4) == 0) raw[18] = 0x48; /* the picture's */
    memcpy(was, raw, sizeof raw);
    regionalMovieSector(lba, raw);
    EXPECT(!memcmp(raw, was, 24) && !memcmp(raw + 2328, was + 2328, 24));
    if (!memcmp(raw, was, sizeof raw)) return;
    EXPECT(was[18] == 0x64);
    int silent = 1;
    for (int i = 24; i < 2328; i++) silent &= raw[i] == 0;
    if (!silent) EXPECT(movie.audio && movie.sourceSectors > 0);
}

static void ranges(void) {
    EXPECT(movie.baseLba >= 0 && movie.baseLba <= 0xFFFFFF && movie.sourceLba >= 0 && movie.sourceLba <= 0xFFFFFF);
}

static void run(void) {
    static const int places[] = {-150, 0, 1000, 449849, 0xFFFFFF};
    int identity[5];
    for (int i = 0; i < 4; i++) sector(runClip(hostileBelow(2) ? 9 : 2) + (int)hostileBelow(RUN_SECTORS));
    sector(places[hostileBelow(sizeof places / sizeof places[0])]);
    for (int i = 0; i < 3; i++) {
        track = (int)hostileBelow(6);
        for (int t = 0; t <= REGIONAL_PACK_SUBTITLES; t++) {
            const char* text = regionalCaptionWith(t, (int)hostileBelow(4));
            EXPECT(text == NULL || strlen(text) < 2048);
        }
        regionalSubtitle();
        regionalMovieIdentity(identity);
        if (i == 1) regionalMovieFrame((int)hostileBelow(5000));
    }
    if (hostileBelow(8)) return;
    /* The next movie plays as it should. */
    int was = situation;
    situation = DISC1;
    play();
    uint8_t raw[2352], jp[2352];
    audioSector(9, runClip(2) + 83, raw);
    regionalMovieSector(runClip(2) + 83, raw);
    discRead(&japanese[0], sourceClip(2) + 87, jp);
    EXPECT(!memcmp(raw + 24, jp + 24, 2304));
    situation = was;
}

/* A game's own states, a movie, a frame or a sector after another: they go in as they are. */
static void sound(void) {
    for (int i = 0; i < 6000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        size_t what = hostileBelow(8);
        if (what == 0) situation = (int)hostileBelow(SITUATIONS), play();
        else if (what == 1) regionalMovieBegin((int)hostileBelow(12000));
        else if (what < 4) regionalMovieFrame((int)hostileBelow(3000));
        else sector((int)hostileBelow(12000));
        EXPECT(stateSame(regionalStateIo));
    }
}

int main(void) {
    static const int32_t numbers[] = {INT_MIN, INT_MIN + 999, -1, 0, 1000, 0xFFFFFF, INT_MAX - 1000, INT_MAX};
    enum { NUMBERS = sizeof numbers / sizeof numbers[0], FIELDS = sizeof(RegionalMovie) / sizeof(int32_t) };
    sound();
    saveCalls = 0;
    regionalStageSubtitles(2);
    EXPECT(saveCalls == 0 && !strcmp(lastSetKey, "cutscene_subtitles") && lastSetInt == 2);
    regionalSetSubtitles(1);
    EXPECT(saveCalls == 1 && !strcmp(lastSetKey, "cutscene_subtitles") && lastSetInt == 1);
    regionalStageCaptionLanguage("de");
    EXPECT(saveCalls == 1 && !strcmp(lastSetKey, "cutscene_caption_language") && !strcmp(lastSetValue, "de"));
    regionalSetCaptionLanguage("en");
    EXPECT(saveCalls == 2 && !strcmp(lastSetKey, "cutscene_caption_language") && !strcmp(lastSetValue, "en"));
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(regionalStateIo);
        EXPECT(hostileLoad(regionalStateIo, 0));
        for (int i = 0; i < 2000 + NUMBERS * FIELDS; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            int one = i - 2000; /* (after the random ones, each number at each place) */
            int in = one < 0 ? hostileLoad(regionalStateIo, seed)
                             : stateWith(regionalStateIo, "movie", (size_t)(one % FIELDS) * sizeof(int32_t),
                                         &numbers[one / FIELDS], sizeof(int32_t));
            if (!in) continue;
            hostileState = seed;
            ranges();
            run();
        }
    }
    printf("regionalhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
