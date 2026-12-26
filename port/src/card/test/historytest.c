/* Disposable-card integration checks cover writes, backups, restores, slot
 * changes, restarts, one image in both slots and a missing save folder.
 * Pass a fresh output directory. */
#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "card/card.h"
#include "system/savestate.h"
#include "system/settings.h"
#include "test/env.h"
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define chdir _chdir
#define close _close
#define dup _dup
#define dup2 _dup2
#define fileno _fileno
#else
#include <unistd.h>
#endif

/* A state of image.c's part (cardImageStateIo): each chunk's tag, place and
 * size kept (savestate.c's format aside), as gameidtest.c does. Over
 * savestate.h's weak declarations: this test links no savestate.c. */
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

static void stateSave(XgState* s) {
    memset(s, 0, sizeof(*s));
    cardImageStateIo(s);
}

static void stateLoad(XgState* s) {
    s->loading = 1;
    s->at = 0;
    cardImageStateIo(s);
}

static int busy[2]; /* the game is using the card in slot 1, slot 2 */
int cardBusy(int slot) { return busy[slot]; }
static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"
static SDL_EnumerationResult SDLCALL countImages(void* user, const char* dir, const char* name) {
    size_t n = strlen(name);
    if (n > 4 && strcmp(name + n - 4, ".mcd") == 0) (*(int*)user)++;
    return SDL_ENUM_CONTINUE;
}

static int fileExists(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info);
}

/* A file of `size` bytes, each byte its offset's low bits plus `seed`. */
static int writePattern(const char* path, size_t size, uint8_t seed) {
    FILE* f = fopen(path, "wb");
    if (f == NULL) return 0;
    int ok = 1;
    for (size_t i = 0; ok && i < size; i++) ok = fputc((uint8_t)(i + seed), f) != EOF;
    return fclose(f) == 0 && ok;
}

static int samePattern(const char* path, size_t size, uint8_t seed) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) return 0;
    int ok = 1;
    for (size_t i = 0; ok && i < size; i++) ok = fgetc(f) == (uint8_t)(i + seed);
    ok = ok && fgetc(f) == EOF;
    fclose(f);
    return ok;
}

/* Slot 2 changes from the menu: a file that is not a 128 KB card is refused
 * and never written, and a missing file is a new formatted card that stays
 * off disk until something changes it. */
static int slotChecks(const char* dir) {
    static uint8_t buf[CARD_SIZE + 1];
    static Card before;
    char shortPath[1024], longPath[1024], fresh[1024], fresh2[1024], err[1200];
    snprintf(shortPath, sizeof(shortPath), "%s/short.gme", dir);
    snprintf(longPath, sizeof(longPath), "%s/long.mcd", dir);
    snprintf(fresh, sizeof(fresh), "%s/fresh.mcd", dir);
    snprintf(fresh2, sizeof(fresh2), "%s/fresh2.mcd", dir);
    SDL_RemovePath(fresh); /* left by an earlier run */
    SDL_RemovePath(fresh2);
    CHECK(writePattern(shortPath, 3904, 7)); /* a .gme-sized file */
    CHECK(writePattern(longPath, CARD_SIZE + 1, 11));
    CHECK(!cardLoadFile(shortPath, buf, CARD_SIZE));
    CHECK(!cardLoadFile(longPath, buf, CARD_SIZE));
    before = cards[1];
    CHECK(!cardSetSlot(1, shortPath, err, sizeof(err)));
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(samePattern(shortPath, 3904, 7));
    CHECK(!cardSetSlot(1, longPath, err, sizeof(err)));
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(samePattern(longPath, CARD_SIZE + 1, 11));
    CHECK(cardFlush(1));
    CHECK(samePattern(shortPath, 3904, 7) && samePattern(longPath, CARD_SIZE + 1, 11));
    /* A missing file: a present, formatted card, written on the first change. */
    CHECK(cardSetSlot(1, fresh, err, sizeof(err)));
    CHECK(cards[1].present && !cards[1].dirty && strcmp(cards[1].path, fresh) == 0);
    CHECK(cardIsFormatted(cards[1].data));
    cardFormatImage(buf);
    CHECK(memcmp(buf, cards[1].data, CARD_SIZE) == 0);
    CHECK(!fileExists(fresh));
    CHECK(cardFlush(1));
    CHECK(!fileExists(fresh));
    CHECK(cardChangedByMenu(1));
    CHECK(cardLoadFile(fresh, buf, CARD_SIZE) && memcmp(buf, cards[1].data, CARD_SIZE) == 0);
    CHECK(cardSetSlot(1, fresh2, err, sizeof(err)));
    CHECK(cards[1].present && cardIsFormatted(cards[1].data) && !fileExists(fresh2));
    cards[1].data[CARD_BLOCK] = 42;
    cards[1].dirty = 1;
    CHECK(cardFlush(1));
    CHECK(cardLoadFile(fresh2, buf, CARD_SIZE) && buf[CARD_BLOCK] == 42);
    /* The refused files are still untouched after all of that. */
    CHECK(samePattern(shortPath, 3904, 7) && samePattern(longPath, CARD_SIZE + 1, 11));
    CHECK(SDL_RemovePath(shortPath) && SDL_RemovePath(longPath));
    CHECK(SDL_RemovePath(fresh) && SDL_RemovePath(fresh2));
    return 0;
}

/* cardImagesReload (an online session ended): a busy slot is left as it is, a
 * dirty card is written back before it is replaced, a configured file that is
 * not a 128 KB card empties the slot and is never touched, and a reloaded card
 * reads as newly inserted. Card 2 is pointed at files through the settings;
 * card 1 stays "none" (XG_CARD1). Files live in a directory made and removed
 * here. */
static int reloadChecks(const char* parent) {
    static uint8_t buf[CARD_SIZE];
    static Card before[2];
    char sub[1024], a[1100], b[1100], gme[1100], lng[1100], err[1200];
    snprintf(sub, sizeof(sub), "%s/reload", parent);
    snprintf(a, sizeof(a), "%s/a.mcd", sub);
    snprintf(b, sizeof(b), "%s/b.mcd", sub);
    snprintf(gme, sizeof(gme), "%s/g.gme", sub);
    snprintf(lng, sizeof(lng), "%s/long.mcd", sub);
    SDL_RemovePath(a); /* left by an earlier run */
    SDL_RemovePath(b);
    SDL_RemovePath(gme);
    SDL_RemovePath(lng);
    SDL_RemovePath(sub);
    CHECK(SDL_CreateDirectory(sub));
    memset(&cards[0], 0, sizeof(cards[0])); /* slot 1: no card, as XG_CARD1 says */
    /* Slot 2: a new card at a missing a.mcd, then changed in memory only. */
    CHECK(cardSetSlot(1, a, err, sizeof(err)));
    CHECK(cards[1].present && !fileExists(a));
    cards[1].data[CARD_BLOCK] = 5;
    cards[1].dirty = 1;
    cards[1].flagNew = 0;
    cardFormatImage(buf);
    buf[CARD_BLOCK] = 9;
    CHECK(cardSaveFile(b, buf, CARD_SIZE));
    settingsSet("card2", b);
    /* 1. Busy: nothing changes, nothing is written. */
    memcpy(before, cards, sizeof(before));
    busy[0] = busy[1] = 1;
    cardImagesReload();
    busy[0] = busy[1] = 0;
    CHECK(memcmp(before, cards, sizeof(before)) == 0);
    CHECK(!fileExists(a));
    CHECK(cardLoadFile(b, buf, CARD_SIZE) && buf[CARD_BLOCK] == 9);
    /* 2 and 4. Not busy: a.mcd is written, then b.mcd replaces it, new. */
    cardImagesReload();
    CHECK(cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 5);
    CHECK(memcmp(buf, before[1].data, CARD_SIZE) == 0);
    CHECK(cards[1].present && !cards[1].dirty && cards[1].flagNew);
    CHECK(strcmp(cards[1].path, b) == 0 && cards[1].data[CARD_BLOCK] == 9);
    CHECK(cardLoadFile(b, buf, CARD_SIZE) && memcmp(buf, cards[1].data, CARD_SIZE) == 0);
    CHECK(!cards[0].present);
    /* 4 again: the same clean card reloaded is new again; its file unchanged. */
    cards[1].flagNew = 0;
    cardImagesReload();
    CHECK(cards[1].present && cards[1].flagNew && cards[1].data[CARD_BLOCK] == 9);
    CHECK(cardLoadFile(b, buf, CARD_SIZE) && memcmp(buf, cards[1].data, CARD_SIZE) == 0);
    /* 3. A .gme-sized file, then one byte over a card: slot empty, file intact. */
    CHECK(writePattern(gme, 3904, 3));
    settingsSet("card2", gme);
    cardImagesReload();
    CHECK(!cards[1].present);
    CHECK(samePattern(gme, 3904, 3));
    CHECK(writePattern(lng, CARD_SIZE + 1, 13));
    CHECK(cardSetSlot(1, b, err, sizeof(err))); /* a card in the slot again */
    CHECK(cards[1].present && !cards[1].dirty);
    settingsSet("card2", lng);
    cardImagesReload();
    CHECK(!cards[1].present);
    CHECK(samePattern(lng, CARD_SIZE + 1, 13));
    CHECK(samePattern(gme, 3904, 3));
    CHECK(cardLoadFile(b, buf, CARD_SIZE) && buf[CARD_BLOCK] == 9);
    settingsSet("card2", "none");
    CHECK(SDL_RemovePath(a) && SDL_RemovePath(b) && SDL_RemovePath(gme) && SDL_RemovePath(lng));
    CHECK(SDL_RemovePath(sub));
    return 0;
}

