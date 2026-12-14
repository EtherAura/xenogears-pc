/*
 * Booting from another disc (port/src/cd/boot.c) on synthetic sectors, no
 * disc: cdBootDiscNumber's reading of the ID sector, and when cdBootTables
 * replaces the tables it is given (power-on, a second call, a reload, a failed
 * read, the executable's embedded tables over the disc's). Run:
 *
 *   cmake --build <build> --target cd_boottest && <build>/cd_boottest
 *
 * The stubbed drive answers Mode 2 Form 1 sectors with their user data at
 * byte 24: the ID "DS0n_XENOGEARS" at LBA 0x17, a patterned file table at
 * LBA 0x18-0x27 and a patterned directory table at LBA 0x28; the stubbed
 * driveExeTables gives tables of another pattern. boot.c keeps its state in
 * statics; the test reaches them through bootStateIo (its xgStateIo below
 * keeps their addresses) to start again from power-on.
 */

#include "cd/cd_internal.h"
#include "system/savestate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

void bootStateIo(XgState* s);

enum {
    USER_OFFSET = 24,
    USER_SIZE = 2048,
    ID_LBA = 0x17,
    TABLE_LBA = 0x18,
    DIRS_LBA = 0x28,
    TABLE_BYTES = 0x8000,
    DIRS_BYTES = 0x7A,
    EXE_WHOLE = TABLE_BYTES / 7 * 7, /* 4681 entries of 7 bytes: 32767 */
    UNTOUCHED = 0xEE,
    GUARD = 64,
};

/* ---- the synthetic disc ---- */

enum IdKind { ID_GOOD, ID_NO_XEN, ID_CHAR };

static int discNumber = 1;   /* the n of "DS0n_XENOGEARS" (ID_GOOD) */
static int idKind = ID_GOOD;
static char idChar = '1';    /* ID_CHAR: this byte where the digit goes */
static int failLba = -1;     /* this sector cannot be read */
static int reads;

static unsigned char discTableByte(int disc, int i) {
    return (unsigned char)(i * 7 + (i >> 8) + disc * 0x31);
}

static unsigned char discDirsByte(int disc, int i) {
    return (unsigned char)(i * 11 + disc * 0x17);
}

int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    unsigned char* user = out + USER_OFFSET;

    reads++;
    if (lba == failLba) {
        return 0;
    }
    memset(out, 0xCC, CD_RAW_SECTOR);
    if (lba == ID_LBA) {
        memcpy(user, "DS01_XENOGEARS", 14);
        user[3] = (unsigned char)(idKind == ID_CHAR ? idChar : '0' + discNumber);
        if (idKind == ID_NO_XEN) {
            user[5] = 'Z'; /* "DS0n_ZENOGEARS" */
        }
    } else if (lba >= TABLE_LBA && lba < TABLE_LBA + TABLE_BYTES / USER_SIZE) {
        for (int j = 0; j < USER_SIZE; j++) {
            user[j] = discTableByte(discNumber, (lba - TABLE_LBA) * USER_SIZE + j);
        }
    } else if (lba == DIRS_LBA) {
        for (int j = 0; j < USER_SIZE; j++) {
            user[j] = discDirsByte(discNumber, j);
        }
    }
    return 1;
}

/* ---- the disc's executable ---- */

static int exeOk;
static int exeCalls;

static unsigned char exeTableByte(int i) {
    return (unsigned char)(i * 13 + (i >> 9) + 0x5A);
}

static unsigned char exeDirsByte(int i) {
    return (unsigned char)(i * 3 + 0x81);
}

int driveExeTables(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]) {
    exeCalls++;
    if (!exeOk) {
        return 0;
    }
    for (int i = 0; i < CD_FILE_TABLE_BYTES; i++) {
        table[i] = exeTableByte(i);
    }
    for (int i = 0; i < CD_EXE_DIRECTORY_BYTES; i++) {
        dirs[i] = exeDirsByte(i);
    }
    return 1;
}

/* ---- boot.c's state, through its save-state hook ---- */

static int* stateReload;
static int* stateTablesDone;
static int stateVars;

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    stateVars++;
    if (n == sizeof(int) && strcmp(tag, "reload") == 0) {
        stateReload = p;
    } else if (n == sizeof(int) && strcmp(tag, "tablesDone") == 0) {
        stateTablesDone = p;
    }
}

