/*
 * Card images on disk (card.h): where they are, loading, writing back, and
 * the layout of a freshly formatted card.
 */

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#include "card.h"
#include "../system/savestate.h"
#include "system/settings.h"
#include "system/env.h"

Card cards[2];
int cardQuiet; /* the command line: no slot messages */

/* Cached FNV-1a hash of clean disk-backed card images so frequent rewind
 * captures do not re-hash 256 KB every 33 ms. Kept out of struct Card. */
static struct {
    int valid;
    uint64_t hash;
    char path[1024];
} hashCache[2];

void cardHashInvalidate(int slot) {
    if (slot == 0 || slot == 1) {
        hashCache[slot].valid = 0;
    }
}

static void invalidateByBuffer(const uint8_t* data) {
    if (data == cards[0].data) {
        hashCache[0].valid = 0;
    } else if (data == cards[1].data) {
        hashCache[1].valid = 0;
    }
}

/* XOR of the frame's first CARD_FRAME - 1 bytes: what its last byte holds. */
static uint8_t frameChecksum(const uint8_t* frame) {
    uint8_t x = 0;
    for (int i = 0; i < CARD_FRAME - 1; i++) {
        x ^= frame[i];
    }
    return x;
}

void cardSetFrameChecksum(uint8_t* frame) {
    frame[CARD_FRAME - 1] = frameChecksum(frame);
}

int cardFrameChecksumOk(const uint8_t* frame) {
    return frame[CARD_FRAME - 1] == frameChecksum(frame);
}

int cardIsFormatted(const uint8_t* data) {
    return data[0] == 'M' && data[1] == 'C';
}

/* The layout PCSX-Redux gives a new card (and the BIOS's format leaves the
 * directory in): header "MC", 15 free directory frames, 20 empty broken
 * sector entries, zeroed replacement and unused frames, and frame 63 (the
 * write test frame) a copy of the header. */
void cardFormatImage(uint8_t* data) {
    invalidateByBuffer(data);
    memset(data, 0, CARD_SIZE);
    data[0] = 'M';
    data[1] = 'C';
    cardSetFrameChecksum(data);
    for (int i = 1; i < 36; i++) { /* directory frames 1-15, then broken-sector frames 16-35 */
        uint8_t* f = data + i * CARD_FRAME;
        if (i < 16) {
            f[0] = DIR_FREE;
        } else {
            memset(f, 0xFF, 4);
        }
        f[8] = 0xFF;
        f[9] = 0xFF;
        cardSetFrameChecksum(f);
    }
    memcpy(data + 63 * CARD_FRAME, data, CARD_FRAME);
}

int cardLoadFile(const char* path, uint8_t* data, size_t size) {
    invalidateByBuffer(data);
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    size_t n = fread(data, 1, size, f);
    int extra = fgetc(f) != EOF;
    fclose(f);
    return n == size && !extra;
}

int cardOpenError(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return errno;
    }
    fclose(f);
    return 0;
}

/* Written to a temporary file first, so a crash never leaves half a card. */
int cardSaveFile(const char* path, const uint8_t* data, size_t size) {
    char tmp[1200];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
        return 0;
    }
    FILE* f = fopen(tmp, "wb");
    if (f == NULL) {
        fprintf(stderr, "card: cannot write %s\n", tmp);
        return 0;
    }
    int ok = fwrite(data, 1, size, f) == size;
    ok &= fclose(f) == 0;
    if (!ok || !SDL_RenamePath(tmp, path)) {
        fprintf(stderr, "card: cannot write %s\n", path);
        remove(tmp);
        return 0;
    }
    return 1;
}

/* Timestamp filenames avoid rotating files before the newest backup is safe.
 * Only our names are considered for retention or accepted by Restore. */
static int backupName(const char* name) {
    if (strlen(name) != 24 || strcmp(name + 20, ".mcd") != 0) {
        return 0;
    }
    for (int i = 0; i < 20; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0;
        }
    }
    return 1;
}

typedef struct {
    CardBackup* items;
    int count, capacity;
} BackupList;