/* A path that just fills out (size - 1 bytes) to a file in dir: "./" repeated,
 * then the name, one byte longer when an odd byte is left. 0: no room. */
static int fullLengthPath(const char* dir, char* out, size_t size) {
    size_t n = (size_t)snprintf(out, size, "%s/", dir);
    size_t end = size - 1 - strlen("full.mcd");
    if (n > end) return 0;
    for (; n + 2 <= end; n += 2) memcpy(out + n, "./", 2);
    snprintf(out + n, size - n, "%s", n == end ? "full.mcd" : "full1.mcd");
    return 1;
}

/* A path longer than a slot holds (1023 bytes) is refused, never cut to the
 * name of another file: `full` is exactly that long, and is what each longer
 * path here would be cut to. From the menu the slot stays as it was; from the
 * settings it is left empty. `full` itself is a card like any other. */
static int longPathChecks(const char* parent) {
    static Card before;
    char full[1024], over[1100], held[1100], err[1200], small[48];
    CHECK(fullLengthPath(parent, full, sizeof(full)));
    CHECK(strlen(full) == 1023 && sizeof(cards[1].path) == 1024);
    snprintf(over, sizeof(over), "%s-long.mcd", full);
    snprintf(held, sizeof(held), "%s/held.mcd", parent);
    SDL_RemovePath(held); /* left by an earlier run */
#ifndef _WIN32 /* a path this long may not open there: only the refusals are checked */
    static uint8_t want[CARD_SIZE], buf[CARD_SIZE];
    cardFormatImage(want);
    for (int i = CARD_BLOCK; i < CARD_SIZE; i++) want[i] = (uint8_t)(i * 7 + (i >> 8) + 19);
    SDL_RemovePath(full);
    CHECK(cardSaveFile(full, want, CARD_SIZE));
#endif
    /* 1. The menu: a card in the slot (new, not on disk) stays, and its setting. */
    CHECK(cardSetSlot(1, held, err, sizeof(err)));
    before = cards[1];
    CHECK(!cardSetSlot(1, over, err, sizeof(err)));
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(strcmp(settingsGet("card2"), held) == 0);
    CHECK(!cardSetSlot(1, over, small, sizeof(small))); /* the reason fits a small buffer */
    CHECK(strstr(small, "slot 2") != NULL && strstr(small, "too long") != NULL);
    /* The default image in a folder whose name leaves no room for card2.mcd. */
    CHECK(testSetEnv("XG_CARD_DIR", full) == 0);
    CHECK(!cardSetSlot(1, "", err, sizeof(err)));
    CHECK(testSetEnv("XG_CARD_DIR", "") == 0);
    CHECK(strstr(err, "too long") != NULL);
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
#ifndef _WIN32
    CHECK(cardLoadFile(full, buf, CARD_SIZE) && memcmp(buf, want, CARD_SIZE) == 0);
    CHECK(cardSetSlot(1, full, err, sizeof(err)));
    CHECK(cards[1].present && strcmp(cards[1].path, full) == 0);
    CHECK(memcmp(cards[1].data, want, CARD_SIZE) == 0);
#endif
    /* 2. The settings: the slot, a card in it until now, is empty. */
    settingsSet("card2", over);
    cardImagesReload();
    CHECK(!cards[1].present && cards[1].path[0] == '\0');
    settingsSet("card2", "none");
#ifndef _WIN32
    CHECK(cardLoadFile(full, buf, CARD_SIZE) && memcmp(buf, want, CARD_SIZE) == 0);
    CHECK(SDL_RemovePath(full));
#endif
    CHECK(!fileExists(held));
    return 0;
}

#ifndef _WIN32 /* there a path under a regular file reads as a missing one */
/* From the menu: a file in a missing folder is a new card, not written until
 * something changes it; a folder and `closed` are refused, and the card in
 * the slot (`held`, on disk) and its setting stay. */
static int unreadableMenuChecks(const char* held, const char* closed, const char* folder) {
    static uint8_t want[CARD_SIZE];
    static Card before;
    char gone[1100], away[1200], err[1200];
    snprintf(gone, sizeof(gone), "%s/gone", folder);
    snprintf(away, sizeof(away), "%s/x.mcd", gone);
    CHECK(cardSetSlot(1, away, err, sizeof(err)));
    CHECK(cards[1].present && !cards[1].dirty && strcmp(cards[1].path, away) == 0);
    cardFormatImage(want);
    CHECK(memcmp(want, cards[1].data, CARD_SIZE) == 0);
    CHECK(cardFlush(1) && !fileExists(gone));
    CHECK(cardSetSlot(1, held, err, sizeof(err)));
    CHECK(cards[1].present && cards[1].data[CARD_BLOCK] == 21);
    before = cards[1];
    CHECK(!cardSetSlot(1, folder, err, sizeof(err)));
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(strcmp(settingsGet("card2"), held) == 0);
    CHECK(!cardSetSlot(1, closed, err, sizeof(err)));
    CHECK(strstr(err, "slot 2: cannot read") != NULL && strstr(err, closed) != NULL);
    CHECK(strstr(err, strerror(ENOTDIR)) != NULL);
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(strcmp(settingsGet("card2"), held) == 0);
    return 0;
}

/* From the settings: the slot, a card in it until now, is empty. */
static int unreadableSettingChecks(const char* held, const char* closed) {
    char err[1200];
    CHECK(cardSetSlot(1, held, err, sizeof(err)));
    CHECK(cards[1].present);
    settingsSet("card2", closed);
    cardImagesReload();
    CHECK(!cards[1].present && cards[1].path[0] == '\0');
    return 0;
}

/* An image that is there but cannot be opened is no missing file, so no new
 * card: `closed`, a path under a regular file, which no user can open, root
 * neither. Both parts run, so that one failing does not hide the other. Files
 * live in a directory made and removed here. */
static int unreadableChecks(const char* parent) {
    static uint8_t image[CARD_SIZE], buf[CARD_SIZE];
    char sub[1024], held[1100], file[1100], closed[1200];
    snprintf(sub, sizeof(sub), "%s/unreadable", parent);
    snprintf(held, sizeof(held), "%s/held.mcd", sub);
    snprintf(file, sizeof(file), "%s/file", sub);
    snprintf(closed, sizeof(closed), "%s/x.mcd", file);
    SDL_RemovePath(held); /* left by an earlier run */
    SDL_RemovePath(file);
    SDL_RemovePath(sub);
    CHECK(SDL_CreateDirectory(sub));
    CHECK(writePattern(file, 3904, 5));
    cardFormatImage(image);
    image[CARD_BLOCK] = 21;
    CHECK(cardSaveFile(held, image, CARD_SIZE));
    int failed = unreadableMenuChecks(held, closed, sub);
    failed |= unreadableSettingChecks(held, closed);
    settingsSet("card2", "none");
    CHECK(samePattern(file, 3904, 5));
    CHECK(cardLoadFile(held, buf, CARD_SIZE) && memcmp(buf, image, CARD_SIZE) == 0);
    CHECK(!failed);
    CHECK(SDL_RemovePath(held) && SDL_RemovePath(file));
    CHECK(SDL_RemovePath(sub));
    return 0;
}
#endif

/* Slot `slot`'s backup history removed: its files, then its directory. */
static int removeHistory(int slot) {
    CardBackup history[CARD_BACKUPS];
    char path[1200];
    int n = cardListBackups(slot, history, CARD_BACKUPS);
    for (int i = 0; i < n; i++) {
        snprintf(path, sizeof(path), "%s.backups/%s", cards[slot].path, history[i].name);
        SDL_RemovePath(path);
    }
    snprintf(path, sizeof(path), "%s.backups", cards[slot].path);
    return n >= 0 && SDL_RemovePath(path);
}

/* cardImageStateIo (a save state's "cardimage" part): a saving pass keeps
 * each slot's image hash and FLAG new-card bit and changes nothing; a loading
 * pass writes a pending change to its file first, then gives back the saved
 * bit for a card whose image is unchanged, and 1 (a new card) for one whose
 * image changed since, or that was not in its slot at the save. Synthetic
 * formatted images in a directory made and removed here. */
