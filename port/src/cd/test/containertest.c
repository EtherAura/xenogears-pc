/*
 * The disc images in a container (cd/container.c) as disc.c presents them, on synthetic images (no game data):
 *   - a path's "<file>#N" read apart (cdImagePathDisc): a number out of range, three digits, no file before '#',
 *     no path, a file buffer too short;
 *   - .pbp files written here: one disc and two ("<file>#2"), blocks stored whole and as deflate's stored blocks
 *     (as a converter writes a block that does not compress), a short last block; the refusals (a table of contents
 *     that does not read, as a PlayStation Store copy's encrypted one; a block that does not unpack; a disc number
 *     past the file's; a disc number of a .bin);
 *   - the .chd fixtures (port/src/cd/test/fixtures, their README.md), made by chdman from the cue sheet this test
 *     writes (--write-synthetic DIR): every sector and track as the cue sheet gives them, the stored pregap
 *     (INDEX 00 in the file) and the virtual one (PREGAP) included, with chdman's default codecs and others.
 *
 *   containertest                      the checks above
 *   containertest --write-synthetic DIR  the synthetic cue sheet and its .bin, for chdman
 *   containertest IMAGE REFERENCE      every sector and track of IMAGE (a .chd, a .pbp, "<file>#2") as REFERENCE's
 *                                      (a .cue): the player's discs and what a converter made of them
 */

#include "cd/cd_internal.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#include "test/check.h"

#ifndef XG_CD_FIXTURES
#error "XG_CD_FIXTURES: the folder of the .chd fixtures (port/CMakeLists.txt)"
#endif

/* ---- the synthetic disc ----
 * Track 1, data: 50 Mode 2 sectors. Track 2, audio: a pregap of 30 sectors in the file (INDEX 00), then 41.
 * Track 3, audio: a pregap of 20 not in the file (PREGAP), then 63. None a multiple of 4 sectors, as a .chd pads
 * each track's frames to one. Each sector's bytes differ from every other's, and an audio sample's two bytes from
 * each other (a reader that swaps them is seen). */
enum {
    DATA = 50, PREGAP2 = 30, AUDIO2 = 41, PREGAP3 = 20, AUDIO3 = 63,
    FILE_SECTORS = DATA + PREGAP2 + AUDIO2 + AUDIO3,
    PBP_SECTORS = DATA + PREGAP2 + AUDIO2 - 10 /* a short last block */
};

static void syntheticSector(int fileSector, int variant, uint8_t* out) {
    if (fileSector < DATA) {
        static const uint8_t sync[12] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
        memcpy(out, sync, 12);
        discWriteHeader(out, fileSector, 2);
        for (int i = 16; i < CD_RAW_SECTOR; i++) out[i] = (uint8_t)(fileSector * 31 + i * 7 + variant * 101);
        out[16] = out[20] = 0; /* file 0 */
        out[18] = out[22] = 8; /* data */
    } else {
        for (int i = 0; i < CD_RAW_SECTOR; i++) out[i] = (uint8_t)(fileSector * 13 + i * (i & 1 ? 5 : 3) + variant);
    }
}

static const char* msfText(int sector) {
    static char text[4][16];
    static int next;
    char* t = text[next++ % 4];
    snprintf(t, 16, "%02d:%02d:%02d", sector / 4500, sector / 75 % 60, sector % 75);
    return t;
}

static int writeSynthetic(const char* dir, int variant, int sectors, const char* name) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.bin", dir, name);
    FILE* f = fopen(path, "wb");
    if (f == NULL) return 0;
    uint8_t s[CD_RAW_SECTOR];
    for (int i = 0; i < sectors; i++) {
        syntheticSector(i, variant, s);
        fwrite(s, sizeof s, 1, f);
    }
    if (fclose(f) != 0) return 0;
    snprintf(path, sizeof path, "%s/%s.cue", dir, name);
    f = fopen(path, "w");
    if (f == NULL) return 0;
    fprintf(f, "FILE \"%s.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n", name);
    fprintf(f, "  TRACK 02 AUDIO\n    INDEX 00 %s\n    INDEX 01 %s\n", msfText(DATA), msfText(DATA + PREGAP2));
    if (sectors > DATA + PREGAP2 + AUDIO2)
        fprintf(f, "  TRACK 03 AUDIO\n    PREGAP %s\n    INDEX 01 %s\n", msfText(PREGAP3),
                msfText(DATA + PREGAP2 + AUDIO2));
    return fclose(f) == 0;
}