static SDL_EnumerationResult SDLCALL findBackup(void* user, const char* dir, const char* name) {
    BackupList* list = user;
    if (!backupName(name)) {
        return SDL_ENUM_CONTINUE;
    }
    char path[1200];
    SDL_PathInfo info;
    if (snprintf(path, sizeof(path), "%s%s", dir, name) >= (int)sizeof(path) ||
        !SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) {
        return SDL_ENUM_CONTINUE;
    }
    if (list->count == list->capacity) {
        int capacity = list->capacity ? list->capacity * 2 : 16;
        CardBackup* items = realloc(list->items, (size_t)capacity * sizeof(*items));
        if (items == NULL) {
            return SDL_ENUM_FAILURE;
        }
        list->items = items;
        list->capacity = capacity;
    }
    CardBackup* item = &list->items[list->count++];
    snprintf(item->name, sizeof(item->name), "%s", name);
    item->modified = info.modify_time;
    return SDL_ENUM_CONTINUE;
}

static int newestBackup(const void* a, const void* b) {
    const CardBackup *left = a, *right = b;
    return strcmp(right->name, left->name);
}

static int backupDirectory(const char* image, char* out, size_t size) {
    return snprintf(out, size, "%s.backups", image) < (int)size;
}

static int readBackups(const char* dir, BackupList* list) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(dir, &info)) {
        return 1; /* no history yet */
    }
    if (info.type != SDL_PATHTYPE_DIRECTORY || !SDL_EnumerateDirectory(dir, findBackup, list)) {
        return 0;
    }
    if (list->count > 1) {
        qsort(list->items, (size_t)list->count, sizeof(*list->items), newestBackup);
    }
    return 1;
}

/* 1 when backup `i` of the list, 0 the newest, holds exactly `data`. */
static int backupHolds(const char* dir, const BackupList* list, int i, const uint8_t* data) {
    static uint8_t kept[CARD_SIZE];
    char path[1200];
    if (i >= list->count) {
        return 0;
    }
    snprintf(path, sizeof(path), "%s/%s", dir, list->items[i].name);
    return cardLoadFile(path, kept, CARD_SIZE) && memcmp(kept, data, CARD_SIZE) == 0;
}

static int preserveImage(const char* image, const uint8_t* data) {
    char dir[1100], path[1200];
    SDL_Time now;
    if (!backupDirectory(image, dir, sizeof(dir)) || !SDL_CreateDirectory(dir) || !SDL_GetCurrentTime(&now)) {
        return 0;
    }
    BackupList list = {0};
    if (!readBackups(dir, &list)) {
        free(list.items);
        return 0;
    }
    /* Kept already, by a try whose write of the image then failed: a copy for
     * each further try would push the older versions out. Only the newest
     * counts: a restored image may equal an older one and is still kept. */
    if (backupHolds(dir, &list, 0, data)) {
        free(list.items);
        return 1;
    }
    /* A fast second write, or a restored system clock, must not overwrite an
     * existing backup. The timestamp is also a deterministic tie breaker. */
    Uint64 stamp = (Uint64)now;
    if (list.count > 0) {
        errno = 0;
        Uint64 latest = strtoull(list.items[0].name, NULL, 10);
        if (errno || latest == UINT64_MAX) {
            free(list.items);
            return 0;
        }
        if (latest >= stamp) {
            stamp = latest + 1;
        }
    }
    free(list.items);
    memset(&list, 0, sizeof(list));
    SDL_PathInfo info;
    do {
        snprintf(path, sizeof(path), "%s/%020llu.mcd", dir, (unsigned long long)stamp++);
    } while (SDL_GetPathInfo(path, &info));
    if (!cardSaveFile(path, data, CARD_SIZE)) {
        return 0;
    }
    if (readBackups(dir, &list)) {
        for (int i = CARD_BACKUPS; i < list.count; i++) {
            snprintf(path, sizeof(path), "%s/%s", dir, list.items[i].name);
            if (!SDL_RemovePath(path)) {
                fprintf(stderr, "card: cannot remove old backup %s\n", path);
            }
        }
    }
    free(list.items);
    return 1;
}

/* Write the image, its previous contents kept as a version first. The game
 * saves into __tmp_file (US and JP), one write at a time, and renames it at the
 * end: with keepUnfinished 0 an image holding that file is replaced without
 * being kept, or the steps of one save would push every older version out. */