static int stateChecks(const char* parent) {
    static uint8_t buf[CARD_SIZE];
    static Card before[2];
    static XgState st;
    char sub[1024], a[1100], b[1100], c[1100];
    Card* one = &cards[0];
    Card* two = &cards[1];
    snprintf(sub, sizeof(sub), "%s/state", parent);
    snprintf(a, sizeof(a), "%s/a.mcd", sub);
    snprintf(b, sizeof(b), "%s/b.mcd", sub);
    snprintf(c, sizeof(c), "%s/c.mcd", sub);
    SDL_RemovePath(a); /* left by an earlier run */
    SDL_RemovePath(b);
    SDL_RemovePath(c);
    SDL_RemovePath(sub);
    CHECK(SDL_CreateDirectory(sub));
    memset(before, 0, sizeof(before));
    memcpy(cards, before, sizeof(before));
    /* Slot 1: a new card not on disk yet, changed in memory and not written,
     * its FLAG bit cleared by the game. Slot 2: a clean card on disk, new. */
    snprintf(one->path, sizeof(one->path), "%s", a);
    one->present = 1;
    cardFormatImage(one->data);
    one->data[CARD_BLOCK] = 1;
    one->dirty = 1;
    one->flagNew = 0;
    snprintf(two->path, sizeof(two->path), "%s", b);
    two->present = 1;
    cardFormatImage(two->data);
    two->data[CARD_BLOCK] = 2;
    CHECK(cardSaveFile(b, two->data, CARD_SIZE));
    two->flagNew = 1;
    /* 1. Saving: both slots' hash and bit; no bit, dirty flag or file changes. */
    memcpy(before, cards, sizeof(before));
    stateSave(&st);
    CHECK(memcmp(before, cards, sizeof(before)) == 0);
    CHECK(!fileExists(a));
    CHECK(cardLoadFile(b, buf, CARD_SIZE) && memcmp(buf, two->data, CARD_SIZE) == 0);
    CHECK(st.count == 2 && strcmp(st.chunks[0].tag, "hash") == 0 && st.chunks[0].n == 2 * sizeof(uint64_t));
    CHECK(strcmp(st.chunks[1].tag, "flagNew") == 0 && st.chunks[1].n == 2 * sizeof(int));
    /* 2. Loading, both images unchanged and both bits flipped since: slot 1's
     * pending change is written to a.mcd first, and the saved 0 and 1 return. */
    one->flagNew = 1;
    two->flagNew = 0;
    stateLoad(&st);
    CHECK(one->flagNew == 0 && two->flagNew == 1);
    CHECK(!one->dirty && cardLoadFile(a, buf, CARD_SIZE) && memcmp(buf, one->data, CARD_SIZE) == 0);
    CHECK(buf[CARD_BLOCK] == 1);
    CHECK(!two->dirty && cardLoadFile(b, buf, CARD_SIZE) && memcmp(buf, two->data, CARD_SIZE) == 0);
    /* 3. Loading after the images changed: the game wrote slot 1's card since
     * (bit cleared, the change pending), and slot 2 holds another image
     * (c.mcd). Slot 1's change is written; both read as new cards. */
    one->data[CARD_BLOCK] = 3;
    one->dirty = 1;
    one->flagNew = 0;
    cardFormatImage(buf);
    buf[CARD_BLOCK] = 4;
    CHECK(cardSaveFile(c, buf, CARD_SIZE));
    snprintf(two->path, sizeof(two->path), "%s", c);
    CHECK(cardLoadFile(c, two->data, CARD_SIZE));
    two->flagNew = 0;
    stateLoad(&st);
    CHECK(one->flagNew == 1 && two->flagNew == 1);
    CHECK(!one->dirty && cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 3);
    CHECK(memcmp(buf, one->data, CARD_SIZE) == 0);
    CHECK(cardLoadFile(c, buf, CARD_SIZE) && memcmp(buf, two->data, CARD_SIZE) == 0);
    /* 4. Slot 2 empty at the save and a card in it at the load: a new card.
     * Slot 1, unchanged, gets its saved 0 back. */
    one->flagNew = 0;
    memset(two, 0, sizeof(*two));
    stateSave(&st);
    snprintf(two->path, sizeof(two->path), "%s", b);
    two->present = 1;
    CHECK(cardLoadFile(b, two->data, CARD_SIZE));
    two->flagNew = 0;
    one->flagNew = 1;
    stateLoad(&st);
    CHECK(two->present && two->flagNew == 1 && one->flagNew == 0);
    CHECK(!one->dirty && !two->dirty);
    CHECK(removeHistory(0)); /* the first a.mcd, kept by the write in 3 */
    CHECK(SDL_RemovePath(a) && SDL_RemovePath(b) && SDL_RemovePath(c));
    CHECK(SDL_RemovePath(sub));
    memset(before, 0, sizeof(before));
    memcpy(cards, before, sizeof(before));
    return 0;
}

/* Both slots emptied without writing anything back, then filled from the menu. */
static int fillSlots(const char* one, const char* two) {
    char err[1200];
    memset(cards, 0, sizeof(cards));
    CHECK(cardSetSlot(0, one, err, sizeof(err)));
    CHECK(cardSetSlot(1, two, err, sizeof(err)));
    return 0;
}

/* Inserting `path` in `slot` is refused, because the other slot holds `image`
 * (the file `path` stands for), and the reason names the path asked for. The
 * slot has a change not written yet: the refusal neither writes nor drops it,
 * and leaves both cards, both settings and the image's file as they were. */
static int refusedChecks(int slot, const char* path, const char* image) {
    static uint8_t want[CARD_SIZE], buf[CARD_SIZE];
    static Card before[2];
    char err[1200], where[32], key[2][1100];
    SDL_RemovePath(cards[slot].path); /* written if an earlier part failed */
    CHECK(cards[slot].present && !fileExists(cards[slot].path));
    CHECK(cardLoadFile(image, want, CARD_SIZE));
    cards[slot].data[CARD_BLOCK] = 6;
    cards[slot].dirty = 1;
    memcpy(before, cards, sizeof(before));
    snprintf(key[0], sizeof(key[0]), "%s", settingsGet("card1"));
    snprintf(key[1], sizeof(key[1]), "%s", settingsGet("card2"));
    CHECK(!cardSetSlot(slot, path, err, sizeof(err)));
    CHECK(memcmp(before, cards, sizeof(before)) == 0);
    CHECK(strcmp(settingsGet("card1"), key[0]) == 0 && strcmp(settingsGet("card2"), key[1]) == 0);
    CHECK(cardLoadFile(image, buf, CARD_SIZE) && memcmp(buf, want, CARD_SIZE) == 0);
    CHECK(!fileExists(cards[slot].path));
    snprintf(where, sizeof(where), "already in slot %d;", 2 - slot);
    CHECK(strstr(err, where) != NULL && strstr(err, path[0] != '\0' ? path : image) != NULL);
    return 0;
}

/* What the refusal is for: slot 1's image asked for in slot 2 as well, then a
 * save in each slot, slot 1's first. Slot 1's save is still on its image. */
static int bothSavedChecks(const char* a, const char* fresh) {
    static uint8_t buf[CARD_SIZE];
    char err[1200];
    if (fillSlots(a, fresh)) return 1;
    cardSetSlot(1, a, err, sizeof(err));
    cards[0].data[CARD_BLOCK] = 7;
    cards[0].dirty = 1;
    CHECK(cardFlush(0));
    cards[1].data[2 * CARD_BLOCK] = 8;
    cards[1].dirty = 1;
    CHECK(cardFlush(1));
    CHECK(cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 7);
    CHECK(cardLoadFile(fresh, buf, CARD_SIZE) && buf[2 * CARD_BLOCK] == 8);
    CHECK(SDL_RemovePath(fresh));
    CHECK(removeHistory(0));
    return 0;
}

/* The inserts that stay allowed: an image its slot gave up, another file, and
 * the same image again in its own slot. */
static int allowedChecks(const char* a, const char* b) {
    char err[1200];
    if (fillSlots(a, "none")) return 1;
    CHECK(cardSetSlot(0, "none", err, sizeof(err)));
    CHECK(cardSetSlot(1, a, err, sizeof(err)));
    CHECK(!cards[0].present && cards[1].present && strcmp(cards[1].path, a) == 0);
    CHECK(strcmp(settingsGet("card1"), "none") == 0 && strcmp(settingsGet("card2"), a) == 0);
    CHECK(cardSetSlot(0, b, err, sizeof(err)));
    CHECK(cards[0].present && strcmp(cards[0].path, b) == 0 && strcmp(settingsGet("card1"), b) == 0);
    cards[1].flagNew = 0;
    CHECK(cardSetSlot(1, a, err, sizeof(err)));
    CHECK(cards[1].present && cards[1].flagNew && strcmp(cards[1].path, a) == 0);
    cards[0].flagNew = 0;
    CHECK(cardSetSlot(0, b, err, sizeof(err)));
    CHECK(cards[0].present && cards[0].flagNew && strcmp(cards[0].path, b) == 0);
    return 0;
}

/* The first byte of a block of slot 2's card changed, and not written yet. */
static void changeSlot2(int block, uint8_t value) {
    cards[1].data[block * CARD_BLOCK] = value;
    cards[1].dirty = 1;
    cards[1].flagNew = 0;
}

/* The image slot 2 holds, inserted there again with a change pending: the
 * change goes to the file and is in the slot too, so that the next save keeps
 * it. */
static int pendingAgainChecks(const char* a) {
    static uint8_t buf[CARD_SIZE];
    char err[1200];
    if (fillSlots("none", a)) return 1;
    changeSlot2(1, 21);
    CHECK(cardSetSlot(1, a, err, sizeof(err)));
    CHECK(cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 21);
    CHECK(memcmp(cards[1].data, buf, CARD_SIZE) == 0);
    CHECK(!cards[1].dirty && cards[1].flagNew == 1);
    changeSlot2(2, 22);
    CHECK(cardFlush(1));
    CHECK(cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 21 && buf[2 * CARD_BLOCK] == 22);
    CHECK(removeHistory(1));
    return 0;
}

