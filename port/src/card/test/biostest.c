/* Exercise synchronous BIOS card operations and their on-disk results. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "pc_card.h"
#include "card/card.h"
#include "system/invariants.h"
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
static uint32_t lastClass; /* the last event delivered */
static int32_t lastSpec;
void DeliverEvent(uint32_t ev, int32_t spec) { lastClass = ev; lastSpec = spec; }
void InitCARD(s32 padEnable);
s32 _card_info(s32 chan);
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

/* The game's calls for a save once __tmp_file is created. With fewer than all
 * pieces it stops there, before the rename; the file is closed then too, as no
 * file is open after a restart. */
static int writeSave(int save, int pieces) {
    uint8_t piece[PIECE];
    int ok = 1;
    int fd = func_80040534("bu10:__tmp_file", 2);
    for (int i = 0; ok && i < pieces; i++) {
        savePiece(save, i, piece);
        ok = func_80040554(fd, piece, PIECE) == PIECE;
    }
    ok = func_80040564(fd) == fd && ok;
    return ok && (pieces < PIECES || func_800405A4("bu10:__tmp_file", "bu10:SAVE"));
}

/* All of the game's calls for a save (src/menu/m_801C8D78.c), over SAVE if it
 * is on the card. */
static int gameSave(int save, int pieces) {
    int ok = cardFindFile(cards[1].data, "SAVE") == 0 || func_800405B4("bu10:SAVE");
    func_800405B4("bu10:__tmp_file"); /* one left behind, if any */
    int fd = func_80040534("bu10:__tmp_file", 0x10200);
    ok = ok && fd >= 2 && func_80040564(fd) == fd;
    return ok && writeSave(save, pieces);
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

/* Whether _card_info answers for slot 2 with this event. */
static int infoGives(int32_t spec) {
    lastClass = 0;
    lastSpec = 0;
    return _card_info(0x10) == 1 && lastClass == EV_CLASS_SWCARD && lastSpec == spec;
}

/* The file calls that read the card's header first all fail on slot 2. */
static int filesRefused(void) {
    char entry[0x24] = {0};
    CHECK(func_80040584("bu10:", entry) == NULL);
    CHECK(func_80040534("bu10:SAVE", 0) == -1);
    CHECK(func_80040534("bu10:NEW", 0x10200) == -1);
    CHECK(func_800405B4("bu10:SAVE") == 0);
    CHECK(func_800405A4("bu10:SAVE", "bu10:MOVED") == 0);
    return 0;
}

/* A card put in while the game runs is new until the first write to it. The
 * game learns of it from _card_info, and its next file call reads the card's
 * directory again. */
static int insertedCard(const char* dir) {
    static uint8_t before[CARD_SIZE], disk[CARD_SIZE];
    Card* c = &cards[1];
    uint8_t* writeTest = c->data + 63 * CARD_FRAME;
    char entry[0x24] = {0};

    /* _card_info leaves the card new. firstfile finds the save on it and
     * writes the header to frame 63: from then on the card is not new. */
    CHECK(insertCard(dir, "inserted.mcd", 1));
    memset(writeTest, 0x55, CARD_FRAME);
    CHECK(cardSaveImage(c->path, c->data) && memcmp(writeTest, c->data, CARD_FRAME) != 0);
    c->flagNew = 1;
    CHECK(infoGives(EV_SPEC_NEW));
    CHECK(c->flagNew);
    CHECK(func_80040584("bu10:", entry) == entry && strcmp(entry, "SAVE") == 0);
    CHECK(!c->flagNew);
    CHECK(memcmp(writeTest, c->data, CARD_FRAME) == 0);
    CHECK(infoGives(EV_SPEC_IOE));

    /* A card that is not formatted stays new, and nothing is written to it,
     * even with a save in its directory. */
    CHECK(insertCard(dir, "unformatted.mcd", 1));
    memset(c->data, 0, CARD_FRAME);
    CHECK(cardSaveImage(c->path, c->data) && !cardIsFormatted(c->data) && cardFindFile(c->data, "SAVE") > 0);
    c->flagNew = 1;
    memcpy(before, c->data, CARD_SIZE);
    CHECK(filesRefused() == 0);
    CHECK(c->flagNew);
    CHECK(memcmp(c->data, before, CARD_SIZE) == 0);
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, before, CARD_SIZE) == 0);

    /* Format writes to it all the same, and the game can save on it. */
    CHECK(func_80040574("bu10:"));
    CHECK(!c->flagNew);
    int fd = func_80040534("bu10:NEW", 0x10200);
    CHECK(fd >= 2 && func_80040564(fd) == fd);

    /* Without a card nothing answers, whatever the last one held. */
    CHECK(insertCard(dir, "removed.mcd", 1));
    c->present = 0;
    CHECK(infoGives(EV_SPEC_TIMEOUT));
    CHECK(filesRefused() == 0);
    CHECK(func_80040574("bu10:") == 0);
    c->present = 1;
    CHECK(!cardBusy(1));
    /* No access and no open file between erasing the previous save
     * and opening the new file. The slot still has to stay busy. */
    pcCardSaving(1);
    CHECK(cardSaveActive() && cardBusy(1) && !cardBusy(0));
    pcCardSaving(-1);
    CHECK(!cardSaveActive() && !cardBusy(1));
    char why[256];
    pcCardSaving(1);
    CHECK(!cardSetSlot(1, "none", why, sizeof why));
    InitCARD(0); /* even an interrupted menu cannot strand the next kernel */
    CHECK(!cardSaveActive() && !cardBusy(1));
    CHECK(cardSetSlot(1, "none", why, sizeof why));
    return 0;
}