static int replaceImage(const char* path, const uint8_t* data, int keepUnfinished) {
    static uint8_t previous[CARD_SIZE];
    FILE* f = fopen(path, "rb");
    if (f != NULL) {
        size_t n = fread(previous, 1, CARD_SIZE, f);
        int valid = n == CARD_SIZE && fgetc(f) == EOF && !ferror(f);
        fclose(f);
        if (!valid) {
            fprintf(stderr, "card: cannot preserve invalid image %s\n", path);
            return 0;
        }
        if (memcmp(previous, data, CARD_SIZE) == 0) {
            return 1;
        }
        int keep = keepUnfinished || cardFindFile(previous, "__tmp_file") == 0;
        if (keep && !preserveImage(path, previous)) {
            fprintf(stderr, "card: cannot back up %s; previous image kept\n", path);
            return 0;
        }
    } else if (errno != ENOENT) {
        fprintf(stderr, "card: cannot read %s before writing\n", path);
        return 0;
    }
    return cardSaveFile(path, data, CARD_SIZE);
}

int cardSaveImage(const char* path, const uint8_t* data) {
    return replaceImage(path, data, 1);
}

static int flushSlot(int slot, int keepUnfinished) {
    Card* c = &cards[slot];
    if (!c->dirty || !c->present || c->path[0] == '\0') {
        return 1;
    }
    if (!replaceImage(c->path, c->data, keepUnfinished)) {
        return 0;
    }
    c->dirty = 0;
    hashCache[slot].valid = 0;
    return 1;
}

int cardListBackups(int slot, CardBackup* out, int max) {
    char dir[1100];
    BackupList list = {0};
    if (slot < 0 || slot > 1 || !cards[slot].present || max < 0 ||
        !backupDirectory(cards[slot].path, dir, sizeof(dir))) {
        return 0;
    }
    int ok = readBackups(dir, &list);
    int count = ok ? (list.count < max ? list.count : max) : -1;
    if (count > 0) {
        memcpy(out, list.items, (size_t)count * sizeof(*out));
    }
    free(list.items);
    return count;
}

/* 1 when the two newest backups are the slot's card and then `disk`, the file
 * now in its place: what a restore keeps before its write of the image fails. */
static int bothKept(const Card* c, const uint8_t* disk) {
    char dir[1100];
    BackupList list = {0};
    int kept = backupDirectory(c->path, dir, sizeof(dir)) && readBackups(dir, &list) &&
               backupHolds(dir, &list, 0, disk) && backupHolds(dir, &list, 1, c->data);
    free(list.items);
    return kept;
}

/* Before a restore: the slot's card as a version when its image was removed or
 * replaced while it was in the slot (a synced folder, another program).
 * replaceImage keeps the file on disk only, and the card is in no file then.
 * Not again when a refused try kept both: the file's copy is the newest, so
 * each further try would add the two in turn and push the older ones out. */
static int preserveCard(const Card* c) {
    static uint8_t disk[CARD_SIZE];
    int onDisk = cardLoadFile(c->path, disk, CARD_SIZE);
    if (onDisk && (memcmp(disk, c->data, CARD_SIZE) == 0 || bothKept(c, disk))) {
        return 1;
    }
    return preserveImage(c->path, c->data);
}

/* system/netplay.c (weak: tests link this file without it). */
int netplayRefuses(const char* what) __attribute__((weak)); /* system/netplay.c: not in an online session */

int cardRestoreBackup(int slot, const char* name, char* err, size_t errSize) {
    static uint8_t restored[CARD_SIZE];
    char dir[1100], path[1200];
    if (netplayRefuses != NULL && netplayRefuses("a memory card restore")) {
        snprintf(err, errSize, "not during an online session");
        return 0;
    }
    if (slot < 0 || slot > 1 || !cards[slot].present || !backupName(name)) {
        snprintf(err, errSize, "no card or invalid backup selection");
        return 0;
    }
    if (cardBusy(slot)) {
        snprintf(err, errSize, "the game is using the card in slot %d; try again in a moment", slot + 1);
        return 0;
    }
    Card* c = &cards[slot];
    if (!backupDirectory(c->path, dir, sizeof(dir))) {
        return 0;
    }
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    int valid = cardLoadFile(path, restored, CARD_SIZE) && cardIsFormatted(restored) && cardFrameChecksumOk(restored);
    for (int i = 1; valid && i < CARD_BLOCKS; i++) {
        valid = cardFrameChecksumOk(restored + i * CARD_FRAME);
    }
    if (!valid) {
        snprintf(err, errSize, "backup is missing or is not a formatted 128 KB card");
        return 0;
    }
    /* Flush any pending changes first: Restore preserves the current version
     * as well as the prior disk image, and commits memory only after disk. */
    if (!flushSlot(slot, 1) || !preserveCard(c) || !cardSaveImage(c->path, restored)) {
        snprintf(err, errSize, "cannot preserve and restore %s; current card kept", c->path);
        return 0;
    }
    memcpy(c->data, restored, CARD_SIZE);
    c->flagNew = 1;
    c->dirty = 0;
    hashCache[slot].valid = 0;
    snprintf(err, errSize, "Restored slot %d; its previous contents are in the backup history", slot + 1);
    return 1;
}