/* The same with a card that is not on disk before the insert writes it. */
static int pendingNewChecks(const char* fresh) {
    static uint8_t buf[CARD_SIZE];
    char err[1200];
    SDL_RemovePath(fresh); /* written if an earlier part failed */
    if (fillSlots("none", fresh)) return 1;
    changeSlot2(1, 23);
    CHECK(!fileExists(fresh));
    CHECK(cardSetSlot(1, fresh, err, sizeof(err)));
    CHECK(cardLoadFile(fresh, buf, CARD_SIZE) && buf[CARD_BLOCK] == 23);
    CHECK(memcmp(cards[1].data, buf, CARD_SIZE) == 0);
    CHECK(!cards[1].dirty && cards[1].flagNew == 1);
    changeSlot2(2, 24);
    CHECK(cardFlush(1));
    CHECK(cardLoadFile(fresh, buf, CARD_SIZE) && buf[CARD_BLOCK] == 23 && buf[2 * CARD_BLOCK] == 24);
    CHECK(removeHistory(1));
    CHECK(SDL_RemovePath(fresh));
    return 0;
}

/* Another image, the default one or none with a change pending: the change is
 * written to the old image, and the slot has what was asked for. */
static int pendingOtherChecks(const char* a, const char* b, const char* card2) {
    static uint8_t buf[CARD_SIZE];
    const char* asked[3] = {b, "", "none"};
    const char* held[3] = {b, card2, ""};
    char err[1200];
    for (int i = 0; i < 3; i++) {
        if (fillSlots("none", a)) return 1;
        changeSlot2(1, (uint8_t)(25 + i));
        CHECK(cardSetSlot(1, asked[i], err, sizeof(err)));
        CHECK(cardLoadFile(a, buf, CARD_SIZE) && buf[CARD_BLOCK] == 25 + i);
        CHECK(strcmp(cards[1].path, held[i]) == 0 && strcmp(settingsGet("card2"), asked[i]) == 0);
        CHECK(!cards[1].dirty && cards[1].present == (i < 2));
        CHECK(i == 2 || (cardLoadFile(held[i], buf, CARD_SIZE) && memcmp(cards[1].data, buf, CARD_SIZE) == 0));
    }
    if (fillSlots("none", a)) return 1;
    CHECK(removeHistory(1));
    return 0;
}

/* The image asked for cannot be read any more once the change is written: its
 * path is the folder that write makes for a's history. The reason is given,
 * and the slot keeps its card, now written, and its setting. */
static int pendingUnreadableChecks(const char* a) {
    static uint8_t buf[CARD_SIZE];
    static Card before;
    char folder[1200], err[1200];
    snprintf(folder, sizeof(folder), "%s.backups", a);
    if (fillSlots("none", a)) return 1;
    CHECK(removeHistory(1)); /* left if an earlier part failed */
    changeSlot2(1, 28);
    before = cards[1];
    before.dirty = 0;
    CHECK(!fileExists(folder));
    CHECK(!cardSetSlot(1, folder, err, sizeof(err)));
    CHECK(strstr(err, folder) != NULL && strstr(err, "formatted") == NULL);
    CHECK(memcmp(&before, &cards[1], sizeof(before)) == 0);
    CHECK(strcmp(settingsGet("card2"), a) == 0);
    CHECK(cardLoadFile(a, buf, CARD_SIZE) && memcmp(cards[1].data, buf, CARD_SIZE) == 0);
    CHECK(removeHistory(1));
    return 0;
}

/* One image is never in both slots: each would write its own copy of the whole
 * card, and the later write would drop the other slot's saves. Every part
 * fills the slots itself and all of them run, so that one failing does not
 * hide the next. Files, the default images too, live in a directory made and
 * removed here. */
static int sameImageChecks(const char* parent) {
    static uint8_t image[CARD_SIZE];
    char sub[1024], a[1100], b[1100], fresh[1100], card1[1100], card2[1100];
    snprintf(sub, sizeof(sub), "%s/same", parent);
    snprintf(a, sizeof(a), "%s/a.mcd", sub);
    snprintf(b, sizeof(b), "%s/b.mcd", sub);
    snprintf(fresh, sizeof(fresh), "%s/fresh.mcd", sub);
    snprintf(card1, sizeof(card1), "%s/card1.mcd", sub);
    snprintf(card2, sizeof(card2), "%s/card2.mcd", sub);
    SDL_RemovePath(fresh); /* left by an earlier run */
    CHECK(SDL_CreateDirectory(sub));
    cardFormatImage(image);
    image[CARD_BLOCK] = 1;
    CHECK(cardSaveFile(a, image, CARD_SIZE) && cardSaveFile(b, image, CARD_SIZE));
    CHECK(cardSaveFile(card1, image, CARD_SIZE) && cardSaveFile(card2, image, CARD_SIZE));
    CHECK(testSetEnv("XG_CARD_DIR", sub) == 0);
    int failed = 0;
    /* 1. Slot 1 holds the image. */
    failed |= fillSlots(a, fresh) || refusedChecks(1, a, a);
    /* 2. Slot 2 holds it, and the default image of each slot in the other. */
    failed |= fillSlots(fresh, a) || refusedChecks(0, a, a);
    failed |= fillSlots(card2, fresh) || refusedChecks(1, "", card2);
    failed |= fillSlots(fresh, card1) || refusedChecks(0, "", card1);
    failed |= bothSavedChecks(a, fresh);
    /* 3. */
    failed |= allowedChecks(a, b);
    /* 4. A change is pending in the slot. */
    failed |= pendingAgainChecks(a);
    failed |= pendingNewChecks(fresh);
    failed |= pendingOtherChecks(a, b, card2);
    failed |= pendingUnreadableChecks(a);
    /* As the other parts leave them: no cards, and none in the settings. */
    memset(cards, 0, sizeof(cards));
    settingsSet("card1", "none");
    settingsSet("card2", "none");
    CHECK(testSetEnv("XG_CARD_DIR", "") == 0);
    CHECK(!failed);
    CHECK(SDL_RemovePath(a) && SDL_RemovePath(b) && SDL_RemovePath(card1) && SDL_RemovePath(card2));
    CHECK(SDL_RemovePath(sub));
    return 0;
}

/* A formatted card that differs from the other versions in one byte. */
static const uint8_t* versionImage(int version) {
    static uint8_t image[CARD_SIZE];
    cardFormatImage(image);
    image[CARD_BLOCK] = (uint8_t)version;
    return image;
}

static int holdsVersion(const char* path, int version) {
    static uint8_t buf[CARD_SIZE];
    return cardLoadFile(path, buf, CARD_SIZE) && memcmp(buf, versionImage(version), CARD_SIZE) == 0;
}

/* The path of slot 1's backup `i`, 0 the newest. 0: there is none. */
static int backupPath(int i, char* out, size_t size) {
    CardBackup history[CARD_BACKUPS];
    if (cardListBackups(0, history, CARD_BACKUPS) <= i) return 0;
    snprintf(out, size, "%s.backups/%s", cards[0].path, history[i].name);
    return 1;
}

static int backupHolds(int i, int version) {
    char path[1200];
    return backupPath(i, path, sizeof(path)) && holdsVersion(path, version);
}

/* The versions saved before the writes fail: more than the history holds. */
#define SAVED (CARD_BACKUPS + 2)

/* The next version cannot be written, as often as the history has places: the
 * image stays, and the history is the ten versions up to the image's own. */
static int blockedWriteChecks(const char* image) {
    CardBackup history[CARD_BACKUPS + 1];
    char tmp[1200];
    snprintf(tmp, sizeof(tmp), "%s.tmp", image);
    CHECK(SDL_CreateDirectory(tmp));
    int refused = 0;
    for (int i = 0; i < CARD_BACKUPS; i++) refused += !cardSaveImage(image, versionImage(SAVED + 1));
    CHECK(SDL_RemovePath(tmp));
    CHECK(refused == CARD_BACKUPS);
    CHECK(holdsVersion(image, SAVED));
    CHECK(cardListBackups(0, history, CARD_BACKUPS + 1) == CARD_BACKUPS);
    for (int i = 0; i < CARD_BACKUPS; i++) CHECK(backupHolds(i, SAVED - i));
    return 0;
}

/* The write that works again finds the image already in the history. */
static int writtenAgainChecks(const char* image) {
    CardBackup before[CARD_BACKUPS], after[CARD_BACKUPS];
    CHECK(cardListBackups(0, before, CARD_BACKUPS) == CARD_BACKUPS);
    CHECK(cardSaveImage(image, versionImage(SAVED + 1)));
    CHECK(holdsVersion(image, SAVED + 1));
    CHECK(cardListBackups(0, after, CARD_BACKUPS) == CARD_BACKUPS);
    for (int i = 0; i < CARD_BACKUPS; i++) CHECK(strcmp(before[i].name, after[i].name) == 0);
    return 0;
}

/* Later changes are kept as always: the next version, one after the newest
 * backup was damaged, and one that an older backup holds as well. */
