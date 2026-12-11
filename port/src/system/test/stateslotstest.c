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
void stateFillHeader(StateHeader* h, size_t size, const uint8_t* body) { abort(); }
uint8_t* stateThumbnail(void) { abort(); }
uint8_t* stateCapture(size_t* size, uint32_t flags) { abort(); }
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

bool stateSlotsTestRename(const char* from, const char* to) {
    ++undoRenames;
    if (injectUndoFailure && undoRenames == 2) {
        return SDL_SetError("injected undo rename failure");
    }
    bool ok = SDL_RenamePath(from, to);
    if (injectUndoFailure && undoRenames == 3 && ok) {
        SDL_ClearError();
    }
    return ok;
}

static void checkUndoRollback(const char* slot, const char* kept, const char* aside) {
    size_t slotSize, keptSize;
    void* slotBytes = SDL_LoadFile(slot, &slotSize);
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(slotBytes != NULL && keptBytes != NULL);
    if (slotBytes != NULL && keptBytes != NULL) {
        injectUndoFailure = 1;
        CHECK(stateUndoSave() == 0);
        injectUndoFailure = 0;
        CHECK(undoRenames == 3);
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

int main(void) {
    checkSlotSelection();

    char dir[80], key[100], slotA[100], slotB[100], newA[120], newB[120], keptA[120], keptB[120];
    char asideA[128];
    snprintf(dir, sizeof dir, "xg-stateslotstest-%llu", (unsigned long long)SDL_GetTicksNS());
    snprintf(key, sizeof key, "%s/key", dir);
    if (SDL_GetPathInfo(dir, NULL) || !SDL_CreateDirectory(dir)) {
        fprintf(stderr, "stateslotstest: cannot create %s\n", dir);
        return 1;
    }
    void* original = NULL;
    void* staged = NULL;
    if (SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_KEY", key, 1) != 0 ||
        !stateSlotPath(1, slotA, sizeof slotA) || !stateSlotPath(2, slotB, sizeof slotB)) {
        CHECK(0 && "configure test directory");
        CHECK(SDL_RemovePath(dir));
        return 1;
    }
    snprintf(newA, sizeof newA, "%s.new", slotA);
    snprintf(newB, sizeof newB, "%s.new", slotB);
    snprintf(keptA, sizeof keptA, "%s/slot1.replaced.xgs", dir);
    snprintf(keptB, sizeof keptB, "%s/slot2.replaced.xgs", dir);
    snprintf(asideA, sizeof asideA, "%s.aside", keptA);

    uint8_t oldA[BODY_SIZE] = {1}, oldB[BODY_SIZE] = {2};
    uint8_t nextA[BODY_SIZE] = {3}, nextB[BODY_SIZE] = {4};
    if (!writeSave(slotA, oldA, "old A") || !writeSave(newA, nextA, "new A") ||
        !writeSave(slotB, oldB, "old B") || !writeSave(newB, nextB, "new B")) {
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

    stateSlotsRecover();

    CHECK(bodyIs(slotA, nextA));
    CHECK(bodyIs(keptA, oldA));
    CHECK(!SDL_GetPathInfo(newA, NULL));
    CHECK(bodyIs(slotB, oldB));
    CHECK(fileIs(slotB, original, originalSize));
    CHECK(fileIs(newB, staged, stagedSize - 1));
    CHECK(!SDL_GetPathInfo(keptB, NULL));
    CHECK(stateFileReadHeader(newB, &preview, NULL) && strcmp(preview.label, "new B") == 0);

    checkUndoRollback(slotA, keptA, asideA);

cleanup:
    SDL_free(staged);
    SDL_free(original);
    const char* files[] = {slotA, newA, keptA, asideA, slotB, newB, keptB, key};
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