int cardFlush(int slot) {
    return flushSlot(slot, 0);
}

static void flushAll(void) {
    cardFlush(0);
    cardFlush(1);
}

/* 1 on success, 0 when the path does not fit, -1 without a save folder
 * (userFolder leaves the reason in SDL_GetError). */
static int defaultPath(int slot, char* out, size_t size) {
    const char* dir = envText("XG_CARD_DIR");
    char* pref = NULL;
    if (dir == NULL) {
        pref = userFolder();
        if (pref == NULL) {
            return -1;
        }
        dir = pref;
    }
    size_t len = strlen(dir);
    const char* sep = len > 0 && (dir[len - 1] == '/' || dir[len - 1] == '\\') ? "" : "/";
    int fits = snprintf(out, size, "%s%scard%d.mcd", dir, sep, slot + 1) < (int)size;
    SDL_free(pref);
    return fits;
}

/* The settings key of slot `slot`: card1 for 0, card2 otherwise. */
static const char* slotKey(int slot) {
    return slot == 0 ? "card1" : "card2";
}

/* Slot `slot` from a card1/card2 value ("none", "" for the default image, or
 * a path) into *c. 0 with a message for a default image without a folder,
 * an overlong path or an unreadable or invalid image. Only a missing file
 * is a new card. */
static int loadSlot(int slot, const char* value, Card* c, char* err, size_t errSize) {
    memset(c, 0, sizeof(*c));
    if (value != NULL && strcmp(value, "none") == 0) {
        snprintf(err, errSize, "slot %d empty", slot + 1);
        return 1;
    }
    int fits;
    if (value != NULL && value[0] != '\0') {
        fits = snprintf(c->path, sizeof(c->path), "%s", value) < (int)sizeof(c->path);
    } else {
        fits = defaultPath(slot, c->path, sizeof(c->path));
        if (fits < 0) {
            snprintf(err, errSize, "slot %d: no save folder (%s)", slot + 1, SDL_GetError());
            return 0;
        }
    }
    if (!fits) {
        /* Cut, the path could name another file, which would then be written. */
        memset(c->path, 0, sizeof(c->path));
        snprintf(err, errSize, "slot %d: the card image's path is too long (over %d bytes)", slot + 1,
                 (int)sizeof(c->path) - 1);
        return 0;
    }
    c->present = 1;
    c->flagNew = 1; /* a card reads as newly inserted after power-on or a swap */
    if (cardLoadFile(c->path, c->data, CARD_SIZE)) {
        snprintf(err, errSize, "slot %d: %s", slot + 1, c->path);
        return 1;
    }
    int error = cardOpenError(c->path);
    if (error != ENOENT) {
        /* There is a file, but not a 128 KB card, or it cannot be opened (no
         * permission, held by another program): never overwrite it. */
        if (error == 0) {
            snprintf(err, errSize, "slot %d: %s is not a 128 KB card image", slot + 1, c->path);
        } else {
            snprintf(err, errSize, "slot %d: cannot read %s (%s)", slot + 1, c->path, strerror(error));
        }
        c->present = 0;
        return 0;
    }
    cardFormatImage(c->data);
    snprintf(err, errSize, "slot %d: %s (new, formatted)", slot + 1, c->path);
    return 1;
}

/* The file or folder at `path`, links followed, as the two numbers that tell
 * it from any other: its device and its number there. 0: none, or it cannot
 * be looked at. */
static int fileNumbers(const char* path, uint64_t id[2]) {
#ifdef _WIN32
    wchar_t w[1100];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1100) == 0) {
        return 0;
    }
    /* FILE_FLAG_BACKUP_SEMANTICS: a folder can be opened too. */
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION info;
    int ok = GetFileInformationByHandle(h, &info) != 0;
    CloseHandle(h);
    if (ok) {
        id[0] = info.dwVolumeSerialNumber;
        id[1] = (uint64_t)info.nFileIndexHigh << 32 | info.nFileIndexLow;
    }
    return ok;
