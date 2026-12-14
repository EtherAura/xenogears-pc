/* Portable slot requests, safe-point parking, and schema and replay refusal. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL_stdinc.h>

#include "../gamestack.h"
#include "../hw.h"
#include "../savestate_internal.h"
#include "../stateimage.h"
#include "../stateportable.h"
#include "../world.h"
#include "../../card/card.h"
#include "../../gpu/gpu.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint32_t vblank;
static int parks;
static int notices;
static char notice[80], reason[80];
static int portableOn = 1;
static int busyCard[2];
static int expectedSaveSlot;
static int parkedSaveOwned;
static int stackActive = 1;
static int anchorDue;

/* The busy-card cases probe save ownership at park time. Other cases leave
 * the request queued for checks after parking. */
int gameStackActive(void) { return stackActive; }
unsigned char* gameStackBase(void) { return NULL; }
void gameStackPark(void) {
    parks++;
    if (expectedSaveSlot > 0) {
        stateRequestDropSave(expectedSaveSlot + 1);
        int queuedAfterOtherSlot = stateBusy();
        stateRequestDropSave(expectedSaveSlot);
        parkedSaveOwned = queuedAfterOtherSlot && !stateBusy();
    }
}
uint32_t hwVSyncCount(void) { return vblank; }
HwWorld* hwWorldCurrent(void) { return NULL; }

int statePortableOn(void) { return portableOn; }
/* The slot path is only stored by the dispatcher. noFolder makes it fail, as with
 * XG_SETTINGS=none and no XG_STATE_DIR. */
static int pathSlot;
static int noFolder;
int stateSlotPath(int slot, char* out, size_t size) {
    pathSlot = slot; /* only a request taken asks for its path */
    if (noFolder) return 0;
    int len = snprintf(out, size, "slot%d.state", slot);
    return len >= 0 && (size_t)len < size;
}
void stateSlotsRecover(void) {}
void stateWriteFinish(int wait) { (void)wait; }

/* Automatic work is disabled by default. */
void stateHarnessCheck(uint32_t count) { (void)count; }
void safeAuditVBlank(void) {}
void safeAuditSafePoint(void) {}
int stateAnchorBetween(void) { return 0; }
int stateAnchorSafePoint(void) { return anchorDue; }
int rewindWanted(uint32_t count) { (void)count; return 0; }
int cardBusy(int slot) { return busyCard[slot]; }
int portSavedModuleOnHeap(void) { return 0; }
int32_t portOverlayCd(void) { return 0; }
static int bookkeepingHeld; /* battling's picture between drawn and put back (xg-9mlq) */
int vramBookkeepingHeld(void) { return bookkeepingHeld; }

void presentNoticeText(const char* text, const char* why) {
    notices++;
    snprintf(notice, sizeof notice, "%s", text);
    snprintf(reason, sizeof reason, "%s", why ? why : "");
}
void presentNotice(const char* fmt, ...) {
    presentNoticeText(fmt, NULL);
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    presentNoticeText(fmt, why);
}

static void checkBusyCardDefersSave(int card, int saveSlot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    parkedSaveOwned = 0;
    expectedSaveSlot = saveSlot;
    busyCard[card] = 1;
    stateRequestSave(saveSlot);

    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    busyCard[card] = 0;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(parkedSaveOwned);
    CHECK(!stateBusy());

    stateRequestDropSave(saveSlot);
    expectedSaveSlot = 0;
    if (failures != priorFailures) {
        fprintf(stderr, "Busy memory card %d, save slot %d\n", card, saveSlot);
    }
}

static void restartEntry(void) {}

static void checkReturnWithoutKeptGamePreservesSave(int slot) {
    notices = 0;
    parks = 0;
    CHECK(!stateKept());
    CHECK(!stateBusy());
    stateRequestSave(slot);
    CHECK(stateBusy());

    stateRequestReturn();
    CHECK(notices == 0);
    CHECK(stateBusy());

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());

    stateRequestDropSave(slot);
    CHECK(!stateBusy());
}

static void checkRestartWaitsForActiveVBlank(void) {
    parks = 0;
    notices = 0;
    stackActive = 1;
    anchorDue = 1;
    CHECK(!stateBusy());
    stateRequestRestart(0, restartEntry);
    CHECK(stateBusy());

    stateSafePark();
    CHECK(stateBusy());
    CHECK(parks == 0);

    stackActive = 0;
    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    stackActive = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
}

/* The park stub leaves a load or restart pending: the slowdown replay drops it at the next
 * VSync (with its note), so the next check starts clean. */
