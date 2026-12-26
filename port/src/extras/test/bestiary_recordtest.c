#include "bestiary_record.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "card/saves.h"
#include "cd/cd.h"
#include "common.h"
#include "main/game_state.h"
#include "pc_bestiary.h"
#include "pc_photo.h"
#include "system/gameid.h"
#include "system/photo.h"
#include "system/settings.h"

static int failures;
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "bestiary_recordtest:%d: %s\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

enum { PATH_SIZE = 2048 }; /* room for the long paths below */

static char settingsFile[PATH_SIZE];
static char carrySetting[16];
static int settingsWrites;
static int disc = 1;
static int japanese;
static int drawing, restoring;
int pcPhotoDrawing(void) { return drawing; }
int photoActive(void) { return drawing || restoring; }
GameState gameState;

const char* settingsPath(void) { return settingsFile; }
const char* settingsGet(const char* key) {
    CHECK(strcmp(key, "bestiary_carry") == 0);
    return carrySetting[0] ? carrySetting : NULL;
}
void settingsSet(const char* key, const char* value) {
    CHECK(strcmp(key, "bestiary_carry") == 0);
    snprintf(carrySetting, sizeof carrySetting, "%s", value);
}
void settingsDescribe(const char* key, const char* comment) {
    (void)key;
    (void)comment;
}
int settingsSave(void) {
    settingsWrites++;
    return 1;
}
int cardGameSaves(CardGameSave* out, int max, int region) {
    (void)out;
    (void)max;
    (void)region;
    return 0;
}
int cdDiscIsJapanese(void) { return japanese; }
int getCurrentDiscNumber(void) { return disc; }

static int fileEquals(const char* path, const char* expected) {
    size_t size;
    char* data = SDL_LoadFile(path, &size);
    int equal = data && size == strlen(expected) && memcmp(data, expected, size) == 0;
    SDL_free(data);
    return equal;
}

static void checkSharedRecord(const char* path, const char* staging) {
    static const char fixture[] =
        "# 1 9 9 7\n"
        "U 1 0 0 9\n"     /* discard high bits */
        "U 1 0 0 4\n"     /* merge with the first row */
        "U 1 0 0 1\n"     /* overlapping bits stay set */
        "J 2 255 127 15\n"
        "U 2 0 0 2\n"
        "J 1 0 0 4\n"
        "X 1 9 9 7\n"
        "u 1 9 9 7\n"
        "U 0 0 0 7\n"
        "U 3 0 0 7\n"
        "U 1 -1 0 7\n"
        "U 1 256 0 7\n"
        "U 1 0 -1 7\n"
        "U 1 0 128 7\n"
        "U 1 9 9\n";
    CHECK(SDL_SaveFile(path, fixture, sizeof fixture - 1));
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 4);
    CHECK(xgBestiaryState('U', 1, 0, 0) == (XG_BESTIARY_SEEN | XG_BESTIARY_CAUGHT_UP));
    CHECK(xgBestiaryState('J', 2, 255, 127) == 7);
    CHECK(xgBestiaryState('U', 2, 0, 0) == XG_BESTIARY_DEFEATED);
    CHECK(xgBestiaryState('J', 1, 0, 0) == XG_BESTIARY_CAUGHT_UP);

    drawing = 1;
    pcBestiaryNote(8, 9, 1);
    CHECK(pcBestiaryKnown(0, 0) == 0 && !pcBestiaryKnown(8, 9));
    CHECK(xgBestiaryCount() == 4 && fileEquals(path, fixture));
    drawing = 0;

    CHECK(xgBestiaryCatchUp('U', 1, 8, 9) == 1);
    CHECK(xgBestiaryState('U', 1, 8, 9) == XG_BESTIARY_CAUGHT_UP);
    CHECK(xgBestiaryCatchUp('U', 1, 8, 9) == 0);
    CHECK(xgBestiaryCatchUp('J', 2, 255, 127) == 0);
    CHECK(fileEquals(path, fixture));

    /* A blocked staging path must leave the existing destination intact. */
    CHECK(SDL_CreateDirectory(staging));
    xgBestiarySave();
    CHECK(fileEquals(path, fixture));
    CHECK(SDL_RemovePath(staging));
    xgBestiarySave();
    CHECK(!SDL_GetPathInfo(staging, NULL));
    CHECK(!fileEquals(path, fixture));

    /* Force a disk reload by changing games before returning to the shared record. */
    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 5);
    CHECK(xgBestiaryState('U', 1, 8, 9) == XG_BESTIARY_CAUGHT_UP);
    CHECK(xgBestiaryState('U', 1, 0, 0) == (XG_BESTIARY_SEEN | XG_BESTIARY_CAUGHT_UP));
    CHECK(xgBestiaryState('J', 2, 255, 127) == 7);
    CHECK(xgBestiaryState('U', 2, 0, 0) == XG_BESTIARY_DEFEATED);
    CHECK(xgBestiaryState('J', 1, 0, 0) == XG_BESTIARY_CAUGHT_UP);

    japanese = 1;
    disc = 2;
    pcBestiaryNote(3, 4, 1);
    CHECK(xgBestiaryState('J', 2, 3, 4) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    CHECK(pcBestiaryKnown(3, 4));
    pcBestiaryGameChanged(0, 1, 0);
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryState('J', 2, 3, 4) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));

    /* A rewrite would remove this marker even if every record bit stayed the same. */
    static const char marker[] = "# Detect a redundant save\n";
    FILE* file = fopen(path, "ab");
    CHECK(file != NULL);
    if (file == NULL) return;
    CHECK(fputs(marker, file) >= 0);
    CHECK(fclose(file) == 0);
    size_t beforeSize;
    char* before = SDL_LoadFile(path, &beforeSize);
    CHECK(before != NULL);
    pcBestiaryNote(3, 4, 1);
    pcBestiaryNote(3, 4, 0);
    size_t afterSize;
    char* after = SDL_LoadFile(path, &afterSize);
    CHECK(before && after && beforeSize == afterSize && memcmp(before, after, beforeSize) == 0);
    SDL_free(before);
    SDL_free(after);
}