#else
    struct stat info;
    if (stat(path, &info) != 0) {
        return 0;
    }
    id[0] = (uint64_t)info.st_dev;
    id[1] = (uint64_t)info.st_ino;
    return 1;
#endif
}

/* The name at the end of an image's path; the folder it is in goes to out
 * ("cards/" as "cards/.", none as "."). */
static const char* splitPath(const char* path, char* out, size_t size) {
#ifdef _WIN32
    const char* ends = "/\\:";
#else
    const char* ends = "/";
#endif
    size_t n = strlen(path);
    while (n > 0 && strchr(ends, path[n - 1]) == NULL) {
        n--;
    }
    snprintf(out, size, "%.*s.", (int)n, path);
    return path + n;
}

/* 1 when the paths of two images name one file, however each is written:
 * relative or whole, with ./ in it, through a link. A file that is there is
 * never one that is not. With neither there yet, it is the same name in the
 * same folder; with no folder either, only the same text. */
static int sameFile(const char* a, const char* b) {
    uint64_t idA[2], idB[2];
    if (strcmp(a, b) == 0) {
        return 1;
    }
    int foundA = fileNumbers(a, idA), foundB = fileNumbers(b, idB);
    if (!foundA && !foundB) {
        char folderA[1100], folderB[1100]; /* a slot's path (1023 bytes) and the "." fit */
        const char* nameA = splitPath(a, folderA, sizeof(folderA));
        const char* nameB = splitPath(b, folderB, sizeof(folderB));
#ifdef _WIN32
        if (SDL_strcasecmp(nameA, nameB) != 0) { /* one name in any case there */
#else
        if (strcmp(nameA, nameB) != 0) {
#endif
            return 0;
        }
        foundA = fileNumbers(folderA, idA);
        foundB = fileNumbers(folderB, idB);
    }
    return foundA && foundB && idA[0] == idB[0] && idA[1] == idB[1];
}

/* Each slot writes back its own copy of the whole card: with one image in
 * both, a save in one slot would erase the other's. */
static int sameImage(const Card* a, const Card* b) {
    return a->present && b->present && sameFile(a->path, b->path);
}

/* Slot `slot` from its setting into *c, as loadSlot. `other`: the card the
 * other slot holds, whose image is refused here (0, and *c is no card), or
 * NULL while that slot is still to be loaded. */
static int loadConfiguredSlot(int slot, const Card* other, Card* c, char* err, size_t errSize) {
    if (!loadSlot(slot, settingsGet(slotKey(slot)), c, err, errSize)) {
        return 0;
    }
    if (other != NULL && sameImage(c, other)) {
        snprintf(err, errSize, "slot %d: %s is already in slot %d", slot + 1, c->path, 2 - slot);
        memset(c, 0, sizeof(*c));
        return 0;
    }
    return 1;
}

void cardImagesInit(void) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    settingsDescribe("card1", "card1, card2: the memory card images in slots 1 and 2 (none: no card; empty: "
                              "card1.mcd/card2.mcd in this folder)");
    for (int slot = 0; slot < 2; slot++) {
        char msg[1200];
        hashCache[slot].valid = 0;
        int ok = loadConfiguredSlot(slot, slot == 1 ? &cards[0] : NULL, &cards[slot], msg, sizeof(msg));
        if (!ok) {
            fprintf(stderr, "card: %s; slot left empty\n", msg);
        } else if (!cardQuiet) {
            fprintf(stderr, "card: %s\n", msg);
        }
    }
    atexit(flushAll);
}

void cardImagesReload(void) {
    static Card next; /* 128 KB: not on the stack */
    int settled[2];   /* the slot holds the card it will hold: left as it is, or loaded */
    cardImagesInit();
    /* Both slots before either is loaded: the settings may exchange the two
     * images, and each must hold its slot's changes when the other reads it. */
    for (int slot = 0; slot < 2; slot++) {
        settled[slot] = cardBusy(slot) || !cardFlush(slot);
        if (settled[slot]) {
            fprintf(stderr, "card: slot %d left as it is (in use, or not written back)\n", slot + 1);
        }
    }
    for (int slot = 0; slot < 2; slot++) {
        char msg[1200];
        if (settled[slot]) {
            continue;
        }
        settled[slot] = 1;
        /* A card the other slot is about to give up is no clash. */
        const Card* other = settled[1 - slot] ? &cards[1 - slot] : NULL;
        if (!loadConfiguredSlot(slot, other, &next, msg, sizeof(msg))) {
            fprintf(stderr, "card: %s; slot left empty\n", msg);
            memset(&cards[slot], 0, sizeof(cards[slot]));
            hashCache[slot].valid = 0;
            continue;
        }
        cards[slot] = next;
        hashCache[slot].valid = 0;
        fprintf(stderr, "card: %s\n", msg);
    }
}