/* As the run starts: nothing done yet, no reload asked for. */
static void powerOn(void) {
    *stateReload = 0;
    *stateTablesDone = 0;
}

/* ---- the caller's tables ---- */

static unsigned char fileTable[TABLE_BYTES + GUARD];
static uint16_t dirTable[(DIRS_BYTES + GUARD) / 2];

static void fillCaller(void) {
    memset(fileTable, UNTOUCHED, sizeof fileTable);
    memset(dirTable, UNTOUCHED, sizeof dirTable);
}

static int callerUntouched(void) {
    const unsigned char* d = (const unsigned char*)dirTable;
    for (size_t i = 0; i < sizeof fileTable; i++) {
        if (fileTable[i] != UNTOUCHED) {
            return 0;
        }
    }
    for (size_t i = 0; i < sizeof dirTable; i++) {
        if (d[i] != UNTOUCHED) {
            return 0;
        }
    }
    return 1;
}

static int guardsUntouched(void) {
    const unsigned char* d = (const unsigned char*)dirTable;
    for (int i = TABLE_BYTES; i < (int)sizeof fileTable; i++) {
        if (fileTable[i] != UNTOUCHED) {
            return 0;
        }
    }
    for (int i = DIRS_BYTES; i < (int)sizeof dirTable; i++) {
        if (d[i] != UNTOUCHED) {
            return 0;
        }
    }
    return 1;
}

/* The first byte of the caller's file table not from the disc's table, -1 if all are. */
static int firstNotDiscTable(int disc, int from, int to) {
    for (int i = from; i < to; i++) {
        if (fileTable[i] != discTableByte(disc, i)) {
            return i;
        }
    }
    return -1;
}

static int firstNotExeTable(int to) {
    for (int i = 0; i < to; i++) {
        if (fileTable[i] != exeTableByte(i)) {
            return i;
        }
    }
    return -1;
}

static int dirsAreDisc(int disc) {
    const unsigned char* d = (const unsigned char*)dirTable;
    for (int i = 0; i < DIRS_BYTES; i++) {
        if (d[i] != discDirsByte(disc, i)) {
            return 0;
        }
    }
    return 1;
}

static int dirsAreExe(void) {
    const unsigned char* d = (const unsigned char*)dirTable;
    for (int i = 0; i < DIRS_BYTES; i++) {
        if (d[i] != exeDirsByte(i)) {
            return 0;
        }
    }
    return 1;
}

static void setDisc(int n) {
    discNumber = n;
    idKind = ID_GOOD;
    failLba = -1;
}

/* ---- cases ---- */

static int testDiscNumber(void) {
    setDisc(2);
    idKind = ID_NO_XEN;
    EXPECT(cdBootDiscNumber() == 0);

    idKind = ID_CHAR;
    idChar = '0';
    EXPECT(cdBootDiscNumber() == 0);
    idChar = ':'; /* just past '9' */
    EXPECT(cdBootDiscNumber() == 0);
    idChar = '/'; /* just before '0' */
    EXPECT(cdBootDiscNumber() == 0);
    idChar = 'A';
    EXPECT(cdBootDiscNumber() == 0);

    for (int n = 1; n <= 9; n++) {
        setDisc(n);
        EXPECTF(cdBootDiscNumber() == n, "disc %d", n);
    }

    setDisc(2);
    failLba = ID_LBA;
    EXPECT(cdBootDiscNumber() == 0);
    setDisc(1);
    return 0;
}

