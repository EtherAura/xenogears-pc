/* A text image's field sections and font (system/gametext_disc.c), disc-free: a section's offset against its
 * archive's size, and the size given with no font, on a synthetic file table, sectors and LZSS streams in memory.
 *
 * gametext_disc.c is included whole; the disc's reads and cdReadImageIndex are stubs. Both images have the same
 * sectors; bare.bin's file table has no 01/06.
 *
 *   a  a field archive's section 7 gives its bytes and size, also where its stream ends the archive
 *   b  an image without 01/06 gives no font and size 0
 *   c  a small 01/06 gives the font's bytes and size
 *   d  section offsets from the archive's size less 4 on, up to FFFFFFFF, give nothing and size 0 (last: a bad
 *      read there ends the test)
 *   e  only whole dialogue tables from a battle event bundle */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gametext_disc.c"

static int checks, failures;
#include "test/check.h"

enum {
    DISC_SECTORS = 8,
    FONT_LBA = 2,
    FIELD_LBA = 4,
    EVENT_LBA = 6,
    EVENT_ENTRY = 8,
    FONT_ENTRY = 5, /* 01/06 in the file table, directory 1 from its first entry */
    FIELD = 3,
    FIELD_DIR = 10, /* directory 4's first entry */
    FIELD_ENTRY = FIELD_DIR + 0xB8 + 2 * FIELD - 1,
    ENTRIES = FIELD_ENTRY + 1,
    FIELD_BYTES = 3000,            /* in the file table */
    ARCHIVE_SIZE = 2 * USER_SIZE,  /* as read: whole sectors */
    SECTION_AT = 0x200,
    UNSET = 12345,
};

struct CdDisc {
    uint8_t table[CD_FILE_TABLE_BYTES];
    uint8_t dirs[CD_DIRECTORY_BYTES];
};

static CdDisc wholeDisc, bareDisc;
static uint8_t sectors[DISC_SECTORS][RAW_SECTOR];

/* LZSS streams and what they hold: literals; literals and a back reference (distance 4, length 8); one byte. */
static const uint8_t packedSection[] = {10, 0, 0, 0, 0, 'd', 'i', 'a', 'l', 'o', 'g', 'u', 'e', 0, '.', 0};
static const uint8_t section[] = {'d', 'i', 'a', 'l', 'o', 'g', 'u', 'e', '.', 0};
static const uint8_t packedFont[] = {12, 0, 0, 0, 0x10, 1, 2, 3, 4, 0x04, 0x50};
static const uint8_t font[] = {1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4};
static const uint8_t packedLast[] = {1, 0, 0, 0, 0, 0x5A};

/* Two script/dialogue pairs. Even the first script decompresses to a valid table. */
static const uint8_t events[] = {
    4, [4] = 20, [8] = 33, [12] = 46, [16] = 52,
    [20] = 8, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 'S', 0,
    [33] = 8, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 'A', 0,
    [46] = 1, 0, 0, 0, 0, 7,
    [52] = 8, 0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 'B', 0,
};

/* ---- the stubs (cd_internal.h) ---- */

CdDisc* discOpen(const char* path) {
    if (!strcmp(path, "whole.bin")) return &wholeDisc;
    if (!strcmp(path, "bare.bin")) return &bareDisc;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
const char* discLastError(void) { return "no such image"; }
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    if (disc == NULL || lba < 0 || lba >= DISC_SECTORS) return 0;
    memcpy(out, sectors[lba], RAW_SECTOR);
    return 1;
}
int cdReadImageIndex(CdDisc* disc, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size) {
    (void)textSource;
    (void)why;
    (void)size;
    memset(info, 0, sizeof(*info));
    info->disc = 1;
    info->sectors = DISC_SECTORS;
    info->entries = ENTRIES;
    snprintf(info->region, sizeof(info->region), "US");
    memcpy(table, disc->table, CD_FILE_TABLE_BYTES);
    memcpy(dirs, disc->dirs, CD_DIRECTORY_BYTES);
    return 1;
}