static int laterWriteChecks(const char* image) {
    char newest[1200];
    CHECK(cardSaveImage(image, versionImage(SAVED + 2)));
    CHECK(holdsVersion(image, SAVED + 2) && backupHolds(0, SAVED + 1));
    CHECK(backupPath(0, newest, sizeof(newest)));
    FILE* f = fopen(newest, "wb");
    CHECK(f != NULL);
    CHECK(fwrite("bad", 1, 3, f) == 3);
    CHECK(fclose(f) == 0);
    CHECK(cardSaveImage(image, versionImage(SAVED + 3)));
    CHECK(holdsVersion(image, SAVED + 3) && backupHolds(0, SAVED + 2));
    CHECK(cardSaveImage(image, versionImage(SAVED + 2)));
    CHECK(cardSaveImage(image, versionImage(SAVED + 4)));
    CHECK(holdsVersion(image, SAVED + 4));
    CHECK(backupHolds(0, SAVED + 2) && backupHolds(1, SAVED + 3) && backupHolds(2, SAVED + 2));
    return 0;
}

/* Writes that fail must not fill the history with copies of the image on disk
 * and push the older versions out. Every part runs, so that one failing does
 * not hide the next. The image lives in a directory made and removed here. */
static int failedWriteChecks(const char* parent) {
    char sub[1024], image[1100], tmp[1200];
    snprintf(sub, sizeof(sub), "%s/failed", parent);
    snprintf(image, sizeof(image), "%s/card.mcd", sub);
    snprintf(tmp, sizeof(tmp), "%s.tmp", image);
    memset(cards, 0, sizeof(cards));
    snprintf(cards[0].path, sizeof(cards[0].path), "%s", image);
    cards[0].present = 1; /* for its history: the card itself is not used */
    SDL_RemovePath(tmp);  /* left by an earlier run */
    removeHistory(0);
    SDL_RemovePath(image);
    CHECK(SDL_CreateDirectory(sub));
    for (int version = 1; version <= SAVED; version++) CHECK(cardSaveImage(image, versionImage(version)));
    CHECK(holdsVersion(image, SAVED) && backupHolds(0, SAVED - 1));
    int failed = blockedWriteChecks(image);
    failed |= writtenAgainChecks(image);
    failed |= laterWriteChecks(image);
    CHECK(removeHistory(0));
    CHECK(SDL_RemovePath(image));
    CHECK(SDL_RemovePath(sub));
    memset(cards, 0, sizeof(cards));
    CHECK(!failed);
    return 0;
}

/* cardImagesInit or cardImagesReload, with what it says on stderr kept in
 * `said` as well. The file it goes through is made and removed in dir. */
static char said[4096];
static int heard(void (*act)(void), const char* dir) {
    char path[1100];
    snprintf(path, sizeof(path), "%s/said.txt", dir);
    FILE* f = fopen(path, "w+b");
    CHECK(f != NULL);
    int fd = fileno(stderr);
    fflush(stderr);
    int own = dup(fd);
    int caught = own >= 0 && dup2(fileno(f), fd) >= 0;
    act();
    fflush(stderr);
    int back = !caught || dup2(own, fd) >= 0;
    if (own >= 0) close(own);
    rewind(f);
    said[fread(said, 1, sizeof(said) - 1, f)] = '\0';
    fputs(said, stderr);
    CHECK(fclose(f) == 0 && SDL_RemovePath(path));
    CHECK(caught && back);
    return 0;
}

/* oneFileChecks' files. Each part begins with them as they are here. */
static struct {
    char dir[1024];
    char a[1100], b[1100]; /* two cards, versions 1 and 2 */
    char copy[1100];       /* another file with a's contents */
    char fresh[1100];      /* not there: a new card */
    char dotted[1100];     /* a, written another way */
} pair;

static int pairFill(const char* one, const char* two) {
    CHECK(cardSaveFile(pair.a, versionImage(1), CARD_SIZE) && cardSaveFile(pair.copy, versionImage(1), CARD_SIZE));
    CHECK(cardSaveFile(pair.b, versionImage(2), CARD_SIZE));
    CHECK(SDL_RemovePath(pair.fresh));
    return fillSlots(one, two);
}

static int pairReload(const char* one, const char* two) {
    settingsSet("card1", one);
    settingsSet("card2", two);
    return heard(cardImagesReload, pair.dir);
}

static int slotHolds(int slot, const char* path, int version) {
    const Card* c = &cards[slot];
    return c->present && !c->dirty && strcmp(c->path, path) == 0 &&
           memcmp(c->data, versionImage(version), CARD_SIZE) == 0;
}

/* Slot `slot` was left empty for the other one's image, and that was said. */
static int leftEmpty(int slot) {
    char where[32];
    snprintf(where, sizeof(where), "already in slot %d", 2 - slot);
    return !cards[slot].present && cards[slot].path[0] == '\0' && strstr(said, where) != NULL;
}

/* The settings name a in both slots, in slot 2 as `again`: slot 1 takes it,
 * slot 2 is left empty, and neither the file nor the settings change. */
static int pairSettingChecks(const char* again) {
    if (pairFill(pair.b, "none") || pairReload(pair.a, again)) return 1;
    CHECK(slotHolds(0, pair.a, 1));
    CHECK(leftEmpty(1));
    CHECK(holdsVersion(pair.a, 1));
    CHECK(strcmp(settingsGet("card1"), pair.a) == 0 && strcmp(settingsGet("card2"), again) == 0);
    return 0;
}

/* The same with the default image of one slot named in the other. Neither
 * file is there: one image that is still to be written is one image too. */
static int pairDefaultChecks(void) {
    char folder[1100], card1[1100], card2[1100];
    snprintf(folder, sizeof(folder), "%s/.", pair.dir);
    snprintf(card1, sizeof(card1), "%s/card1.mcd", pair.dir);
    snprintf(card2, sizeof(card2), "%s/card2.mcd", pair.dir);
    if (pairFill(pair.b, "none")) return 1;
    CHECK(testSetEnv("XG_CARD_DIR", folder) == 0);
    int failed = pairReload(card2, "");
    int one = cards[0].present && strcmp(cards[0].path, card2) == 0 && leftEmpty(1);
    failed |= pairReload("", card1);
    int two = cards[0].present && strcmp(cards[0].path, card1) != 0 && leftEmpty(1);
    failed |= pairReload("", ""); /* each its own: both */
    int both = cards[0].present && cards[1].present;
    CHECK(testSetEnv("XG_CARD_DIR", "") == 0);
    CHECK(!failed);
    CHECK(one);
    CHECK(two);
    CHECK(both);
    CHECK(!fileExists(card1) && !fileExists(card2));
    return 0;
}

/* An image slot 1 cannot take (here a folder) leaves slot 2 its own. */
static int pairRefusedChecks(void) {
    if (pairFill(pair.b, "none") || pairReload(pair.dir, pair.a)) return 1;
    CHECK(!cards[0].present && slotHolds(1, pair.a, 1));
    return 0;
}

/* From the menu, a card that is not on disk yet: another spelling of it is
 * refused, another name or a file that is there is not. In a folder that is
 * missing too only the text can tell. */
static int pairMissingChecks(void) {
    char again[1100], other[1100], gone[1100], beside[1100], err[1200];
    snprintf(again, sizeof(again), "%s/./fresh.mcd", pair.dir);
    snprintf(other, sizeof(other), "%s/fresh2.mcd", pair.dir);
    snprintf(gone, sizeof(gone), "%s/gone/x.mcd", pair.dir);
    snprintf(beside, sizeof(beside), "%s/gone/y.mcd", pair.dir);
    if (pairFill(pair.fresh, "none")) return 1;
    CHECK(!cardSetSlot(1, again, err, sizeof(err)));
    CHECK(strstr(err, "already in slot 1;") != NULL && !cards[1].present);
    CHECK(cardSetSlot(1, other, err, sizeof(err)));
    CHECK(cardSetSlot(1, pair.a, err, sizeof(err)));
    if (pairFill(gone, "none")) return 1;
    CHECK(!cardSetSlot(1, gone, err, sizeof(err)));
    CHECK(cardSetSlot(1, beside, err, sizeof(err)));
    CHECK(!fileExists(pair.fresh) && !fileExists(other));
    return 0;
}

/* In the folder itself: a name alone and the whole path of the same file. */
static int besideChecks(void) {
    char whole[1100], wholeFresh[1100], err[1200];
    char* here = SDL_GetCurrentDirectory(); /* ends in a separator */
    CHECK(here != NULL);
    snprintf(whole, sizeof(whole), "%sa.mcd", here);
    snprintf(wholeFresh, sizeof(wholeFresh), "%sfresh.mcd", here);
    SDL_free(here);
    if (fillSlots("a.mcd", "none")) return 1;
    CHECK(!cardSetSlot(1, whole, err, sizeof(err)));
    if (fillSlots(wholeFresh, "none")) return 1;
    CHECK(!cardSetSlot(1, "fresh.mcd", err, sizeof(err)));
    CHECK(cardSetSlot(1, "b.mcd", err, sizeof(err)));
    return 0;
}

static int pairRelativeChecks(void) {
    if (pairFill("none", "none")) return 1;
    char* before = SDL_GetCurrentDirectory();
    CHECK(before != NULL && chdir(pair.dir) == 0);
    int failed = besideChecks();
    CHECK(chdir(before) == 0);
    SDL_free(before);
    return failed;
}

