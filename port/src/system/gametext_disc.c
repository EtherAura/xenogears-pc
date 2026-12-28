/*
 * Text from a Xenogears image other than the drive's (gametext.h): its file
 * table, its files, its LZSS streams, and where the game keeps its text
 * tables. Images are opened read-only with their own reader (cd/disc.c);
 * the drive, its pair and the game's state are never touched.
 *
 * The text tables (each the format getDialogParamPointer reads: a u32
 * header, u16 offsets from +4, the texts), as the game loads them:
 *   kernel        01/07, LZSS, an offset bundle (u32 n, u32 offsets): each
 *                 member a table (setupPrintDialogTextVar; member 27 is the
 *                 name entry's code table)
 *   menu          10/01 and 10/02: offset bundles of LZSS members
 *                 (m_801C65F4.c: the labels are 10/01's 4th, the
 *                 descriptions 10/02's)
 *   battle common 0C/03: an offset bundle of LZSS members (the battle's item
 *                 and attack names: its 16th and 38th; bld_801E4048.c)
 *   battle set    0D/2+2n: the enemy set's strings at the u16 at +0x30
 *   world         24/2C+0Bc: LZSS, its place texts at the u32 at +0x1C
 *                 (finalizeWorldMapFileLoading)
 *   battle event  20/02: pairs of LZSS members, script then dialogue
 *                 (battleEventEntry). Some pairs have no dialogue.
 *   field         04/B8+2n: section 7 (dialogue), section 5 (scripts)
 * Measured on the four retail images: every one of these parses as a table.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd_internal.h"
#include "cd/verify.h"
#include "common.h"
#include "gametext.h"
#include "pc_gametext.h"

#define RAW_SECTOR 2352
#define USER_OFFSET 24
#define USER_SIZE 2048
#define FILE_MAX (16 << 20)
#define FILE_SLACK 16

struct GtImage {
    CdDisc* disc;
    char path[4096];
    CdImageInfo info;
    uint8_t table[CD_FILE_TABLE_BYTES];
    uint8_t dirs[CD_DIRECTORY_BYTES];
};

static uint32_t le32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint16_t le16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static int readUser(GtImage* im, int lba, int sectors, uint8_t* out) {
    uint8_t raw[RAW_SECTOR];
    for (int i = 0; i < sectors; i++) {
        if (!discRead(im->disc, lba + i, raw)) return 0;
        memcpy(out + i * USER_SIZE, raw + USER_OFFSET, USER_SIZE);
    }
    return 1;
}

GtImage* gtImageOpen(const char* path, char* why, size_t size) {
    GtImage* im = calloc(1, sizeof(*im));
    if (im == NULL) return NULL;
    im->disc = path && *path ? discOpen(path) : NULL;
    if (!im->disc) {
        if (size) snprintf(why, size, "%s", path && *path ? discLastError() : "Choose a text image.");
        free(im);
        return NULL;
    }
    if (!cdReadImageIndex(im->disc, 1, &im->info, im->table, im->dirs, why, size)) {
        gtImageClose(im);
        return NULL;
    }
    snprintf(im->path, sizeof(im->path), "%s", path);
    return im;
}

void gtImageClose(GtImage* im) {
    if (im == NULL) return;
    if (im->disc != NULL) discClose(im->disc);
    free(im);
}

const char* gtImagePath(const GtImage* im) { return im ? im->path : ""; }
const char* gtImageRegion(const GtImage* im) { return im ? im->info.region : ""; }
int gtImageDisc(const GtImage* im) { return im ? im->info.disc : 0; }
int gtImageRelease(const GtImage* im) { return im && im->info.release; }
const char* gtImageLanguage(const GtImage* im) { return im ? im->info.language : NULL; }
int gtImageAtelierFrench(const GtImage* im) { return im && im->info.atelierFrench; }
int gtImageJ2cChinese(const GtImage* im) { return im && im->info.j2cChinese; }
int gtImageMegeraRussian(const GtImage* im) { return im && im->info.megeraRussian; }

/* An edition's identity without reading the image whole: its release and disc, its file table and
 * directories (a file grown, shrunk or moved) and its font (a translation's own letters), FNV-1a 64.
 * The same image by another path, or a copy of it, has the same; a translation almost always differs. */
