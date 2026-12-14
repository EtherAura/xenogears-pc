#include "gpu/gpu.h"
#include "system/savestate.h"
#include "system/savestate_internal.h"
#include "system/statecodec.h"
#include "system/stateportable.h"

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* These file operations do not need the live game, UI, or save worker. */
void presentNotice(const char* fmt, ...) {}
void presentNoticeWhy(const char* why, const char* fmt, ...) {}
static char lastLog[256];
void stateLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastLog, sizeof lastLog, fmt, args);
    va_end(args);
}
int stateLogOn(void) { abort(); }
int stateAddressesMove(void) { abort(); }
/* stateWrite's header and picture: what writeSave below fills, and no thumbnail (a file may have none). */
void stateFillHeader(StateHeader* h, size_t size, const uint8_t* body) {
    memset(h, 0, sizeof *h);
    memcpy(h->region, "US", 3);
    h->bodySize = size;
    h->bodyHash = stateHash(body, size, 0);
}
uint8_t* stateThumbnail(void) { return NULL; }
/* captureOutOfMemory: stateWriteExact's capture fails as out of memory; any other capture is a fault. */
static int captureOutOfMemory;
uint8_t* stateCapture(size_t* size, uint32_t flags) {
    if (captureOutOfMemory) {
        return NULL;
    }
    abort();
}
int statePortableMake(const uint8_t* body, size_t size, StatePortable* out, char* why, size_t whySize) { abort(); }
int stateUsable(const StateHeader* h, const uint8_t* body, const char* path, int trusted, char* why, size_t size) {
    abort();
}
const char* stateUsableRefusal(void) { abort(); }
void stateRequestDropSave(int slot) { abort(); }

static int failures;
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "stateslotstest:%d: %s failed\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

enum { BODY_SIZE = 512 };

static int writeSave(const char* path, const uint8_t* body, const char* label) {
    StateHeader h = {0};
    char why[256];
    memcpy(h.region, "US", 3);
    snprintf(h.label, sizeof h.label, "%s", label);
    h.bodySize = BODY_SIZE;
    h.bodyHash = stateHash(body, BODY_SIZE, 0);
    if (!stateFileWrite(path, &h, NULL, body, why, sizeof why)) {
        fprintf(stderr, "stateslotstest: %s: %s\n", path, why);
        return 0;
    }
    return 1;
}

static int bodyIs(const char* path, const uint8_t* expected) {
    StateHeader h;
    uint8_t* body;
    char why[256];
    if (!stateFileReadStored(path, &h, &body, why, sizeof why)) {
        fprintf(stderr, "stateslotstest: %s: %s\n", path, why);
        return 0;
    }
    int same = h.bodySize == BODY_SIZE && memcmp(body, expected, BODY_SIZE) == 0;
    free(body);
    return same;
}

static int fileIs(const char* path, const void* expected, size_t size) {
    size_t n;
    void* data = SDL_LoadFile(path, &n);
    int same = data != NULL && n == size && memcmp(data, expected, size) == 0;
    SDL_free(data);
    return same;
}

static int injectUndoFailure;
static int undoRenames;

static void checkSlotSelection(void) {
    int previous = stateSelectedSlot();

    stateSelectSlot(0);
    CHECK(stateSelectedSlot() == STATE_SLOTS);
    stateSelectSlot(STATE_SLOTS + 1);
    CHECK(stateSelectedSlot() == 1);
    stateSelectSlot(-1);
    CHECK(stateSelectedSlot() == STATE_SLOTS - 1);
    stateSelectSlot(1);
    CHECK(stateSelectedSlot() == 1);
    stateSelectSlot(STATE_SLOTS);
    CHECK(stateSelectedSlot() == STATE_SLOTS);

    stateSelectSlot(previous);
}

/* injectUndoFailure: which of stateUndoSave's renames fails (2: kept->slot, 3: .aside->kept), 0 for
 * none. The rollback's renames after it clear the error, so the message must be the failing one's. */
bool stateSlotsTestRename(const char* from, const char* to) {
    ++undoRenames;
    if (injectUndoFailure && undoRenames == injectUndoFailure) {
        return SDL_SetError("injected undo rename failure");
    }
    bool ok = SDL_RenamePath(from, to);
    if (injectUndoFailure && undoRenames > injectUndoFailure && ok) {
        SDL_ClearError();
    }
    return ok;
}