#ifndef _WIN32
/* Symbolic links: one to the image, and one to its folder, by which a card
 * not on disk yet is found as well. */
static int pairLinkChecks(void) {
    char link[1100], folder[1100], through[1200], err[1200];
    snprintf(link, sizeof(link), "%s/link.mcd", pair.dir);
    snprintf(folder, sizeof(folder), "%s/here", pair.dir);
    snprintf(through, sizeof(through), "%s/fresh.mcd", folder);
    CHECK(SDL_RemovePath(link) && SDL_RemovePath(folder)); /* left by an earlier run */
    CHECK(symlink("a.mcd", link) == 0 && symlink(".", folder) == 0);
    int failed = pairFill(pair.a, pair.fresh) || refusedChecks(1, link, pair.a);
    failed |= pairFill(pair.fresh, link) || refusedChecks(0, pair.a, pair.a);
    failed |= pairSettingChecks(link);
    failed |= pairFill(pair.fresh, "none");
    int refused = !cardSetSlot(1, through, err, sizeof(err));
    memset(cards, 0, sizeof(cards));
    CHECK(SDL_RemovePath(link) && SDL_RemovePath(folder));
    CHECK(refused);
    CHECK(!failed);
    return 0;
}

/* A path as long as a slot holds, to a card not on disk yet and to the same
 * one written; another image stays allowed beside it. */
static int pairLongChecks(void) {
    char full[1024], plain[1100], err[1200];
    CHECK(fullLengthPath(pair.dir, full, sizeof(full)) && strlen(full) == 1023);
    snprintf(plain, sizeof(plain), "%s/%s", pair.dir, strrchr(full, '/') + 1);
    CHECK(SDL_RemovePath(plain)); /* left by an earlier run */
    if (pairFill(plain, "none")) return 1;
    int missing = !cardSetSlot(1, full, err, sizeof(err));
    memset(&cards[1], 0, sizeof(cards[1]));
    int written = cardSaveFile(plain, versionImage(1), CARD_SIZE);
    int there = !cardSetSlot(1, full, err, sizeof(err));
    int other = !fillSlots(pair.a, "none") && cardSetSlot(1, full, err, sizeof(err));
    memset(cards, 0, sizeof(cards));
    CHECK(SDL_RemovePath(plain));
    CHECK(written && other);
    CHECK(missing);
    CHECK(there);
    return 0;
}
#endif

/* The images of the two slots exchanged in the settings: a valid pair. With
 * `pending` each card has a change not written yet, which must be on its file
 * before the other slot reads it. */
static int pairExchangeChecks(int pending) {
    int inA = pending ? 31 : 1, inB = pending ? 32 : 2;
    if (pairFill(pair.a, pair.b)) return 1;
    cards[0].data[CARD_BLOCK] = (uint8_t)inA;
    cards[1].data[CARD_BLOCK] = (uint8_t)inB;
    cards[0].dirty = cards[1].dirty = pending;
    if (pairReload(pair.b, pair.a)) return 1;
    CHECK(holdsVersion(pair.a, inA) && holdsVersion(pair.b, inB));
    CHECK(slotHolds(0, pair.b, inB));
    CHECK(slotHolds(1, pair.a, inA));
    CHECK(cards[0].flagNew && cards[1].flagNew);
    return 0;
}

/* Two files with equal contents are two cards. */
static int pairEqualChecks(void) {
    if (pairFill(pair.a, pair.copy)) return 1;
    CHECK(slotHolds(0, pair.a, 1) && slotHolds(1, pair.copy, 1));
    if (pairReload(pair.copy, pair.a)) return 1;
    CHECK(slotHolds(0, pair.copy, 1) && slotHolds(1, pair.a, 1));
    return 0;
}

/* Slot `kept` holds a with a pending change and is left as it is: in use, or
 * (inUse 0) not written back, a folder being in the way. The other slot may
 * not have a then, whatever `kept`'s own setting names, but may have what
 * that names. Once `kept` is free both get what the settings say. */
static int pairKeptChecks(int kept, int inUse) {
    static Card before;
    char tmp[1200];
    int other = 1 - kept;
    snprintf(tmp, sizeof(tmp), "%s.tmp", pair.a);
    if (pairFill(kept == 0 ? pair.a : pair.b, kept == 0 ? pair.b : pair.a)) return 1;
    cards[kept].data[CARD_BLOCK] = 33;
    cards[kept].dirty = 1;
    before = cards[kept];
    if (inUse) {
        busy[kept] = 1;
    } else {
        CHECK(SDL_CreateDirectory(tmp));
    }
    int failed = pairReload(pair.b, pair.b);
    int allowed = slotHolds(other, pair.b, 2);
    failed |= pairReload(kept == 0 ? pair.b : pair.a, kept == 0 ? pair.a : pair.b);
    int empty = leftEmpty(other);
    int same = memcmp(&before, &cards[kept], sizeof(before)) == 0;
    int unwritten = holdsVersion(pair.a, 1);
    busy[kept] = 0;
    CHECK(SDL_RemovePath(tmp));
    CHECK(!failed);
    CHECK(allowed);
    CHECK(same && unwritten);
    CHECK(empty);
    cardImagesReload();
    CHECK(slotHolds(kept, pair.b, 2) && slotHolds(other, pair.a, 33) && holdsVersion(pair.a, 33));
    return 0;
}

/* One image is one file, however its path is written, and the settings are
 * held to it as the menu is. All parts run, so that one failing does not hide
 * the next. Files live in a directory made and removed here. */
static int oneFileChecks(const char* parent) {
    snprintf(pair.dir, sizeof(pair.dir), "%s/onefile", parent);
    snprintf(pair.a, sizeof(pair.a), "%s/a.mcd", pair.dir);
    snprintf(pair.b, sizeof(pair.b), "%s/b.mcd", pair.dir);
    snprintf(pair.copy, sizeof(pair.copy), "%s/copy.mcd", pair.dir);
    snprintf(pair.fresh, sizeof(pair.fresh), "%s/fresh.mcd", pair.dir);
    snprintf(pair.dotted, sizeof(pair.dotted), "%s/./a.mcd", pair.dir);
    CHECK(SDL_CreateDirectory(pair.dir));
    /* 1. The settings name one image twice. */
    int failed = pairSettingChecks(pair.a);
    failed |= pairSettingChecks(pair.dotted);
    failed |= pairDefaultChecks();
    failed |= pairRefusedChecks();
    /* 2. The menu, and other ways to write a path. */
    failed |= pairFill(pair.a, pair.fresh) || refusedChecks(1, pair.dotted, pair.a);
    failed |= pairFill(pair.fresh, pair.a) || refusedChecks(0, pair.dotted, pair.a);
    failed |= pairMissingChecks();
    failed |= pairRelativeChecks();
#ifndef _WIN32
    failed |= pairLinkChecks();
    failed |= pairLongChecks();
#endif
    /* 3. Pairs that are valid. */
    failed |= pairExchangeChecks(0);
    failed |= pairExchangeChecks(1);
    failed |= pairEqualChecks();
    /* 4. One slot left as it is. */
    for (int kept = 0; kept < 2; kept++) {
        failed |= pairKeptChecks(kept, 1);
        failed |= pairKeptChecks(kept, 0);
    }
    /* As the other parts leave them: no cards, and none in the settings. */
    int refilled = !pairFill(pair.a, pair.b) && removeHistory(0) && removeHistory(1);
    memset(cards, 0, sizeof(cards));
    settingsSet("card1", "none");
    settingsSet("card2", "none");
    CHECK(refilled);
    CHECK(!failed);
    CHECK(SDL_RemovePath(pair.a) && SDL_RemovePath(pair.b) && SDL_RemovePath(pair.copy));
    CHECK(SDL_RemovePath(pair.dir));
    return 0;
}

/* restoreKeepsChecks' image, in a folder of its own, and the temporary file it
 * is written through. */
static struct {
    char dir[1024], image[1100], tmp[1200];
} own;

/* Each part begins here. Three contents written in turn: the third is the card
 * in slot 1 and the image on disk, the first two are versions. */
static int restoreStart(void) {
    memset(cards, 0, sizeof(cards));
    snprintf(cards[0].path, sizeof(cards[0].path), "%s", own.image);
    cards[0].present = 1;
    SDL_RemovePath(own.tmp); /* left if an earlier part failed */
    removeHistory(0);
    SDL_RemovePath(own.image);
    for (int version = 1; version <= 3; version++) {
        memcpy(cards[0].data, versionImage(version), CARD_SIZE);
        cards[0].dirty = 1;
        CHECK(cardFlush(0));
    }
    CHECK(slotHolds(0, own.image, 3) && holdsVersion(own.image, 3));
    CHECK(backupHolds(0, 2) && backupHolds(1, 1));
    return 0;
}

static int historyCount(void) {
    CardBackup history[CARD_BACKUPS];
    return cardListBackups(0, history, CARD_BACKUPS);
}

/* How many of slot 1's backups hold `version`. */
static int copiesOf(int version) {
    int copies = 0;
    for (int i = 0; i < CARD_BACKUPS; i++) copies += backupHolds(i, version);
    return copies;
}