uint64_t gtImageIdentity(GtImage* im) {
    if (im == NULL) return 0;
    uint64_t h = 0xCBF29CE484222325ull;
    const uint8_t head[3] = {(uint8_t)im->info.disc, (uint8_t)im->info.region[0], (uint8_t)im->info.region[1]};
    const struct { const uint8_t* p; size_t n; } parts[] = {
        {head, sizeof head}, {im->table, sizeof im->table}, {im->dirs, sizeof im->dirs}};
    for (size_t k = 0; k < sizeof parts / sizeof parts[0]; k++)
        for (size_t i = 0; i < parts[k].n; i++) h = (h ^ parts[k].p[i]) * 0x100000001B3ull;
    int size = 0;
    uint8_t* font = gtImageFont(im, &size);
    for (int i = 0; font != NULL && i < size; i++) h = (h ^ font[i]) * 0x100000001B3ull;
    free(font);
    return h;
}

/* Megera's narrow lower case (GT_MEGERA_NARROW_FROM), besides the game's (codes below the header's narrow count). */
void gtImageFontWidths(const GtImage* im, GtFont* f) {
    if (!gtImageMegeraRussian(im) || f == NULL) return;
    f->narrowFrom = GT_MEGERA_NARROW_FROM - f->first;
    f->narrowTo = GT_MEGERA_NARROW_TO - f->first;
}

/* File `file` (from 1) of directory `dir`, whole sectors (an LZSS stream may
 * run into the padding, as the game's loader reads it). */
uint8_t* gtImageFile(GtImage* im, int dir, int file, int* size) {
    *size = 0;
    if (im == NULL || dir < 0 || dir >= USER_SIZE / 2 || file < 1) return NULL;
    unsigned base = le16(im->dirs + 2 * dir);
    if (base == 0 || base == 0xFFFF) return NULL;
    unsigned entry = base - 1 + (unsigned)file - 1;
    if (entry >= (unsigned)im->info.entries) return NULL;
    const uint8_t* e = im->table + entry * 7;
    unsigned lba = e[0] | e[1] << 8 | e[2] << 16;
    int32_t bytes = (int32_t)le32(e + 3);
    if (lba == 0xFFFFFF || bytes <= 0 || bytes > FILE_MAX) return NULL;
    int sectors = (bytes + USER_SIZE - 1) / USER_SIZE;
    uint8_t* out = malloc((size_t)sectors * USER_SIZE + FILE_SLACK);
    if (out == NULL || !readUser(im, (int)lba, sectors, out)) {
        free(out);
        return NULL;
    }
    memset(out + sectors * USER_SIZE, 0, FILE_SLACK);
    *size = sectors * USER_SIZE;
    return out;
}

/* The game's LZSS (tools/xenofs.py describes it): u32 size, then groups of
 * eight items under a flag byte (LSB first): 0 a literal, 1 a u16 back
 * reference (12-bit distance, length + 3 in the top 4 bits). */
uint8_t* gtLzss(const uint8_t* src, int size, int* outSize) {
    *outSize = 0;
    if (src == NULL || size < 4) return NULL;
    uint32_t n = le32(src);
    if (n == 0 || n > FILE_MAX) return NULL;
    uint8_t* out = malloc(n + 16);
    if (out == NULL) return NULL;
    uint32_t o = 0;
    int i = 4;
    while (o < n && i < size) {
        int flags = src[i++];
        for (int k = 0; k < 8 && o < n; k++, flags >>= 1) {
            if (flags & 1) {
                if (i + 1 >= size) goto bad;
                int ref = src[i] | src[i + 1] << 8;
                i += 2;
                uint32_t dist = (uint32_t)(ref & 0xFFF), len = (uint32_t)(ref >> 12) + 3;
                if (dist == 0 || dist > o) goto bad;
                for (uint32_t j = 0; j < len && o < n; j++, o++) out[o] = out[o - dist];
            } else {
                if (i >= size) goto bad;
                out[o++] = src[i++];
            }
        }
    }
    if (o != n) goto bad;
    memset(out + n, 0, 16);
    *outSize = (int)n;
    return out;
bad:
    free(out);
    return NULL;
}

uint8_t* gtFieldSection(GtImage* im, int field, int section, int* size) {
    *size = 0;
    if (field < 0 || field >= 730 || section < 0 || section >= 9) return NULL;
    int bytes;
    uint8_t* arch = gtImageFile(im, 4, 0xB8 + 2 * field, &bytes);
    if (arch == NULL || bytes < 0x154) {
        free(arch);
        return NULL;
    }
    uint32_t want = le32(arch + 0x10C + 4 * section), at = le32(arch + 0x130 + 4 * section);
    uint8_t* out = NULL;
    if (want != 0 && at < (uint32_t)bytes - 4) out = gtLzss(arch + at, bytes - (int)at, size);
    free(arch);
    return out;
}

