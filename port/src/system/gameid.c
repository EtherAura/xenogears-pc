/* The running game's identity (include/pc_gameid.h, gameid.h). */

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "common.h"
#include "gameid.h"
#include "pc_gameid.h"
#include "readlines.h"
#include "savestate.h"
#include "settings.h"

#define TAIL_OFFSET PC_GAMEID_TAIL_DATA /* in the save's data (block +PC_GAMEID_TAIL_BLOCK) */
#define MAGIC PC_GAMEID_MAGIC
_Static_assert(TAIL_OFFSET == 0x1E00, "the tail's place in the save data");
_Static_assert(sizeof(MAGIC) - 1 == PC_GAMEID_MAGIC_BYTES && PC_GAMEID_ID_AT == 4, "the magic, then the id");
#define CLEAR_MAGIC PC_GAMEID_CLEAR_MAGIC
_Static_assert(PC_GAMEID_CLEAR_AT == PC_GAMEID_ID_AT + 4, "the clear record starts where the id ends");
_Static_assert(sizeof(CLEAR_MAGIC) - 1 == PC_GAMEID_CLEAR_MAGIC_BYTES &&
                   PC_GAMEID_CLEAR_VERSION_AT == PC_GAMEID_CLEAR_MAGIC_BYTES &&
                   PC_GAMEID_CLEAR_FLAGS_AT == PC_GAMEID_CLEAR_VERSION_AT + 1 &&
                   PC_GAMEID_CLEAR_FLAGS_AT < PC_GAMEID_CLEAR_BYTES,
               "the clear record's magic, version and flags");
_Static_assert(TAIL_OFFSET + PC_GAMEID_CLEAR_AT + PC_GAMEID_CLEAR_BYTES <= 0x1EFF, "the tail ends before the sum byte");

static unsigned gameId;    /* 0: not saved yet, or a save without one */
static int gameFresh = 1;  /* the kernel's new game, nothing loaded */
static int gameCleared;    /* the game was cleared: its saves carry the clear record */

/* The lines read (readlines.h): weak here only, for the tests that link this file without them. */
extern void readLinesGame(unsigned id, int fresh, int event) __attribute__((weak));
extern void xgVisitGame(unsigned id, int assigned, int restoring) __attribute__((weak));

static void changed(int event, int restoring) {
    if (pcBestiaryGameChanged != NULL) pcBestiaryGameChanged(gameId, gameFresh, event == READLINES_NUMBERED);
    if (readLinesGame != NULL) readLinesGame(gameId, gameFresh, event);
    if (xgVisitGame != NULL) xgVisitGame(gameId, event == READLINES_NUMBERED, restoring);
}

char* gameRecordPath(const char* name, unsigned id) {
    const char* settings = settingsPath();
    if (settings == NULL || settings[0] == '\0') return NULL;
    const char* slash = strrchr(settings, '/');
#ifdef _WIN32
    const char* back = strrchr(settings, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
#endif
    const char* ending = strrchr(name, '.'); /* the name's own, or .txt */
    size_t folder = slash != NULL ? (size_t)(slash - settings + 1) : 0;
    size_t size = strlen(name) + sizeof("-00000000.txt");
    char* path = malloc(folder + size);
    if (path == NULL) return NULL;
    memcpy(path, settings, folder);
    if (ending != NULL && id != 0) snprintf(path + folder, size, "%.*s-%08x%s", (int)(ending - name), name, id, ending);
    else if (ending != NULL) snprintf(path + folder, size, "%s", name);
    else if (id != 0) snprintf(path + folder, size, "%s-%08x.txt", name, id);
    else snprintf(path + folder, size, "%s.txt", name);
    return path;
}

static unsigned newId(void) {
    static unsigned serial;
    uint64_t a = (uint64_t)time(NULL) * 0x9E3779B97F4A7C15ull;
    a ^= SDL_GetPerformanceCounter() * 0xC2B2AE3D27D4EB4Full;
    a ^= (uint64_t)++serial << 48;
    a ^= a >> 29;
    a *= 0xBF58476D1CE4E5B9ull;
    a ^= a >> 32;
    unsigned id = (unsigned)a;
    return id != 0 ? id : 1;
}

unsigned portGameId(void) { return gameId; }
int portGameFresh(void) { return gameFresh; }
int portGameCleared(void) { return gameCleared; }

void pcGameIdSetCleared(int cleared) { gameCleared = cleared != 0; }

void pcGameIdNewGame(void) {
    gameId = 0;
    gameFresh = 1;
    gameCleared = 0;
    changed(READLINES_NEW_GAME, 0);
}

/* Cleared only by a record of the version known here; anything else is not. */
static int readCleared(const u8* r) {
    return memcmp(r, CLEAR_MAGIC, PC_GAMEID_CLEAR_MAGIC_BYTES) == 0 &&
           r[PC_GAMEID_CLEAR_VERSION_AT] == PC_GAMEID_CLEAR_VERSION &&
           (r[PC_GAMEID_CLEAR_FLAGS_AT] & PC_GAMEID_CLEAR_FLAG_CLEARED) != 0;
}

/* A game not cleared leaves the record's bytes as they are, but for a stale
 * record, which would read back as cleared: that one is zeroed. */
static void writeCleared(u8* r) {
    if (gameCleared) {
        memset(r, 0, PC_GAMEID_CLEAR_BYTES);
        memcpy(r, CLEAR_MAGIC, PC_GAMEID_CLEAR_MAGIC_BYTES);
        r[PC_GAMEID_CLEAR_VERSION_AT] = PC_GAMEID_CLEAR_VERSION;
        r[PC_GAMEID_CLEAR_FLAGS_AT] = PC_GAMEID_CLEAR_FLAG_CLEARED;
    } else if (memcmp(r, CLEAR_MAGIC, PC_GAMEID_CLEAR_MAGIC_BYTES) == 0) {
        memset(r, 0, PC_GAMEID_CLEAR_BYTES);
    }
}

void pcGameIdLoadTail(const u8* data) {
    const u8* t = data + TAIL_OFFSET;
    const u8* i = t + PC_GAMEID_ID_AT;
    gameId = memcmp(t, MAGIC, PC_GAMEID_MAGIC_BYTES) == 0
                 ? (unsigned)i[0] | (unsigned)i[1] << 8 | (unsigned)i[2] << 16 | (unsigned)i[3] << 24
                 : 0;
    gameFresh = 0;
    gameCleared = readCleared(t + PC_GAMEID_CLEAR_AT);
    changed(READLINES_LOADED, 0);
}

void pcGameIdSaveTail(u8* data) {
    u8* t = data + TAIL_OFFSET;
    if (gameId == 0) {
        gameId = newId();
        changed(READLINES_NUMBERED, 0);
        gameFresh = 0;
    }
    memcpy(t, MAGIC, PC_GAMEID_MAGIC_BYTES);
    u8* i = t + PC_GAMEID_ID_AT;
    i[0] = (u8)gameId;
    i[1] = (u8)(gameId >> 8);
    i[2] = (u8)(gameId >> 16);
    i[3] = (u8)(gameId >> 24);
    writeCleared(t + PC_GAMEID_CLEAR_AT);
}

void gameIdStateIo(XgState* s) {
    XG_STATE_VAR(s, gameId);
    XG_STATE_VAR(s, gameFresh);
    XG_STATE_VAR(s, gameCleared);
    if (xgStateLoading(s)) changed(READLINES_LOADED, 1);
}