static int newCardAt = -1; /* the write to this sector finds a card just put in */

/* bu.c calls this before each write (the game's log of them). */
void invariantCardWrite(int slot, int sector, const uint8_t* frame) {
    if (sector == newCardAt) {
        cards[slot].flagNew = 1;
        newCardAt = -1;
    }
}

/* A create that fails leaves no file, as the game tries it again. */
static int failedCreate(const char* dir) {
    static uint8_t before[CARD_SIZE], disk[CARD_SIZE];
    Card* c = &cards[1];
    char blocker[1100], entry[0x24] = {0};
    int count, countAfter;

    /* The image cannot be written: a directory has its temporary file's name.
     * The old save is erased by then, so its directory frame is used again. */
    CHECK(insertCard(dir, "retry.mcd", 1) && func_800405B4("bu10:SAVE"));
    snprintf(blocker, sizeof(blocker), "%s.tmp", c->path);
    CHECK(SDL_CreateDirectory(blocker));
    memcpy(before, c->data, CARD_SIZE);
    CHECK(func_80040534("bu10:__tmp_file", 0x10200) == -1);
    EXPECT(memcmp(c->data, before, CARD_SIZE) == 0);
    EXPECT(func_80040584("bu10:__tmp_file", entry) == NULL);

    /* It can again: the next try works, and so does the rest of the save. */
    CHECK(SDL_RemovePath(blocker));
    int fd = func_80040534("bu10:__tmp_file", 0x10200);
    EXPECT(fd >= 2);
    CHECK(func_80040564(fd) == fd);
    CHECK(writeSave(1, PIECES));
    CHECK(!c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, c->data, CARD_SIZE) == 0);
    CHECK(holdsSave(disk, 1) && cardFindFile(disk, "__tmp_file") == 0);

    /* The card refuses the second of two directory frames: the first goes
     * back too, and the next flush has nothing to write or to keep. */
    memcpy(before, c->data, CARD_SIZE);
    versionWithSave(1, &count);
    newCardAt = 3;
    CHECK(func_80040534("bu10:__tmp_file", 0x20200) == -1 && newCardAt == -1);
    EXPECT(memcmp(c->data, before, CARD_SIZE) == 0);
    CHECK(c->dirty && cardFlush(1) && !c->dirty);
    EXPECT(cardLoadFile(c->path, disk, CARD_SIZE) && memcmp(disk, before, CARD_SIZE) == 0);
    versionWithSave(1, &countAfter);
    EXPECTF(countAfter == count, "%d versions, then %d", count, countAfter);
    fd = func_80040534("bu10:__tmp_file", 0x20200);
    EXPECT(fd >= 2 && func_80040564(fd) == fd);
    return failures != 0;
}

