/* Exercise synchronous BIOS card operations and their on-disk results. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "card/card.h"
#include "system/system.h"
#include "test/env.h"

void hwSafePoint(void) {}
int slowdownBiosMissed(void) { return 0; }
void hwYield(void) { exit(3); }
double hwNow(void) { return 0; }
double hwVSyncPeriod(void) { return 1.0 / 60; }
uint32_t hwVSyncCount(void) { return 0; }
void hwScheduleAt(double at, HwEvent fn, void* arg) { fn(arg); }
void hwEventHandler(HwEvent fn) { (void)fn; } /* (bu.c's HW_EVENT_HANDLER) */
void DeliverEvent(uint32_t ev, int32_t spec) {}
void InitCARD(s32 padEnable);
s32 func_80040534(char* path, s32 mode);
s32 func_80040544(s32 fd, void* buf, s32 n);
s32 func_80040554(s32 fd, void* buf, s32 n);
s32 func_80040564(s32 fd);
s32 func_80040574(char* path);
void* func_80040584(char* path, void* dir);
void* func_80040594(void* dir);
s32 func_800405A4(char* oldPath, char* newPath);
s32 func_800405B4(char* path);

static int checks, failures;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

/* A game save against the card's backup history, on slot 2 with images of its
 * own. The game writes a one-block save in 32 pieces of 0x100 bytes. */
enum { PIECES = 32, PIECE = 0x100 };

/* Piece i of save `save` (0 to 5): no two pieces of any saves are alike, and none is blank. */
static void savePiece(int save, int i, uint8_t* out) {
    memset(out, 1 + save * PIECES + i, PIECE);
}

static int holdsSave(const uint8_t* image, int save) {
    uint8_t piece[PIECE];
    int block = cardFindFile(image, "SAVE");
    for (int i = 0; block > 0 && i < PIECES; i++) {
        savePiece(save, i, piece);
        if (memcmp(image + block * CARD_BLOCK + i * PIECE, piece, PIECE) != 0) return 0;
    }
    return block > 0;
}

/* A new card in slot 2, without a history: blank, or with save 0 on it. */
static int insertCard(const char* dir, const char* file, int saved) {
    Card* c = &cards[1];
    memset(c, 0, sizeof(*c));
    snprintf(c->path, sizeof(c->path), "%s/%s", dir, file);
    c->present = 1;
    cardFormatImage(c->data);
    if (saved) {
        int block = cardCreateFile(c->data, "SAVE", 1, NULL);
        for (int i = 0; i < PIECES; i++) savePiece(0, i, c->data + block * CARD_BLOCK + i * PIECE);
    }
    return cardSaveImage(c->path, c->data);
}

/* The game's calls for a save (src/menu/m_801C8D78.c), over SAVE if it is on
 * the card. With fewer than all pieces it stops there, before the rename; the
 * file is closed then too, as no file is open after a restart. */
static int gameSave(int save, int pieces) {
    uint8_t piece[PIECE];
    int ok = cardFindFile(cards[1].data, "SAVE") == 0 || func_800405B4("bu10:SAVE");
    func_800405B4("bu10:__tmp_file"); /* one left behind, if any */
    int fd = func_80040534("bu10:__tmp_file", 0x10200);
    ok = ok && fd >= 2 && func_80040564(fd) == fd;
    fd = func_80040534("bu10:__tmp_file", 2);
    for (int i = 0; ok && i < pieces; i++) {
        savePiece(save, i, piece);
        ok = func_80040554(fd, piece, PIECE) == PIECE;
    }
    ok = func_80040564(fd) == fd && ok;
    return ok && (pieces < PIECES || func_800405A4("bu10:__tmp_file", "bu10:SAVE"));
}

static int loadVersion(const char* name, uint8_t* out) {
    char path[1200];
    snprintf(path, sizeof(path), "%s.backups/%s", cards[1].path, name);
    return cardLoadFile(path, out, CARD_SIZE);
}

/* The newest version holding save `save` (0: the latest), or -1; *count: how many versions there are. */
static int versionWithSave(int save, int* count) {
    static uint8_t version[CARD_SIZE];
    CardBackup history[CARD_BACKUPS];
    *count = cardListBackups(1, history, CARD_BACKUPS);
    for (int i = 0; i < *count; i++) {
        if (loadVersion(history[i].name, version) && holdsSave(version, save)) return i;
    }
    return -1;
}

static int versionIs(int i, const uint8_t* image) {
    static uint8_t version[CARD_SIZE];
    CardBackup history[CARD_BACKUPS];
    return cardListBackups(1, history, CARD_BACKUPS) > i && loadVersion(history[i].name, version) &&
           memcmp(version, image, CARD_SIZE) == 0;
}

static int restoreVersion(int i) {
    CardBackup history[CARD_BACKUPS];
    char err[1200];
    return cardListBackups(1, history, CARD_BACKUPS) > i && cardRestoreBackup(1, history[i].name, err, sizeof(err));
}