/* ---- the tables and sectors ---- */

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i);
}
static void entry(CdDisc* d, int index, int lba, int bytes) {
    uint8_t* e = d->table + 7 * index;
    e[0] = (uint8_t)lba;
    put32(e + 3, (uint32_t)bytes);
}
static void tables(CdDisc* d, int fontBytes) {
    d->dirs[2 * 1] = 1; /* (from 1) */
    d->dirs[2 * 4] = FIELD_DIR + 1;
    entry(d, FONT_ENTRY, FONT_LBA, fontBytes);
    entry(d, FIELD_ENTRY, FIELD_LBA, FIELD_BYTES);
}
static void putFile(int lba, int at, const uint8_t* data, int size) {
    for (int i = 0; i < size; i++, at++) sectors[lba + at / USER_SIZE][USER_OFFSET + at % USER_SIZE] = data[i];
}
/* The field archive's section 7: a size that is not 0, and its offset. */
static void sectionAt(uint32_t at) {
    uint8_t word[4];
    put32(word, sizeof(section));
    putFile(FIELD_LBA, 0x10C + 4 * 7, word, 4);
    put32(word, at);
    putFile(FIELD_LBA, 0x130 + 4 * 7, word, 4);
}
static void build(void) {
    tables(&wholeDisc, sizeof(packedFont));
    tables(&bareDisc, 0);
    wholeDisc.dirs[2 * 0x20] = EVENT_ENTRY; /* file 2 */
    entry(&wholeDisc, EVENT_ENTRY, EVENT_LBA, sizeof events);
    putFile(EVENT_LBA, 0, events, sizeof events);
    putFile(FONT_LBA, 0, packedFont, sizeof(packedFont));
    putFile(FIELD_LBA, SECTION_AT, packedSection, sizeof(packedSection));
    putFile(FIELD_LBA, ARCHIVE_SIZE - (int)sizeof(packedLast), packedLast, sizeof(packedLast));
}

/* ---- the cases ---- */

static void goodSection(GtImage* im) {
    int size = UNSET;
    sectionAt(SECTION_AT);
    uint8_t* out = gtFieldSection(im, FIELD, 7, &size);
    EXPECTF(out != NULL && size == (int)sizeof(section) && !memcmp(out, section, sizeof(section)), "size %d", size);
    free(out);

    size = UNSET;
    sectionAt(ARCHIVE_SIZE - sizeof(packedLast));
    out = gtFieldSection(im, FIELD, 7, &size);
    EXPECTF(out != NULL && size == 1 && out[0] == 0x5A, "size %d", size);
    free(out);
}

static void noFont(GtImage* bare) {
    int size = UNSET;
    uint8_t* out = gtImageFont(bare, &size);
    EXPECT(out == NULL);
    EXPECTF(size == 0, "size %d", size);
    free(out);
}

static void smallFont(GtImage* im) {
    int size = UNSET;
    uint8_t* out = gtImageFont(im, &size);
    EXPECTF(out != NULL && size == (int)sizeof(font) && !memcmp(out, font, sizeof(font)), "size %d", size);
    free(out);
}

static void visitEvent(void* user, const GtKey* key, const uint8_t* table, int size) {
    int* count = user;
    EXPECT(key->kind == GT_KIND_BATTLE_EVENT && key->file == 2 && key->member == 2 * (*count + 1));
    EXPECT(gtKeyCategory(key) == GT_DIALOGUE);
    EXPECT(size == 8 && table[6] == 'A' + *count && table[7] == 0);
    (*count)++;
}