static void dropPendingBySlowdown(void) {
    stackActive = 1;
    CHECK(SDL_setenv_unsafe("XG_SLOWDOWN", "1", 1) == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    CHECK(!stateBusy());
}

static void checkPendingLoadRefusesLoad(int first, int second) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(first);
    CHECK(stateBusy());
    CHECK(pathSlot == first);
    CHECK(notices == 0);

    stateRequestLoad(second);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "Another save or load is under way") == 0);
    CHECK(stateBusy());
    CHECK(pathSlot == first); /* the second never took the request */
    CHECK(parks == 0);

    /* The first is still a load: no save drop clears it, and it parks at the next VSync. */
    stateRequestDropSave(first);
    stateRequestDropSave(second);
    CHECK(stateBusy());
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 1);

    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, load of slot %d asked\n", first, second);
    }
}

/* Whether the restart is what is pending: no park while the game is off its stack, one at the
 * first active VSync, a later load still refused for the mode change. */
static void checkRestartParksAtActiveVBlank(int slot) {
    const int priorNotices = notices;
    parks = 0;
    stackActive = 0;
    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == priorNotices);

    stackActive = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == priorNotices);

    stateRequestLoad(slot);
    CHECK(notices == priorNotices + 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
}

static void checkPendingRestartRefusesLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestRestart(0, restartEntry);
    CHECK(stateBusy());

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
    CHECK(pathSlot == 0); /* the load never took the request */
    CHECK(parks == 0);

    checkRestartParksAtActiveVBlank(slot);
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Restart pending, load of slot %d asked\n", slot);
    }
}

static void checkRestartReplacesPendingLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);

    stateRequestRestart(0, restartEntry);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
    CHECK(parks == 0);

    checkRestartParksAtActiveVBlank(slot);
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, restart asked\n", slot);
    }
}

/* A slot number outside the request's range is ignored: nothing queued, no notice. */
static void checkSlotIgnored(int load, int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    if (load) {
        stateRequestLoad(slot);
    } else {
        stateRequestSave(slot);
    }
    CHECK(!stateBusy());
    CHECK(notices == 0);
    CHECK(pathSlot == -2);
    CHECK(parks == 0);
    if (failures != priorFailures) {
        fprintf(stderr, "%s of slot %d out of range\n", load ? "Load" : "Save", slot);
        /* A request wrongly taken is cleared so the later checks start clean. */
        if (load) {
            if (stateBusy()) dropPendingBySlowdown();
        } else {
            stateRequestDropSave(slot);
        }
    }
}

/* A load of a slot at either end of its range (the undo file, the last slot) is taken. */
static void checkLoadSlotTaken(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(notices == 0);
    CHECK(pathSlot == slot);
    CHECK(parks == 0);

    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d in range\n", slot);
    }
}

/* A slot load the player asked for: no safe point parks it; a VSync with a busy card (card 0
 * or 1) or held VRAM bookkeeping (card -1) keeps it queued without a notice; the first VSync
 * after the hold ends parks once. The park stub leaves the load pending, so a further VSync
 * would park it again: the slowdown replay drops it instead. */
static void checkHoldDefersLoad(int card, int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);
    CHECK(notices == 0);

    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    if (card >= 0) {
        busyCard[card] = 1;
    } else {
        bookkeepingHeld = 1;
    }
    for (int i = 0; i < 3; i++) {
        vblank++;
        stateVBlankPoint();
        CHECK(parks == 0);
        CHECK(notices == 0);
        CHECK(stateBusy());
    }
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    if (card >= 0) {
        busyCard[card] = 0;
    } else {
        bookkeepingHeld = 0;
    }
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());

    dropPendingBySlowdown();
    CHECK(parks == 1);
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d held by %s\n", slot,
                card == 0 ? "busy memory card 0" : card == 1 ? "busy memory card 1" : "VRAM bookkeeping");
    }
}

/* Without a folder for save states a slot load or save is refused with a notice and leaves
 * nothing pending; a load from a named file (XG_STATE) takes its path as given and is still
 * taken, parking at the next active VSync. */
static void checkNoFolderRefusesSlots(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    stackActive = 1;
    noFolder = 1;
    CHECK(!stateBusy());

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "No folder for save states") == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());

    stateRequestSave(slot);
    CHECK(notices == 2);
    CHECK(strcmp(notice, "No folder for save states") == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());

    vblank++;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 2);
    CHECK(!stateBusy());

    pathSlot = -2;
    stateRequestLoadFile("x.state");
    CHECK(stateBusy());
    CHECK(notices == 2);
    CHECK(pathSlot == -2); /* the file's path, not a slot's */
    CHECK(parks == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 2);

    noFolder = 0;
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "No folder for save states, slot %d\n", slot);
    }
}

/* An online session (netplay.c's netplayActive, weak in savestate_internal.h): save states stay
 * off so both players' games stay the same. Off by default, so every other check runs offline. */
static int online;
int netplayActive(void) { return online; }

static const char onlineOff[] = "Save states are off during an online session";

/* A player's load or save asked while online is refused with the notice and leaves nothing
 * pending; nothing parks at the next VSync or safe point. */