/* failAt 2: one rollback rename (.aside->slot); failAt 3: two (slot->kept, .aside->slot). */
static void checkUndoRollback(const char* slot, const char* kept, const char* aside, int failAt) {
    size_t slotSize, keptSize;
    void* slotBytes = SDL_LoadFile(slot, &slotSize);
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(slotBytes != NULL && keptBytes != NULL);
    if (slotBytes != NULL && keptBytes != NULL) {
        undoRenames = 0;
        injectUndoFailure = failAt;
        CHECK(stateUndoSave() == 0);
        injectUndoFailure = 0;
        CHECK(undoRenames == (failAt == 2 ? 3 : 5));
        CHECK(strcmp(lastLog, "Cannot undo the save to slot 1: injected undo rename failure") == 0);
        CHECK(fileIs(slot, slotBytes, slotSize));
        CHECK(fileIs(kept, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(aside, NULL));

        CHECK(stateUndoSave() == 1);
        CHECK(fileIs(slot, keptBytes, keptSize));
        CHECK(fileIs(kept, slotBytes, slotSize));
        CHECK(!SDL_GetPathInfo(aside, NULL));

        CHECK(stateUndoSave() == -1);
        CHECK(fileIs(slot, slotBytes, slotSize));
        CHECK(fileIs(kept, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(aside, NULL));
    }
    SDL_free(keptBytes);
    SDL_free(slotBytes);
}

/* The slot's file gone, only the kept state left: undo moves the kept state into the slot, and a
 * second press finds nothing to undo. Every other slot's kept state is removed first, so the lowest
 * kept slot stateUndoSave picks is this one, and nothing is left for the second press. */
static void checkUndoKeptOnly(const char* slot, const char* kept, const char* aside, const char* otherKept,
                              const uint8_t* keptBody) {
    if (SDL_GetPathInfo(slot, NULL)) {
        CHECK(SDL_RemovePath(slot));
    }
    if (SDL_GetPathInfo(otherKept, NULL)) {
        CHECK(SDL_RemovePath(otherKept));
    }
    CHECK(writeSave(kept, keptBody, "kept only"));
    size_t keptSize;
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(keptBytes != NULL);
    CHECK(!SDL_GetPathInfo(slot, NULL));
    CHECK(!SDL_GetPathInfo(aside, NULL));
    if (keptBytes != NULL) {
        lastLog[0] = '\0';
        CHECK(stateUndoSave() == 1);
        CHECK(fileIs(slot, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(kept, NULL));
        CHECK(!SDL_GetPathInfo(aside, NULL));
        CHECK(strcmp(lastLog, "Slot 1 is as it was before the last save over it") == 0);

        lastLog[0] = '\0';
        CHECK(stateUndoSave() == 0);
        CHECK(strcmp(lastLog, "No save to undo") == 0);
        CHECK(fileIs(slot, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(kept, NULL));
        CHECK(!SDL_GetPathInfo(aside, NULL));
    }
    SDL_free(keptBytes);
}

/* stateWrite takes the body it is given and frees it: a malloc'd copy. */
static uint8_t* bodyCopy(const uint8_t* body) {
    uint8_t* copy = malloc(BODY_SIZE);
    if (copy != NULL) {
        memcpy(copy, body, BODY_SIZE);
    }
    return copy;
}

/* Which slots' kept states (slot<n>.replaced.xgs) exist, slot n at bit n. */
static unsigned keptSlots(const char* dir) {
    unsigned mask = 0;
    char path[160];
    for (int slot = 1; slot <= STATE_SLOTS; slot++) {
        snprintf(path, sizeof path, "%s/slot%d.replaced.xgs", dir, slot);
        if (SDL_GetPathInfo(path, NULL)) {
            mask |= 1u << slot;
        }
    }
    return mask;
}

/* A save over slot 2's state (keepReplaced, run inline with sync=1): the new state is written beside the
 * slot, the slot's state becomes slot2.replaced.xgs, and slot 1's kept state goes. */
static void checkSaveOverSlot(const char* dir, const char* slot, const char* fresh, const char* kept,
                              const char* otherKept, const uint8_t* oldBody, const uint8_t* newBody) {
    if (SDL_GetPathInfo(fresh, NULL)) {
        CHECK(SDL_RemovePath(fresh));
    }
    CHECK(writeSave(slot, oldBody, "old slot 2"));
    CHECK(writeSave(otherKept, oldBody, "kept from slot 1"));
    CHECK(!SDL_GetPathInfo(kept, NULL));
    CHECK(!SDL_GetPathInfo(fresh, NULL));

    stateWrite(slot, "slot 2", bodyCopy(newBody), BODY_SIZE, 1, 0, 2);

    CHECK(stateWritePending() == NULL);
    CHECK(bodyIs(slot, newBody));
    CHECK(bodyIs(kept, oldBody));
    CHECK(!SDL_GetPathInfo(otherKept, NULL));
    CHECK(!SDL_GetPathInfo(fresh, NULL));
    CHECK(keptSlots(dir) == 1u << 2);
}

/* A save to an empty slot keeps nothing: the slot holds the new state, and no kept state is made or
 * removed. */
static void checkSaveToEmptySlot(const char* dir, const char* slot, const char* fresh, const char* kept,
                                 const uint8_t* body) {
    CHECK(!SDL_GetPathInfo(slot, NULL));
    unsigned before = keptSlots(dir);
    stateWrite(slot, "slot 4", bodyCopy(body), BODY_SIZE, 1, 0, 4);
    CHECK(stateWritePending() == NULL);
    CHECK(bodyIs(slot, body));
    CHECK(!SDL_GetPathInfo(fresh, NULL));
    CHECK(!SDL_GetPathInfo(kept, NULL));
    CHECK(keptSlots(dir) == before);
}

/* stateWriteExact out of memory, with no body (path: a fresh slot path) and with the exact capture
 * failing after its job was made (path2): no job is left and no file is written either time. */
static void checkWriteExactOutOfMemory(const char* path, const char* path2, const uint8_t* body) {
    StateHeader safe = {0};
    memcpy(safe.region, "US", 3);
    safe.bodySize = BODY_SIZE;
    safe.bodyHash = stateHash(body, BODY_SIZE, 0);

    CHECK(!SDL_GetPathInfo(path, NULL));
    lastLog[0] = '\0';
    stateWriteExact(path, 1, 1, &safe, NULL, BODY_SIZE, 0);
    CHECK(strcmp(lastLog, "State not saved (slot 1): out of memory") == 0);
    CHECK(!SDL_GetPathInfo(path, NULL));
    CHECK(stateWritePending() == NULL);

    CHECK(!SDL_GetPathInfo(path2, NULL));
    uint8_t* copy = bodyCopy(body); /* (stateWriteExact frees it) */
    CHECK(copy != NULL);
    if (copy != NULL) {
        lastLog[0] = '\0';
        captureOutOfMemory = 1;
        stateWriteExact(path2, 1, 1, &safe, copy, BODY_SIZE, 0);
        captureOutOfMemory = 0;
        CHECK(strcmp(lastLog, "State not saved (slot 1): out of memory") == 0);
        CHECK(!SDL_GetPathInfo(path2, NULL));
        CHECK(stateWritePending() == NULL);
    }
}

int main(void) {
    checkSlotSelection();

    char dir[80], key[100], slotA[100], slotB[100], newA[120], newB[120], keptA[120], keptB[120];
    char asideA[128], undo[100], partA[120], partB[120], partUndo[120];
    char slotC[100], newC[120], keptC[120], slotD[100], newD[120], keptD[120];
    char slotE[100], newE[120], keptE[120], slotF[100], newF[120], keptF[120];
    char exactNoBody[120], exactNoCapture[120];
    snprintf(dir, sizeof dir, "xg-stateslotstest-%llu", (unsigned long long)SDL_GetTicksNS());
    snprintf(exactNoBody, sizeof exactNoBody, "%s/exact-no-body.xgs", dir);
    snprintf(exactNoCapture, sizeof exactNoCapture, "%s/exact-no-capture.xgs", dir);
    snprintf(key, sizeof key, "%s/key", dir);
    if (SDL_GetPathInfo(dir, NULL) || !SDL_CreateDirectory(dir)) {
        fprintf(stderr, "stateslotstest: cannot create %s\n", dir);
        return 1;
    }
    void* original = NULL;
    void* staged = NULL;
    void* junkSlotE = NULL;
    size_t junkSlotESize = 0;
    if (SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_KEY", key, 1) != 0 ||
        !stateSlotPath(1, slotA, sizeof slotA) || !stateSlotPath(2, slotB, sizeof slotB) ||
        !stateSlotPath(3, slotC, sizeof slotC) || !stateSlotPath(4, slotD, sizeof slotD) ||
        !stateSlotPath(5, slotE, sizeof slotE) || !stateSlotPath(6, slotF, sizeof slotF) ||
        !stateSlotPath(STATE_UNDO, undo, sizeof undo)) {
        CHECK(0 && "configure test directory");
        CHECK(SDL_RemovePath(dir));
        return 1;
    }
    snprintf(newA, sizeof newA, "%s.new", slotA);
    snprintf(newB, sizeof newB, "%s.new", slotB);
    snprintf(keptA, sizeof keptA, "%s/slot1.replaced.xgs", dir);
    snprintf(keptB, sizeof keptB, "%s/slot2.replaced.xgs", dir);
    snprintf(asideA, sizeof asideA, "%s.aside", keptA);
    /* Slot C: a save cut between keepReplaced's two renames, the slot's state already kept and the
     * new one still beside the empty slot. */
    snprintf(newC, sizeof newC, "%s.new", slotC);
    snprintf(keptC, sizeof keptC, "%s/slot3.replaced.xgs", dir);
    /* Slot D: empty until a save to it (checkSaveToEmptySlot). */
    snprintf(newD, sizeof newD, "%s.new", slotD);
    snprintf(keptD, sizeof keptD, "%s/slot4.replaced.xgs", dir);
    /* Writes cut short (a crash, or stateWriteQuit giving up), named as stateslots.c's dropPartial
     * looks for them: a fresh save's, a save over a state's, and the undo state's. */
    snprintf(partA, sizeof partA, "%s.tmp", slotA);
    snprintf(partB, sizeof partB, "%s.new.tmp", slotB);
    snprintf(partUndo, sizeof partUndo, "%s.tmp", undo);
    /* Slot E: a .new with no readable header, which recovery leaves as it is. Slot F: a finished .new
     * with the slot's older kept state (slot6.replaced.xgs) already there, which the slot's state
     * replaces. */
    snprintf(newE, sizeof newE, "%s.new", slotE);
    snprintf(keptE, sizeof keptE, "%s/slot5.replaced.xgs", dir);
    snprintf(newF, sizeof newF, "%s.new", slotF);
    snprintf(keptF, sizeof keptF, "%s/slot6.replaced.xgs", dir);

    uint8_t oldA[BODY_SIZE] = {1}, oldB[BODY_SIZE] = {2};
    uint8_t nextA[BODY_SIZE] = {3}, nextB[BODY_SIZE] = {4};
    uint8_t oldC[BODY_SIZE] = {5}, nextC[BODY_SIZE] = {6}, nextD[BODY_SIZE] = {7};
    uint8_t oldE[BODY_SIZE] = {8}, oldF[BODY_SIZE] = {9}, nextF[BODY_SIZE] = {10}, keptOldF[BODY_SIZE] = {11};
    if (!writeSave(slotA, oldA, "old A") || !writeSave(newA, nextA, "new A") ||
        !writeSave(slotB, oldB, "old B") || !writeSave(newB, nextB, "new B") ||
        !writeSave(keptC, oldC, "old C") || !writeSave(newC, nextC, "new C") ||
        !writeSave(slotE, oldE, "old E") ||
        !writeSave(slotF, oldF, "old F") || !writeSave(newF, nextF, "new F") ||
        !writeSave(keptF, keptOldF, "older F")) {
        failures++;
        goto cleanup;
    }
    size_t originalSize, stagedSize;
    original = SDL_LoadFile(slotB, &originalSize);
    staged = SDL_LoadFile(newB, &stagedSize);
    /* With no trailer or exact state, the file ends with the packed main body. */
    if (original == NULL || staged == NULL || stagedSize < 2 || !SDL_SaveFile(newB, staged, stagedSize - 1)) {
        CHECK(0 && "truncate staged body");
        goto cleanup;
    }
    StateHeader preview;
    uint8_t* body;
    char why[256] = "";
    CHECK(!stateFileReadStored(newB, &preview, &body, why, sizeof why));
    CHECK(strcmp(why, "the file is cut short") == 0);
    free(body);
    static const char partial[] = "XGS partial";
    CHECK(SDL_SaveFile(partA, partial, sizeof partial - 1));
    CHECK(SDL_SaveFile(partB, partial, sizeof partial - 1));
    CHECK(SDL_SaveFile(partUndo, partial, sizeof partial - 1));
    CHECK(!SDL_GetPathInfo(slotC, NULL));
    static const char junk[] = "junk";
    junkSlotE = SDL_LoadFile(slotE, &junkSlotESize);
    CHECK(junkSlotE != NULL);
    CHECK(SDL_SaveFile(newE, junk, sizeof junk - 1));
    CHECK(!stateFileReadHeader(newE, &preview, NULL));
    CHECK(!SDL_GetPathInfo(keptE, NULL));

    stateSlotsRecover();

    CHECK(!SDL_GetPathInfo(partA, NULL));
    CHECK(!SDL_GetPathInfo(partB, NULL));
    CHECK(!SDL_GetPathInfo(partUndo, NULL));
    CHECK(!SDL_GetPathInfo(undo, NULL));

    CHECK(bodyIs(slotA, nextA));
    CHECK(bodyIs(keptA, oldA));
    CHECK(!SDL_GetPathInfo(newA, NULL));
    CHECK(bodyIs(slotB, oldB));
    CHECK(fileIs(slotB, original, originalSize));
    CHECK(fileIs(newB, staged, stagedSize - 1));
    CHECK(!SDL_GetPathInfo(keptB, NULL));
    CHECK(stateFileReadHeader(newB, &preview, NULL) && strcmp(preview.label, "new B") == 0);
    CHECK(bodyIs(slotC, nextC));
    CHECK(bodyIs(keptC, oldC));
    CHECK(!SDL_GetPathInfo(newC, NULL));
    CHECK(fileIs(slotE, junkSlotE, junkSlotESize));
    CHECK(fileIs(newE, junk, sizeof junk - 1));
    CHECK(!SDL_GetPathInfo(keptE, NULL));
    CHECK(bodyIs(slotF, nextF));
    CHECK(bodyIs(keptF, oldF));
    CHECK(!SDL_GetPathInfo(newF, NULL));
    /* Slots E and F's files go before the checks below, which count every slot's kept state. */
    const char* recovered[] = {slotE, newE, slotF, keptF};
    for (size_t i = 0; i < sizeof recovered / sizeof recovered[0]; i++) {
        CHECK(SDL_RemovePath(recovered[i]));
    }

    checkUndoRollback(slotA, keptA, asideA, 2);
    checkUndoRollback(slotA, keptA, asideA, 3);
    checkUndoKeptOnly(slotA, keptA, asideA, keptC, oldA);
    checkSaveOverSlot(dir, slotB, newB, keptB, keptA, oldB, nextB);
    checkSaveToEmptySlot(dir, slotD, newD, keptD, nextD);
    CHECK(bodyIs(keptB, oldB));
    checkWriteExactOutOfMemory(exactNoBody, exactNoCapture, nextD);

cleanup:
    SDL_free(junkSlotE);
    SDL_free(staged);
    SDL_free(original);
    const char* files[] = {slotA, newA, keptA, asideA, slotB, newB, keptB, slotC, newC, keptC,
                           slotD, newD, keptD, slotE, newE, keptE, slotF, newF, keptF, partA, partB, partUndo, undo, key, exactNoBody,
                           exactNoCapture};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (SDL_GetPathInfo(files[i], NULL)) {
            CHECK(SDL_RemovePath(files[i]));
        }
    }
    CHECK(SDL_RemovePath(dir));
    if (!failures) {
        puts("stateslotstest: ok");
    }
    return failures != 0;
}