/* 737's J2C font as the stock format: its glyphs are 13 bytes, which its printer (0x80018D70 in its 00/02)
 * unpacks to the stock 22 (pc_gametext.h pcFontUnpackGlyph, which the port's printer uses too, playing its
 * discs). The header's +6 (where the lead pages start) counts the same glyphs. */
uint8_t* gtFontUnpackJ2c(const uint8_t* packed, int size, int* outSize) {
    *outSize = 0;
    if (packed == NULL || size < 14) return NULL;
    int at = le16(packed + 2), lead = le16(packed + 4), first = le16(packed + 12);
    if (at < 14 || at >= size || first < 0x10 || lead > 0xFF || !pcFontPacked(lead, le16(packed + 6), first))
        return NULL;
    int count = (size - at) / 13;
    uint8_t* out = malloc((size_t)at + (size_t)count * 22 + 16);
    if (out == NULL) return NULL;
    memcpy(out, packed, (size_t)at);
    out[6] = (uint8_t)((lead - first) * 22);
    out[7] = (uint8_t)((lead - first) * 22 >> 8);
    for (int g = 0; g < count; g++) {
        u16 rows[11];
        uint8_t* row = out + at + 22 * g;
        pcFontUnpackGlyph(packed + at + 13 * g, rows);
        for (int r = 0; r < 11; r++) {
            row[2 * r] = (uint8_t)rows[r];
            row[2 * r + 1] = (uint8_t)(rows[r] >> 8);
        }
    }
    memset(out + at + count * 22, 0, 16);
    *outSize = at + count * 22;
    return out;
}

/* 737's Chinese patch leaves 01/06 as it was: its executable keeps a copy of the file table's first entries
 * (00/02 from +0x804, the game's discFileTable at 0x80010004), and there 01/06's entry names a font of its own,
 * LZSS like the disc's, in the place of a file the game no longer reads (12/03 on Disc 1). */
static uint8_t* j2cFont(GtImage* im, int* size) {
    *size = 0;
    unsigned base = le16(im->dirs + 2);
    if (base == 0 || base == 0xFFFF) return NULL;
    unsigned entry = base - 1 + 6 - 1;
    int exeBytes;
    uint8_t* exe = gtImageFile(im, 0, 2, &exeBytes);
    if (exe == NULL || 0x804 + (entry + 1) * 7 > (unsigned)exeBytes) {
        free(exe);
        return NULL;
    }
    const uint8_t* e = exe + 0x804 + entry * 7;
    unsigned lba = e[0] | e[1] << 8 | e[2] << 16;
    int32_t bytes = (int32_t)le32(e + 3);
    free(exe);
    if (bytes <= 0 || bytes > FILE_MAX || lba >= (unsigned)im->info.sectors) return NULL;
    int sectors = (bytes + USER_SIZE - 1) / USER_SIZE;
    if ((unsigned)sectors > (unsigned)im->info.sectors - lba) return NULL;
    uint8_t* raw = malloc((size_t)sectors * USER_SIZE);
    if (raw == NULL || !readUser(im, (int)lba, sectors, raw)) {
        free(raw);
        return NULL;
    }
    int packedSize;
    uint8_t* packed = gtLzss(raw, sectors * USER_SIZE, &packedSize);
    free(raw);
    uint8_t* out = gtFontUnpackJ2c(packed, packedSize, size);
    free(packed);
    return out;
}

uint8_t* gtImageFont(GtImage* im, int* size) {
    *size = 0;
    if (im != NULL && im->info.j2cChinese) return j2cFont(im, size);
    int bytes;
    uint8_t* file = gtImageFile(im, 1, 6, &bytes);
    uint8_t* out = file ? gtLzss(file, bytes, size) : NULL;
    free(file);
    return out;
}

/* loadInitialGameState reads ten u16 character codes per slot from 10/03, terminated by 15.
 * Member 28 of the kernel (01/07) maps a code to one or two bytes in this release's font.
 * It is a raw code table, not a table of strings like the other members. */
