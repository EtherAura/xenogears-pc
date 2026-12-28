/* The game's identity (gameid.c): a fresh game has none; its first save
 * gives it one, written into the save data's free tail; loading reads it
 * back; a tail without one is no id. The record keeper's hook sees each
 * change. A cleared game's saves carry the clear record after the id. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "pc_gameid.h"
#include "system/gameid.h"
#include "system/readlines.h"
#include "system/savestate.h"
#include "system/settings.h"

/* A state of gameid.c's part: each chunk's tag, place and size kept
 * (savestate.c's format aside). Strong over savestate.h's weak declarations. */
struct XgState {
    int loading;
    size_t at;
    unsigned char bytes[256];
    struct {
        char tag[32];
        size_t at, n;
    } chunks[8];
    int count;
};
int xgStateLoading(const XgState* s) { return s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (s->at + n > sizeof s->bytes || s->count == 8) abort();
    if (s->loading) {
        memcpy(p, s->bytes + s->at, n);
    } else {
        snprintf(s->chunks[s->count].tag, sizeof s->chunks[0].tag, "%s", tag);
        s->chunks[s->count].at = s->at;
        s->chunks[s->count++].n = n;
        memcpy(s->bytes + s->at, p, n);
    }
    s->at += n;
}

static int changes, assigned;
static unsigned lastId;
static int lastFresh;
void pcBestiaryGameChanged(unsigned id, int fresh, int isAssigned) {
    changes++;
    assigned += isAssigned;
    lastId = id;
    lastFresh = fresh;
}

/* The list of the lines read hears of the same changes, and which kind each is. */
static int lineChanges[3];
static int lastEvent;
static unsigned linesId;
static int linesFresh;
void readLinesGame(unsigned id, int fresh, int event) {
    lineChanges[event]++;
    lastEvent = event;
    linesId = id;
    linesFresh = fresh;
}

static const char* settingsFile;
const char* settingsPath(void) { return settingsFile; }

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static int recordIs(const char* settings, const char* name, unsigned id, const char* want) {
    settingsFile = settings;
    char* path = gameRecordPath(name, id);
    int same = path != NULL && want != NULL ? strcmp(path, want) == 0 : path == NULL && want == NULL;
    free(path);
    return same;
}

/* A record's file is beside settings.ini, under the game's id. */
static void testRecordPath(void) {
    CHECK(recordIs("/a.b/c/settings.ini", "bestiary", 0xBEEF, "/a.b/c/bestiary-0000beef.txt"));
    CHECK(recordIs("/a.b/c/settings.ini", "lines", 0xFFFFFFFFu, "/a.b/c/lines-ffffffff.txt"));
    CHECK(recordIs("/a.b/c/settings.ini", "bestiary", 0, "/a.b/c/bestiary.txt"));
    CHECK(recordIs("settings.ini", "lines", 0, "lines.txt"));
    CHECK(recordIs("settings.ini", "lines", 1, "lines-00000001.txt"));
    CHECK(recordIs("/a.b/c/settings.ini", "lastlines.bin", 0xBEEF, "/a.b/c/lastlines-0000beef.bin"));
    CHECK(recordIs("settings.ini", "lastlines.bin", 0xFFFFFFFFu, "lastlines-ffffffff.bin"));
    CHECK(recordIs("settings.ini", "lastlines.bin", 0, "lastlines.bin"));
    CHECK(recordIs("settings.ini", "a.b.longer", 1, "a.b-00000001.longer"));
    CHECK(recordIs("", "lines", 1, NULL));
    CHECK(recordIs(NULL, "lines", 0, NULL));
}

/* Each kind of change by its name: a new game, a load (a save's or a state's), the first save's number. */
static void testLinesHook(void) {
    static u8 data[0x1F00];
    static XgState st;
    memset(data, 0, sizeof(data));
    memset(lineChanges, 0, sizeof(lineChanges));
    pcGameIdNewGame();
    CHECK(lineChanges[READLINES_NEW_GAME] == 1 && linesId == 0 && linesFresh == 1);
    pcGameIdSaveTail(data);
    CHECK(lineChanges[READLINES_NUMBERED] == 1 && linesId == portGameId() && linesId != 0 && linesFresh == 1);
    pcGameIdSaveTail(data);
    CHECK(lineChanges[READLINES_NUMBERED] == 1 && lineChanges[READLINES_LOADED] == 0);
    pcGameIdLoadTail(data);
    CHECK(lineChanges[READLINES_LOADED] == 1 && linesId == portGameId() && linesFresh == 0);
    memset(&st, 0, sizeof st);
    gameIdStateIo(&st);
    CHECK(lineChanges[READLINES_LOADED] == 1);
    st.at = 0;
    st.loading = 1;
    gameIdStateIo(&st);
    CHECK(lineChanges[READLINES_LOADED] == 2 && lastEvent == READLINES_LOADED);
    CHECK(lineChanges[READLINES_NEW_GAME] == 1 && lineChanges[READLINES_NUMBERED] == 1);
}

