#include "gpu/gpu.h"
#include "system/engine.h"
#include "system/l10n.h"
#include "system/savestate.h"
#include "system/settings.h"
#include <errno.h>
#include "system/savestate_internal.h"
#include "system/statecodec.h"
#include "system/stateportable.h"
#include "system/uihooks.h"

#include <SDL3/SDL.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef VERSION_JP
#define THIS_REGION "JP"
#define OTHER_REGION "US"
#else
#define THIS_REGION "US"
#define OTHER_REGION "JP"
#endif

/* Capture notices without the live game or UI. */
static char lastNotice[256];
static char lastNoticeWhy[256];
void presentNotice(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastNotice, sizeof lastNotice, fmt, args);
    va_end(args);
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastNotice, sizeof lastNotice, fmt, args);
    va_end(args);
    snprintf(lastNoticeWhy, sizeof lastNoticeWhy, "%s", why);
}
/* The settings menu (system/uihooks.h): none here. What the note asks its words for is kept, and a room or a movie
 * gets some of its own (ui/place_names.cpp has the real ones: ui/test/place_namestest.cpp). */
static struct {
    int calls, mode, room, hasLabel;
} lastPlace;
void uiPlaceOfState(int mode, int room, const char* label, const char* safePlace, char* out, int size) {
    lastPlace.calls++;
    lastPlace.mode = mode;
    lastPlace.room = room;
    lastPlace.hasLabel = label != NULL;
    if (mode == 1 && room == 650) {
        snprintf(out, (size_t)size, "the place of room 650");
    } else if (mode == 6) {
        snprintf(out, (size_t)size, "a movie's words");
    } else {
        snprintf(out, (size_t)size, "%s", label != NULL ? label : safePlace);
    }
}
static char lastLog[256];
void stateLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastLog, sizeof lastLog, fmt, args);
    va_end(args);
}
static StateAbout current = {.room = 25, .step = 12, .party = {0, -1, 10}, .level = {5, 0, 7}};
static const uint8_t* exactBody; /* checkAbout: the game has reached a movie */
int stateLogOn(void) {
    if (!exactBody) abort();
    return 0;
}
int stateAddressesMove(void) {
    if (!exactBody) abort();
    return 0;
}
void stateFillAbout(StateAbout* about) { *about = current; }
/* stateWrite's header and picture: what writeSave below fills, and no thumbnail (a file may have none). */
void stateFillHeader(StateHeader* h, size_t size, const uint8_t* body) {
    memset(h, 0, sizeof *h);
    memcpy(h->region, THIS_REGION, 3);
    h->bodySize = size;
    h->bodyHash = stateHash(body, size, 0);
    if (exactBody) {
        h->mode = 6;
        h->place = -1;
        h->vblank = 720;
        snprintf(h->label, sizeof h->label, "Movie");
        memcpy(h->buildId, stateBuildId(), sizeof h->buildId);
    }
}
uint8_t* stateThumbnail(void) { return NULL; }
/* stateWriteExact's capture fails as out of memory or takes the fixture's moment. */
static int captureOutOfMemory;
enum { BODY_SIZE = 512 };
static uint8_t* bodyCopy(const uint8_t* body);
uint8_t* stateCapture(size_t* size, uint32_t flags) {
    if (captureOutOfMemory) {
        return NULL;
    }
    if (!exactBody || flags != 0) abort();
    *size = BODY_SIZE;
    return bodyCopy(exactBody);
}
int engineThis(void) { return ENGINE_ORIGINAL; }
const char* engineExecutable(int e) {
    (void)e;
    return NULL;
}
static const char* portableFailure;
int statePortableMake(const uint8_t* body, size_t size, StatePortable* out, char* why, size_t whySize) {
    if (portableFailure) {
        snprintf(why, whySize, "%s", portableFailure);
        return 0;
    }
    if (!exactBody || size != BODY_SIZE) abort();
    *out = (StatePortable){.schemaHash = 1, .safePoint = 2};
    return 1;
}
int statePortableExport(const StateFileImage* src, const char* destPath, char* why, size_t whySize) {
    if (src == NULL || destPath == NULL) {
        snprintf(why, whySize, "bad export");
        return 0;
    }
    return stateFileWriteRawBytes(destPath, src->bytes, src->size, why, whySize);
}
static const char* usablePath;
static const char* refusedPath;
static const char refusalReason[] = "sentinel refusal reason";
static const char missingDisc[] = "It needs the other disc";
static int lastTrusted;
int stateUsable(const StateHeader* h, const uint8_t* body, const char* path, int trusted, char* why, size_t size) {
    (void)body;
    lastTrusted = trusted;
    if (refusedPath != NULL && strcmp(path, refusedPath) == 0) {
        snprintf(why, size, "%s", h->disc == 2 ? missingDisc : refusalReason);
        return LOADS_NOT;
    }
    if (usablePath == NULL || strcmp(path, usablePath) != 0) {
        abort();
    }
    return LOADS_RAW;
}
int stateUsableImage(const StateHeader* h, const uint8_t* body, const StateFileImage* image, const char* path,
                     int trusted, char* why, size_t size) {
    (void)image;
    return stateUsable(h, body, path, trusted, why, size);
}
int stateUsableHeaderOnly(const StateHeader* h, char* why, size_t size) {
    (void)why;
    (void)size;
    return (h->flags & STATE_FLAG_PORTABLE) ? LOADS_CONVERTED : LOADS_NOT;
}
int stateUsableForOtherEngine(const StateHeader* h) {
    (void)h;
    return 0;
}
const char* stateUsableRefusal(void) { return missingDisc; }
int stateUsableOtherVersionOnly(void) { return 0; } /* (stateusabletest.c has it) */
const char* stateUnreadable(const char* why) { abort(); } /* (for such a state alone) */
static const char* dropSavePath;
static int dropSaveCalls;
static int droppedSlot;
static bool dropSaveFileExisted;

void stateRequestDropSave(int slot) {
    if (dropSavePath == NULL) {
        fprintf(stderr, "stateslotstest: unexpected drop-save request for slot %d\n", slot);
        abort();
    }
    ++dropSaveCalls;
    droppedSlot = slot;
    dropSaveFileExisted = SDL_GetPathInfo(dropSavePath, NULL);
}

static int failures;
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "stateslotstest:%d: %s failed\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

static int writeSaveWithMetadata(const char* path, const uint8_t* body, StateHeader h) {
    char why[256];
    memcpy(h.region, THIS_REGION, 3);
    h.bodySize = BODY_SIZE;
    h.bodyHash = stateHash(body, BODY_SIZE, 0);
    if (!stateFileWrite(path, &h, NULL, body, why, sizeof why)) {
        fprintf(stderr, "stateslotstest: %s: %s\n", path, why);
        return 0;
    }
    return 1;
}