/* What cardRestoreBackup returns for `version`. -1: no backup holds it. */
static int restoreVersion(int version) {
    char path[1200], err[1200];
    for (int i = 0; i < CARD_BACKUPS; i++) {
        if (backupHolds(i, version) && backupPath(i, path, sizeof(path))) {
            return cardRestoreBackup(0, strrchr(path, '/') + 1, err, sizeof(err));
        }
    }
    return -1;
}

static int firstRestored(void) {
    return slotHolds(0, own.image, 1) && cards[0].flagNew && holdsVersion(own.image, 1);
}

/* The first content restored `times` times while a folder is in the way of the
 * write: refused each time, the card in the slot left as it was. */
static int blockedRestores(int times) {
    static Card before;
    int refused = 0;
    before = cards[0];
    CHECK(SDL_CreateDirectory(own.tmp));
    for (int i = 0; i < times; i++) refused += restoreVersion(1) == 0;
    CHECK(SDL_RemovePath(own.tmp));
    CHECK(refused == times);
    CHECK(memcmp(&before, &cards[0], sizeof(before)) == 0);
    return 0;
}

/* The image as the card left it: a restore adds one version, the card's. */
static int restoreUnchangedChecks(void) {
    if (restoreStart()) return 1;
    CHECK(restoreVersion(1) == 1);
    CHECK(firstRestored());
    CHECK(historyCount() == 3 && backupHolds(0, 3));
    if (restoreStart() || blockedRestores(1)) return 1;
    CHECK(holdsVersion(own.image, 3));
    CHECK(historyCount() == 3 && backupHolds(0, 3));
    return 0;
}

/* The image removed meanwhile: only the slot still has the third content. */
static int restoreRemovedChecks(void) {
    if (restoreStart()) return 1;
    CHECK(SDL_RemovePath(own.image));
    CHECK(restoreVersion(1) == 1);
    CHECK(firstRestored());
    CHECK(copiesOf(3) == 1 && historyCount() == 3);
    return 0;
}

/* The same refused twice: one copy of the card, and no more once it works. */
static int restoreRemovedAgainChecks(void) {
    if (restoreStart()) return 1;
    CHECK(SDL_RemovePath(own.image));
    if (blockedRestores(2)) return 1;
    CHECK(!fileExists(own.image));
    CHECK(copiesOf(3) == 1 && historyCount() == 3);
    CHECK(restoreVersion(1) == 1);
    CHECK(firstRestored());
    CHECK(copiesOf(3) == 1 && historyCount() == 3);
    return 0;
}

/* The image replaced by another card meanwhile: the slot's and that one. */
static int restoreReplacedChecks(void) {
    if (restoreStart()) return 1;
    CHECK(cardSaveFile(own.image, versionImage(4), CARD_SIZE));
    CHECK(restoreVersion(1) == 1);
    CHECK(firstRestored());
    CHECK(copiesOf(4) == 1);
    CHECK(copiesOf(3) == 1 && historyCount() == 4);
    return 0;
}

/* The same refused as often as the history has places: one copy of each, and
 * the older versions are still there. */
static int restoreReplacedAgainChecks(void) {
    if (restoreStart()) return 1;
    CHECK(cardSaveFile(own.image, versionImage(4), CARD_SIZE));
    if (blockedRestores(CARD_BACKUPS)) return 1;
    CHECK(holdsVersion(own.image, 4));
    CHECK(historyCount() == 4);
    for (int version = 1; version <= 4; version++) CHECK(copiesOf(version) == 1);
    CHECK(restoreVersion(1) == 1);
    CHECK(firstRestored());
    CHECK(historyCount() == 4 && copiesOf(3) == 1 && copiesOf(4) == 1);
    return 0;
}

/* Replaced by a file that is no card: refused, and the file is not touched. */
static int restoreNoCardChecks(void) {
    if (restoreStart()) return 1;
    CHECK(writePattern(own.image, 3904, 7));
    CHECK(restoreVersion(1) == 0 && restoreVersion(1) == 0);
    CHECK(slotHolds(0, own.image, 3) && samePattern(own.image, 3904, 7));
    CHECK(copiesOf(3) <= 1);
    return 0;
}

/* The card cannot be kept (no name is left after the newest backup's): the
 * restore is refused, the card stays and no image is written. */
static int restoreUnkeptChecks(void) {
    const char* last = "18446744073709551615.mcd";
    char path[1200], err[1200];
    if (restoreStart()) return 1;
    snprintf(path, sizeof(path), "%s.backups/%s", own.image, last);
    CHECK(cardSaveFile(path, versionImage(1), CARD_SIZE));
    CHECK(SDL_RemovePath(own.image));
    CHECK(!cardRestoreBackup(0, last, err, sizeof(err)));
    CHECK(strstr(err, "current card kept") != NULL);
    CHECK(slotHolds(0, own.image, 3) && !fileExists(own.image));
    return 0;
}

/* A restore keeps the card in the slot too when its image was removed or
 * replaced while it was in there. All parts run, so that one failing does not
 * hide the next. The image lives in a directory made and removed here. */
static int restoreKeepsChecks(const char* parent) {
    snprintf(own.dir, sizeof(own.dir), "%s/restore", parent);
    snprintf(own.image, sizeof(own.image), "%s/card.mcd", own.dir);
    snprintf(own.tmp, sizeof(own.tmp), "%s.tmp", own.image);
    CHECK(SDL_CreateDirectory(own.dir));
    int failed = restoreUnchangedChecks();
    failed |= restoreRemovedChecks();
    failed |= restoreRemovedAgainChecks();
    failed |= restoreReplacedChecks();
    failed |= restoreReplacedAgainChecks();
    failed |= restoreNoCardChecks();
    failed |= restoreUnkeptChecks();
    CHECK(removeHistory(0));
    CHECK(SDL_RemovePath(own.image));
    CHECK(SDL_RemovePath(own.dir));
    memset(cards, 0, sizeof(cards));
    CHECK(!failed);
    return 0;
}

/* The start, a run of its own (cardImagesInit works once per process): the
 * settings name one image for both slots, each in its own way. As in
 * pairSettingChecks. The file lives in a directory made and removed here. */
static int startChecks(const char* parent) {
    snprintf(pair.dir, sizeof(pair.dir), "%s/start", parent);
    snprintf(pair.a, sizeof(pair.a), "%s/a.mcd", pair.dir);
    snprintf(pair.dotted, sizeof(pair.dotted), "%s/./a.mcd", pair.dir);
    CHECK(SDL_CreateDirectory(pair.dir));
    CHECK(cardSaveFile(pair.a, versionImage(1), CARD_SIZE));
    CHECK(testSetEnv("XG_CARD1", pair.a) == 0 && testSetEnv("XG_CARD2", pair.dotted) == 0);
    CHECK(heard(cardImagesInit, pair.dir) == 0);
    CHECK(slotHolds(0, pair.a, 1));
    CHECK(leftEmpty(1));
    CHECK(holdsVersion(pair.a, 1));
    CHECK(strcmp(settingsGet("card1"), pair.a) == 0 && strcmp(settingsGet("card2"), pair.dotted) == 0);
    memset(cards, 0, sizeof(cards));
    CHECK(SDL_RemovePath(pair.a) && SDL_RemovePath(pair.dir));
    printf("card history start: %d checks passed\n", checks);
    return 0;
}

/* Neither a new card nor one already in the working directory is a default
 * without a save folder. Even a pending write must leave that directory alone. */
static int noDefaultChecks(void (*load)(void), int existing) {
    CHECK(heard(load, ".") == 0);
    if (existing) CHECK(cards[0].data[CARD_BLOCK] != 1);
    for (int slot = 0; slot < 2; slot++) {
        cards[slot].data[CARD_BLOCK] = 9;
        cards[slot].dirty = 1;
        CHECK(cardFlush(slot));
    }
    if (existing) CHECK(holdsVersion("card1.mcd", 1));
    else CHECK(!fileExists("card1.mcd"));
    CHECK(!fileExists("card2.mcd"));
    CHECK(!fileExists("card1.mcd.tmp") && !fileExists("card2.mcd.tmp"));
    CHECK(!fileExists("card1.mcd.backups") && !fileExists("card2.mcd.backups"));
    CHECK(userFolder() == NULL);
    const char* why = SDL_GetError();
    CHECK(strstr(why, "XG_DATA_DIR") != NULL);
    for (int slot = 0; slot < 2; slot++) {
        char message[1200];
        CHECK(!cards[slot].present && cards[slot].path[0] == '\0');
        snprintf(message, sizeof(message), "slot %d: no save folder (%s); slot left empty", slot + 1, why);
        CHECK(strstr(said, message) != NULL);
    }
    return 0;
}

/* The folder choice and cardImagesInit each happen once, so this has its own run.
 * A relative image and a relative XG_CARD_DIR are still the player's choice. */
static int noFolderChecks(const char* parent) {
    static Card before;
    char dir[1024], err[1200], small[48];
    CHECK(snprintf(dir, sizeof(dir), "%s/no-folder", parent) < (int)sizeof(dir));
    char* cwd = SDL_GetCurrentDirectory();
    CHECK(cwd != NULL && SDL_CreateDirectory(dir) && chdir(dir) == 0);
    CHECK(writePattern("a-file", 1, 7));
    CHECK(testSetEnv("XG_DATA_DIR", "a-file/below") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_SETTINGS") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_CARD1") == 0 && SDL_unsetenv_unsafe("XG_CARD2") == 0);