static void checkOnlineRefusesRequests(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    online = 1;

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());
    CHECK(pathSlot == -2); /* never taken */

    stateRequestSave(slot);
    CHECK(notices == 2);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());
    CHECK(pathSlot == -2);

    vblank++;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 2);
    CHECK(!stateBusy());

    online = 0;
    if (stateBusy()) dropPendingBySlowdown();
    stateRequestDropSave(slot);
    if (failures != priorFailures) {
        fprintf(stderr, "Online session, slot %d asked\n", slot);
    }
}

/* A load taken before the session starts is dropped at the next VSync with the notice, not
 * parked. */
static void checkOnlineDropsPendingLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);
    CHECK(notices == 0);

    online = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(!stateBusy());
    CHECK(notices == 1);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());

    online = 0;
    if (stateBusy()) dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, online session started\n", slot);
    }
}

/* An anchor due at a safe point while online is dropped quietly: no park, no notice, nothing
 * left pending. Offline the same safe point parks for it. */
static void checkOnlineDropsAnchorQuietly(void) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    anchorDue = 1;
    online = 1;
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    online = 0;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    anchorDue = 0;
    if (failures != priorFailures) {
        fprintf(stderr, "Anchor due at a safe point, online session\n");
    }
}

int main(void) {
    const int saveSlot = 2, loadSlot = 3;
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    CHECK(stateSlotsPortable());
    CHECK(!stateBusy());
    const char* restartWhy = "prefilled reason";
    CHECK(stateRestartAvailable(&restartWhy));
    CHECK(restartWhy == NULL);

    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(!stateRestartAvailable(&restartWhy));
    CHECK(restartWhy != NULL &&
          strcmp(restartWhy, "Please wait for the current save, load or mode change.") == 0);
    CHECK(notices == 0);
    CHECK(parks == 0);

    stateRequestLoad(loadSlot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "Another save waits for a safe point") == 0);
    CHECK(stateBusy());
    CHECK(parks == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    stateSafePark();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 1);

    stateRequestDropSave(loadSlot);
    CHECK(stateBusy());
    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());
    CHECK(stateRestartAvailable(&restartWhy));
    CHECK(restartWhy == NULL);

    notices = 0;
    parks = 0;
    portableOn = 0;
    stateRequestSave(saveSlot);
    CHECK(notices == 1);
    CHECK(strcmp(reason, "This build has no state schema") == 0);
    CHECK(!stateBusy());

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());

    portableOn = 1;
    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(notices == 1);
    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());

    /* SAFE_WAIT in savestate.c is 120 vblanks. */
    const uint32_t noticeDelay = 120;
    notices = 0;
    parks = 0;
    const uint32_t queuedAt = vblank;
    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    while (vblank < queuedAt + noticeDelay - 1) {
        vblank++;
        stateVBlankPoint();
        CHECK(stateBusy());
        CHECK(parks == 0);
        CHECK(notices == 0);
    }

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Saving to slot %d") == 0);
    CHECK(strcmp(reason, "Waiting for a safe point") == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());

    checkBusyCardDefersSave(0, saveSlot);
    checkBusyCardDefersSave(1, loadSlot);

    notices = 0;
    parks = 0;
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    stateRequestLoad(loadSlot);
    CHECK(stateBusy());
    CHECK(notices == 0);
    CHECK(parks == 0);

    CHECK(SDL_setenv_unsafe("XG_SLOWDOWN", "1", 1) == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(!stateBusy());
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Save states are off") == 0);
    CHECK(strcmp(reason, "Not during the slowdown replay or with XG_OVERLAY_CD") == 0);

    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(!stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    checkReturnWithoutKeptGamePreservesSave(saveSlot);

    checkPendingLoadRefusesLoad(loadSlot, saveSlot);
    checkPendingRestartRefusesLoad(loadSlot);
    checkRestartReplacesPendingLoad(loadSlot);

    checkSlotIgnored(1, -1);
    checkSlotIgnored(1, STATE_SLOTS + 1);
    checkSlotIgnored(0, STATE_UNDO);
    checkSlotIgnored(0, STATE_SLOTS + 1);
    checkLoadSlotTaken(STATE_UNDO);
    checkLoadSlotTaken(STATE_SLOTS);

    checkHoldDefersLoad(0, loadSlot);
    checkHoldDefersLoad(1, loadSlot);
    checkHoldDefersLoad(-1, loadSlot);

    checkNoFolderRefusesSlots(saveSlot);

    checkOnlineRefusesRequests(loadSlot);
    checkOnlineRefusesRequests(saveSlot);
    checkOnlineDropsPendingLoad(loadSlot);
    checkOnlineDropsAnchorQuietly();

    /* Run last because the park stub leaves the restart queued. */
    checkRestartWaitsForActiveVBlank();

    if (failures == 0) puts("staterequesttest: ok");
    return failures != 0;
}