/* Every track and every sector of `image` as `reference` has them; 1 if so. */
static int sameDisc(const char* image, const char* reference) {
    CdDisc* a = discOpen(image);
    if (a == NULL) {
        fprintf(stderr, "%s: %s\n", image, discLastError());
        return 0;
    }
    CdDisc* b = discOpen(reference);
    if (b == NULL) {
        fprintf(stderr, "%s: %s\n", reference, discLastError());
        discClose(a);
        return 0;
    }
    int ok = 1;
    if (discTrackCount(a) != discTrackCount(b) || discSectorCount(a) != discSectorCount(b)) {
        fprintf(stderr, "%s: %d tracks, %d sectors; %s: %d tracks, %d sectors\n", image, discTrackCount(a),
                discSectorCount(a), reference, discTrackCount(b), discSectorCount(b));
        ok = 0;
    }
    for (int i = 0; ok && i < discTrackCount(a); i++) {
        if (discTrackNumber(a, i) != discTrackNumber(b, i) || discTrackStart(a, i) != discTrackStart(b, i) ||
            discTrackIsAudio(a, i) != discTrackIsAudio(b, i)) {
            fprintf(stderr, "%s: track %d (number %d, LBA %d, audio %d) is not the reference's (%d, %d, %d)\n", image,
                    i + 1, discTrackNumber(a, i), discTrackStart(a, i), discTrackIsAudio(a, i), discTrackNumber(b, i),
                    discTrackStart(b, i), discTrackIsAudio(b, i));
            ok = 0;
        }
    }
    uint8_t x[CD_RAW_SECTOR], y[CD_RAW_SECTOR];
    int count = discSectorCount(b), differ = 0;
    for (int lba = 0; ok && lba < count + 2; lba++) {
        int ra = discRead(a, lba, x), rb = discRead(b, lba, y);
        if (ra != rb || (ra && memcmp(x, y, sizeof x) != 0)) {
            if (differ++ < 5) fprintf(stderr, "%s: LBA %d differs from the reference's\n", image, lba);
        }
    }
    discClose(a);
    discClose(b);
    return ok && differ == 0;
}

/* ---- .pbp files ---- */

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint8_t toBcd(int v) {
    return (uint8_t)((v / 10) << 4 | v % 10);
}

static void msf(uint8_t* out, int lba) {
    lba += 150;
    out[0] = toBcd(lba / 4500);
    out[1] = toBcd(lba / 75 % 60);
    out[2] = toBcd(lba % 75);
}

/* PBP_PSAR_PAST_END: the header's DATA.PSAR offset is the file's end. PBP_NOT_PSISOIMG: the PSAR is not a
 * PSISOIMG0000 (a PSP game's is NPUMDIMG). PBP_NO_DISCS: a PSTITLEIMG000000 whose five disc offsets are all 0. */
typedef enum {
    PBP_GOOD,
    PBP_GARBLED_TOC,
    PBP_BAD_BLOCK,
    PBP_CUT,
    PBP_PSAR_PAST_END,
    PBP_NOT_PSISOIMG,
    PBP_NO_DISCS
} PbpFlaw;

/* A PSISOIMG0000 of the synthetic disc's first `sectors` (tracks 1 and 2: their sectors as one file, as a converter
 * takes a single-file cue sheet) of `variant`, into out (grown as needed); its size. Block 0 stored whole, the rest
 * as deflate's stored blocks. */