/* Whether every byte of a save's data outside [from, to) is v. */
static int restIs(const u8* data, int from, int to, u8 v) {
    for (int i = 0; i < 0x1F00; i++) {
        if ((i < from || i >= to) && data[i] != v) return 0;
    }
    return 1;
}

/* Whether the tail's first 8 bytes are the running game's id record. */
static int idRecordIs(const u8* data, unsigned id) {
    const u8 want[8] = {'X', 'G', 'I', 'D', (u8)id, (u8)(id >> 8), (u8)(id >> 16), (u8)(id >> 24)};
    return memcmp(data + 0x1E00, want, 8) == 0;
}

/* New Game after a loss gets its own id. Continue can still return to the old game. */
static void testNewGameAfterLoss(void) {
    static u8 oldSave[0x1F00], newSave[0x1F00];
    pcGameIdNewGame();
    pcGameIdSaveTail(oldSave);
    unsigned oldId = portGameId();
    CHECK(oldId != 0 && idRecordIs(oldSave, oldId));

    pcGameIdNewGame();
    CHECK(portGameId() == 0 && portGameFresh());
    pcGameIdSaveTail(newSave);
    unsigned newId = portGameId();
    CHECK(newId != 0 && newId != oldId && idRecordIs(newSave, newId));

    pcGameIdLoadTail(oldSave);
    CHECK(portGameId() == oldId && !portGameFresh());
}

/* The clear record after the id: 'XGCL', version 1, flags (bit 0: cleared), two zero bytes. */
static void testCleared(void) {
    static const u8 record[8] = {'X', 'G', 'C', 'L', 1, 1, 0, 0};
    static const u8 none[8];
    static u8 data[0x1F00], again[0x1F00];

    /* a cleared game's save holds the record, and only the 16 bytes of the two
     * records are written: the sum byte (+0x1EFF) stays the game's */
    pcGameIdNewGame();
    CHECK(portGameCleared() == 0);
    pcGameIdSetCleared(4); /* any nonzero */
    CHECK(portGameCleared() == 1);
    memset(data, 0, sizeof(data));
    pcGameIdSaveTail(data);
    unsigned id = portGameId();
    CHECK(id != 0 && idRecordIs(data, id));
    CHECK(memcmp(data + 0x1E08, record, 8) == 0);
    CHECK(restIs(data, 0x1E00, 0x1E10, 0) && data[0x1EFF] == 0);
    memset(again, 0x5A, sizeof(again));
    pcGameIdSaveTail(again);
    CHECK(memcmp(again + 0x1E00, data + 0x1E00, 16) == 0 && restIs(again, 0x1E00, 0x1E10, 0x5A));

    /* a new game is not cleared; the save read back is, with its id, and saves the same bytes again */
    pcGameIdNewGame();
    CHECK(portGameCleared() == 0 && portGameId() == 0);
    pcGameIdLoadTail(data);
    CHECK(portGameCleared() == 1 && portGameId() == id && portGameFresh() == 0);
    memcpy(again, data, sizeof(data));
    pcGameIdSaveTail(again);
    CHECK(memcmp(again, data, sizeof(data)) == 0);
    memset(again, 0, sizeof(again));
    pcGameIdSaveTail(again);
    CHECK(memcmp(again, data, sizeof(data)) == 0);

    /* a game not cleared writes its id's 8 bytes and no other */
    pcGameIdNewGame();
    memset(data, 0x5A, sizeof(data));
    pcGameIdSaveTail(data);
    CHECK(portGameId() != 0 && idRecordIs(data, portGameId()));
    CHECK(restIs(data, 0x1E00, 0x1E08, 0x5A));

    /* but a stale record is wiped, those 8 bytes alone */
    memcpy(data + 0x1E08, record, 8);
    pcGameIdSaveTail(data);
    CHECK(portGameCleared() == 0 && memcmp(data + 0x1E08, none, 8) == 0);
    CHECK(data[0x1E10] == 0x5A && restIs(data, 0x1E00, 0x1E10, 0x5A));
    CHECK(idRecordIs(data, portGameId()));
    pcGameIdLoadTail(data);
    CHECK(portGameCleared() == 0);

    /* loaded over a cleared game: an id alone, an empty tail and each near miss are not cleared */
    memset(data, 0, sizeof(data));
    pcGameIdSetCleared(1);
    pcGameIdLoadTail(data);
    CHECK(portGameCleared() == 0 && portGameId() == 0);
    memcpy(data + 0x1E00, "XGID\x78\x56\x34\x12", 8);
    pcGameIdSetCleared(1);
    pcGameIdLoadTail(data);
    CHECK(portGameCleared() == 0 && portGameId() == 0x12345678u);
    static const u8 nearMiss[][8] = {
        {'X', 'G', 'C', 'M', 1, 1, 0, 0},    /* another magic */
        {'Y', 'G', 'C', 'L', 1, 1, 0, 0},
        {'X', 'G', 'C', 'L', 0, 1, 0, 0},    /* another version */
        {'X', 'G', 'C', 'L', 2, 1, 0, 0},
        {'X', 'G', 'C', 'L', 1, 0, 0, 0},    /* the flag clear */
        {'X', 'G', 'C', 'L', 1, 0xFE, 0, 0}, /* every flag but it */
    };
    for (size_t m = 0; m < sizeof(nearMiss) / sizeof(nearMiss[0]); m++) {
        memcpy(data + 0x1E08, nearMiss[m], 8);
        pcGameIdSetCleared(1);
        pcGameIdLoadTail(data);
        CHECK(portGameCleared() == 0 && portGameId() == 0x12345678u);
    }
    memcpy(data + 0x1E08, record, 8); /* and the record itself, in the same place, is */
    pcGameIdLoadTail(data);
    CHECK(portGameCleared() == 1 && portGameId() == 0x12345678u);
}