static int writeSave(const char* path, const uint8_t* body, const char* label) {
    StateHeader h = {0};
    snprintf(h.label, sizeof h.label, "%s", label);
    return writeSaveWithMetadata(path, body, h);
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

static int failPublish;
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

static void checkSlotInfoCleared(int slot) {
    uint8_t dummyThumb;
    XgStateInfo info = {
        .exists = 1,
        .usable = 1,
        .label = "stale label",
        .thumb = &dummyThumb,
        .thumbW = 8,
        .thumbH = 4,
    };

    CHECK(stateSlotInfo(slot, &info) == 0);
    CHECK(info.exists == 0);
    CHECK(info.usable == 0);
    CHECK(info.label[0] == '\0');
    CHECK(info.thumb == NULL);
    CHECK(info.thumbW == 0);
    CHECK(info.thumbH == 0);
    CHECK(info.aboutRoom == -1 && !info.aboutWorld && info.step == -1);
    for (int i = 0; i < 3; i++) CHECK(info.party[i] == -1 && info.level[i] == 0);
}

static void checkMissingAndEmptySlotInfo(int slot, const char* path) {
    CHECK(!SDL_GetPathInfo(path, NULL));
    checkSlotInfoCleared(slot);

    if (!SDL_SaveFile(path, "", 0)) {
        CHECK(0 && "create zero-byte slot file");
        return;
    }
    SDL_PathInfo file;
    CHECK(SDL_GetPathInfo(path, &file) && file.type == SDL_PATHTYPE_FILE && file.size == 0);
    checkSlotInfoCleared(slot);
    CHECK(SDL_RemovePath(path));
}

static void checkRefusedSlotInfo(int slot, const char* path) {
    const uint8_t body[BODY_SIZE] = {1};
    const StateHeader header = {.label = "Refused save", .savedAt = 400};
    XgStateInfo info;

    CHECK(writeSaveWithMetadata(path, body, header));
    refusedPath = path;
    CHECK(stateSlotInfo(slot, &info) == 1);
    refusedPath = NULL;
    CHECK(info.exists == 1);
    CHECK(info.usable == 0);
    CHECK(strcmp(info.why, refusalReason) == 0);
    CHECK(strcmp(info.label, header.label) == 0);
    CHECK(info.savedAt == header.savedAt);
    stateInfoFree(&info);

    CHECK(SDL_RemovePath(path));
    CHECK(!SDL_GetPathInfo(path, NULL));
    CHECK(stateSlotInfo(slot, &info) == 0);
    CHECK(info.exists == 0);
    CHECK(info.usable == 0);
    CHECK(info.why[0] == '\0');
    CHECK(info.label[0] == '\0');
}

/* Slot 6 has had no trust lookup. Keep the file unchanged while Disc 2 becomes available. */
static void checkTrustedSlotNotice(const char* path) {
    const uint8_t body[BODY_SIZE] = {1};
    StateHeader header = {.label = "Disc two save", .disc = 2, .savedAt = 86400};
    XgStateInfo info;
    int previous = stateSelectedSlot();

    memcpy(header.buildId, stateBuildId(), sizeof header.buildId);
    CHECK(writeSaveWithMetadata(path, body, header));
    CHECK(stateFileTrusted(path));
    stateSelectSlot(6);
    refusedPath = path;
    lastTrusted = 0;
    CHECK(stateSlotInfo(6, &info) == 1);
    CHECK(lastTrusted == 1);
    CHECK(info.otherBuild == 0);
    CHECK(info.usable == 0);
    CHECK(strcmp(info.why, missingDisc) == 0);

    lastNotice[0] = lastNoticeWhy[0] = '\0';
    lastTrusted = 0;
    stateNoteSlot();
    CHECK(lastTrusted == 1);
    CHECK(strcmp(lastNotice, NC_("save state", "Slot 6: Disc two save")) == 0);
    CHECK(strcmp(lastNoticeWhy, info.why) == 0);
    refusedPath = NULL;
    stateInfoFree(&info);

    usablePath = path;
    lastNotice[0] = lastNoticeWhy[0] = '\0';
    lastTrusted = 0;
    stateNoteSlot();
    CHECK(lastTrusted == 1);
    static const char prefix[] = "Slot 6: Disc two save\n";
    CHECK(strncmp(lastNotice, prefix, sizeof prefix - 1) == 0);
    CHECK(strlen(lastNotice) > sizeof prefix - 1);
    CHECK(lastNoticeWhy[0] == '\0');
    usablePath = NULL;
    stateSelectSlot(previous);
    CHECK(SDL_RemovePath(path));
}

/* 86400 is January 1 or 2, 1970 in every time zone. */
static void checkDateText(void) {
    static const char shape[] = "0000-00-00 00:00";
    char date[32];

    stateDateText(86400, date, sizeof date);
    CHECK(strlen(date) == sizeof shape - 1);
    CHECK(strncmp(date, "1970-01-0", 9) == 0);
    for (size_t i = 0; i < sizeof shape - 1 && date[i] != '\0'; i++) {
        CHECK(shape[i] == '0' ? date[i] >= '0' && date[i] <= '9' : date[i] == shape[i]);
    }
}

/* A damaged or hand-made file's savedAt may be no date: the notice has "-" in its place. */
static void checkImpossibleDate(int slot, const char* path) {
    const uint8_t body[BODY_SIZE] = {1};
    const int64_t times[] = {INT64_MAX, INT64_MIN};
    char date[32], expected[64];
    int previous = stateSelectedSlot();

    snprintf(expected, sizeof expected, "Slot %d: No date\n-", slot);
    stateSelectSlot(slot);
    usablePath = path;
    for (size_t i = 0; i < sizeof times / sizeof times[0]; i++) {
        memset(date, 'x', sizeof date);
        stateDateText(times[i], date, sizeof date);
        CHECK(memcmp(date, "-", 2) == 0);

        const StateHeader header = {.label = "No date", .savedAt = times[i]};
        CHECK(!SDL_GetPathInfo(path, NULL));
        CHECK(writeSaveWithMetadata(path, body, header));
        lastNotice[0] = lastNoticeWhy[0] = '\0';
        stateNoteSlot();
        CHECK(strcmp(lastNotice, expected) == 0);
        CHECK(lastNoticeWhy[0] == '\0');
        CHECK(SDL_RemovePath(path));
    }
    usablePath = NULL;
    stateSelectSlot(previous);
}

/* The location changed between the safe point and the save. Both views should show where it loads. */
static void checkExactSlotNotice(int slot, const char* path, int sameBuild) {
    const uint8_t body[BODY_SIZE] = {1};
    StatePortable trailer = {.schemaHash = 1, .safePoint = 2};
    StateHeader safe;
    stateFillHeader(&safe, BODY_SIZE, body);
    memcpy(safe.buildId, stateBuildId(), sizeof safe.buildId);
    if (!sameBuild) {
        safe.buildId[0] ^= 1;
    }
    safe.savedAt = 86400;
    safe.disc = 1;
    safe.vblank = 600;
    safe.playTime = 10;
    snprintf(safe.label, sizeof safe.label, "Safe point");
    StateHeader moment = safe;
    moment.vblank = 720;
    moment.playTime = 12;
    snprintf(moment.label, sizeof moment.label, "Saved moment");
    char why[256];
    CHECK(stateFileWriteExact(path, &safe, NULL, body, &trailer, &moment, body, why, sizeof why));
    CHECK(stateFileTrusted(path));

    const StateHeader* expected = sameBuild ? &moment : &safe;
    XgStateInfo info;
    usablePath = path;
    CHECK(stateSlotInfo(slot, &info) == 1);
    CHECK(info.exact == sameBuild);
    CHECK(info.earlier == 2);
    CHECK(info.vblank == expected->vblank);
    CHECK(info.playTime == expected->playTime);
    CHECK(strcmp(info.label, expected->label) == 0);
    stateInfoFree(&info);

    int previous = stateSelectedSlot();
    stateSelectSlot(slot);
    lastNotice[0] = lastNoticeWhy[0] = '\0';
    stateNoteSlot();
    char prefix[128];
    snprintf(prefix, sizeof prefix, "Slot %d: %s\n", slot, expected->label);
    CHECK(strncmp(lastNotice, prefix, strlen(prefix)) == 0);
    CHECK(strlen(lastNotice) > strlen(prefix));
    CHECK(lastNoticeWhy[0] == '\0');
    stateSelectSlot(previous);
    usablePath = NULL;
    CHECK(SDL_RemovePath(path));

    /* A crafted moment with moment.vblank < safe.vblank must clamp earlier to 0, never underflow. */
    moment.vblank = safe.vblank - 60;
    CHECK(stateFileWriteExact(path, &safe, NULL, body, &trailer, &moment, body, why, sizeof why));
    usablePath = path;
    CHECK(stateSlotInfo(slot, &info) == 1 && info.earlier == 0);
    stateInfoFree(&info);
    usablePath = NULL;
    CHECK(SDL_RemovePath(path));
}

/* Where each state was made comes back from its header's numbers, this build's and another build's alike, and the
 * corner note is asked for with them. A number that is no mode or no room is listed all the same, with its label. */
static void checkSlotPlaces(int slot, const char* path) {
    const uint8_t body[BODY_SIZE] = {1};
    const struct {
        int32_t headerMode, headerPlace;
        const char* label;
        int mode, room;
        const char* note; /* NULL: the label */
    } made[] = {
        {1, 1, "Field 1", 1, 1, NULL},
        {1, 0, "Field 0", 1, 0, NULL},
        {1, 650, "Field 650", 1, 650, "the place of room 650"},
        {1, 0xC000 + 650, "Field 49802", 1, 650, "the place of room 650"}, /* walked through in a Gear */
        {1, 0xC000 + 238, "Field 49390", 1, 238, NULL}, /* (the label stays the file's: ui/place_names.cpp words it) */
        {1, 0x400, "Field 1024", 3, -1, NULL}, /* on the way to the world map */
        {1, 0xC000 + 0x401, "Field 50177", 3, -1, NULL},
        {2, -1, "Battle", 2, -1, NULL},
        {3, -1, "World map", 3, -1, NULL},
        {6, -1, "Movie", 6, -1, "a movie's words"},
        /* wrong numbers */
        {1, 800, "Field 800", 1, 800, NULL},
        {1, -7, "Field", 1, -1, NULL},
        {1, 0x10000 + 650, "Field 66186", 1, -1, NULL},
        {2, 650, "Battle", 2, -1, NULL},
        {99, 650, "Starting", 99, -1, NULL},
        {-1, -1, "Starting", -1, -1, NULL},
    };
    int previous = stateSelectedSlot();

    stateSelectSlot(slot);
    usablePath = path;
    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++) {
        for (int sameBuild = 0; sameBuild <= 1; sameBuild++) {
            StateHeader header = {.savedAt = 86400, .mode = made[i].headerMode, .place = made[i].headerPlace};
            snprintf(header.label, sizeof header.label, "%s", made[i].label);
            memcpy(header.buildId, stateBuildId(), sizeof header.buildId);
            header.buildId[0] ^= (uint8_t)!sameBuild;
            CHECK(writeSaveWithMetadata(path, body, header));
            CHECK(stateFileTrusted(path));

            int before = failures;
            XgStateInfo info;
            CHECK(stateSlotInfo(slot, &info) == 1);
            CHECK(info.exists == 1 && info.otherBuild == !sameBuild);
            CHECK(info.mode == made[i].mode);
            CHECK(info.room == made[i].room);
            CHECK(strcmp(info.label, made[i].label) == 0);
            CHECK(info.aboutRoom == -1 && !info.aboutWorld && info.step == -1);
            for (int k = 0; k < 3; k++) CHECK(info.party[k] == -1 && info.level[k] == 0);
            stateInfoFree(&info);

            char prefix[128];
            snprintf(prefix, sizeof prefix, "Slot %d: %s\n", slot, made[i].note != NULL ? made[i].note : made[i].label);
            memset(&lastPlace, 0, sizeof lastPlace);
            stateNoteSlot();
            CHECK(lastPlace.calls == 1 && lastPlace.hasLabel);
            CHECK(lastPlace.mode == made[i].mode && lastPlace.room == made[i].room);
            CHECK(strncmp(lastNotice, prefix, strlen(prefix)) == 0);
            if (failures != before) {
                fprintf(stderr, "stateslotstest: (mode %d, place %d, %s build)\n", (int)made[i].headerMode,
                        (int)made[i].headerPlace, sameBuild ? "this" : "another");
            }
            CHECK(SDL_RemovePath(path));
        }
    }
    usablePath = NULL;
    stateSelectSlot(previous);
}