static size_t psisoimg(uint8_t** out, int variant, int sectors, PbpFlaw flaw) {
    enum { BLOCK = 16 * CD_RAW_SECTOR };
    int blocks = (sectors + 15) / 16;
    size_t size = 0x100000 + (size_t)blocks * (BLOCK + 5);
    uint8_t* p = calloc(1, size);
    memcpy(p, flaw == PBP_NOT_PSISOIMG ? "NPUMDIMG0000" : "PSISOIMG0000", 12);
    memcpy(p + 0x400, "_SLUS_99999", 11);
    uint8_t* toc = p + 0x800;
    toc[0] = 0x41, toc[2] = 0xA0, toc[7] = 0x01, toc[8] = 0x20;
    toc[10] = 0x01, toc[12] = 0xA1, toc[17] = 0x02;
    toc[20] = 0x01, toc[22] = 0xA2, msf(toc + 27, sectors);
    toc[30] = 0x41, toc[32] = 0x01, msf(toc + 37, 0);
    toc[40] = 0x01, toc[42] = 0x02, msf(toc + 47, DATA + PREGAP2);
    if (flaw == PBP_GARBLED_TOC) {
        for (int i = 0; i < 0x3FC; i++) toc[i] = (uint8_t)(i * 151 + 7);
    }
    size_t at = 0;
    uint8_t block[BLOCK];
    for (int b = 0; b < blocks; b++) {
        memset(block, 0, sizeof block);
        for (int i = 0; i < 16 && b * 16 + i < sectors; i++)
            syntheticSector(b * 16 + i, variant, block + i * CD_RAW_SECTOR);
        uint8_t* e = p + 0x4000 + b * 32;
        uint8_t* d = p + 0x100000 + at;
        put32(e, (uint32_t)at);
        if (b == 0) {
            memcpy(d, block, BLOCK);
            e[4] = BLOCK & 0xFF, e[5] = BLOCK >> 8;
            at += BLOCK;
        } else {
            d[0] = 1; /* the last block, stored */
            d[1] = BLOCK & 0xFF, d[2] = BLOCK >> 8, d[3] = (uint8_t)~d[1], d[4] = (uint8_t)~d[2];
            memcpy(d + 5, block, BLOCK);
            if (flaw == PBP_BAD_BLOCK && b == 1) d[3] ^= 1; /* LEN and NLEN disagree */
            e[4] = (BLOCK + 5) & 0xFF, e[5] = (BLOCK + 5) >> 8;
            at += BLOCK + 5;
        }
    }
    if (flaw == PBP_BAD_BLOCK) {
        /* The first block too: the reader checks it on opening. */
        uint8_t* e = p + 0x4000;
        e[4] = 0x10, e[5] = 0; /* 16 bytes of a whole block: no deflate */
    }
    *out = p;
    return 0x100000 + at;
}

static int writePbp(const char* path, int discs, PbpFlaw flaw) {
    int sectors = PBP_SECTORS;
    uint8_t* isos[2] = {NULL, NULL};
    size_t sizes[2] = {0, 0};
    for (int d = 0; d < discs; d++) sizes[d] = psisoimg(&isos[d], d, sectors, flaw);
    FILE* f = fopen(path, "wb");
    if (f == NULL) return 0;
    uint8_t head[0x28] = {0, 'P', 'B', 'P', 0, 0, 1, 0};
    for (int i = 0; i < 8; i++) put32(head + 8 + 4 * i, 0x28);
    put32(head + 0x24, 0x10000);
    fwrite(head, sizeof head, 1, f);
    static uint8_t zeros[0x10000];
    fwrite(zeros, 0x10000 - sizeof head, 1, f);
    if (discs == 1) {
        fwrite(isos[0], flaw == PBP_CUT ? 0x100000 + 1000 : sizes[0], 1, f);
    } else {
        uint8_t title[0x8000] = {0};
        memcpy(title, "PSTITLEIMG000000", 16);
        if (flaw != PBP_NO_DISCS) {
            put32(title + 0x200, 0x8000);
            put32(title + 0x204, (uint32_t)(0x8000 + ((sizes[0] + 0x7FFF) & ~(size_t)0x7FFF)));
        }
        fwrite(title, sizeof title, 1, f);
        fwrite(isos[0], sizes[0], 1, f);
        fwrite(zeros, ((sizes[0] + 0x7FFF) & ~(size_t)0x7FFF) - sizes[0], 1, f);
        fwrite(isos[1], sizes[1], 1, f);
    }
    if (flaw == PBP_PSAR_PAST_END) {
        /* The PSAR offset at the file's end: no 16-byte magic fits there. */
        uint8_t at[4];
        long end = ftell(f);
        put32(at, (uint32_t)end);
        if (end <= 0 || fseek(f, 0x24, SEEK_SET) != 0 || fwrite(at, 4, 1, f) != 1) {
            fclose(f);
            free(isos[0]);
            free(isos[1]);
            return 0;
        }
    }
    free(isos[0]);
    free(isos[1]);
    return fclose(f) == 0;
}

static int refused(const char* path, const char* words) {
    CdDisc* d = discOpen(path);
    if (d != NULL) {
        discClose(d);
        fprintf(stderr, "%s opened, but should not\n", path);
        return 0;
    }
    if (strstr(discLastError(), words) == NULL) {
        fprintf(stderr, "%s: \"%s\" does not say \"%s\"\n", path, discLastError(), words);
        return 0;
    }
    return 1;
}