int main(void) {
    static u8 data[0x1F00];

    pcGameIdNewGame();
    CHECK(portGameId() == 0 && portGameFresh() == 1);
    CHECK(changes == 1 && lastId == 0 && lastFresh == 1 && assigned == 0);

    memset(data, 0, sizeof(data));
    pcGameIdSaveTail(data);
    unsigned id = portGameId();
    CHECK(id != 0 && portGameFresh() == 0);
    CHECK(assigned == 1 && lastId == id && lastFresh == 1); /* assigned while still fresh */
    CHECK(memcmp(data + 0x1E00, "XGID", 4) == 0);
    CHECK(data[0x1E04] == (u8)id && data[0x1E07] == (u8)(id >> 24));
    /* all four id bytes, little-endian */
    CHECK(data[0x1E04] == (u8)portGameId() && data[0x1E05] == (u8)(portGameId() >> 8) &&
          data[0x1E06] == (u8)(portGameId() >> 16) && data[0x1E07] == (u8)(portGameId() >> 24));
    /* only the tail is touched */
    int clean = 1;
    for (int i = 0; i < 0x1E00; i++) clean &= data[i] == 0;
    for (int i = 0x1E08; i < 0x1F00; i++) clean &= data[i] == 0;
    CHECK(clean);

    pcGameIdSaveTail(data); /* a second save keeps the id */
    CHECK(portGameId() == id && assigned == 1);

    pcGameIdNewGame();
    CHECK(portGameId() == 0 && portGameFresh() == 1);
    pcGameIdLoadTail(data);
    CHECK(portGameId() == id && portGameFresh() == 0 && lastId == id && lastFresh == 0);

    memset(data, 0, sizeof(data));
    pcGameIdLoadTail(data); /* a save written without an id */
    CHECK(portGameId() == 0 && portGameFresh() == 0);
    pcGameIdSaveTail(data); /* gets one now, and the hook sees it was not fresh */
    CHECK(portGameId() != 0 && portGameId() != id && assigned == 2 && lastFresh == 0);

    /* a near-miss magic is no id, whatever follows it (loads assign nothing) */
    static const char* const nearMiss[] = {"XGIE", "YGID"};
    for (int m = 0; m < 2; m++) {
        memset(data, 0, sizeof(data));
        memcpy(data + 0x1E00, nearMiss[m], 4);
        data[0x1E04] = 0x78; data[0x1E05] = 0x56; data[0x1E06] = 0x34; data[0x1E07] = 0x12;
        pcGameIdNewGame();
        pcGameIdLoadTail(data);
        CHECK(portGameId() == 0 && portGameFresh() == 0);
    }

    /* a hand-built tail decodes all four id bytes, little-endian */
    memset(data, 0, sizeof(data));
    memcpy(data + 0x1E00, "XGID", 4);
    data[0x1E04] = 0x78; data[0x1E05] = 0x56; data[0x1E06] = 0x34; data[0x1E07] = 0x12;
    pcGameIdNewGame();
    pcGameIdLoadTail(data);
    CHECK(portGameId() == 0x12345678u && portGameFresh() == 0 && lastId == 0x12345678u && lastFresh == 0);
    CHECK(assigned == 2);

    /* a saving pass records the id, then the fresh flag, and calls no hook */
    static XgState st;
    memset(data, 0, sizeof(data));
    memcpy(data + 0x1E00, "XGID", 4);
    data[0x1E04] = 0xD4; data[0x1E05] = 0xC3; data[0x1E06] = 0xB2; data[0x1E07] = 0xA1;
    pcGameIdLoadTail(data);
    CHECK(portGameId() == 0xA1B2C3D4u && portGameFresh() == 0);
    int changesBefore = changes;
    pcGameIdSetCleared(1); /* the third chunk's value; no hook either */
    memset(&st, 0, sizeof st);
    gameIdStateIo(&st);
    CHECK(st.count == 3);
    CHECK(strcmp(st.chunks[0].tag, "gameId") == 0 && st.chunks[0].n == sizeof(unsigned));
    CHECK(strcmp(st.chunks[1].tag, "gameFresh") == 0 && st.chunks[1].n == sizeof(int));
    CHECK(strcmp(st.chunks[2].tag, "gameCleared") == 0 && st.chunks[2].n == sizeof(int));
    unsigned savedId;
    int savedFresh, savedCleared;
    memcpy(&savedId, st.bytes + st.chunks[0].at, sizeof savedId);
    memcpy(&savedFresh, st.bytes + st.chunks[1].at, sizeof savedFresh);
    memcpy(&savedCleared, st.bytes + st.chunks[2].at, sizeof savedCleared);
    CHECK(savedId == 0xA1B2C3D4u && savedFresh == 0);
    CHECK(savedCleared == 1);
    CHECK(changes == changesBefore);
    CHECK(portGameId() == 0xA1B2C3D4u && portGameFresh() == 0);
    CHECK(portGameCleared() == 1);

    /* a loading pass of that state over a new game restores the id, the fresh
     * flag and the clear marker, and calls the hook once with them (a load
     * assigns nothing) */
    pcGameIdNewGame();
    CHECK(portGameId() == 0 && portGameFresh() == 1 && lastId == 0 && lastFresh == 1);
    CHECK(portGameCleared() == 0);
    changesBefore = changes;
    int assignedBefore = assigned;
    st.at = 0;
    st.loading = 1;
    gameIdStateIo(&st);
    CHECK(st.at == sizeof(unsigned) + sizeof(int) + sizeof(int));
    CHECK(portGameId() == 0xA1B2C3D4u && portGameFresh() == 0);
    CHECK(portGameCleared() == 1);
    CHECK(changes == changesBefore + 1 && lastId == 0xA1B2C3D4u && lastFresh == 0);
    CHECK(assigned == assignedBefore);

    /* a state of a game not cleared, loaded over a cleared one, takes the marker away */
    pcGameIdSetCleared(0);
    memset(&st, 0, sizeof st);
    gameIdStateIo(&st);
    pcGameIdSetCleared(1);
    st.at = 0;
    st.loading = 1;
    gameIdStateIo(&st);
    CHECK(portGameCleared() == 0);

    testNewGameAfterLoss();
    testCleared();
    testLinesHook();
    testRecordPath();

    printf(failures ? "gameidtest: %d failure(s)\n" : "gameidtest: ok\n", failures);
    return failures != 0;
}
