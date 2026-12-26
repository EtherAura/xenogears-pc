/* The disc swap's watch of the game (swap.c) and the file tables' place at a reset (boot.c) from a hostile state
 * (system/test/statehostile.h).
 *
 * The game waits for the other disc as it does at the end of the first (situations). Whatever the state's flags and
 * count say, its polls go on being counted, a new wait gets its disc (or the player is asked for it) and a reset has
 * whole tables. */
#include "../swap.c"

#include "system/test/statehostile.h"
#include "statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- what the two files call --------------------------------------------------------------------------------- */

static HwEvent queued; /* a swapEvent under way */
static int swaps;      /* discs that went into the drive */
static int inDrive;    /* the disc there */
static int there;      /* the other one's image can be found */

double hwNow(void) { return 1; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)at, (void)arg;
    queued = fn;
}
static void safePoint(void) {
    HwEvent fn = queued;
    queued = NULL;
    if (fn != NULL) fn(NULL);
}

const char* settingsGet(const char* key) { return key[0] ? NULL : key; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { return 1; }
void presentNotice(const char* fmt, ...) { (void)fmt; }

static int discOf(const char* path) { return path[0] == '1' ? 1 : path[0] == '2' ? 2 : 0; }
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    memset(info, 0, sizeof *info);
    info->disc = discOf(path);
    snprintf(info->region, sizeof info->region, "US");
    snprintf(why, size, "no such image");
    return info->disc != 0;
}
int cdVerifyPair(const char* first, const char* other, const char* region, CdImageInfo info[2], char* why,
                 size_t size) {
    (void)region;
    return cdVerifyImage(first, &info[0], why, size) && cdVerifyImage(other, &info[1], why, size) &&
           info[0].disc + info[1].disc == 3;
}
int cdImageSibling(const char* path, char* out, size_t size) {
    (void)path, (void)out, (void)size;
    return 0;
}
int cdImagePathDisc(const char* path, char* out, size_t size) {
    (void)path, (void)out, (void)size;
    return 0;
}
int cdImageDiscs(const char* path) {
    (void)path;
    return 1;
}
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image, (void)region;
    snprintf(out, size, "%d.cue", disc);
    return there;
}
int cdChangeDisc(const char* path) {
    if (!there) return 0;
    inDrive = discOf(path);
    swaps++;
    return 1;
}
int cdInsertDisc(const char* path) { return cdChangeDisc(path); }

/* The disc in the drive: its number at LBA 0x17, its file table and its directory's from 0x18 and 0x28. */
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    memset(out, lba == 0x17 ? 0 : inDrive, CD_RAW_SECTOR);
    if (lba == 0x17) {
        memcpy(out + 24, "DS0n_XENOGEARS", 14);
        out[24 + 3] = (uint8_t)('0' + inDrive);
    }
    EXPECT(lba >= 0x17 && lba <= 0x28);
    return 1;
}
int driveExeTables(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]) {
    (void)table, (void)dirs;
    return 0;
}

/* ---- a game's wait for the other disc ------------------------------------------------------------------------ */

enum {
    PLAYING, /* no wait */
    WAITING, /* the drive stopped and asked twice whether its shell is open */
    ASKED,   /* the swap is on its way */
    MISSING, /* no image of the other disc: the player was asked for it */
    SITUATIONS
};

static void polled(int n) {
    while (n-- > 0) cdSwapNoteCommand(CDC_NOP);
}

static uint8_t fileTable[0x8000];
static uint16_t directoryTable[0x3D];

static void play(void) {
    queued = NULL;
    inDrive = 1;
    there = situation != MISSING;
    cdSwapInit("1.cue");
    cdSwapNoteCommand(CDC_PAUSE);
    polls = pending = 0;
    if (situation == PLAYING) return;
    cdSwapNoteCommand(CDC_STOP);
    polled(situation == WAITING ? 2 : AUTO_POLLS);
    if (situation != MISSING) return;
    safePoint();
    EXPECT(settled && missing);
    polled(20);
}

static void io(XgState* s) {
    swapStateIo(s);
    bootStateIo(s);
}

static void ranges(void) { EXPECT(polls >= 0 && polls <= INT_MAX / 2); }

static void run(void) {
    int was = swaps;
    if (hostileBelow(4)) safePoint();
    /* The wait under way goes on. */
    int waits = afterStop != 0 && !settled && swaps == was;
    for (int i = 0; i < 6; i++) {
        polled(1);
        if (pending && queued) safePoint();
        cdSwapTakeMissing();
    }
    if (waits && !pending) EXPECT(there ? swaps == was + 1 : settled);
    there = 1;
    if (hostileBelow(2)) cdSwapRequest();
    /* The next one: a flag that says the swap is on its way when none is leaves it to the player's key. */
    queued = NULL;
    cdSwapNoteCommand(CDC_PAUSE);
    EXPECT(cdSwapRequest() == -1);
    was = swaps;
    cdSwapNoteCommand(CDC_STOP);
    polled(AUTO_POLLS + 1);
    EXPECT(cdSwapWanted());
    if (pending && queued == NULL) EXPECT(cdSwapRequest() == (paths[1][0] != '\0'));
    else safePoint();
    if (paths[1][0]) EXPECT(swaps == was + 1);
    /* A reset: the tables stay, or the disc's come whole. */
    memset(fileTable, 9, sizeof fileTable);
    memset(directoryTable, 9, sizeof directoryTable);
    if (hostileBelow(2)) cdBootTablesReload();
    cdBootTables(fileTable, directoryTable);
    int byte = fileTable[0], other = 0;
    for (size_t i = 0; i < sizeof fileTable; i++) other += fileTable[i] != byte;
    for (size_t i = 0; i < sizeof directoryTable; i++) other += ((uint8_t*)directoryTable)[i] != byte;
    EXPECT(other == 0 && (byte == 9 || byte == inDrive));
}

/* A game's own states, a command or a poll after another: they go in as they are. */
static void sound(void) {
    static const uint8_t commands[] = {CDC_NOP, CDC_NOP, CDC_NOP,  CDC_NOP,  CDC_NOP,
                                       CDC_NOP, CDC_NOP, CDC_STOP, CDC_STOP, CDC_READN};
    situation = PLAYING;
    play();
    for (int i = 0; i < 20000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        cdSwapNoteCommand(commands[hostileBelow(sizeof commands)]);
        if (hostileBelow(3) == 0) safePoint();
        if (hostileBelow(50) == 0) there = !there;
        if (hostileBelow(50) == 0) cdSwapForReset();
        if (hostileBelow(50) == 0) cdBootTablesReload();
        if (hostileBelow(50) == 0) cdBootTables(fileTable, directoryTable);
        EXPECT(stateSame(io));
    }
}

int main(void) {
    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(io);
        EXPECT(hostileLoad(io, 0));
        for (int i = 0; i < 2000; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            play(); /* (the paths are this run's, not the state's) */
            if (!hostileLoad(io, seed)) continue;
            ranges();
            run();
        }
    }
    printf("swaphostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