/* A state saved in a movie, its safe point in a room before it: the build that saved it loads the movie, another
 * the room, and each list says so. The same from one room to the next, walked through in a Gear. */
static void checkExactSlotPlace(int slot, const char* path, int sameBuild) {
    const uint8_t body[BODY_SIZE] = {1};
    const struct {
        int32_t mode, place;
        const char* label;
        int room;
    } moments[] = {{6, -1, "Movie", -1}, {1, 0xC000 + 650, "Field 49802", 650}};
    StatePortable trailer = {.schemaHash = 1, .safePoint = 2};
    StateHeader safe;
    stateFillHeader(&safe, BODY_SIZE, body);
    memcpy(safe.buildId, stateBuildId(), sizeof safe.buildId);
    safe.buildId[0] ^= (uint8_t)!sameBuild;
    safe.savedAt = 86400;
    safe.vblank = 600;
    safe.mode = 1;
    safe.place = 15;
    snprintf(safe.label, sizeof safe.label, "Field 15");

    usablePath = path;
    for (size_t i = 0; i < sizeof moments / sizeof moments[0]; i++) {
        StateHeader moment = safe;
        moment.vblank = 720;
        moment.mode = moments[i].mode;
        moment.place = moments[i].place;
        snprintf(moment.label, sizeof moment.label, "%s", moments[i].label);
        char why[256];
        CHECK(stateFileWriteExact(path, &safe, NULL, body, &trailer, &moment, body, why, sizeof why));

        XgStateInfo info;
        CHECK(stateSlotInfo(slot, &info) == 1);
        CHECK(info.exact == sameBuild);
        CHECK(info.mode == (sameBuild ? moments[i].mode : 1));
        CHECK(info.room == (sameBuild ? moments[i].room : 15));
        CHECK(strcmp(info.label, sameBuild ? moments[i].label : "Field 15") == 0);
        CHECK(strcmp(info.safePlace, "Field 15") == 0); /* (the shared file's name: the safe point is what it has) */
        stateInfoFree(&info);

        /* Even on another build, the facts describe the picture. The header
         * fields still refer to the moment that build loads. */
        StateAbout pictured = current;
        pictured.room = 650;
        StateFileImage img;
        CHECK(stateFileImageRead(path, &img, why, sizeof why));
        CHECK(stateAboutWrite(stateDir(), path, stateAboutKey(img.bytes), &pictured));
        stateFileImageFree(&img);
        CHECK(stateSlotInfo(slot, &info) && info.exact == sameBuild);
        CHECK(info.step == pictured.step && info.aboutRoom == 650 && !info.aboutWorld);
        CHECK(info.mode == (sameBuild ? moments[i].mode : 1) && info.room == (sameBuild ? moments[i].room : 15));
        CHECK(strcmp(info.label, sameBuild ? moments[i].label : "Field 15") == 0);
        stateInfoFree(&info);
        CHECK(SDL_RemovePath(path));
    }
    usablePath = NULL;
}

static void checkSlotMetadata(const char* slotA, const char* slotB, const char* keptB) {
    const uint8_t body[BODY_SIZE] = {1};
    const struct {
        int slot;
        const char* path;
        StateHeader header;
    } saves[] = {
        {1, slotA, {.label = "First save", .savedAt = 100, .disc = 1,
                    .vblank = 600, .playTime = 10, .appVersion = "1.2.3"}},
        {2, slotB, {.label = "Second save", .savedAt = 300, .disc = 2,
                    .vblank = 1800, .playTime = 30, .appVersion = "2.3.4"}},
        {STATE_REPLACED, keptB, {.label = "Kept save", .savedAt = 200, .disc = 0,
                                .vblank = 1200, .playTime = 20, .appVersion = "3.4.5"}},
    };

    for (size_t i = 0; i < sizeof saves / sizeof saves[0]; i++) {
        CHECK(writeSaveWithMetadata(saves[i].path, body, saves[i].header));
    }
    for (size_t i = 0; i < sizeof saves / sizeof saves[0]; i++) {
        const StateHeader* expected = &saves[i].header;
        XgStateInfo info;
        usablePath = saves[i].path;
        CHECK(stateSlotInfo(saves[i].slot, &info) == 1);
        usablePath = NULL;
        CHECK(info.usable == 1);
        CHECK(strcmp(info.label, expected->label) == 0);
        CHECK(info.savedAt == expected->savedAt);
        CHECK(info.disc == (int)expected->disc);
        CHECK(info.vblank == expected->vblank);
        CHECK(info.playTime == expected->playTime);
        CHECK(strcmp(info.appVersion, expected->appVersion) == 0);
    }
    CHECK(stateReplacedSlot() == 2);
}

/* injectUndoFailure selects the failing rename (1: slot->.aside, 2: kept->slot, 3: .aside->kept),
 * or 0 for none. Successful rollback renames clear the error, so the log must retain the failure. */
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