static void partyNames(const uint8_t* state, int bytes, const uint8_t* kernel, int size,
                       uint8_t out[GT_PARTY_MEMBERS][GT_PARTY_BYTES]) {
    memset(out, 0, GT_PARTY_MEMBERS * GT_PARTY_BYTES);
    if (!state || bytes < GT_PARTY_MEMBERS * 20 || !kernel || size < 30 * 4) return;
    uint32_t count = le32(kernel), start = le32(kernel + 28 * 4), end = le32(kernel + 29 * 4);
    if (count < 29 || count > 512 || start < (count + 1) * 4 || start >= end || end > (uint32_t)size) return;
    for (int member = 0; member < GT_PARTY_MEMBERS; member++) {
        uint8_t name[GT_PARTY_BYTES];
        int n = 0;
        for (int i = 0; i < 10; i++) {
            unsigned code = le16(state + member * 20 + i * 2);
            if (code == 15) {
                memcpy(out[member], name, (size_t)n);
                break;
            }
            if (code >= (end - start) / 2) break;
            const uint8_t* glyph = kernel + start + code * 2;
            if ((glyph[0] ? glyph[0] : glyph[1]) < 0x10 || glyph[0] == 0xFF) break;
            if (glyph[0]) name[n++] = glyph[0];
            name[n++] = glyph[1];
        }
    }
}

void gtImagePartyNames(GtImage* image, uint8_t out[GT_PARTY_MEMBERS][GT_PARTY_BYTES]) {
    int bytes, packedSize, size;
    uint8_t* state = gtImageFile(image, 0x10, 3, &bytes);
    uint8_t* packed = gtImageFile(image, 1, 7, &packedSize);
    uint8_t* kernel = gtLzss(packed, packedSize, &size);
    partyNames(state, bytes, kernel, size, out);
    free(kernel);
    free(packed);
    free(state);
}

/* ---- text tables ------------------------------------------------------------------------- */

/* Entries: the header's u16 + 1 when the offsets hold that many, else as
 * many as fit before the first text. Offsets may repeat (an empty entry,
 * or one text for two) but never go back or out of the table; with
 * `anyOrder` they may go back, and the lowest bounds the offsets. */
static int parseTable(const uint8_t* base, int size, GtTable* t, int anyOrder) {
    memset(t, 0, sizeof(*t));
    if (base == NULL || size < 7) return 0;
    int first = le16(base + 4), count = le16(base) + 1;
    if (first < 6 || first >= size) return 0;
    /* only the header's entries: a field's window sizes follow its offsets */
    for (int i = 1; anyOrder && i < count && 4 + 2 * i < first; i++) {
        int o = le16(base + 4 + 2 * i);
        if (o >= 6 && o < first) first = o;
    }
    int fit = (first - 4) / 2;
    if (count > fit) count = fit;
    int prev = first;
    for (int i = 0; i < count; i++) {
        int o = le16(base + 4 + 2 * i);
        if ((o < prev && !anyOrder) || o >= size || o < first) return 0;
        prev = o;
    }
    t->base = base;
    t->size = size;
    t->count = count;
    return 1;
}
int gtTableParse(const uint8_t* base, int size, GtTable* t) { return parseTable(base, size, t, 0); }
int gtTableParseAnyOrder(const uint8_t* base, int size, GtTable* t) { return parseTable(base, size, t, 1); }

/* 737's Chinese patch shares and reorders its texts: offsets go back in 286 of Disc 1's fields (as the game's
 * getDialogParamPointer reads them, any order works). Its tables are read in any order; other images' are not. */
int gtImageTableParse(const GtImage* im, const uint8_t* base, int size, GtTable* t) {
    return im != NULL && im->info.j2cChinese ? gtTableParseAnyOrder(base, size, t) : gtTableParse(base, size, t);
}

/* A source's table numbers its texts as the running release's table does when
 * it has as many entries. Measured on the four retail images: every text
 * table has as many entries in both releases but battle set 152 (0D/152, the
 * Urobolus fight), where JP counts down from 5 (entries 11 to 16) and US from
 * 2 (11 to 13), so every later text is 3 entries later in JP (64 entries, US
 * 61); the tables with as many entries hold the same texts in the same order
 * (their codes differ only in line breaks, a name escape, and descriptions
 * one release leaves blank). Each translation image here (German, Spanish,
 * French, Italian, Russian; 737's Chinese) has its base release's counts, but
 * the Chinese world map list: one list of 41 places for every world map,
 * where the last two (24/209, 24/220) have 40, the 27th of them standing for
 * two places, the rest one earlier. A table that does not fit keeps the
 * disc's texts. */
int gtTableFits(int entries, const GtTable* source) {
    return source != NULL && source->count > 0 && source->count == entries;
}