static void battleEvents(GtImage* im) {
    int count = 0, size;
    EXPECT(gtImageTables(im, visitEvent, &count) == 2 && count == 2);
    GtKey key = {GT_KIND_BATTLE_EVENT, 2, 1};
    uint8_t* copy = gtImageTable(im, &key, &size);
    EXPECT(copy == NULL && size == 0);
    free(copy);
    key.member = 4;
    copy = gtImageTable(im, &key, &size);
    EXPECT(copy != NULL && size == 8 && copy[6] == 'B');
    free(copy);

    /* The next script starts with 'A', 0 and the sector padding with 'B', 0.
     * Each supplies the last two literals of the preceding line table. */
    uint8_t* file = sectors[EVENT_LBA] + USER_OFFSET;
    uint8_t* fileSize = im->table + 7 * EVENT_ENTRY + 3;
    put32(file + 12, 44);
    put32(fileSize, sizeof events - 2);
    count = 0;
    EXPECT(gtImageTables(im, visitEvent, &count) == 2 && count == 2);

    /* A 24-literal stream takes 31 bytes. It needs all 13 stored bytes,
     * two bytes of sector padding and all 16 zeros after the sector. */
    uint8_t* last = file + USER_SIZE - 15;
    put32(fileSize, USER_SIZE - 2);
    put32(file + 16, USER_SIZE - 15);
    memcpy(last, file + 52, sizeof events - 52);
    put32(last, 24);
    copy = gtImageTable(im, &key, &size);
    EXPECT(copy != NULL && size == 24 && copy[6] == 'B' && copy[23] == 0);
    free(copy);

    /* 32 literals take 40 bytes. The two members have only 11 and 15 bytes
     * respectively, even counting the whole sector for the last one. */
    put32(file + 33, 32);
    memset(file + 46, 0, 3 * 9); /* three more literal groups if read without a bound */
    put32(last, 32);
    for (key.member = 2; key.member <= 4; key.member += 2) {
        copy = gtImageTable(im, &key, &size);
        EXPECT(copy == NULL && size == 0);
        free(copy);
    }
    count = 0;
    EXPECT(gtImageTables(im, visitEvent, &count) == 0 && count == 0);
    /* A complete stream with an offset outside the table is no dialogue either. */
    put32(last, 8);
    last[9] = 8;
    EXPECT(gtImageTables(im, visitEvent, &count) == 0 && count == 0);
}

static void badOffsets(GtImage* im) {
    static const uint32_t offsets[] = {0xFFFFFFFC, 0xFFFFFFFD, 0xFFFFFFFE, 0xFFFFFFFF, ARCHIVE_SIZE, ARCHIVE_SIZE - 4};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        int size = UNSET;
        printf("section 7 at %08X\n", (unsigned)offsets[i]); /* (the last line when a bad read ends the test) */
        fflush(stdout);
        sectionAt(offsets[i]);
        uint8_t* out = gtFieldSection(im, FIELD, 7, &size);
        EXPECTF(out == NULL && size == 0, "offset %08X, size %d", (unsigned)offsets[i], size);
        free(out);
    }
}

/* Two slots with different code lengths. A zero second byte is part of a
 * glyph. A missing terminator or out-of-range code invalidates just its slot. */
static void initialNames(void) {
    uint8_t state[GT_PARTY_MEMBERS * 20] = {1, 0, 2, 0, 15, 0, [20] = 2, 0, 15, 0};
    uint8_t kernel[128] = {29, [120] = 0, 0x27, 0, 0x38, 0xFA, 0};
    uint8_t names[GT_PARTY_MEMBERS][GT_PARTY_BYTES];
    put32(kernel + 28 * 4, 120);
    put32(kernel + 29 * 4, 126);
    partyNames(state, sizeof state, kernel, sizeof kernel, names);
    EXPECT(!memcmp(names[0], "\x38\xFA\0", 4));
    EXPECT(!memcmp(names[1], "\xFA\0", 3));
    EXPECT(!names[2][0]);
    state[0] = 3;
    partyNames(state, sizeof state, kernel, sizeof kernel, names);
    EXPECT(!names[0][0] && names[1][0] == 0xFA);
    put32(kernel + 29 * 4, 0xFFFFFFFF);
    partyNames(state, sizeof state, kernel, sizeof kernel, names);
    EXPECT(!names[1][0]);
}

int main(void) {
    char why[256] = "";
    build();
    GtImage* whole = gtImageOpen("whole.bin", why, sizeof(why));
    GtImage* bare = gtImageOpen("bare.bin", why, sizeof(why));
    CHECK(whole != NULL && bare != NULL);
    goodSection(whole);
    noFont(bare);
    smallFont(whole);
    battleEvents(whole);
    initialNames();
    badOffsets(whole);
    gtImageClose(whole);
    gtImageClose(bare);
    printf("gametext_disctest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
