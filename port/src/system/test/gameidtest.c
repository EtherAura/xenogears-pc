/* The game's identity (gameid.c): a fresh game has none; its first save
 * gives it one, written into the save data's free tail; loading reads it
 * back; a tail without one is no id. The record keeper's hook sees each
 * change. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "pc_gameid.h"
#include "system/gameid.h"
#include "system/savestate.h"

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

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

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
    memset(&st, 0, sizeof st);
    gameIdStateIo(&st);
    CHECK(st.count == 2);
    CHECK(strcmp(st.chunks[0].tag, "gameId") == 0 && st.chunks[0].n == sizeof(unsigned));
    CHECK(strcmp(st.chunks[1].tag, "gameFresh") == 0 && st.chunks[1].n == sizeof(int));
    unsigned savedId;
    int savedFresh;
    memcpy(&savedId, st.bytes + st.chunks[0].at, sizeof savedId);
    memcpy(&savedFresh, st.bytes + st.chunks[1].at, sizeof savedFresh);
    CHECK(savedId == 0xA1B2C3D4u && savedFresh == 0);
    CHECK(changes == changesBefore);
    CHECK(portGameId() == 0xA1B2C3D4u && portGameFresh() == 0);

    /* a loading pass of that state over a new game restores the id and the
     * fresh flag, and calls the hook once with them (a load assigns nothing) */
    pcGameIdNewGame();
    CHECK(portGameId() == 0 && portGameFresh() == 1 && lastId == 0 && lastFresh == 1);
    changesBefore = changes;
    int assignedBefore = assigned;
    st.at = 0;
    st.loading = 1;
    gameIdStateIo(&st);
    CHECK(st.at == sizeof(unsigned) + sizeof(int));
    CHECK(portGameId() == 0xA1B2C3D4u && portGameFresh() == 0);
    CHECK(changes == changesBefore + 1 && lastId == 0xA1B2C3D4u && lastFresh == 0);
    CHECK(assigned == assignedBefore);

    printf(failures ? "gameidtest: %d failure(s)\n" : "gameidtest: ok\n", failures);
    return failures != 0;
}