static int saveHistory(const char* dir) {
    static uint8_t disk[CARD_SIZE], unfinished[CARD_SIZE], pending[CARD_SIZE];
    Card* c = &cards[1];
    int count, at;

    /* A new save adds one version. */
    CHECK(insertCard(dir, "new.mcd", 0));
    CHECK(gameSave(0, PIECES) && cardLoadFile(c->path, disk, CARD_SIZE) && holdsSave(disk, 0));
    versionWithSave(0, &count);
    EXPECTF(count == 1, "a new save: %d versions", count);

    /* A save over a save adds two, one of them with the old save. */
    CHECK(insertCard(dir, "over.mcd", 1));
    CHECK(gameSave(1, PIECES) && cardLoadFile(c->path, disk, CARD_SIZE) && holdsSave(disk, 1));
    at = versionWithSave(0, &count);
    EXPECTF(count == 2 && at >= 0, "a save over a save: %d versions, the old save in version %d", count, at);

    /* Four more saves leave the first one in the history. */
    for (int save = 2; save <= 5; save++) CHECK(gameSave(save, PIECES));
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE) && holdsSave(disk, 5));
    at = versionWithSave(0, &count);
    EXPECTF(at >= 0, "five saves over the first: %d versions, the first save in version %d", count, at);

    /* A save that stops part of the way, by a quit or a crash. */
    CHECK(insertCard(dir, "stopped.mcd", 1));
    CHECK(gameSave(1, 20) && cardFlush(1) && cardLoadFile(c->path, unfinished, CARD_SIZE));
    CHECK(cardFindFile(unfinished, "__tmp_file") > 0 && cardFindFile(unfinished, "SAVE") == 0);
    at = versionWithSave(0, &count);
    EXPECTF(at >= 0, "a save stopped after 20 writes: %d versions, the old save in version %d", count, at);

    /* Restore brings the old save back and keeps the unfinished image it replaces. */
    CHECK(at >= 0 && restoreVersion(at));
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE) && holdsSave(disk, 0) && memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(versionIs(0, unfinished));

    /* So does an import from the menu ... */
    CHECK(restoreVersion(0) && memcmp(c->data, unfinished, CARD_SIZE) == 0 && versionIs(0, disk));
    CHECK(cardCreateFile(c->data, "IMPORT", 1, NULL) > 0 && cardChangedByMenu(1) && versionIs(0, unfinished));
    /* ... the command line, which writes through cardSaveImage ... */
    CHECK(restoreVersion(0) && !versionIs(0, unfinished));
    CHECK(cardSaveImage(c->path, disk) && versionIs(0, unfinished));
    /* ... and a Restore while a change waits to be written: both are kept. */
    CHECK(restoreVersion(0) && versionIs(0, disk));
    CHECK(cardCreateFile(c->data, "PENDING", 1, NULL) > 0);
    c->dirty = 1;
    memcpy(pending, c->data, CARD_SIZE);
    CHECK(restoreVersion(0) && holdsSave(c->data, 0) && versionIs(0, pending) && versionIs(1, unfinished));
    return failures != 0;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_CARD1", "none");
    testSetEnv("XG_CARD2", "none");
    InitCARD(0); /* accesses complete synchronously without StartCARD */
    Card* c = &cards[0];
    snprintf(c->path, sizeof(c->path), "%s/bios.mcd", argv[1]);
    c->present = 1;
    cardFormatImage(c->data);
    int changed[CARD_BLOCKS];
    CHECK(cardCreateFile(c->data, "TEST", 1, changed) != 0);
    CHECK(cardSaveImage(c->path, c->data));
    static uint8_t original[CARD_SIZE], disk[CARD_SIZE];
    memcpy(original, c->data, CARD_SIZE);
    char history[1100];
    snprintf(history, sizeof(history), "%s.backups", c->path);
    FILE* f = fopen(history, "wb");
    CHECK(f != NULL && fclose(f) == 0); /* directory creation will fail */
    uint8_t data[CARD_FRAME];
    memset(data, 42, sizeof(data));
    int fd = func_80040534("bu00:TEST", 0);
    CHECK(fd >= 2);
    CHECK(func_80040554(fd, data, sizeof(data)) == -1);
    CHECK(c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, original, CARD_SIZE) == 0);
    CHECK(func_80040564(fd) == fd);
    memcpy(c->data, original, CARD_SIZE); c->dirty = 0;
    CHECK(func_80040534("bu00:NEW", 0x10200) == -1);
    CHECK(c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, original, CARD_SIZE) == 0);
    memcpy(c->data, original, CARD_SIZE); c->dirty = 0;
    CHECK(!func_800405A4("bu00:TEST", "bu00:RENAMED"));
    CHECK(c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, original, CARD_SIZE) == 0);
    memcpy(c->data, original, CARD_SIZE); c->dirty = 0;
    CHECK(!func_800405B4("bu00:TEST"));
    CHECK(c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, original, CARD_SIZE) == 0);
    memcpy(c->data, original, CARD_SIZE); c->dirty = 0;
    CHECK(!func_80040574("bu00:"));
    CHECK(c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, original, CARD_SIZE) == 0);
    CHECK(SDL_RemovePath(history));
    memcpy(c->data, original, CARD_SIZE); c->dirty = 0;
    fd = func_80040534("bu00:TEST", 0);
    CHECK(fd >= 2 && func_80040554(fd, data, sizeof(data)) == sizeof(data));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && disk[CARD_BLOCK] == 42);
    CHECK(func_80040564(fd) == fd);

    const int createOneBlock = 0x10200;
    fd = func_80040534("bu00:TENT", createOneBlock);
    CHECK(fd >= 2);
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, c->data, CARD_SIZE) == 0);
    int tentBlock = cardFindFile(disk, "TENT");
    CHECK(tentBlock > 0 && cardFindFile(disk, "TEST") > 0);

    memset(data, 0xA5, sizeof(data));
    CHECK(func_80040554(fd, data, sizeof(data)) == sizeof(data));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(memcmp(disk + tentBlock * CARD_BLOCK, data, sizeof(data)) == 0);
    CHECK(func_80040564(fd) == fd);

    fd = func_80040534("bu00:TENT", 0);
    CHECK(fd >= 2);
    uint8_t readback[CARD_BLOCK + CARD_FRAME];
    CHECK(func_80040544(fd, readback, CARD_FRAME - 1) == -1);
    CHECK(func_80040544(fd, readback, 0) == -1);
    CHECK(func_80040544(fd, readback, sizeof(readback)) == -1);
    CHECK(func_80040544(fd, readback, CARD_FRAME) == CARD_FRAME);
    CHECK(memcmp(readback, data, sizeof(data)) == 0);
    CHECK(func_80040544(fd, readback, CARD_BLOCK - CARD_FRAME) == CARD_BLOCK - CARD_FRAME);
    CHECK(func_80040544(fd, readback, CARD_FRAME) == -1);
    CHECK(func_80040564(fd) == fd);

    char dir[0x24] = {0};
    CHECK(func_80040584("bu00:", dir) == dir && strcmp(dir, "TEST") == 0);
    CHECK(func_80040594(dir) == dir && strcmp(dir, "TENT") == 0);
    CHECK(func_80040594(dir) == NULL);
    CHECK(func_80040584("bu00:TE?T", dir) == dir && strcmp(dir, "TEST") == 0);
    CHECK(func_80040594(dir) == dir && strcmp(dir, "TENT") == 0);
    CHECK(func_80040594(dir) == NULL);
    CHECK(func_80040584("bu00:?EST", dir) == dir && strcmp(dir, "TEST") == 0);
    CHECK(func_80040594(dir) == NULL);
    CHECK(func_80040584("bu00:T*", dir) == dir && strcmp(dir, "TEST") == 0);
    CHECK(func_80040594(dir) == dir && strcmp(dir, "TENT") == 0);
    CHECK(func_80040594(dir) == NULL);
    CHECK(func_80040584("bu00:TEN*", dir) == dir && strcmp(dir, "TENT") == 0);
    CHECK(func_80040594(dir) == NULL);

    memcpy(original, disk, CARD_SIZE);
    CHECK(func_80040534("bu00:TENT", createOneBlock) == -1);
    CHECK(func_80040534("bu00:BAD?", createOneBlock) == -1);
    CHECK(func_80040534("bu00:BAD*", createOneBlock) == -1);
    CHECK(!func_800405A4("bu00:TENT", "bu00:TEST"));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, original, CARD_SIZE) == 0 && memcmp(c->data, original, CARD_SIZE) == 0);

    CHECK(func_800405A4("bu00:TENT", "bu00:SAVED"));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(cardFindFile(disk, "TENT") == 0 && cardFindFile(disk, "SAVED") == tentBlock);
    CHECK(memcmp(disk + CARD_BLOCK, original + CARD_BLOCK, CARD_SIZE - CARD_BLOCK) == 0);

    CHECK(func_800405B4("bu00:SAVED"));
    CHECK(func_80040534("bu00:SAVED", 0) == -1);
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(cardFindFile(disk, "SAVED") == 0 && cardFindFile(disk, "TEST") > 0);
    CHECK(memcmp(disk + CARD_BLOCK, original + CARD_BLOCK, CARD_SIZE - CARD_BLOCK) == 0);

    /* Format writes only the header, directory and broken-sector list. */
    const size_t formatBytes = 36 * CARD_FRAME;
    c->data[formatBytes - 1] ^= 0xFF;
    c->data[formatBytes] = 0x5A;
    CHECK(cardSaveImage(c->path, c->data));
    cardFormatImage(original);
    memcpy(original + formatBytes, c->data + formatBytes, CARD_SIZE - formatBytes);
    CHECK(func_80040574("bu00:"));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE));
    CHECK(memcmp(disk, original, CARD_SIZE) == 0 && memcmp(c->data, original, CARD_SIZE) == 0);
    CHECK(func_80040584("bu00:", dir) == NULL);
    if (saveHistory(argv[1])) return 1;
    printf("card BIOS: %d checks passed\n", checks);
    return 0;
}