static int testBoot(void) {
    /* The patterns differ where the test tells them apart. */
    CHECK(discTableByte(2, EXE_WHOLE) != exeTableByte(EXE_WHOLE));
    CHECK(discTableByte(1, 0) != discTableByte(2, 0));
    CHECK(discDirsByte(1, 0) != discDirsByte(2, 0) && discDirsByte(2, 0) != exeDirsByte(0));
    CHECK(EXE_WHOLE == 32767);

    bootStateIo(NULL);
    CHECK(stateVars == 2 && stateReload && stateTablesDone);
    /* This process starts at power-on. */
    EXPECT(*stateReload == 0 && *stateTablesDone == 0);

    /* Disc 1 at power-on: the linked executable's own tables stay. */
    setDisc(1);
    exeOk = 1;
    exeCalls = 0;
    fillCaller();
    cdBootTables(fileTable, dirTable);
    EXPECT(callerUntouched());
    EXPECT(exeCalls == 0);
    EXPECT(*stateTablesDone == 1);

    /* A second call (a soft reset) does nothing, even on disc 2. */
    setDisc(2);
    reads = 0;
    cdBootTables(fileTable, dirTable);
    EXPECT(callerUntouched());
    EXPECT(reads == 0 && exeCalls == 0);

    /* After cdBootTablesReload disc 1 is read too: without the executable's
     * tables, the disc's whole file table and directory table. */
    setDisc(1);
    exeOk = 0;
    cdBootTablesReload();
    EXPECT(*stateReload == 1);
    cdBootTables(fileTable, dirTable);
    EXPECT(*stateReload == 0);
    EXPECT(exeCalls == 1);
    {
        int bad = firstNotDiscTable(1, 0, TABLE_BYTES);
        EXPECTF(bad < 0, "byte %d", bad);
    }
    EXPECT(dirsAreDisc(1));
    EXPECT(guardsUntouched());

    /* And only the call after the reload: the next does nothing. */
    setDisc(2);
    fillCaller();
    reads = 0;
    cdBootTables(fileTable, dirTable);
    EXPECT(callerUntouched());
    EXPECT(reads == 0);

    /* A sector that cannot be read leaves the tables as they were: in the file
     * table, at its end, in the directory table. */
    static const int failAt[] = {TABLE_LBA, TABLE_LBA + 8, TABLE_LBA + 15, DIRS_LBA};
    for (size_t k = 0; k < sizeof failAt / sizeof failAt[0]; k++) {
        setDisc(2);
        exeOk = 1;
        failLba = failAt[k];
        exeCalls = 0;
        fillCaller();
        cdBootTablesReload();
        cdBootTables(fileTable, dirTable);
        EXPECTF(callerUntouched(), "LBA 0x%X", failAt[k]);
        EXPECTF(exeCalls == 0, "LBA 0x%X", failAt[k]);
    }

    /* Not a Xenogears disc, even after a reload: nothing is read past the ID. */
    setDisc(2);
    idKind = ID_NO_XEN;
    fillCaller();
    reads = 0;
    cdBootTablesReload();
    cdBootTables(fileTable, dirTable);
    EXPECT(callerUntouched());
    EXPECT(reads == 1);

    /* Disc 2 at power-on, its executable's tables readable: every whole entry
     * (4681 of 7 bytes, 32767 bytes) and the directory table are the
     * executable's; the table's last byte stays the disc's. */
    powerOn();
    setDisc(2);
    exeOk = 1;
    exeCalls = 0;
    fillCaller();
    cdBootTables(fileTable, dirTable);
    EXPECT(exeCalls == 1);
    {
        int bad = firstNotExeTable(EXE_WHOLE);
        EXPECTF(bad < 0, "byte %d", bad);
    }
    EXPECT(fileTable[EXE_WHOLE] == discTableByte(2, EXE_WHOLE));
    EXPECT(fileTable[EXE_WHOLE] != exeTableByte(EXE_WHOLE));
    EXPECT(dirsAreExe());
    EXPECT(guardsUntouched());

    /* A second call does nothing. */
    fillCaller();
    reads = 0;
    exeCalls = 0;
    cdBootTables(fileTable, dirTable);
    EXPECT(callerUntouched());
    EXPECT(reads == 0 && exeCalls == 0);

    /* Disc 2 at power-on without the executable's tables: the disc's. */
    powerOn();
    setDisc(2);
    exeOk = 0;
    fillCaller();
    cdBootTables(fileTable, dirTable);
    {
        int bad = firstNotDiscTable(2, 0, TABLE_BYTES);
        EXPECTF(bad < 0, "byte %d", bad);
    }
    EXPECT(dirsAreDisc(2));
    EXPECT(guardsUntouched());
    return 0;
}

int main(void) {
    int status = testDiscNumber();
    if (!status) {
        status = testBoot();
    }
    printf("cd_boottest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