static void checkFreshGames(const char* first, const char* next) {
    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryGameFresh() && xgBestiaryGameId() == 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(5, 6, 1);
    CHECK(!SDL_GetPathInfo(first, NULL));
    restoring = 1;
    pcBestiaryGameChanged(0, 1, 0); /* gameIdStateIo puts back the same fresh game */
    restoring = 0;
    drawing = 1;
    CHECK(pcBestiaryKnown(5, 6));
    drawing = 0;
    pcBestiaryGameChanged(0xbeef, 1, 1);
    CHECK(!xgBestiaryGameFresh() && xgBestiaryGameId() == 0xbeef);
    CHECK(SDL_GetPathInfo(first, NULL));
    CHECK(settingsWrites == 0);

    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 0);
    xgBestiaryView(0xbeef);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('J', 2, 5, 6) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    xgBestiaryViewGame();

    xgBestiaryCarry(0xbeef);
    CHECK(strcmp(carrySetting, "0000beef") == 0 && settingsWrites == 1);
    CHECK(xgBestiaryCarryPending() == 0xbeef);
    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('J', 2, 5, 6) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    pcBestiaryNote(7, 8, 0);
    CHECK(!SDL_GetPathInfo(next, NULL));
    pcBestiaryGameChanged(0xcafe, 1, 1);
    CHECK(SDL_GetPathInfo(next, NULL));
    CHECK(strcmp(carrySetting, "none") == 0 && settingsWrites == 2);
    CHECK(xgBestiaryCarryPending() == XG_BESTIARY_CARRY_NONE);

    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 0);
    xgBestiaryView(0xcafe);
    CHECK(xgBestiaryCount() == 2);
    CHECK(xgBestiaryState('J', 2, 5, 6) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    CHECK(xgBestiaryState('J', 2, 7, 8) == XG_BESTIARY_SEEN);
    xgBestiaryView(0xbeef);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('J', 2, 7, 8) == 0);
}