#ifdef _WIN32
    CHECK(testSetEnv("XG_CARD_DIR", "") == 0); /* clear the executable's CRT copy too */
#endif
    CHECK(SDL_unsetenv_unsafe("XG_CARD_DIR") == 0);
    if (noDefaultChecks(cardImagesInit, 0)) return 1;

    /* A refused menu change leaves even a pending write and the setting alone. */
    CHECK(cardSaveFile("card1.mcd", versionImage(1), CARD_SIZE));
    CHECK(cardSetSlot(0, "chosen.mcd", err, sizeof(err)));
    CHECK(slotHolds(0, "chosen.mcd", 0));
    cards[0].data[CARD_BLOCK] = 2;
    cards[0].dirty = 1;
    before = cards[0];
    CHECK(!cardSetSlot(0, "", err, sizeof(err)));
    CHECK(strstr(err, "slot 1") != NULL && strstr(err, "XG_DATA_DIR a-file/below") != NULL);
    CHECK(!cardSetSlot(0, "", small, sizeof(small)));
    CHECK(strstr(small, "slot 1") != NULL && strstr(small, "XG_DATA_DIR") != NULL);
    CHECK(memcmp(&before, &cards[0], sizeof(before)) == 0 && !fileExists("chosen.mcd"));
    CHECK(strcmp(settingsGet("card1"), "chosen.mcd") == 0);
    settingsSet("card1", "");
    if (noDefaultChecks(cardImagesReload, 1)) return 1;
    CHECK(holdsVersion("chosen.mcd", 2));

    CHECK(SDL_CreateDirectory("cards"));
    CHECK(cardSaveFile("cards/card1.mcd", versionImage(3), CARD_SIZE));
    CHECK(testSetEnv("XG_CARD_DIR", "cards") == 0);
    CHECK(cardSetSlot(0, "", err, sizeof(err)));
    CHECK(slotHolds(0, "cards/card1.mcd", 3));
    cards[0].data[CARD_BLOCK] = 4;
    cards[0].dirty = 1;
    CHECK(cardFlush(0));
    CHECK(holdsVersion("cards/card1.mcd", 4) && backupHolds(0, 3));
    CHECK(holdsVersion("card1.mcd", 1) && !fileExists("card2.mcd"));
    CHECK(removeHistory(0) && SDL_RemovePath("cards/card1.mcd") && SDL_RemovePath("cards"));
    CHECK(SDL_RemovePath("chosen.mcd") && SDL_RemovePath("card1.mcd") && SDL_RemovePath("a-file"));
    memset(cards, 0, sizeof(cards));
    CHECK(chdir(cwd) == 0 && SDL_RemovePath(dir));
    SDL_free(cwd);
    printf("card history without a save folder: %d checks passed\n", checks);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) return 2;
    if (argc == 3 && strcmp(argv[2], "no-folder") == 0) return noFolderChecks(argv[1]);
    if (argc == 2) {
        const char* args[] = {argv[0], argv[1], "no-folder", NULL};
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != NULL);
        int code = -1;
        bool exited = SDL_WaitProcess(child, true, &code);
        SDL_DestroyProcess(child);
        CHECK(exited && code == 0);
    }
    testSetEnv("XG_SETTINGS", "none");
    if (argc == 3 && strcmp(argv[2], "start") == 0) return startChecks(argv[1]);
    testSetEnv("XG_CARD1", "none");
    /* The restart begins with a path no slot can hold: an empty slot too, and
     * no cut path left in it. */
    char over[1100];
    memset(over, 'x', sizeof(over) - 1);
    over[sizeof(over) - 1] = '\0';
    testSetEnv("XG_CARD2", argc == 3 ? over : "none");
    cardImagesInit();
    testSetEnv("XG_CARD2", "none");
    CHECK(!cards[1].present && cards[1].path[0] == '\0');
    CHECK(SDL_CreateDirectory(argv[1]));
    Card* c = &cards[0];
    snprintf(c->path, sizeof(c->path), "%s/card.mcd", argv[1]);
    c->present = 1;
    CardBackup history[CARD_BACKUPS];
    if (argc == 3) {
        CHECK(cardLoadFile(c->path, c->data, CARD_SIZE));
        CHECK(c->data[CARD_BLOCK] == 99);
        CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
        if (slotChecks(argv[1])) return 1;
        if (reloadChecks(argv[1])) return 1;
        if (longPathChecks(argv[1])) return 1;
#ifndef _WIN32
        if (unreadableChecks(argv[1])) return 1;
#endif
        if (stateChecks(argv[1])) return 1;
        if (sameImageChecks(argv[1])) return 1;
        if (failedWriteChecks(argv[1])) return 1;
        if (oneFileChecks(argv[1])) return 1;
        if (restoreKeepsChecks(argv[1])) return 1;
        printf("card history restart: %d checks passed\n", checks);
        return 0;
    }
    cardFormatImage(c->data);
    CHECK(cardSaveImage(c->path, c->data));
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == 0);
    for (int version = 1; version <= CARD_BACKUPS + 3; version++) {
        c->data[CARD_BLOCK] = (uint8_t)version;
        c->dirty = 1;
        CHECK(cardFlush(0));
        CHECK(!c->dirty);
    }
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
    char dir[1100];
    snprintf(dir, sizeof(dir), "%s.backups", c->path);
    int files = 0;
    CHECK(SDL_EnumerateDirectory(dir, countImages, &files) && files == CARD_BACKUPS);
    char newest[32];
    snprintf(newest, sizeof(newest), "%s", history[0].name);
    CHECK(cardSaveImage(c->path, c->data));
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
    CHECK(strcmp(history[0].name, newest) == 0); /* unchanged writes don't rotate */
    char err[1200];
    busy[0] = busy[1] = 1;
    CHECK(!cardRestoreBackup(0, newest, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == CARD_BACKUPS + 3);
    busy[0] = busy[1] = 0;
    CHECK(!cardRestoreBackup(0, "../card.mcd", err, sizeof(err)));
    CHECK(cardRestoreBackup(0, newest, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == CARD_BACKUPS + 2 && c->flagNew && !c->dirty);
    static uint8_t disk[CARD_SIZE];
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
    /* Restore's first backup contains the state we just replaced. */
    CHECK(cardRestoreBackup(0, history[0].name, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == CARD_BACKUPS + 3);
    c->dirty = 1;
    c->data[CARD_BLOCK] = 99;
    CHECK(cardRestoreBackup(0, newest, err, sizeof(err))); /* pending memory also preserved */
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
    CHECK(cardRestoreBackup(0, history[0].name, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == 99);
    /* History is discovered from disk, independent of slot or process state. */
    cards[1] = *c;
    CHECK(cardListBackups(1, history, CARD_BACKUPS) == CARD_BACKUPS);
    CHECK(cardListBackups(-1, history, CARD_BACKUPS) == 0);
    char bad[1200];
    snprintf(bad, sizeof(bad), "%s.backups/%s", c->path, history[0].name);
    FILE* f = fopen(bad, "wb");
    CHECK(f != NULL);
    CHECK(fwrite("bad", 1, 3, f) == 3);
    CHECK(fclose(f) == 0);
    CHECK(!cardRestoreBackup(0, history[0].name, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == 99);
    memcpy(disk, c->data, CARD_SIZE);
    disk[CARD_FRAME + 40] ^= 1; /* valid header, corrupt directory checksum */
    CHECK(cardSaveFile(bad, disk, CARD_SIZE));
    CHECK(!cardRestoreBackup(0, history[0].name, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == 99);
    /* A blocked output must keep both live memory and the existing image. */
    snprintf(bad, sizeof(bad), "%s.tmp", c->path);
    CHECK(SDL_CreateDirectory(bad));
    CHECK(cardListBackups(0, history, CARD_BACKUPS) == CARD_BACKUPS);
    CHECK(!cardRestoreBackup(0, history[2].name, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == 99);
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE) && disk[CARD_BLOCK] == 99);
    CHECK(SDL_RemovePath(bad));
    /* An inaccessible history location must not destroy the prior card. */
    char other[1024];
    snprintf(other, sizeof(other), "%s/blocked.mcd", argv[1]);
    CHECK(cardSaveImage(other, disk));
    snprintf(bad, sizeof(bad), "%s.backups", other);
    f = fopen(bad, "wb");
    CHECK(f != NULL && fclose(f) == 0);
    disk[CARD_BLOCK] = 100;
    CHECK(!cardSaveImage(other, disk));
    CHECK(cardLoadFile(other, disk, CARD_SIZE) && disk[CARD_BLOCK] == 99);
    if (slotChecks(argv[1])) return 1;
    if (reloadChecks(argv[1])) return 1;
    if (longPathChecks(argv[1])) return 1;
#ifndef _WIN32
    if (unreadableChecks(argv[1])) return 1;
#endif
    if (stateChecks(argv[1])) return 1;
    if (sameImageChecks(argv[1])) return 1;
    if (failedWriteChecks(argv[1])) return 1;
    if (oneFileChecks(argv[1])) return 1;
    if (restoreKeepsChecks(argv[1])) return 1;
    printf("card history:%d checks passed\n", checks);
    return 0;
}
