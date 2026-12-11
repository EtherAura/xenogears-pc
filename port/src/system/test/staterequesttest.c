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
/* The slot path is only stored by the dispatcher. */
int stateSlotPath(int slot, char* out, size_t size) {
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
int vramBookkeepingHeld(void) { return 0; }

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

    /* Run last because the park stub leaves the restart queued. */
    checkRestartWaitsForActiveVBlank();

    if (failures == 0) puts("staterequesttest: ok");
    return failures != 0;
}