/* Without a settings file a record is in memory only. */
static void checkNoSettings(void) {
    settingsFile[0] = '\0';
    xgBestiaryViewGame();
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(1, 2, 1);
    CHECK(xgBestiaryCount() == 1);
    CHECK(!SDL_GetPathInfo("bestiary.txt", NULL));
    xgBestiaryReset();
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(1, 2, 1);
    pcBestiaryGameChanged(0xbeef, 0, 0);
    CHECK(xgBestiaryCount() == 0);
}

/* Windows opens no name over 259 characters here, and macOS none over 1023 bytes. */
#if !defined(_WIN32) && !defined(__APPLE__)
enum {
    PART_LENGTH = 200,   /* one folder's name (a file system's limit for one is 255) */
    PARTS = 6,           /* folders in each other */
    FILLED_LENGTH = 1011 /* with settings.ini after it, all that a 1024-byte buffer holds */
};

static void joinPath(char* out, const char* folder, const char* name) {
    CHECK(SDL_snprintf(out, PATH_SIZE, "%s/%s", folder, name) < PATH_SIZE);
}

static int fileCount(const char* folder) {
    int count = -1;
    char** names = SDL_GlobDirectory(folder, NULL, 0, &count);
    CHECK(names != NULL);
    SDL_free(names);
    return count;
}

/* The folder and every file in it, also one a failed check left there. */
static void removeFolder(const char* folder) {
    int count = 0;
    char** names = SDL_GlobDirectory(folder, NULL, 0, &count);
    CHECK(names != NULL);
    for (int i = 0; names != NULL && i < count; i++) {
        char path[PATH_SIZE];
        joinPath(path, folder, names[i]);
        CHECK(SDL_RemovePath(path));
    }
    SDL_free(names);
    CHECK(SDL_RemovePath(folder));
}

/* Every record is beside settings.ini, however long its folder's path; the ones in the folders above stay as they are. */
static void checkLongFolder(const char* dir) {
    static const char other[] = "U 1 99 99 7\n";
    static char folders[PARTS + 1][PATH_SIZE], others[PARTS][PATH_SIZE];
    CHECK(SDL_snprintf(folders[0], PATH_SIZE, "%s", dir) < PATH_SIZE);
    for (int i = 0; i < PARTS; i++) {
        char part[PART_LENGTH + 1];
        memset(part, 'a' + i, PART_LENGTH);
        part[PART_LENGTH] = '\0';
        joinPath(others[i], folders[i], "bestiary.txt");
        CHECK(SDL_SaveFile(others[i], other, sizeof other - 1));
        joinPath(folders[i + 1], folders[i], part);
        CHECK(SDL_CreateDirectory(folders[i + 1]));
    }
    const char* folder = folders[PARTS];
    char shared[PATH_SIZE], first[PATH_SIZE];
    CHECK(strlen(folder) >= 1100);
    joinPath(settingsFile, folder, "settings.ini");
    joinPath(shared, folder, "bestiary.txt");
    joinPath(first, folder, "bestiary-0000beef.txt");
    japanese = 0;
    disc = 1;

    xgBestiaryViewGame();
    pcBestiaryGameChanged(0, 1, 0);
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(1, 2, 1);
    CHECK(SDL_GetPathInfo(shared, NULL));
    CHECK(fileCount(folder) == 1);
    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('U', 1, 1, 2) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));

    /* The next new game starts with that record and keeps its own under its id. */
    xgBestiaryCarry(0);
    pcBestiaryGameChanged(0, 1, 0);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('U', 1, 1, 2) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    pcBestiaryGameChanged(0xbeef, 1, 1);
    CHECK(SDL_GetPathInfo(first, NULL));
    CHECK(fileCount(folder) == 2);
    xgBestiaryReset();
    CHECK(!SDL_GetPathInfo(first, NULL));
    CHECK(SDL_GetPathInfo(shared, NULL));

    pcBestiaryGameChanged(0, 0, 0);
    CHECK(xgBestiaryCount() == 1);
    xgBestiaryReset();
    CHECK(xgBestiaryCount() == 0);
    CHECK(!SDL_GetPathInfo(shared, NULL));
    CHECK(fileCount(folder) == 0);

    for (int i = 0; i < PARTS; i++) CHECK(fileEquals(others[i], other));
    for (int i = PARTS; i > 0; i--) removeFolder(folders[i]);
    CHECK(SDL_RemovePath(others[0]));
}