/* An erase closes the file it erases, and no other: the game loses the handle
 * of a save whose first write fails, and the slot would stay in use. */
static int erasedWhileOpen(const char* dir) {
    static uint8_t disk[CARD_SIZE];
    Card* c = &cards[1];
    char blocker[1100];
    uint8_t piece[PIECE];

    /* The game's calls when the image cannot be written at the save's first
     * write (as in failedCreate): it goes on with handle 0. */
    savePiece(0, 0, piece);
    CHECK(insertCard(dir, "lost.mcd", 0));
    snprintf(blocker, sizeof(blocker), "%s.tmp", c->path);
    int fd = func_80040534("bu10:__tmp_file", 0x10200);
    CHECK(fd >= 2 && func_80040564(fd) == fd);
    fd = func_80040534("bu10:__tmp_file", 2);
    CHECK(fd >= 2 && SDL_CreateDirectory(blocker));
    CHECK(func_80040554(fd, piece, PIECE) == -1);
    CHECK(SDL_RemovePath(blocker));
    CHECK(func_80040554(0, piece, PIECE) == -1 && func_80040554(0, piece, PIECE) == -1);
    CHECK(func_80040564(0) == -1 && cardBusy(1));
    CHECK(func_800405B4("bu10:__tmp_file"));
    EXPECT(!cardBusy(1));

    /* The next save works and leaves the slot free. */
    CHECK(gameSave(1, PIECES) && !c->dirty && cardLoadFile(c->path, disk, CARD_SIZE) && holdsSave(disk, 1));
    EXPECT(!cardBusy(1));

    /* Both handles of an erased file close. Another file of the slot stays
     * open, and so does the file with the same block number in slot 1. */
    int erased = func_80040534("bu10:SAVE", 2), again = func_80040534("bu10:SAVE", 2);
    int kept = func_80040534("bu10:KEPT", 0x10200), other = func_80040534("bu00:OTHER", 0x10200);
    CHECK(erased >= 2 && again >= 2 && kept >= 2 && other >= 2);
    int keptBlock = cardFindFile(c->data, "KEPT"), otherBlock = cardFindFile(cards[0].data, "OTHER");
    CHECK(keptBlock > 0 && otherBlock > 0 && otherBlock == cardFindFile(c->data, "SAVE"));
    CHECK(func_800405B4("bu10:SAVE"));
    EXPECT(func_80040554(erased, piece, PIECE) == -1 && func_80040554(again, piece, PIECE) == -1);
    EXPECT(func_80040554(kept, piece, PIECE) == PIECE && func_80040554(other, piece, PIECE) == PIECE);
    CHECK(cardLoadFile(c->path, disk, CARD_SIZE));
    EXPECT(memcmp(disk + keptBlock * CARD_BLOCK, piece, PIECE) == 0);
    CHECK(cardLoadFile(cards[0].path, disk, CARD_SIZE));
    EXPECT(memcmp(disk + otherBlock * CARD_BLOCK, piece, PIECE) == 0);
    EXPECT(func_80040564(other) == other && !cardBusy(0));

    /* The card refuses the erase: the file is still there, and open. */
    newCardAt = keptBlock;
    CHECK(!func_800405B4("bu10:KEPT") && newCardAt == -1 && cardFindFile(c->data, "KEPT") == keptBlock);
    EXPECT(cardBusy(1));

    /* The card takes it but the image cannot be written: erase fails, and the
     * file is closed all the same. */
    CHECK(SDL_CreateDirectory(blocker));
    CHECK(!func_800405B4("bu10:KEPT") && c->dirty && cardFindFile(c->data, "KEPT") == 0);
    EXPECT(!cardBusy(1) && func_80040564(kept) == -1);
    CHECK(SDL_RemovePath(blocker) && cardFlush(1));
    return failures != 0;
}