/* Entry `index`: from its offset to the table's end (4 KB at most); where
 * it ends is for a reader of its codes to find (an escape's operand or a
 * two-byte character's second byte may be 0, the end code). */
const uint8_t* gtTableEntry(const GtTable* t, int index, int* length) {
    *length = 0;
    if (t == NULL || t->base == NULL || index < 0 || index >= t->count) return NULL;
    int o = le16(t->base + 4 + 2 * index);
    *length = t->size - o < 4096 ? t->size - o : 4096;
    return t->base + o;
}

/* A field's window sizes, two bytes an entry after the offsets: all of them
 * are within the table, or none is given (they may overlap the texts). */
const uint8_t* gtTableWindowSizes(const GtTable* t) {
    if (t == NULL || t->base == NULL || 4 + 4 * t->count > t->size) return NULL;
    return t->base + 4 + 2 * t->count;
}

uint64_t gtFingerprint(const uint8_t* base, int size) {
    uint64_t h = 0xCBF29CE484222325ull;
    int first = le16(base + 4);
    int head = first < 132 ? first : 132;
    if (size >= 0 && head > size) head = size;
    for (int i = 0; i < head; i++) h = (h ^ base[i]) * 0x100000001B3ull;
    for (int i = 0; i < 256 && (size < 0 || first + i < size); i++) {
        uint8_t c = base[first + i];
        h = (h ^ c) * 0x100000001B3ull;
        if (c == 0) break;
    }
    return h;
}

int gtKeyCategory(const GtKey* k) {
    switch (k->kind) {
    case GT_KIND_KERNEL:
        if (k->member == 28 || k->member == 50) return -1; /* the code table (27), the buttons (49) */
        return k->member == 19 ? GT_BATTLE : GT_NAMES;     /* 18: the battle's labels */
    case GT_KIND_MENU:
        return GT_MENUS;
    case GT_KIND_BATTLE_COMMON:
    case GT_KIND_BATTLE_SET:
        return GT_BATTLE;
    case GT_KIND_WORLD:
    case GT_KIND_BATTLE_EVENT:
        return GT_DIALOGUE;
    default:
        return -1;
    }
}

/* Each kind's files (in its directory). */
static const struct {
    int dir, first, step, count, compressed, bundle;
} kinds[GT_KINDS] = {
    [GT_KIND_KERNEL] = {0x01, 7, 1, 1, 1, 1},
    [GT_KIND_MENU] = {0x10, 1, 1, 2, 0, 1},
    [GT_KIND_BATTLE_COMMON] = {0x0C, 3, 1, 1, 0, 1},
    [GT_KIND_BATTLE_SET] = {0x0D, 2, 2, 76, 0, 0},
    [GT_KIND_WORLD] = {0x24, 0x2C, 0x0B, 17, 1, 0},
    [GT_KIND_BATTLE_EVENT] = {0x20, 2, 1, 1, 0, 1},
};

typedef struct {
    GtVisit visit;
    void* user;
    GtKey key;
} Rekeyed;
static void visitRekeyed(void* user, const GtKey* key, const uint8_t* table, int size) {
    (void)key;
    Rekeyed* r = user;
    r->visit(r->user, &r->key, table, size);
}