static int pbpChecks(const char* dir) {
    char cue[1024], cue2[1024], one[1024], two[1024], bad[1024];
    CHECK(writeSynthetic(dir, 0, PBP_SECTORS, "pbp-disc1"));
    CHECK(writeSynthetic(dir, 1, PBP_SECTORS, "pbp-disc2"));
    snprintf(cue, sizeof cue, "%s/pbp-disc1.cue", dir);
    snprintf(cue2, sizeof cue2, "%s/pbp-disc2.cue", dir);
    snprintf(one, sizeof one, "%s/one.pbp", dir);
    snprintf(two, sizeof two, "%s/two.pbp", dir);
    CHECK(writePbp(one, 1, PBP_GOOD));
    CHECK(writePbp(two, 2, PBP_GOOD));
    CHECK(sameDisc(one, cue));
    CHECK(sameDisc(two, cue));
    char path[1100];
    snprintf(path, sizeof path, "%s#2", two);
    CHECK(sameDisc(path, cue2));
    snprintf(path, sizeof path, "%s#1", two);
    CHECK(sameDisc(path, cue));
    CHECK(cdImageDiscs(one) == 1 && cdImageDiscs(two) == 2);
    CdDisc* d = discOpen(one);
    CHECK(d != NULL && discTrackCount(d) == 2 && discTrackIsAudio(d, 1) && discTrackStart(d, 1) == DATA + PREGAP2);
    discClose(d);
    snprintf(path, sizeof path, "%s#3", two);
    CHECK(refused(path, "not a disc 3"));
    snprintf(path, sizeof path, "%s#2", one);
    CHECK(refused(path, "one disc, not a disc 2"));
    snprintf(path, sizeof path, "%s/pbp-disc1.bin#2", dir);
    CHECK(refused(path, "has no disc 2"));
    snprintf(bad, sizeof bad, "%s/garbled.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_GARBLED_TOC) && refused(bad, "encrypted"));
    snprintf(bad, sizeof bad, "%s/badblock.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_BAD_BLOCK) && refused(bad, "does not unpack"));
    snprintf(bad, sizeof bad, "%s/cut.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_CUT) && refused(bad, "cut short"));
    /* The PSAR's offset past the file: refused before any read there, so not as a PSP game. */
    snprintf(bad, sizeof bad, "%s/nopsar.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_PSAR_PAST_END) && refused(bad, "holds no PlayStation disc"));
    CHECK(strstr(discLastError(), "PSP") == NULL);
    CHECK(cdImageDiscs(bad) == 0);
    snprintf(bad, sizeof bad, "%s/psp.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_NOT_PSISOIMG) && refused(bad, "does not read"));
    CHECK(cdImageDiscs(bad) == 0);
    snprintf(bad, sizeof bad, "%s/nodiscs.pbp", dir);
    CHECK(writePbp(bad, 2, PBP_NO_DISCS) && refused(bad, "lists no discs"));
    CHECK(cdImageDiscs(bad) == 0);
    /* A block past the first that does not unpack: the open succeeds, that read fails. */
    snprintf(bad, sizeof bad, "%s/later.pbp", dir);
    CHECK(writePbp(bad, 1, PBP_GOOD));
    FILE* f = fopen(bad, "r+b");
    CHECK(f != NULL);
    uint8_t e[8];
    CHECK(fseek(f, 0x10000 + 0x4000 + 32 * 2, SEEK_SET) == 0 && fread(e, 8, 1, f) == 1);
    CHECK(fseek(f, 0x10000 + 0x100000 + (long)(e[0] | e[1] << 8 | e[2] << 16) + 3, SEEK_SET) == 0);
    fputc(0x55, f); /* NLEN of block 2 */
    fclose(f);
    d = discOpen(bad);
    uint8_t s[CD_RAW_SECTOR];
    CHECK(d != NULL && discRead(d, 0, s) && !discRead(d, 2 * 16, s) && discRead(d, 3 * 16, s));
    discClose(d);
    return 0;
}

/* ---- "<file>#N" (cdImagePathDisc, as cd_internal.h has it) ---- */

static int pathDiscChecks(void) {
    char file[64];
    CHECK(cdImagePathDisc("a.pbp#0", file, sizeof file) == 0 && strcmp(file, "a.pbp") == 0);
    CHECK(cdImagePathDisc("a.pbp#6", file, sizeof file) == 0 && strcmp(file, "a.pbp") == 0);
    CHECK(cdImagePathDisc("a.pbp#05", file, sizeof file) == 5 && strcmp(file, "a.pbp") == 0);
    CHECK(cdImagePathDisc("a.pbp#123", file, sizeof file) == 1 && strcmp(file, "a.pbp#123") == 0);
    CHECK(cdImagePathDisc("disc2", file, sizeof file) == 1 && strcmp(file, "disc2") == 0);
    CHECK(cdImagePathDisc("#2", file, sizeof file) == 1 && strcmp(file, "#2") == 0);
    memset(file, 'x', sizeof file);
    CHECK(cdImagePathDisc(NULL, file, sizeof file) == 1 && file[0] == '\0');
    /* A buffer of 4: the file's first 3 bytes and a NUL, nothing written past it. */
    memset(file, 'x', sizeof file);
    CHECK(cdImagePathDisc("a.pbp#2", file, 4) == 2 && memcmp(file, "a.p", 4) == 0 && file[4] == 'x');
    return 0;
}

/* ---- .chd fixtures ---- */

static int copyChdWithMetadataEdit(const char* src, const char* dst, const char* oldText, const char* newText) {
    size_t length = strlen(oldText);
    if (strlen(newText) != length) return 0;
    size_t size;
    uint8_t* bytes = SDL_LoadFile(src, &size);
    if (bytes == NULL) return 0;
    int saved = 0;
    for (size_t i = 0; i + length <= size; i++) {
        if (memcmp(bytes + i, oldText, length) == 0) {
            memcpy(bytes + i, newText, length);
            saved = SDL_SaveFile(dst, bytes, size);
            break;
        }
    }
    SDL_free(bytes);
    return saved;
}

/* How many of an opened image's sectors do not read; -1 when it was refused at once. */
static int unreadable(const char* path) {
    CdDisc* d = discOpen(path);
    if (d == NULL) return -1;
    uint8_t s[CD_RAW_SECTOR];
    int failed = 0;
    for (int lba = 0; lba < discSectorCount(d); lba++) failed += !discRead(d, lba, s);
    discClose(d);
    return failed;
}

/* A .chd with one field of its header (version 5, big-endian) set to what no real file has: refused when opened, or
 * its reads fail; never a crash. */
static int craftedHeaders(const char* src, const char* dir) {
    static const struct {
        const char* what;
        size_t at;
        int bytes;
        uint64_t value;
    } fields[] = {
        {"header length 0", 8, 4, 0},           {"header length, all ones", 8, 4, UINT32_MAX},
        {"version 99", 12, 4, 99},              {"an unknown codec", 16, 4, 0x78787878},
        {"size, all ones", 32, 8, UINT64_MAX},  {"map past the end", 40, 8, 1ull << 40},
        {"map, all ones", 40, 8, UINT64_MAX},   {"metadata, all ones", 48, 8, UINT64_MAX},
        {"hunks of 0 bytes", 56, 4, 0},         {"hunks, all ones", 56, 4, UINT32_MAX},
        {"units of 0 bytes", 60, 4, 0},
    };
    size_t size;
    uint8_t* bytes = SDL_LoadFile(src, &size);
    CHECK(bytes != NULL && size > 124);
    char path[1024];
    snprintf(path, sizeof path, "%s/crafted.chd", dir);
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        uint8_t kept[8];
        memcpy(kept, bytes + fields[i].at, 8);
        for (int b = 0; b < fields[i].bytes; b++) {
            bytes[fields[i].at + b] = (uint8_t)(fields[i].value >> (8 * (fields[i].bytes - 1 - b)));
        }
        CHECK(SDL_SaveFile(path, bytes, size));
        int failed = unreadable(path);
        if (failed == 0) fprintf(stderr, "%s: read as if nothing was wrong\n", fields[i].what);
        CHECK(failed != 0);
        memcpy(bytes + fields[i].at, kept, 8);
    }
    SDL_free(bytes);
    return 0;
}

/* A byte of the compressed data changed, at places all over the file, for each codec: the sector it belongs to does
 * not read, or the image is refused; never a crash, and never other data than the image's own. */
static int damagedHunks(const char* dir) {
    static const char* fixtures[] = {"synthetic.chd", "synthetic-cdzs.chd", "synthetic-zstd.chd", "synthetic-zlib.chd"};
    char path[1100], bad[1024];
    snprintf(bad, sizeof bad, "%s/damaged.chd", dir);
    for (size_t i = 0; i < sizeof fixtures / sizeof fixtures[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", XG_CD_FIXTURES, fixtures[i]);
        size_t size;
        uint8_t* bytes = SDL_LoadFile(path, &size);
        CHECK(bytes != NULL && size > 4096);
        int noticed = 0, tries = 0;
        for (size_t at = 2048; at < size; at += size / 24 + 1, tries++) {
            bytes[at] ^= 0x5A;
            CHECK(SDL_SaveFile(bad, bytes, size));
            noticed += unreadable(bad) != 0;
            bytes[at] ^= 0x5A;
        }
        SDL_free(bytes);
        CHECK(tries >= 20 && noticed >= tries * 3 / 4);
    }
    return 0;
}

static int chdChecks(const char* dir) {
    char cue[1024];
    CHECK(writeSynthetic(dir, 0, FILE_SECTORS, "synthetic"));
    snprintf(cue, sizeof cue, "%s/synthetic.cue", dir);
    static const char* fixtures[] = {"synthetic.chd", "synthetic-cdzs.chd", "synthetic-zstd.chd", "synthetic-zlib.chd"};
    for (size_t i = 0; i < sizeof fixtures / sizeof fixtures[0]; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", XG_CD_FIXTURES, fixtures[i]);
        CHECK(sameDisc(path, cue));
    }
    char path[1100];
    snprintf(path, sizeof path, "%s/synthetic.chd#2", XG_CD_FIXTURES);
    CHECK(refused(path, "one disc, not a disc 2"));
    CHECK(cdImageDiscs(path) == 0);
    snprintf(path, sizeof path, "%s/synthetic.chd", XG_CD_FIXTURES);
    CHECK(cdImageDiscs(path) == 1);
    CdDisc* d = discOpen(path);
    CHECK(d != NULL && discTrackCount(d) == 3 && discTrackStart(d, 1) == DATA + PREGAP2 &&
          discTrackStart(d, 2) == DATA + PREGAP2 + AUDIO2 + PREGAP3);
    discClose(d);
    char bad[1024];
    snprintf(bad, sizeof bad, "%s/bad-type.chd", dir);
    CHECK(copyChdWithMetadataEdit(path, bad, "TYPE:MODE2_RAW", "TYPE:MODE2_RAX"));
    CHECK(refused(bad, "which the port does not read"));
    snprintf(bad, sizeof bad, "%s/bad-frames.chd", dir);
    CHECK(copyChdWithMetadataEdit(path, bad, "FRAMES:", "FRAMEZ:"));
    CHECK(refused(bad, "says nothing usable"));
    CHECK(craftedHeaders(path, dir) == 0 && damagedHunks(dir) == 0);
    /* A .chd cut short: refused when opened, or its reads fail; never a crash. */
    char cut[1024];
    snprintf(cut, sizeof cut, "%s/cut.chd", dir);
    FILE* in = fopen(path, "rb");
    FILE* out = fopen(cut, "wb");
    CHECK(in != NULL && out != NULL);
    uint8_t buffer[4096];
    size_t n, total = 0;
    while ((n = fread(buffer, 1, sizeof buffer, in)) > 0 && total < 8192) total += fwrite(buffer, 1, n, out);
    fclose(in);
    fclose(out);
    d = discOpen(cut);
    if (d != NULL) {
        uint8_t s[CD_RAW_SECTOR];
        int failed = 0;
        for (int lba = 0; lba < discSectorCount(d); lba++) failed += !discRead(d, lba, s);
        CHECK(failed > 0);
        discClose(d);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[1], "--write-synthetic") == 0) {
        return writeSynthetic(argv[2], 0, FILE_SECTORS, "synthetic") ? 0 : 1;
    }
    if (argc == 3) {
        int same = sameDisc(argv[1], argv[2]);
        printf("%s: %s\n", argv[1], same ? "every sector and track as the reference's" : "DIFFERS");
        return same ? 0 : 1;
    }
    const char* dir = "build/pc/container-fixtures";
    SDL_CreateDirectory(dir);
    if (pathDiscChecks() != 0 || pbpChecks(dir) != 0 || chdChecks(dir) != 0) return 1;
    printf("Disc containers: %d checks passed\n", checks);
    return 0;
}