/* The game's Copy moves a save of any length in pieces of 0x200 bytes. */
enum { COPY_PIECE = 0x200, COPY_SIZE = 3 * CARD_BLOCK, COPY_PIECES = COPY_SIZE / COPY_PIECE };

/* A save's bytes: no two frames are alike, in one save or in two with different tags. */
static void fillSave(char tag, uint8_t* out, int size) {
    for (int i = 0; i < size; i++) out[i] = (uint8_t)(i % 2 ? tag : i / CARD_FRAME);
}

/* The directory frame a block must have; next: the file's next block, 0 after the last. */
static void expectFrame(uint8_t* image, int block, int state, int size, int next, const char* name) {
    uint8_t* f = image + block * CARD_FRAME;
    memset(f, 0, CARD_FRAME);
    f[0] = (uint8_t)state;
    f[5] = (uint8_t)(size >> 8);
    f[8] = next ? (uint8_t)(next - 1) : 0xFF;
    f[9] = next ? 0 : 0xFF;
    snprintf((char*)f + 0x0A, CARD_NAME_MAX + 1, "%s", name);
    cardSetFrameChecksum(f);
}

/* The copy's frames: blocks 1, 3 and 5 in this order, in use or erased. */
static void expectCopy(uint8_t* image, const char* name, int erased) {
    int freed = erased ? DIR_DELETED_FIRST - DIR_FIRST : 0;
    expectFrame(image, 1, DIR_FIRST + freed, COPY_SIZE, 3, name);
    expectFrame(image, 3, DIR_MIDDLE + freed, 0, 5, "");
    expectFrame(image, 5, DIR_LAST + freed, 0, 0, "");
}

/* The first block that is not as expected in slot 2's image file or on its
 * card, -1 if all are, CARD_BLOCKS if the file cannot be read. */
static int wrongBlock(const uint8_t* expected) {
    static uint8_t disk[CARD_SIZE];
    if (!cardLoadFile(cards[1].path, disk, CARD_SIZE)) return CARD_BLOCKS;
    for (int b = 0; b < CARD_BLOCKS; b++) {
        size_t at = (size_t)b * CARD_BLOCK;
        if (memcmp(disk + at, expected + at, CARD_BLOCK) != 0) return b;
        if (memcmp(cards[1].data + at, expected + at, CARD_BLOCK) != 0) return b;
    }
    return -1;
}

/* Up to n pieces, one after the other; how many could be read. */
static int readPieces(int fd, uint8_t* out, int n) {
    int i = 0;
    while (i < n && func_80040544(fd, out + i * COPY_PIECE, COPY_PIECE) == COPY_PIECE) i++;
    return i;
}

/* A save of three blocks copied to a card with gaps: its blocks are not next
 * to each other, and a wrong one would be another save's. */