/* Rollback renames by failure point: none at 1, .aside->slot at 2, slot->kept and .aside->slot at 3. */
static void checkUndoRollback(const char* slot, const char* kept, const char* aside, int failAt) {
    const int expectedRenames[] = {0, 1, 3, 5};
    size_t slotSize, keptSize;
    void* slotBytes = SDL_LoadFile(slot, &slotSize);
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(slotBytes != NULL && keptBytes != NULL);
    if (slotBytes != NULL && keptBytes != NULL) {
        undoRenames = 0;
        injectUndoFailure = failAt;
        CHECK(stateUndoSave() == 0);
        injectUndoFailure = 0;
        CHECK(undoRenames == expectedRenames[failAt]);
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

/* Deleting slot 1 leaves its kept state for undo. Clear the other kept state so a second undo
 * finds nothing. */
static void checkDeleteAndUndoKeptOnly(const char* slot, const char* kept, const char* aside,
                                       const char* otherKept, const uint8_t* keptBody) {
    if (SDL_GetPathInfo(otherKept, NULL)) {
        CHECK(SDL_RemovePath(otherKept));
    }
    CHECK(writeSave(kept, keptBody, "kept only"));
    size_t keptSize;
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(keptBytes != NULL);

    int serial = stateSerial();
    lastNotice[0] = lastNoticeWhy[0] = '\0';
    dropSavePath = slot;
    CHECK(stateDeleteSlot(1) == 1);
    dropSavePath = NULL;
    CHECK(lastNotice[0] == '\0');
    CHECK(lastNoticeWhy[0] == '\0');
    CHECK(dropSaveCalls == 1);
    CHECK(droppedSlot == 1);
    CHECK(dropSaveFileExisted);
    CHECK(stateSerial() == serial + 1);
    CHECK(!SDL_GetPathInfo(slot, NULL));
    CHECK(!SDL_GetPathInfo(aside, NULL));
    if (keptBytes != NULL) {
        CHECK(fileIs(kept, keptBytes, keptSize));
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

/* A folder with a file in it where the state's file would be: no user can delete it with one call. Only
 * a slot's failed delete posts a notice, not the undo state's or the kept one's. */
static void checkDeleteFailure(int slot, const char* path) {
    char blocker[160];
    snprintf(blocker, sizeof blocker, "%s/blocker", path);
    CHECK(!SDL_GetPathInfo(path, NULL));
    if (!SDL_CreateDirectory(path)) {
        CHECK(0 && "create delete blocker directory");
        return;
    }
    if (SDL_SaveFile(blocker, "x", 1)) {
        int serial = stateSerial();
        int calls = dropSaveCalls;
        lastNotice[0] = lastNoticeWhy[0] = lastLog[0] = '\0';
        SDL_ClearError();
        dropSavePath = path;
        CHECK(stateDeleteSlot(slot) == 0);
        dropSavePath = NULL;
        CHECK(dropSaveCalls == calls + 1);
        CHECK(droppedSlot == slot);
        CHECK(stateSerial() == serial + 1);
        CHECK(fileIs(blocker, "x", 1));
        if (slot >= 1 && slot <= STATE_SLOTS) {
            char expected[64];
            snprintf(expected, sizeof expected, "Slot %d", slot);
            CHECK(strcmp(lastNotice, expected) == 0);
            CHECK(strcmp(lastNoticeWhy, "The file cannot be written") == 0);
            snprintf(expected, sizeof expected, "Cannot delete slot %d: ", slot);
            CHECK(strncmp(lastLog, expected, strlen(expected)) == 0);
            CHECK(strlen(lastLog) > strlen(expected)); /* (SDL's reason) */
        } else {
            CHECK(lastNotice[0] == '\0');
            CHECK(lastNoticeWhy[0] == '\0');
        }
    } else {
        CHECK(0 && "write delete blocker file");
    }
    if (SDL_GetPathInfo(blocker, NULL)) {
        CHECK(SDL_RemovePath(blocker));
    }
    CHECK(SDL_RemovePath(path));
}

/* stateWrite takes the body it is given and frees it: a malloc'd copy. */
static uint8_t* bodyCopy(const uint8_t* body) {
    uint8_t* copy = malloc(BODY_SIZE);
    if (copy != NULL) {
        memcpy(copy, body, BODY_SIZE);
    }
    return copy;
}

/* Exercise both the worker handoff and the synchronous fallback. No path
 * from the schema diagnostic may reach the notice or its English log line. */
static void checkSaveFailures(const char* dir, const char* slot) {
    uint8_t body[BODY_SIZE] = {0};
    const char* cases[][2] = {
        {"this build's state schema (/private/game.xgschema) does not describe it: it was read from another image "
         "(abcd; this one is ef01)", "The save schema does not match this build"},
        {"its encoding failed: /private/game.xgschema", "Could not prepare the save state"},
        {"it was not saved at a safe point", "No safe point to save at"},
        {"out of memory", "Out of memory"},
    };
    for (size_t i = 0; i < SDL_arraysize(cases); ++i) {
        portableFailure = cases[i][0];
        stateWrite(slot, "slot 5", bodyCopy(body), BODY_SIZE, 0, STATE_FLAG_PORTABLE, 5);
        stateWriteFinish(1);
        CHECK(!strcmp(lastNotice, "Cannot save to slot 5"));
        CHECK(!strcmp(lastNoticeWhy, cases[i][1]));
        CHECK(!SDL_GetPathInfo(slot, NULL));
    }
    portableFailure = NULL;
    const struct { int error; const char* reason; int folder; } disk[] = {
        {ENOSPC, "Not enough disk space", 0}, {ENAMETOOLONG, "The file's path is too long", 0},
        {EACCES, "Write access denied", 1}, {EROFS, "The drive is read-only", 1},
        {EBUSY, "The save file is in use", 0}, {EIO, "The file cannot be written", 0},
    };
    char withFolder[128];
    snprintf(withFolder, sizeof withFolder, "Cannot save to slot 5 (%s)", dir);
    for (size_t i = 0; i < SDL_arraysize(disk); ++i) {
        failPublish = disk[i].error;
        stateWrite(slot, "slot 5", bodyCopy(body), BODY_SIZE, 1, 0, 5);
        CHECK(!strcmp(lastNotice, disk[i].folder ? withFolder : "Cannot save to slot 5"));
        CHECK(!strcmp(lastNoticeWhy, disk[i].reason));
        CHECK(!SDL_GetPathInfo(slot, NULL));
    }
    failPublish = 0;
}

static void checkFacts(int slot, const char* path, const StateAbout* expected) {
    XgStateInfo info;
    usablePath = path;
    CHECK(stateSlotInfo(slot, &info) && info.usable && info.ownMac);
    usablePath = NULL;
    CHECK(info.step == expected->step);
    CHECK(info.aboutRoom == expected->room && info.aboutWorld == (expected->room == -1));
    CHECK(!memcmp(info.party, expected->party, sizeof info.party));
    CHECK(!memcmp(info.level, expected->level, sizeof info.level));
    stateInfoFree(&info);
}

/* The real writes, including a save between safe points, with only the game's inputs supplied here. */
static void checkAbout(const char* dir, const char* slot, const char* kept, const char* undo) {
    const uint8_t ordinary[BODY_SIZE] = {31}, anchor[BODY_SIZE] = {32}, moment[BODY_SIZE] = {33};
    const StateAbout before = current;
    const StateAbout movie = {.room = -1, .step = 34, .party = {1, 2, -1}, .level = {11, 13, 0}};
    char folder[120];
    snprintf(folder, sizeof folder, "%s/about", dir);

    /* A file blocks the directory even when the test can write anywhere. */
    CHECK(SDL_SaveFile(folder, "x", 1));
    lastNotice[0] = lastNoticeWhy[0] = '\0';
    stateWrite(slot, "slot 4", bodyCopy(ordinary), BODY_SIZE, 1, 0, 4);
    CHECK(!strcmp(lastNotice, "Saved to slot 4") && !lastNoticeWhy[0]);
    CHECK(bodyIs(slot, ordinary) && fileIs(folder, "x", 1));
    usablePath = slot;
    XgStateInfo info;
    CHECK(stateSlotInfo(4, &info) && info.usable && info.ownMac);
    CHECK(info.step == -1 && info.aboutRoom == -1 && !info.aboutWorld);
    for (int i = 0; i < 3; i++) CHECK(info.party[i] == -1 && info.level[i] == 0);
    stateInfoFree(&info);
    usablePath = NULL;
    CHECK(SDL_RemovePath(folder) && SDL_RemovePath(slot));

    stateWrite(slot, "slot 4", bodyCopy(ordinary), BODY_SIZE, 0, 0, 4);
    stateWriteFinish(1);
    checkFacts(4, slot, &before);
    CHECK(SDL_CopyFile(slot, undo));
    checkFacts(STATE_UNDO, undo, &before);
    CHECK(SDL_RemovePath(undo));

    StateHeader safe;
    stateFillHeader(&safe, BODY_SIZE, anchor);
    memcpy(safe.buildId, stateBuildId(), sizeof safe.buildId);
    safe.mode = 1;
    safe.place = 15;
    safe.vblank = 600;
    snprintf(safe.label, sizeof safe.label, "Field 15");
    current = movie;
    exactBody = moment;
    stateWriteExact(slot, 4, 1, &safe, bodyCopy(anchor), BODY_SIZE, 0);
    exactBody = NULL;
    current = before;
    CHECK(stateReplacedSlot() == 4);
    checkFacts(4, slot, &movie);
    checkFacts(STATE_REPLACED, kept, &before);
    usablePath = slot;
    CHECK(stateSlotInfo(4, &info) && info.exact && info.earlier == 2);
    CHECK(info.mode == 6 && info.room == -1 && !strcmp(info.label, "Movie"));
    stateInfoFree(&info);
    usablePath = NULL;

    CHECK(stateUndoSave() == 4);
    checkFacts(4, slot, &before);
    checkFacts(STATE_REPLACED, kept, &movie);
    CHECK(stateUndoSave() == -4);
    checkFacts(4, slot, &movie);
    checkFacts(STATE_REPLACED, kept, &before);
    dropSavePath = slot;
    CHECK(stateDeleteSlot(4));
    dropSavePath = NULL;
    checkSlotInfoCleared(4);
    checkFacts(STATE_REPLACED, kept, &before);
    CHECK(SDL_RemovePath(kept));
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

/* Block the staged write after checkSaveOverSlot has populated both slot 2 and its kept save. */
static void checkSaveOverSlotWriteFailure(const char* dir, const char* slot, const char* fresh, const char* kept,
                                         const char* temp, const uint8_t* slotBody, const uint8_t* keptBody,
                                         const uint8_t* newBody) {
    char blocker[160];
    snprintf(blocker, sizeof blocker, "%s/blocker", temp);
    if (!SDL_CreateDirectory(temp)) {
        CHECK(0 && "create staged write blocker directory");
        return;
    }
    if (SDL_SaveFile(blocker, "x", 1)) {
        size_t slotSize, keptSize;
        void* slotBytes = SDL_LoadFile(slot, &slotSize);
        void* keptBytes = SDL_LoadFile(kept, &keptSize);
        unsigned before = keptSlots(dir);
        CHECK(slotBytes != NULL && keptBytes != NULL);
        CHECK(!SDL_GetPathInfo(fresh, NULL));
        lastNotice[0] = '\0';
        lastNoticeWhy[0] = '\0';

        failPublish = EIO;
        stateWrite(slot, "slot 2", bodyCopy(newBody), BODY_SIZE, 1, 0, 2);
        failPublish = 0;

        CHECK(strcmp(lastNotice, "Cannot save to slot 2") == 0);
        CHECK(strcmp(lastNoticeWhy, "The file cannot be written") == 0);
        CHECK(bodyIs(slot, slotBody));
        CHECK(bodyIs(kept, keptBody));
        CHECK(slotBytes != NULL && fileIs(slot, slotBytes, slotSize));
        CHECK(keptBytes != NULL && fileIs(kept, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(fresh, NULL));
        CHECK(stateWritePending() == NULL);
        CHECK(keptSlots(dir) == before);
        SDL_free(keptBytes);
        SDL_free(slotBytes);
    } else {
        CHECK(0 && "write staged write blocker file");
    }
    if (SDL_GetPathInfo(blocker, NULL)) {
        CHECK(SDL_RemovePath(blocker));
    }
    CHECK(SDL_RemovePath(temp));
}

/* Continue after checkSaveOverSlot installed B over A. The fixture gives A, B and C savedAt=0. */
static void checkUndoAfterOverwrite(const char* slot, const char* kept, const uint8_t* oldBody,
                                    const uint8_t* replacement) {
    CHECK(stateUndoSave() == 2);
    CHECK(bodyIs(slot, oldBody));

    stateWrite(slot, "slot 2", bodyCopy(replacement), BODY_SIZE, 0, 0, 2);
    CHECK(stateUndoSave() == 2);
    CHECK(strcmp(lastNotice, "Save to slot 2 undone") == 0);
    CHECK(bodyIs(slot, oldBody));
    CHECK(bodyIs(kept, replacement));

    CHECK(stateUndoSave() == -2);
    CHECK(strcmp(lastNotice, "Save to slot 2 redone") == 0);
    CHECK(bodyIs(slot, replacement));
    CHECK(bodyIs(kept, oldBody));
}

static void checkRedoWithNewerKept(const char* dir, const char* slot, const char* kept, const char* aside,
                                   const uint8_t* oldBody, const uint8_t* newBody) {
    const StateHeader older = {.savedAt = 100};
    const StateHeader newer = {.savedAt = 200};
    CHECK(writeSaveWithMetadata(slot, oldBody, older));
    CHECK(writeSaveWithMetadata(kept, newBody, newer));
    CHECK(keptSlots(dir) == 1u << 2);
    CHECK(!SDL_GetPathInfo(aside, NULL));

    size_t slotSize, keptSize;
    void* slotBytes = SDL_LoadFile(slot, &slotSize);
    void* keptBytes = SDL_LoadFile(kept, &keptSize);
    CHECK(slotBytes != NULL && keptBytes != NULL);
    if (slotBytes != NULL && keptBytes != NULL) {
        lastNotice[0] = '\0';
        CHECK(stateUndoSave() == -2);
        CHECK(strcmp(lastNotice, "Save to slot 2 redone") == 0);
        CHECK(fileIs(slot, keptBytes, keptSize));
        CHECK(fileIs(kept, slotBytes, slotSize));
        CHECK(!SDL_GetPathInfo(aside, NULL));

        lastNotice[0] = '\0';
        CHECK(stateUndoSave() == 2);
        CHECK(strcmp(lastNotice, "Save to slot 2 undone") == 0);
        CHECK(fileIs(slot, slotBytes, slotSize));
        CHECK(fileIs(kept, keptBytes, keptSize));
        CHECK(!SDL_GetPathInfo(aside, NULL));
    }
    SDL_free(keptBytes);
    SDL_free(slotBytes);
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
    memcpy(safe.region, THIS_REGION, 3);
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

static void checkSharingSlots(const char* dir) {
    char place[64], name[128], why[256] = "";
    stateFormatSafePlace(1, 14, place, sizeof place);
    CHECK(strcmp(place, "Field 14") == 0);
    stateFormatSafePlace(2, -1, place, sizeof place);
    CHECK(strcmp(place, "Battle") == 0);
    stateFormatSafePlace(99, 0, place, sizeof place);
    CHECK(strcmp(place, "Unknown") == 0);
    /* The room without the flags above it (walked through in a Gear); no number for what is no room. */
    const struct {
        int32_t place;
        const char* safe;
    } fields[] = {
        {0, "Field 0"},           {729, "Field 729"},       {0xC000 + 238, "Field 238"}, {0x4000 + 238, "Field 238"},
        {0xC000 + 0, "Field 0"},  {0xC000 + 729, "Field 729"}, {730, "Field"},           {0xC000 + 730, "Field"},
        {0x400, "Field"},         {0xC000 + 0x401, "Field"}, {-1, "Field"},              {0x10000 + 238, "Field"},
    };
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        stateFormatSafePlace(1, fields[i].place, place, sizeof place);
        if (strcmp(place, fields[i].safe) != 0) {
            fprintf(stderr, "stateslotstest: the safe place of field %d is %s, not %s\n", (int)fields[i].place, place,
                    fields[i].safe);
            failures++;
        }
    }

    XgStateInfo info;
    memset(&info, 0, sizeof info);
    snprintf(info.safePlace, sizeof info.safePlace, "Field 14");
    info.playTime = 3 * 3600 + 12 * 60 + 5;
    stateSuggestedFilename(&info, name, sizeof name);
    CHECK(strcmp(name, "Xenogears - Field 14, 3h12.xgs") == 0);
    info.playTime = 40000000u; /* >= 10000h -> omit play time */
    stateSuggestedFilename(&info, name, sizeof name);
    CHECK(strcmp(name, "Xenogears - Field 14.xgs") == 0);

    /* Import into first free slot; refuse bad-sig and wrong-region files. */
    char extGood[1100], extBadSig[1100], extOther[1100], outSlotPath[1100];
    snprintf(extGood, sizeof extGood, "%s/ext-good.xgs", dir);
    snprintf(extBadSig, sizeof extBadSig, "%s/ext-badsig.xgs", dir);
    snprintf(extOther, sizeof extOther, "%s/ext-other.xgs", dir);
    uint8_t body[BODY_SIZE] = {0x77, 0x88, 0x99};
    CHECK(writeSave(extGood, body, "imported"));

    /* A state from the other release must be refused in either program. */
    StateHeader otherHeader = {0};
    memcpy(otherHeader.region, OTHER_REGION, 3);
    otherHeader.bodySize = BODY_SIZE;
    otherHeader.bodyHash = stateHash(body, BODY_SIZE, 0);
    CHECK(stateFileWrite(extOther, &otherHeader, NULL, body, why, sizeof why));
    int outSlot = -1;
    CHECK(!stateSlotImport(extOther, 0, &outSlot, why, sizeof why) && outSlot == 0);

    /* Bad signature and truncated body both refused on import. */
    size_t gn = 0;
    uint8_t* gb = SDL_LoadFile(extGood, &gn);
    CHECK(gb != NULL && gn > 260);
    if (gb != NULL && gn > 260) {
        gb[gn - 1] ^= 1;
        CHECK(SDL_SaveFile(extBadSig, gb, gn));
        outSlot = -1;
        CHECK(!stateSlotImport(extBadSig, 0, &outSlot, why, sizeof why) && outSlot == 0 &&
              strstr(why, "damaged") != NULL);
        /* Truncated body (header intact, body cut off) refused on import. */
        CHECK(SDL_SaveFile(extBadSig, gb, 256));
        outSlot = -1;
        CHECK(!stateSlotImport(extBadSig, 0, &outSlot, why, sizeof why) && outSlot == 0 &&
              strstr(why, "damaged") != NULL);
        SDL_free(gb);
    }

    /* Untrusted slot with bogus appVersion has appVersion cleared by stateSlotInfo(). */
    {
        char slot5[1100];
        if (stateSlotPath(5, slot5, sizeof slot5)) {
            uint8_t raw[256 + BODY_SIZE + 64];
            memset(raw, 0, sizeof raw);
            memcpy(raw, "XGSTATE\0", 8);
            raw[8] = STATE_FORMAT;
            raw[13] = 1; /* headerSize = 256 */
            memcpy(raw + 32, THIS_REGION, 2);
            raw[36] = 1;
            uint8_t packed[BODY_SIZE + 64];
            size_t pn = statePack(body, BODY_SIZE, packed);
            uint64_t bsz = BODY_SIZE, bh = stateHash(body, BODY_SIZE, 0);
            for (int i = 0; i < 8; i++) {
                raw[200 + i] = (uint8_t)(bsz >> (8 * i));
                raw[208 + i] = (uint8_t)(bh >> (8 * i));
                raw[224 + i] = (uint8_t)(pn >> (8 * i));
            }
            snprintf((char*)(raw + 240), 16, "evil-ver!");
            raw[76] = 1; /* made in a room (H_MODE, H_PLACE, H_LABEL) */
            raw[80] = 638 & 0xFF;
            raw[81] = 638 >> 8;
            snprintf((char*)(raw + 84), 48, "evil label");
            memcpy(raw + 256, packed, pn);
            CHECK(SDL_SaveFile(slot5, raw, 256 + pn));
            XgStateInfo badVer;
            CHECK(stateSlotInfo(5, &badVer) && !badVer.ownMac && badVer.appVersion[0] == '\0');
            CHECK(!badVer.fileAccepted);
            /* Its label is never shown, in the list or in the corner note; its numbers say where it was made. */
            CHECK(badVer.label[0] == '\0' && strcmp(badVer.safePlace, "Field 638") == 0);
            CHECK(badVer.mode == 1 && badVer.room == 638);
            stateInfoFree(&badVer);
            int previous = stateSelectedSlot();
            stateSelectSlot(5);
            memset(&lastPlace, 0, sizeof lastPlace);
            stateNoteSlot();
            CHECK(lastPlace.calls == 1 && !lastPlace.hasLabel && lastPlace.mode == 1 && lastPlace.room == 638);
            CHECK(strcmp(lastNotice, NC_("save state", "Slot 5: Field 638")) == 0);
            /* The same in a Gear, in a room without a name: the room, not its number with the flags. */
            const int32_t geared = 0xC000 + 238;
            raw[80] = geared & 0xFF;
            raw[81] = geared >> 8;
            CHECK(SDL_SaveFile(slot5, raw, 256 + pn));
            CHECK(stateSlotInfo(5, &badVer) && !badVer.ownMac && badVer.label[0] == '\0');
            CHECK(strcmp(badVer.safePlace, "Field 238") == 0 && badVer.mode == 1 && badVer.room == 238);
            stateInfoFree(&badVer);
            stateNoteSlot();
            CHECK(!lastPlace.hasLabel && lastPlace.mode == 1 && lastPlace.room == 238);
            CHECK(strcmp(lastNotice, NC_("save state", "Slot 5: Field 238")) == 0);
            raw[80] = 638 & 0xFF;
            raw[81] = 638 >> 8;
            CHECK(SDL_SaveFile(slot5, raw, 256 + pn));
            stateSelectSlot(previous);
            /* Approval survives a slot-list refresh, grants no device or raw
             * trust and follows the complete bytes, not the slot number. */
            uint8_t digest[STATE_MAC_SIZE];
            stateDigest(raw, 256 + pn, digest);
            CHECK(!stateAcceptedFile(digest));
            CHECK(stateRememberFile(digest));
            stateSlotsInvalidateTrust();
            CHECK(stateSlotInfo(5, &badVer) && badVer.fileAccepted && !badVer.ownMac &&
                  !badVer.deviceAccepted && !badVer.canShare);
            stateInfoFree(&badVer);
            raw[84] ^= 1;
            uint8_t changed[STATE_MAC_SIZE];
            stateDigest(raw, 256 + pn, changed);
            CHECK(!stateAcceptedFile(changed) && stateAcceptedFile(digest));
            char receipts[256], receipt[340], hex[65];
            for (size_t i = 0; i < sizeof digest; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
            snprintf(receipts, sizeof receipts, "%s/accepted-states", dir);
            snprintf(receipt, sizeof receipt, "%s/%s", receipts, hex);
            CHECK(SDL_SaveFile(receipt, changed, sizeof changed) && !stateAcceptedFile(digest));
            CHECK(SDL_RemovePath(receipt));
            CHECK(SDL_RemovePath(receipts));
            CHECK(SDL_RemovePath(slot5));
        }
    }

    /* Valid import lands in first free slot (slot 5 is empty at this point). */
    int serialBefore = stateSerial();
    outSlot = 0;
    CHECK(stateSlotImport(extGood, 0, &outSlot, why, sizeof why) && outSlot >= 1 && outSlot <= STATE_SLOTS);
    CHECK(stateSerial() > serialBefore);
    if (outSlot >= 1 && outSlot <= STATE_SLOTS && stateSlotPath(outSlot, outSlotPath, sizeof outSlotPath)) {
        CHECK(bodyIs(outSlotPath, body));
        CHECK(SDL_RemovePath(outSlotPath));
    }

    /* Slot 11 used to be the in-memory index for the state kept on overwrite.
     * It must have its own file now, independent of the last slot and its undo. */
    char slot11[1100];
    CHECK(stateSlotPath(11, slot11, sizeof slot11));
    CHECK(stateSlotPath(STATE_SLOTS, outSlotPath, sizeof outSlotPath));
    CHECK(writeSave(slot11, body, "eleven"));
    CHECK(stateSlotImport(extGood, STATE_SLOTS, &outSlot, why, sizeof why) && outSlot == STATE_SLOTS);
    uint8_t next[BODY_SIZE] = {0x42};
    stateWrite(outSlotPath, "last slot", bodyCopy(next), BODY_SIZE, 1, 0, STATE_SLOTS);
    CHECK(bodyIs(outSlotPath, next) && stateReplacedSlot() == STATE_SLOTS);
    CHECK(stateUndoSave() == STATE_SLOTS && bodyIs(outSlotPath, body));
    dropSavePath = slot11;
    CHECK(stateDeleteSlot(11) && !SDL_GetPathInfo(slot11, NULL));
    dropSavePath = NULL;
    CHECK(stateReplacedSlot() == STATE_SLOTS && stateUndoSave() == -STATE_SLOTS);
    CHECK(bodyIs(outSlotPath, next));
    CHECK(SDL_RemovePath(outSlotPath));
    snprintf(outSlotPath, sizeof outSlotPath, "%s/slot%d.replaced.xgs", dir, STATE_SLOTS);
    CHECK(SDL_RemovePath(outSlotPath));

    int s2 = stateSerial();
    stateSlotsInvalidateTrust();
    CHECK(stateSerial() > s2);

    SDL_RemovePath(extGood);
    SDL_RemovePath(extBadSig);
    SDL_RemovePath(extOther);
}

#ifdef TEST_FILE_LOCKS
/* A shared save folder where the server has no record-lock service. */
static int lockError;
int __real_fcntl(int fd, int cmd, ...);
int __wrap_fcntl(int fd, int cmd, ...) {
    if (cmd == F_GETFL) return __real_fcntl(fd, cmd);
    if (cmd == F_SETLKW && lockError) {
        errno = lockError;
        return -1;
    }
    va_list args;
    va_start(args, cmd);
    int result = cmd == F_SETFL ? __real_fcntl(fd, cmd, va_arg(args, int))
                                : __real_fcntl(fd, cmd, va_arg(args, struct flock*));
    va_end(args);
    return result;
}

static void checkMissingLocks(const char* slot, const char* ini) {
    const int errors[] = {ENOLCK, EOPNOTSUPP, ENOSYS};
    for (int i = 0; i < 3; ++i) {
        uint8_t body[BODY_SIZE] = {0};
        body[0] = i + 1;
        lockError = errors[i];
        stateWrite(slot, "slot 1", bodyCopy(body), BODY_SIZE, 1, 0, 1);
        CHECK(bodyIs(slot, body));
        dropSavePath = slot;
        CHECK(stateDeleteSlot(1) && !SDL_GetPathInfo(slot, NULL));
        dropSavePath = NULL;
        settingsSetInt("volume", 10 + i);
        CHECK(settingsSave());
        char line[32];
        int n = snprintf(line, sizeof line, "volume=%d\n", 10 + i);
        CHECK(fileIs(ini, line, n));
    }
    lockError = EIO; /* a real error still stops the transaction */
    uint8_t body[BODY_SIZE] = {0};
    stateWrite(slot, "slot 1", bodyCopy(body), BODY_SIZE, 1, 0, 1);
    CHECK(!strcmp(lastNoticeWhy, "Cannot lock the save folder"));
    lockError = EACCES;
    stateWrite(slot, "slot 1", bodyCopy(body), BODY_SIZE, 1, 0, 1);
    CHECK(!strcmp(lastNoticeWhy, "Write access denied") && strstr(lastNotice, stateDir()));
    CHECK(!SDL_GetPathInfo(slot, NULL));
    lockError = EIO;
    settingsSetInt("volume", 15);
    CHECK(!settingsSave() && fileIs(ini, "volume=12\n", 10));
    lockError = 0;
    CHECK(settingsSave() && SDL_RemovePath(ini));
    char sibling[120];
    snprintf(sibling, sizeof sibling, "%s.lock", ini);
    CHECK(SDL_RemovePath(sibling));
}
#endif

/* Startup recovery has already run. A second copy dies after keeping the
 * old slot but before moving its complete .new into place. */
static void checkLateRecovery(const char* slot, const char* fresh, const char* kept, const char* source) {
    uint8_t old[BODY_SIZE] = {1}, next[BODY_SIZE] = {2}, imported[BODY_SIZE] = {3};
    CHECK(writeSave(source, imported, "import"));
    for (int i = 0; i < 3; ++i) {
        CHECK(writeSaveWithMetadata(slot, old, (StateHeader){.savedAt = 1}));
        CHECK(writeSaveWithMetadata(fresh, next, (StateHeader){.savedAt = 2}));
        CHECK(SDL_RenamePath(slot, kept));
        if (i == 0) {
            char why[256], dest[1100];
            int chosen;
            CHECK(stateSlotImport(source, 0, &chosen, why, sizeof why));
            CHECK(chosen > 1 && stateSlotPath(chosen, dest, sizeof dest) && bodyIs(dest, imported) && SDL_RemovePath(dest));
            CHECK(bodyIs(slot, next) && bodyIs(kept, old));
        } else if (i == 1) {
            CHECK(stateUndoSave() == 1);
            CHECK(bodyIs(slot, old) && bodyIs(kept, next));
        } else {
            dropSavePath = slot;
            CHECK(stateDeleteSlot(1) && !SDL_GetPathInfo(slot, NULL));
            dropSavePath = NULL;
            CHECK(bodyIs(kept, old));
        }
        CHECK(!SDL_GetPathInfo(fresh, NULL));
    }
    CHECK(SDL_RemovePath(source));
}

/* Pause a writer after it has flushed, before its rename. Another process writes
 * to the same destination and fails there. Even a writer without the slot lock
 * (such as an export) must never touch the paused writer's staging file. */
static const char* competing;
int stateSlotsTestPublish(const char* path) {
    if (failPublish) {
        errno = failPublish;
        return 0;
    }
    if (competing) {
        const char* args[] = {competing, "--fail", path, stateDir(), NULL};
        competing = NULL;
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != NULL);
        if (child) {
            int code;
            CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
            SDL_DestroyProcess(child);
        }
    }
    return 1;
}

int main(int argc, char** argv) {
    if (argc == 4 && !strcmp(argv[1], "--fail")) {
#ifndef _WIN32
        /* The parent must also exclude other slot transactions through
         * the last rename, including recovery in a freshly started game. */
        char path[128];
        snprintf(path, sizeof path, "%s/slots.lock", argv[3]);
        int fd = open(path, O_RDWR);
        struct flock owner = {.l_type = F_WRLCK, .l_whence = SEEK_SET, .l_len = 1};
        if (fd < 0 || fcntl(fd, F_GETLK, &owner) != 0 || owner.l_type != F_WRLCK) failures++;
        if (fd >= 0) close(fd);
#endif
        uint8_t body[BODY_SIZE] = {85};
        StateHeader h;
        stateFillHeader(&h, sizeof body, body);
        char why[256];
        failPublish = EIO;
        return stateFileWrite(argv[2], &h, NULL, body, why, sizeof why) || strncmp(why, "cannot write", 12) || failures;
    }
    checkSlotSelection();

    char dir[80], key[100], slotA[100], slotB[100], newA[120], newB[120], keptA[120], keptB[120];
    char asideA[128], asideB[128], undo[100], partA[120], partB[120], partUndo[120];
    char slotC[100], newC[120], keptC[120], slotD[100], newD[120], keptD[120];
    char slotE[100], newE[120], keptE[120], slotF[100], newF[120], keptF[120];
    char slotG[100], newG[120], keptG[120], slotH[100], newH[120], keptH[120];
    char slotI[100], newI[120], keptI[120];
    char exactNoBody[120], exactNoCapture[120];
    snprintf(dir, sizeof dir, "xg-stateslotstest-%llu", (unsigned long long)SDL_GetTicksNS());
    snprintf(exactNoBody, sizeof exactNoBody, "%s/exact-no-body.xgs", dir);
    snprintf(exactNoCapture, sizeof exactNoCapture, "%s/exact-no-capture.xgs", dir);
    snprintf(key, sizeof key, "%s/key", dir);
    if (SDL_GetPathInfo(dir, NULL) || !SDL_CreateDirectory(dir)) {
        fprintf(stderr, "stateslotstest: cannot create %s\n", dir);
        return 1;
    }
#ifdef TEST_FILE_LOCKS
    char ini[100];
    snprintf(ini, sizeof ini, "%s/settings.ini", dir);
    CHECK(SDL_SaveFile(ini, "volume=50\n", 10));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", ini, 1) == 0);
#endif
    void* original = NULL;
    void* staged = NULL;
    void* junkSlotE = NULL;
    size_t junkSlotESize = 0;
    void* originalG = NULL;
    void* portableBytes = NULL;
    void* originalI = NULL;
    void* untrustedI = NULL;
    if (SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_KEY", key, 1) != 0 ||
        !stateSlotPath(1, slotA, sizeof slotA) || !stateSlotPath(2, slotB, sizeof slotB) ||
        !stateSlotPath(3, slotC, sizeof slotC) || !stateSlotPath(4, slotD, sizeof slotD) ||
        !stateSlotPath(5, slotE, sizeof slotE) || !stateSlotPath(6, slotF, sizeof slotF) ||
        !stateSlotPath(7, slotG, sizeof slotG) || !stateSlotPath(8, slotH, sizeof slotH) ||
        !stateSlotPath(9, slotI, sizeof slotI) || !stateSlotPath(STATE_UNDO, undo, sizeof undo)) {
        CHECK(0 && "configure test directory");
        CHECK(SDL_RemovePath(dir));
        return 1;
    }
    snprintf(newA, sizeof newA, "%s.new", slotA);
    snprintf(newB, sizeof newB, "%s.new", slotB);
    snprintf(keptA, sizeof keptA, "%s/slot1.replaced.xgs", dir);
    snprintf(keptB, sizeof keptB, "%s/slot2.replaced.xgs", dir);
    snprintf(asideA, sizeof asideA, "%s.aside", keptA);
    snprintf(asideB, sizeof asideB, "%s.aside", keptB);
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
    snprintf(newG, sizeof newG, "%s.new", slotG);
    snprintf(keptG, sizeof keptG, "%s/slot7.replaced.xgs", dir);
    snprintf(newH, sizeof newH, "%s.new", slotH);
    snprintf(keptH, sizeof keptH, "%s/slot8.replaced.xgs", dir);
    snprintf(newI, sizeof newI, "%s.new", slotI);
    snprintf(keptI, sizeof keptI, "%s/slot9.replaced.xgs", dir);

    uint8_t oldA[BODY_SIZE] = {1}, oldB[BODY_SIZE] = {2};
    uint8_t nextA[BODY_SIZE] = {3}, nextB[BODY_SIZE] = {4};
    uint8_t oldC[BODY_SIZE] = {5}, nextC[BODY_SIZE] = {6}, nextD[BODY_SIZE] = {7};
    uint8_t oldE[BODY_SIZE] = {8}, oldF[BODY_SIZE] = {9}, nextF[BODY_SIZE] = {10}, keptOldF[BODY_SIZE] = {11};
    uint8_t oldG[BODY_SIZE] = {12}, oldH[BODY_SIZE] = {13}, nextPortable[BODY_SIZE] = {14};
    uint8_t oldI[BODY_SIZE] = {15}, nextI[BODY_SIZE] = {16};
    if (!writeSave(slotA, oldA, "old A") || !writeSave(newA, nextA, "new A") ||
        !writeSave(slotB, oldB, "old B") || !writeSave(newB, nextB, "new B") ||
        !writeSave(keptC, oldC, "old C") || !writeSave(newC, nextC, "new C") ||
        !writeSave(slotE, oldE, "old E") ||
        !writeSave(slotF, oldF, "old F") || !writeSave(newF, nextF, "new F") ||
        !writeSave(keptF, keptOldF, "older F") ||
        !writeSave(slotG, oldG, "old G") || !writeSave(slotH, oldH, "old H") ||
        !writeSave(slotI, oldI, "old I") || !writeSave(newI, nextI, "new I")) {
        failures++;
        goto cleanup;
    }
    /* Slot I: a valid-format .new whose MAC tag is tampered (untrusted) must NOT be promoted over slot 9. */
    size_t originalISize = 0, untrustedISize = 0;
    originalI = SDL_LoadFile(slotI, &originalISize);
    untrustedI = SDL_LoadFile(newI, &untrustedISize);
    if (originalI == NULL || untrustedI == NULL || untrustedISize < 256 + 56) {
        CHECK(0 && "load slot I fixtures");
        goto cleanup;
    }
    size_t tpI = (size_t)((uint8_t*)untrustedI)[216] | ((size_t)((uint8_t*)untrustedI)[217] << 8) |
                 ((size_t)((uint8_t*)untrustedI)[218] << 16) | ((size_t)((uint8_t*)untrustedI)[219] << 24);
    CHECK(tpI >= 56 && 256 + tpI <= untrustedISize);
    ((uint8_t*)untrustedI)[256 + tpI - 56 + 16] ^= 0xFF; /* flip first byte of XGMAC tag (after XGSIGN) */
    CHECK(SDL_SaveFile(newI, untrustedI, untrustedISize));
    CHECK(!stateFileTrusted(newI));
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
    char abandoned[160], exporting[160];
    snprintf(abandoned, sizeof abandoned, "%s.new.saving.123.456.tmp", slotB);
    snprintf(exporting, sizeof exporting, "%s.123.456.tmp", slotB);
    CHECK(SDL_SaveFile(abandoned, partial, sizeof partial - 1));
    CHECK(SDL_SaveFile(exporting, partial, sizeof partial - 1));
    CHECK(!SDL_GetPathInfo(slotC, NULL));
    static const char junk[] = "junk";
    junkSlotE = SDL_LoadFile(slotE, &junkSlotESize);
    CHECK(junkSlotE != NULL);
    CHECK(SDL_SaveFile(newE, junk, sizeof junk - 1));
    CHECK(!stateFileReadHeader(newE, &preview, NULL));
    CHECK(!SDL_GetPathInfo(keptE, NULL));

    /* Stage the same portable save twice, with just the last byte of G's trailer missing. */
    StatePortable trailer = {.schemaHash = 1, .safePoint = 2};
    StateHeader header;
    stateFillHeader(&header, BODY_SIZE, nextPortable);
    CHECK(stateFileWritePortable(newH, &header, NULL, nextPortable, &trailer, why, sizeof why));
    size_t originalGSize, portableSize;
    originalG = SDL_LoadFile(slotG, &originalGSize);
    portableBytes = SDL_LoadFile(newH, &portableSize);
    if (originalG == NULL || portableBytes == NULL || portableSize < 2 ||
        !SDL_SaveFile(newG, portableBytes, portableSize - 1)) {
        CHECK(0 && "truncate staged trailer");
        goto cleanup;
    }
    CHECK(stateFileReadStored(newG, &preview, &body, why, sizeof why));
    CHECK(preview.flags & STATE_FLAG_PORTABLE);
    free(body);
    CHECK(!stateFileReadPortable(newG, &trailer, why, sizeof why));
    CHECK(strcmp(why, "its trailer is damaged") == 0);
    statePortableFree(&trailer);
    CHECK(!SDL_GetPathInfo(keptG, NULL));

    stateSlotsRecover();

    CHECK(!SDL_GetPathInfo(partA, NULL));
    CHECK(!SDL_GetPathInfo(partB, NULL));
    CHECK(!SDL_GetPathInfo(partUndo, NULL));
    CHECK(!SDL_GetPathInfo(abandoned, NULL));
    CHECK(fileIs(exporting, partial, sizeof partial - 1) && SDL_RemovePath(exporting));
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
    CHECK(fileIs(slotG, originalG, originalGSize));
    CHECK(fileIs(newG, portableBytes, portableSize - 1));
    CHECK(!SDL_GetPathInfo(keptG, NULL));
    CHECK(fileIs(slotH, portableBytes, portableSize));
    CHECK(stateFileReadPortable(slotH, &trailer, why, sizeof why));
    statePortableFree(&trailer);
    CHECK(bodyIs(keptH, oldH));
    CHECK(!SDL_GetPathInfo(newH, NULL));
    CHECK(fileIs(slotI, originalI, originalISize));
    CHECK(fileIs(newI, untrustedI, untrustedISize));
    CHECK(!SDL_GetPathInfo(keptI, NULL));
    /* Clear these slots, including any unexpected kept G or I, before the undo checks below. */
    const char* recovered[] = {slotE, newE, slotF, keptF, slotG, newG, keptG, slotH, keptH, slotI, newI, keptI};
    for (size_t i = 0; i < sizeof recovered / sizeof recovered[0]; i++) {
        CHECK(SDL_RemovePath(recovered[i]));
    }

    checkUndoRollback(slotA, keptA, asideA, 1);
    checkUndoRollback(slotA, keptA, asideA, 2);
    checkUndoRollback(slotA, keptA, asideA, 3);
    checkDeleteAndUndoKeptOnly(slotA, keptA, asideA, keptC, oldA);
    checkDeleteFailure(4, slotD);
    checkDeleteFailure(STATE_UNDO, undo);
    checkDeleteFailure(STATE_REPLACED, keptD); /* (no other state is kept here) */
    checkAbout(dir, slotD, keptD, undo);
    checkSaveFailures(dir, slotE);
    checkSaveOverSlot(dir, slotB, newB, keptB, keptA, oldB, nextB);
    checkSaveOverSlotWriteFailure(dir, slotB, newB, keptB, partB, nextB, oldB, nextD);
    checkMissingAndEmptySlotInfo(4, slotD);
    checkRefusedSlotInfo(5, slotE);
    checkDateText();
    checkImpossibleDate(5, slotE);
    checkTrustedSlotNotice(slotF);
    checkExactSlotNotice(7, slotG, 1);
    checkExactSlotNotice(8, slotH, 0);
    checkSlotPlaces(7, slotG);
    checkExactSlotPlace(7, slotG, 1);
    checkExactSlotPlace(8, slotH, 0);
    checkSaveToEmptySlot(dir, slotD, newD, keptD, nextD);
    CHECK(bodyIs(keptB, oldB));
    checkUndoAfterOverwrite(slotB, keptB, oldB, nextD);
    /* The redo at the end of checkUndoAfterOverwrite clears the direction flag, as on restart. */
    checkRedoWithNewerKept(dir, slotB, keptB, asideB, oldB, nextB);
    checkWriteExactOutOfMemory(exactNoBody, exactNoCapture, nextD);
    checkSlotMetadata(slotA, slotB, keptB);
    checkSharingSlots(dir);

    competing = argv[0];
    stateWrite(slotA, "slot 1", bodyCopy(nextA), BODY_SIZE, 1, 0, 1);
    CHECK(!competing && !strcmp(lastNotice, "Saved to slot 1"));
    CHECK(bodyIs(slotA, nextA));
    checkFacts(1, slotA, &current);
    checkLateRecovery(slotA, newA, keptA, undo);
#ifdef TEST_FILE_LOCKS
    checkMissingLocks(slotA, ini);
#endif

cleanup:
    SDL_free(untrustedI);
    SDL_free(originalI);
    SDL_free(portableBytes);
    SDL_free(originalG);
    SDL_free(junkSlotE);
    SDL_free(staged);
    SDL_free(original);
    const char* files[] = {slotA, newA, keptA, asideA, slotB, newB, keptB, asideB, slotC, newC, keptC,
                           slotD, newD, keptD, slotE, newE, keptE, slotF, newF, keptF, slotG, newG, keptG,
                           slotH, newH, keptH, slotI, newI, keptI, partA, partB, partUndo, undo, key,
                           exactNoBody, exactNoCapture};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (SDL_GetPathInfo(files[i], NULL)) {
            CHECK(SDL_RemovePath(files[i]));
        }
    }
    stateAboutSweep(dir);
    char folder[120];
    snprintf(folder, sizeof folder, "%s/about", dir);
    CHECK(SDL_RemovePath(folder));
    snprintf(folder, sizeof folder, "%s/slots.lock", dir);
    CHECK(SDL_RemovePath(folder));
    CHECK(SDL_RemovePath(dir));
    if (!failures) {
        puts("stateslotstest: ok");
    }
    return failures != 0;
}