/* The file's tables: visit(user, key, table, size), each member's own copy. */
static int fileTables(GtImage* im, int kind, int file, int onlyMember, GtVisit visit, void* user) {
    int bytes, visited = 0;
    if (kind == GT_KIND_WORLD && im->info.j2cChinese) {
        Rekeyed r = {visit, user, {kind, file, 0}};
        return fileTables(im, GT_KIND_KERNEL, kinds[GT_KIND_KERNEL].first, GT_J2C_WORLD_MEMBER, visitRekeyed, &r);
    }
    int battleEvent = kind == GT_KIND_BATTLE_EVENT;
    uint8_t* raw = gtImageFile(im, kinds[kind].dir, file, &bytes);
    if (raw == NULL) return 0;
    uint8_t* data = raw;
    int size = bytes;
    if (kinds[kind].compressed) {
        data = gtLzss(raw, bytes, &size);
        free(raw);
        raw = NULL;
        if (data == NULL) return 0;
    }
    GtKey key = {kind, file, 0};
    GtTable t;
    if (kinds[kind].bundle) {
        uint32_t n = size >= 8 ? le32(data) : 0;
        if (n == 0 || n > 512 || 4 + 4 * n > (uint32_t)size) n = 0;
        for (uint32_t m = 1; m <= n; m++) {
            if (onlyMember && (int)m != onlyMember) continue;
            if (battleEvent && (m & 1)) continue; /* script */
            if (kind == GT_KIND_KERNEL && m == GT_J2C_WORLD_MEMBER && im->info.j2cChinese && visit != visitRekeyed)
                continue;
            uint32_t at = le32(data + 4 * m);
            if (at >= (uint32_t)size) continue;
            uint32_t end = m < n ? le32(data + 4 * (m + 1)) : (uint32_t)size;
            if (battleEvent && (at < 4 + 4 * n || end <= at || end > (uint32_t)size)) continue;
            if (end < at || end > (uint32_t)size) end = (uint32_t)size;
            key.member = (int)m;
            if (kinds[kind].compressed) {
                /* members of a decompressed bundle are the tables themselves */
                if (gtImageTableParse(im, data + at, (int)(end - at), &t)) {
                    visit(user, &key, data + at, (int)(end - at));
                    visited++;
                }
            } else {
                int n2;
                /* The last LZSS group can read into the next script. Beyond
                 * the final sector gtImageFile supplies FILE_SLACK zeros. */
                int limit = battleEvent ? (int)end + FILE_SLACK : size;
                uint8_t* member = gtLzss(data + at, limit - (int)at, &n2);
                if (member != NULL && gtImageTableParse(im, member, n2, &t)) {
                    visit(user, &key, member, n2);
                    visited++;
                }
                free(member);
            }
        }
    } else {
        uint32_t at = kind == GT_KIND_BATTLE_SET ? (size > 0x32 ? le16(data + 0x30) : 0)
                                                 : (size > 0x20 ? le32(data + 0x1C) : 0);
        if (at > 0 && at < (uint32_t)size && gtImageTableParse(im, data + at, size - (int)at, &t)) {
            visit(user, &key, data + at, size - (int)at);
            visited++;
        }
    }
    free(data);
    return visited;
}

uint8_t* gtImageMember(GtImage* im, int dir, int file, int member, int* size) {
    int bytes;
    *size = 0;
    uint8_t* data = gtImageFile(im, dir, file, &bytes);
    if (data == NULL) return NULL;
    uint32_t n = bytes >= 8 ? le32(data) : 0;
    uint8_t* out = NULL;
    if (member >= 1 && (uint32_t)member <= n && n <= 512 && 4 + 4 * n <= (uint32_t)bytes) {
        uint32_t at = le32(data + 4 * member);
        uint32_t end = (uint32_t)member < n ? le32(data + 4 * (member + 1)) : (uint32_t)bytes;
        /* with what follows it in the file: an LZSS stream may end in the
         * middle of a group, its last items read from the next member's
         * bytes (the game's decoder stops at the size it wrote) */
        uint32_t keep = (uint32_t)bytes - at < (end - at) + GT_MEMBER_SLACK ? (uint32_t)bytes - at
                                                                             : (end - at) + GT_MEMBER_SLACK;
        if (at < end && end <= (uint32_t)bytes && (out = calloc(1, (end - at) + GT_MEMBER_SLACK)) != NULL) {
            memcpy(out, data + at, keep);
            *size = (int)(end - at);
        }
    }
    free(data);
    return out;
}

int gtImageTables(GtImage* im, GtVisit visit, void* user) {
    int n = 0;
    for (int kind = 0; kind < GT_KINDS; kind++) {
        for (int i = 0; i < kinds[kind].count; i++) {
            n += fileTables(im, kind, kinds[kind].first + i * kinds[kind].step, 0, visit, user);
        }
    }
    return n;
}

typedef struct {
    uint8_t* copy;
    int size;
} OneTable;

static void keepOne(void* user, const GtKey* key, const uint8_t* table, int size) {
    (void)key;
    OneTable* one = user;
    if (one->copy != NULL) return;
    one->copy = malloc((size_t)size + 16);
    if (one->copy == NULL) return;
    memcpy(one->copy, table, (size_t)size);
    memset(one->copy + size, 0, 16);
    one->size = size;
}

uint8_t* gtImageTable(GtImage* im, const GtKey* key, int* size) {
    OneTable one = {NULL, 0};
    *size = 0;
    if (key == NULL || key->kind < 0 || key->kind >= GT_KINDS) return NULL;
    if (kinds[key->kind].bundle && key->member <= 0) return NULL;
    fileTables(im, key->kind, key->file, key->member, keepOne, &one);
    *size = one.size;
    return one.copy;
}