int cardSetSlot(int slot, const char* path, char* err, size_t errSize) {
    static Card next; /* 128 KB: not on the stack */
    if (netplayRefuses != NULL && netplayRefuses("a memory card change")) { /* the game would see it on one side */
        snprintf(err, errSize, "not during an online session");
        return 0;
    }
    cardImagesInit();
    if (cardBusy(slot)) {
        snprintf(err, errSize, "the game is using the card in slot %d; try again in a moment", slot + 1);
        return 0;
    }
    if (!loadSlot(slot, path, &next, err, errSize)) {
        return 0;
    }
    if (sameImage(&next, &cards[1 - slot])) {
        snprintf(err, errSize, "slot %d: %s is already in slot %d; take it out there first", slot + 1, next.path,
                 2 - slot);
        return 0;
    }
    int pending = cards[slot].present && cards[slot].dirty; /* cardFlush clears dirty */
    if (!cardFlush(slot)) {
        snprintf(err, errSize, "cannot write the card in slot %d back to %s", slot + 1, cards[slot].path);
        return 0;
    }
    /* The image may be the slot's own, just written: `next` is from before. */
    if (pending && !loadSlot(slot, path, &next, err, errSize)) {
        return 0;
    }
    cards[slot] = next;
    hashCache[slot].valid = 0;
    settingsSet(slotKey(slot), path);
    settingsSave();
    fprintf(stderr, "card: %s (inserted from the settings menu)\n", err);
    return 1;
}

int cardChangedByMenu(int slot) {
    Card* c = &cards[slot];
    c->dirty = 1;
    c->flagNew = 1;
    hashCache[slot].valid = 0;
    return flushSlot(slot, 1);
}

/* ---- save states (system/savestate.h) ---- */

static uint64_t imageHashRaw(const Card* c) {
    if (!c->present) {
        return 0;
    }
    uint64_t h = 0xcbf29ce484222325ull;
    const uint64_t* w = (const uint64_t*)c->data;
    for (size_t i = 0; i < CARD_SIZE / 8; i++) {
        h = (h ^ w[i]) * 0x100000001b3ull;
    }
    return h;
}

static uint64_t imageHashCached(int slot) {
    const Card* c = &cards[slot];
    if (!c->present) {
        return 0;
    }
    if (!c->dirty && c->path[0] != '\0') {
        if (hashCache[slot].valid && strcmp(hashCache[slot].path, c->path) == 0) {
            return hashCache[slot].hash;
        }
        uint64_t h = imageHashRaw(c);
        hashCache[slot].hash = h;
        snprintf(hashCache[slot].path, sizeof(hashCache[slot].path), "%s", c->path);
        hashCache[slot].valid = 1;
        return h;
    }
    return imageHashRaw(c);
}

/* A card's FLAG "new card" bit as the state's game saw it, and what was on
 * each card then. A load writes pending changes to disk first; a card whose
 * contents changed since (a game saved on it later, another image chosen)
 * comes back as a new card, so the game reads its directory again, as after
 * a swap. The images themselves are never rolled back. */
void cardImageStateIo(XgState* s) {
    uint64_t hash[2] = {0, 0};
    int flagNew[2] = {cards[0].flagNew, cards[1].flagNew};
    if (!xgStateLoading(s)) {
        hash[0] = imageHashCached(0);
        hash[1] = imageHashCached(1);
    }
    XG_STATE_VAR(s, hash);
    XG_STATE_VAR(s, flagNew);
    if (!xgStateLoading(s)) {
        return;
    }
    cardImagesInit();
    for (int slot = 0; slot < 2; slot++) {
        cardFlush(slot);
        hashCache[slot].valid = 0;
        if (cards[slot].present) {
            cards[slot].flagNew = imageHashRaw(&cards[slot]) == hash[slot] ? flagNew[slot] : 1;
        }
    }
}