static int fragmentedCopy(const char* dir) {
    static uint8_t expected[CARD_SIZE], save[COPY_SIZE], got[COPY_SIZE];
    static const uint8_t copySize[4] = {0x00, 0x60, 0x00, 0x00};
    Card* c = &cards[1];
    char entry[0x24] = {0};
    int done, wrong;

    /* Saves A to D in blocks 1 to 4, then A and C erased. Their bytes stay in
     * the free blocks, so a piece that is not written shows. */
    CHECK(insertCard(dir, "gaps.mcd", 0));
    for (int b = 1; b <= 4; b++) {
        char name[2] = {(char)('A' + b - 1), '\0'};
        CHECK(cardCreateFile(c->data, name, 1, NULL) == b);
        fillSave(name[0], c->data + b * CARD_BLOCK, CARD_BLOCK);
    }
    CHECK(cardSaveImage(c->path, c->data));
    memcpy(expected, c->data, CARD_SIZE);
    CHECK(func_800405B4("bu10:A") && func_800405B4("bu10:C"));
    CHECK(cardFindFile(c->data, "B") == 2 && cardFindFile(c->data, "D") == 4 && cardFreeBlocks(c->data) == 13);
    expectFrame(expected, 1, DIR_DELETED_FIRST, CARD_BLOCK, 0, "A");
    expectFrame(expected, 3, DIR_DELETED_FIRST, CARD_BLOCK, 0, "C");
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the erases: block %d", wrong);

    /* The create takes the free blocks from the lowest on. */
    int fd = func_80040534("bu10:__tmp_file", 0x30200);
    CHECK(fd >= 2 && func_80040564(fd) == fd);
    expectCopy(expected, "__tmp_file", 0);
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the create: block %d", wrong);

    /* The pieces fill these blocks in the file's order, and no others. */
    fillSave('S', save, COPY_SIZE);
    fd = func_80040534("bu10:__tmp_file", 2);
    CHECK(fd >= 2);
    for (done = 0; done < COPY_PIECES; done++) {
        if (func_80040554(fd, save + done * COPY_PIECE, COPY_PIECE) != COPY_PIECE) break;
    }
    EXPECTF(done == COPY_PIECES, "%d pieces written", done);
    CHECK(func_80040564(fd) == fd);
    for (int i = 0; i < 3; i++) memcpy(expected + (1 + 2 * i) * CARD_BLOCK, save + i * CARD_BLOCK, CARD_BLOCK);
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the writes: block %d", wrong);

    /* They read back in order, and nothing does past the end. */
    fd = func_80040534("bu10:__tmp_file", 1);
    CHECK(fd >= 2);
    done = readPieces(fd, got, COPY_PIECES);
    EXPECTF(done == COPY_PIECES, "%d pieces read", done);
    EXPECT(memcmp(got, save, COPY_SIZE) == 0);
    EXPECT(func_80040544(fd, got, COPY_PIECE) == -1);
    CHECK(func_80040564(fd) == fd);

    /* One read goes on from a block to the file's next one. */
    for (int end = CARD_BLOCK; end < COPY_SIZE; end += CARD_BLOCK) {
        int before = end - COPY_PIECE;
        memset(got, 0, sizeof(got));
        fd = func_80040534("bu10:__tmp_file", 1);
        CHECK(fd >= 2);
        EXPECT(readPieces(fd, got, before / COPY_PIECE) == before / COPY_PIECE);
        EXPECT(func_80040544(fd, got + before, 2 * COPY_PIECE) == 2 * COPY_PIECE);
        EXPECTF(memcmp(got, save, (size_t)end + COPY_PIECE) == 0, "across %#x", (unsigned)end);
        CHECK(func_80040564(fd) == fd);
    }

    /* The rename changes the name alone. firstfile gives the size at 18h. */
    CHECK(func_800405A4("bu10:__tmp_file", "bu10:COPIED"));
    EXPECT(func_80040584("bu10:__tmp_file", entry) == NULL);
    EXPECT(func_80040584("bu10:COPIED", entry) == entry && strcmp(entry, "COPIED") == 0);
    EXPECT(memcmp(entry + 0x18, copySize, sizeof(copySize)) == 0);
    expectCopy(expected, "COPIED", 0);
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the rename: block %d", wrong);

    /* The erase frees the copy's blocks and no others. */
    CHECK(func_800405B4("bu10:COPIED"));
    expectCopy(expected, "COPIED", 1);
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the erase: block %d", wrong);

    /* A save one block too long for the card changes nothing on it. */
    CHECK(cardFreeBlocks(c->data) == 13);
    EXPECT(func_80040534("bu10:__tmp_file", 0xE0200) == -1);
    EXPECT(!c->dirty && !cardBusy(1));
    wrong = wrongBlock(expected);
    EXPECTF(wrong == -1, "after the refused create: block %d", wrong);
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
    if (insertedCard(argv[1])) return 1;
    if (failedCreate(argv[1])) return 1;
    if (erasedWhileOpen(argv[1])) return 1;
    if (fragmentedCopy(argv[1])) return 1;
    printf("card BIOS: %d checks passed\n", checks);
    return 0;
}
