/* Disposable-card integration checks. Pass a fresh output directory. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "card/card.h"
#include "system/savestate.h"
#include "system/settings.h"
#include "test/env.h"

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

static int busy;
int cardBusy(int slot) { return busy; }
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
    busy = 1;
    cardImagesReload();
    busy = 0;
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

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) return 2;
    testSetEnv("XG_SETTINGS", "none");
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
        if (stateChecks(argv[1])) return 1;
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
    busy = 1;
    CHECK(!cardRestoreBackup(0, newest, err, sizeof(err)));
    CHECK(c->data[CARD_BLOCK] == CARD_BACKUPS + 3);
    busy = 0;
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
    if (stateChecks(argv[1])) return 1;
    printf("card history:%d checks passed\n", checks);
    return 0;
}