/* The folder's path leaves room for settings.ini in 1024 bytes, not for the longer names of two games' records. */
static void checkFilledFolder(const char* dir) {
    char folder[PATH_SIZE], first[PATH_SIZE], next[PATH_SIZE];
    joinPath(folder, dir, "filled");
    CHECK(SDL_CreateDirectory(folder));
    joinPath(first, folder, "bestiary-0000beef.txt");
    joinPath(next, folder, "bestiary-0000cafe.txt");
    size_t at = strlen(folder);
    memcpy(settingsFile, folder, at);
    settingsFile[at++] = '/';
    if ((FILLED_LENGTH - at) % 2 != 0) settingsFile[at++] = '/';
    while (at < FILLED_LENGTH) {
        settingsFile[at++] = '.';
        settingsFile[at++] = '/';
    }
    CHECK(at == FILLED_LENGTH);
    memcpy(settingsFile + at, "settings.ini", sizeof "settings.ini");
    japanese = 0;
    disc = 1;

    xgBestiaryViewGame();
    pcBestiaryGameChanged(0xbeef, 0, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(1, 2, 1);
    pcBestiaryGameChanged(0xcafe, 0, 0);
    CHECK(xgBestiaryCount() == 0);
    pcBestiaryNote(3, 4, 0);
    CHECK(SDL_GetPathInfo(first, NULL));
    CHECK(SDL_GetPathInfo(next, NULL));
    CHECK(fileCount(folder) == 2); /* no .new file */

    pcBestiaryGameChanged(0xbeef, 0, 0);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('U', 1, 1, 2) == (XG_BESTIARY_SEEN | XG_BESTIARY_DEFEATED));
    CHECK(xgBestiaryState('U', 1, 3, 4) == 0);
    xgBestiaryView(0xcafe);
    CHECK(xgBestiaryCount() == 1);
    CHECK(xgBestiaryState('U', 1, 3, 4) == XG_BESTIARY_SEEN);
    CHECK(xgBestiaryState('U', 1, 1, 2) == 0);
    removeFolder(folder);
}
#endif

int main(void) {
    char dir[64], shared[128], staging[128], first[128], next[128];
    snprintf(dir, sizeof dir, "xg-bestiary-recordtest-%llu", (unsigned long long)SDL_GetTicksNS());
    if (SDL_GetPathInfo(dir, NULL) || !SDL_CreateDirectory(dir)) {
        fprintf(stderr, "bestiary_recordtest: cannot create %s\n", dir);
        return 1;
    }
    snprintf(settingsFile, sizeof settingsFile, "%s/settings.ini", dir);
    snprintf(shared, sizeof shared, "%s/bestiary.txt", dir);
    snprintf(staging, sizeof staging, "%s/bestiary.txt.new", dir);
    snprintf(first, sizeof first, "%s/bestiary-0000beef.txt", dir);
    snprintf(next, sizeof next, "%s/bestiary-0000cafe.txt", dir);
    checkSharedRecord(shared, staging);
    checkFreshGames(first, next);
    checkNoSettings();
#if !defined(_WIN32) && !defined(__APPLE__)
    checkLongFolder(dir);
    checkFilledFolder(dir);
#endif

    const char* records[] = {shared, first, next};
    for (size_t i = 0; i < SDL_arraysize(records); i++) {
        char temp[132];
        snprintf(temp, sizeof temp, "%s.new", records[i]);
        CHECK(!SDL_GetPathInfo(temp, NULL));
        if (SDL_GetPathInfo(temp, NULL)) CHECK(SDL_RemovePath(temp));
        if (SDL_GetPathInfo(records[i], NULL)) CHECK(SDL_RemovePath(records[i]));
    }
    CHECK(SDL_RemovePath(dir));
    return failures != 0;
}
