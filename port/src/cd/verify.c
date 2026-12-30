#include "verify.h"
#include "cd_internal.h"
#include "../system/env.h"
#include "../system/l10n.h" /* N_: the reasons, translated where they are shown (setup.c) */
#include "../../third_party/rcheevos/src/rhash/md5.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static unsigned u16(const uint8_t* p) {
    return p[0] | (unsigned)p[1] << 8;
}
static uint32_t u32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
/* "DS01_XENOGEARS" or "DS02_XENOGEARS": the disc identity at the start of sector 23's user data. */
static int isIdentity(const uint8_t* id) {
    return !memcmp(id, "DS0", 3) && (id[3] == '1' || id[3] == '2') && !memcmp(id + 4, "_XENOGEARS", 10);
}

/* `n` bytes at `offset`: 1, 0 past the end, -1 on a read failure. */
static int readAt(FILE* fp, Sint64 size, Sint64 offset, uint8_t* out, size_t n) {
    if (offset + (Sint64)n > size) return 0;
    if (fseek(fp, (long)offset, SEEK_SET) != 0 || fread(out, 1, n, fp) != n) return -1;
    return 1;
}

static int imageKind(const char* path);
static int sheetKind(const CdCueFiles* files, size_t first) {
    if (files->unreadable) return CD_REFUSED_UNREADABLE;
    for (size_t i = first; i < files->count; i++)
        if (imageKind(files->paths[i]) == CD_REFUSED_COOKED) return CD_REFUSED_COOKED;
    return CD_REFUSED_OTHER;
}

void cdFreeCueFiles(CdCueFiles* files) {
    for (size_t i = 0; i < files->count; i++) free(files->paths[i]);
    free(files->paths);
}

static int compareTrack(const void* a, const void* b) {
    const char *x = *(char* const*)a, *y = *(char* const*)b;
#ifdef _WIN32
    return SDL_strcasecmp(x, y);
#else
    return strcmp(x, y);
#endif
}

int cdIsCueTrack(CdCueFiles* files, const char* path) {
    if (!files->count) return 0;
    if (!files->sorted) {
        qsort(files->paths, files->count, sizeof *files->paths, compareTrack);
        files->sorted = 1;
    }
#ifdef _WIN32
    char name[4096];
    SDL_strlcpy(name, path, sizeof name);
    for (char* p = name; *p; p++) if (*p == '\\') *p = '/';
    path = name;
#endif
    return bsearch(&path, files->paths, files->count, sizeof *files->paths, compareTrack) != NULL;
}

int cdRefusedImageKind(const char* path) {
    if (!path || !*path) return CD_REFUSED_UNREADABLE;
    size_t n = strlen(path);
    if (n > 4 && !SDL_strcasecmp(path + n - 4, ".cue")) {
        CdCueFiles files = {0};
        discClose(discOpenQuiet(path, &files));
        int kind = sheetKind(&files, 0);
        cdFreeCueFiles(&files);
        return kind;
    }
    char file[4096];
    FILE* fp;
    /* For "<file>#2" the container magic is in <file>. Ordinary paths need only the one open below. */
    if (cdImagePathDisc(path, file, sizeof file) > 0 && strcmp(file, path) && (fp = fopen(file, "rb")) != NULL) {
        int kind = cdContainerKind(fp);
        fclose(fp);
        if (kind != CD_CONTAINER_NONE) return CD_REFUSED_OTHER;
    }
    return imageKind(path);
}

/* An image file (not a sheet): raw or MODE2/2336 Xenogears, cooked Xenogears, foreign or unreadable. The identity
 * (sector 23's user data) says which, where sectors of each size keep it: Xenogears whatever else was wrong, the length
 * and the volume descriptor included. */
static int imageKind(const char* path) {
    static const struct { int at, kind; } places[] = {
        {23 * CD_RAW_SECTOR + 24, CD_REFUSED_OTHER}, {23 * 2048, CD_REFUSED_COOKED}, {23 * 2336 + 8, CD_REFUSED_OTHER},
    };
    SDL_PathInfo pathInfo;
    if (!SDL_GetPathInfo(path, &pathInfo) || pathInfo.type != SDL_PATHTYPE_FILE)
        return CD_REFUSED_UNREADABLE;
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) return CD_REFUSED_UNREADABLE;
    if (cdContainerKind(fp) != CD_CONTAINER_NONE) {
        fclose(fp);
        return CD_REFUSED_OTHER; /* the container reader's own reason stands */
    }
    Sint64 size = (Sint64)pathInfo.size;
    int kind = CD_REFUSED_FOREIGN;
    for (size_t i = 0; kind == CD_REFUSED_FOREIGN && i < SDL_arraysize(places); i++) {
        uint8_t id[14];
        int got = readAt(fp, size, places[i].at, id, sizeof id);
        if (got < 0) kind = CD_REFUSED_UNREADABLE;
        else if (got && isIdentity(id)) kind = places[i].kind;
    }
    fclose(fp);
    return kind;
}

static int error(char* why, size_t size, const char* text) {
    if (size)
        snprintf(why, size, "%s", text);
    return 0;
}
static int user(CdDisc* d, int lba, uint8_t* out) {
    uint8_t raw[CD_RAW_SECTOR];
    if (lba < 0 || lba >= discSectorCount(d) || !discRead(d, lba, raw) || raw[15] != 2 || (raw[18] & 0x20))
        return 0;
    memcpy(out, raw + 24, 2048);
    return 1;
}
/* A file of the ISO root directory (`name` without its ";1"): its first sector and its length. 0 when the root has
 * none, or a record before it is malformed. */
static int rootFile(CdDisc* d, const char* name, uint32_t* file, uint32_t* length) {
    uint8_t p[2048], dir[2048];
    if (!user(d, 16, p) || p[0] != 1 || memcmp(p + 1, "CD001", 5))
        return 0;
    uint32_t lba = u32(p + 158), bytes = u32(p + 166);
    if (lba >= (unsigned)discSectorCount(d) || bytes == 0 || bytes > 128 * 1024)
        return 0;
    size_t len = strlen(name);
    for (uint32_t done = 0; done < bytes; done += 2048) {
        if (!user(d, (int)lba + (int)(done / 2048), dir))
            return 0;
        unsigned limit = bytes - done < 2048 ? bytes - done : 2048;
        for (unsigned at = 0; at < limit && dir[at]; at += dir[at]) {
            unsigned n = dir[at];
            if (n < 34 || n > limit - at || dir[at + 32] > n - 33)
                return 0;
            if (dir[at + 32] != len + 2 || memcmp(dir + at + 33, name, len) || memcmp(dir + at + 33 + len, ";1", 2))
                continue;
            *file = u32(dir + at + 2);
            *length = u32(dir + at + 10);
            return *file < (unsigned)discSectorCount(d);
        }
    }
    return 0;
}
static int boot(CdDisc* d, char out[32]) {
    uint8_t p[2048];
    uint32_t file, length;
    if (!rootFile(d, "SYSTEM.CNF", &file, &length) || length == 0 || length > 2048 || !user(d, (int)file, p))
        return 0;
    char cnf[2049];
    memcpy(cnf, p, length);
    cnf[length] = 0;
    char* name = strstr(cnf, "cdrom:");
    if (!name)
        return 0;
    name += 6;
    while (*name == '\\' || *name == '/')
        name++;
    unsigned k = 0;
    while (name[k] && name[k] != ';' && name[k] != '\r' && name[k] != '\n' && k < 31) {
        out[k] = name[k];
        k++;
    }
    out[k] = 0;
    return k != 0;
}
int discIsJapanese(CdDisc* d) {
    char name[32];
    return d && boot(d,name) && !strncmp(name,"SLPS_011.",9);
}
/* Measured on Atelier 1.1 standard and undub outputs. Identify the entire
 * file and directory index and its sector count before masking any slots. */
static int atelierIndex(const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc, sectors; uint32_t fileCrc, dirCrc; } editions[] = {
        {1, 305574, 0xbef7a4d9, 0xcb8f1e5b}, {2, 292750, 0x7b4c00ea, 0xcc6fd9e9},
        {1, 305760, 0x0e7474d5, 0xcb8f1e5b}, {2, 292936, 0x5a4771c6, 0xcc6fd9e9},
    };
    if (strcmp(info->region, "US")) return 0;
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (info->disc == editions[i].disc && info->sectors == editions[i].sectors &&
            SDL_crc32(0, table, CD_FILE_TABLE_BYTES) == editions[i].fileCrc &&
            SDL_crc32(0, dirs, CD_DIRECTORY_BYTES) == editions[i].dirCrc) return 1;
    }
    return 0;
}

/* Atelier Traduction's Undub patch 1.01 on the US discs (the English text, with the Japanese voices): code of its
 * own in the same retail-empty entries as its French 1.1 (280 to 381; it hooks getFileStartSector and the SPU transfer
 * _dws to load voices of its own, which the port's code does not), so they read as entries past the image. Measured
 * on both of its images; identified whole, as Atelier's French are, and read with those entries masked. */
static int undubIndex(const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc, sectors; uint32_t fileCrc, dirCrc; } editions[] = {
        {1, 305677, 0xb27aabd3, 0xcb8f1e5b}, {2, 292885, 0x36f7031c, 0xcc6fd9e9},
    };
    if (strcmp(info->region, "US")) return 0;
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (info->disc == editions[i].disc && info->sectors == editions[i].sectors &&
            SDL_crc32(0, table, CD_FILE_TABLE_BYTES) == editions[i].fileCrc &&
            SDL_crc32(0, dirs, CD_DIRECTORY_BYTES) == editions[i].dirCrc) return 1;
    }
    return 0;
}

/* Perfect Works' full presets (all_*: its script with its gameplay and graphics options; xg-g0ra.7) keep code of
 * their own in file-table slots the retail disc leaves empty (283 to 376), which read as entries past the image's end
 * (its loader jumps there: they are code, not files). Measured on all twelve of 0.11.4 and of 0.12.1: two tables a
 * disc (the normal-text presets', and the fast-text and no-graphics ones'), the retail directory tables. Identified
 * whole, as Atelier's are, and read with those entries masked: as a text source, or as a game disc whose data plays
 * on the port's code (its code changes do not apply); the edition's name, or NULL. Its other presets (bug fixes,
 * story mode) keep the release's table rules and are named by their parts (system/perfectworks.c). */
static const char* perfectWorksIndex(const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc, sectors; uint32_t fileCrc, dirCrc; } editions[] = {
        {1, 305561, 0x1fbab9ec, 0xcb8f1e5b}, {1, 305561, 0xde3d7305, 0xcb8f1e5b},
        {2, 292787, 0xda28fe92, 0xcc6fd9e9}, {2, 292787, 0x53aeb278, 0xcc6fd9e9},
        /* 0.12.1 (its xdelta presets on Redump's discs,): the same two tables a disc, laid out as
         * 0.11.4's (entries 283 to 376 past the image), three sectors longer. */
        {1, 305564, 0xf2f81507, 0xcb8f1e5b}, {1, 305564, 0xb8bdff25, 0xcb8f1e5b},
        {2, 292789, 0xc4482747, 0xcc6fd9e9}, {2, 292789, 0x7a157644, 0xcc6fd9e9},
    };
    static const char* const names[] = {"Perfect Works Build 0.11.4", "Perfect Works Build 0.12.1"};
    if (strcmp(info->region, "US")) return NULL;
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (info->disc == editions[i].disc && info->sectors == editions[i].sectors &&
            SDL_crc32(0, table, CD_FILE_TABLE_BYTES) == editions[i].fileCrc &&
            SDL_crc32(0, dirs, CD_DIRECTORY_BYTES) == editions[i].dirCrc) return names[i / 4];
    }
    return NULL;
}

/* Translations of the US release that keep the release's table rules (no code in its slots), named for the player
 * (setup, F1, the start notice): measured on the images their teams' patches make from Redump's US discs (a movie
 * patch, Romhack Hispano's "con videos" or SadNES cITy's, changes no table). Their data plays on the port's code.
 * SadNES cITy's Italian also carries Perfect Works' battle fixes and Japanese controls (the same code): perfectworks.c
 * finds those and plays them as the port's own. */
static int translationName(CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc, sectors; uint32_t fileCrc, dirCrc; const char *name, *language; } editions[] = {
        {1, 305494, 0x138685b8, 0xcb8f1e5b, "Helsionium's German translation 1.03", "de"},
        {2, 307918, 0xae551d31, 0xcc6fd9e9, "Helsionium's German translation 1.03", "de"},
        {1, 305464, 0x91f898ab, 0xcb8f1e5b, "Romhack Hispano's Spanish translation v1", "es"},
        {2, 292674, 0xed7ba342, 0xcc6fd9e9, "Romhack Hispano's Spanish translation v1", "es"},
        {1, 305510, 0xd1c4116f, 0xcb8f1e5b, "SadNES cITy's Italian translation 1.2.1", "it"},
        {2, 307916, 0xf1fa9b16, 0xcc6fd9e9, "SadNES cITy's Italian translation 1.2.1", "it"},
    };
    if (strcmp(info->region, "US")) return 0;
    uint32_t fileCrc = SDL_crc32(0, table, CD_FILE_TABLE_BYTES), dirCrc = SDL_crc32(0, dirs, CD_DIRECTORY_BYTES);
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (info->disc == editions[i].disc && info->sectors == editions[i].sectors &&
            fileCrc == editions[i].fileCrc && dirCrc == editions[i].dirCrc) {
            info->mod = editions[i].name;
            info->language = editions[i].language;
            return 1;
        }
    }
    return 0;
}

/* 737's Chinese translation of the Japanese release (J2C 1.21: a PPF 2.0 patch a disc, made for SLPS-01160/01161)
 * keeps code of its own in file-table entries 280 to 360, which the retail discs leave empty and which read as entries
 * past the image's end. Measured on both patched images; identified whole, as Atelier's are. As a game disc their data
 * plays on the port's code (their code changes do not apply). Their font is not 01/06 (gametext_disc.c reads it).
 * Disc 1 boots a start menu of the patch's own (a new SLPS_011.60, 262144 bytes at the image's end), which loads
 * cdrom:\OMEGA___.__;1: the release's executable under another name, in its place, patched in 684 bytes (J2C_EXE). */
#define J2C_EXE "OMEGA___.__"
static int j2cIndex(const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc, sectors; uint32_t fileCrc, dirCrc; } editions[] = {
        {1, 305357, 0x915933a2, 0xcb8f1e5b}, {2, 310344, 0x225ad46b, 0x66a39725},
    };
    if (strcmp(info->region, "JP")) return 0;
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (info->disc == editions[i].disc && info->sectors == editions[i].sectors &&
            SDL_crc32(0, table, CD_FILE_TABLE_BYTES) == editions[i].fileCrc &&
            SDL_crc32(0, dirs, CD_DIRECTORY_BYTES) == editions[i].dirCrc) return 1;
    }
    return 0;
}

/* RGR Studio's Russian translation of the US release, in Megera's edition (RGdb RUS-01632, edition B: its own discs,
 * booting XENOGEAR.EXE), moved 3214 files and wrote where they went in its executable's copy of the file table only
 * (00/02 from +0x804, the game's discFileTable at 0x80010004); the table at sector 24 is still the retail one.
 * Measured on both of its images:
 * the retail table and directories, its executable whole. The executable's table becomes the image's. As a game disc
 * their data plays on the port's code, read through that table (gamedata.c, cd/boot.c), from XENOGEAR.EXE (exe). */
static int megeraIndex(CdDisc* d, const CdImageInfo* info, uint8_t* table, const uint8_t* dirs) {
    static const struct { int disc; uint32_t fileCrc, dirCrc, exeCrc; } editions[] = {
        {1, 0x0bf6d113, 0xcb8f1e5b, 0x12da4727}, {2, 0x582759d6, 0xcc6fd9e9, 0x877754d6},
    };
    enum { EXE_BYTES = 303104, EXE_TABLE = 0x804 };
    size_t k = 0;
    while (k < SDL_arraysize(editions) &&
           (info->disc != editions[k].disc || SDL_crc32(0, table, CD_FILE_TABLE_BYTES) != editions[k].fileCrc ||
            SDL_crc32(0, dirs, CD_DIRECTORY_BYTES) != editions[k].dirCrc))
        k++;
    if (k == SDL_arraysize(editions)) return 0;
    unsigned entry = u16(dirs) - 1 + 2 - 1; /* 00/02 */
    const uint8_t* e = table + entry * 7;
    unsigned lba = e[0] | (unsigned)e[1] << 8 | (unsigned)e[2] << 16;
    if (u32(e + 3) != EXE_BYTES) return 0;
    uint8_t* exe = malloc(EXE_BYTES);
    int ok = exe != NULL;
    for (unsigned i = 0; ok && i < EXE_BYTES / 2048; i++) ok = user(d, (int)(lba + i), exe + 2048 * i);
    ok = ok && SDL_crc32(0, exe, EXE_BYTES) == editions[k].exeCrc;
    if (ok) memcpy(table, exe + EXE_TABLE, CD_FILE_TABLE_BYTES);
    free(exe);
    return ok;
}

/* The release's own discs, US and JP (Redump's,): their file and directory tables, the tables any
 * dump of those discs has, whatever its container. A mod that moves a file (every one known) changes the file table;
 * one that only rewrote a file in place, at its size, would still read as the release. */
static int releaseIndex(const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs) {
    static const struct { const char* region; int disc; uint32_t fileCrc, dirCrc; } editions[] = {
        {"US", 1, 0x0bf6d113, 0xcb8f1e5b}, {"US", 2, 0x582759d6, 0xcc6fd9e9},
        {"JP", 1, 0xbf42cc5d, 0xcb8f1e5b}, {"JP", 2, 0x0c412b94, 0x66a39725},
    };
    uint32_t fileCrc = SDL_crc32(0, table, CD_FILE_TABLE_BYTES), dirCrc = SDL_crc32(0, dirs, CD_DIRECTORY_BYTES);
    for (size_t i = 0; i < SDL_arraysize(editions); i++) {
        if (!strcmp(info->region, editions[i].region) && info->disc == editions[i].disc &&
            fileCrc == editions[i].fileCrc && dirCrc == editions[i].dirCrc) return 1;
    }
    return 0;
}

int cdReadImageIndex(CdDisc* d, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size) {
    if (size)
        why[0] = 0;
    memset(info, 0, sizeof(*info));
    CdImageInfo found = {0};
    const char* problem = NULL;
    int megera = 0; /* boots XENOGEAR.EXE: Megera's, if its executable says so */
    (void)textSource; /* every known translation's discs start the game too: the same checks for both */
    found.sectors = discSectorCount(d);
    uint8_t raw[CD_RAW_SECTOR];
    int read = discRead(d, 23, raw);
    if (read && isIdentity(raw + 24) && (raw[15] != 2 || (raw[18] & 0x20)))
        problem = N_("Cannot read sector 23 as Mode 2. Make a raw BIN image (2352 bytes per sector) from your disc.");
    else if (!read || !isIdentity(raw + 24))
        problem = N_("No Xenogears disc identity at sector 23. Choose a complete raw disc image.");
    else {
        found.disc = raw[24 + 3] - '0';
        if (!boot(d, found.boot))
            problem = N_("Cannot read SYSTEM.CNF from the ISO directory. The image is incomplete or malformed.");
        else {
            const char* expectedUS = found.disc == 1 ? "SLUS_006.64" : "SLUS_006.69";
            const char* expectedJP = found.disc == 1 ? "SLPS_011.60" : "SLPS_011.61";
            if (!strcmp(found.boot, expectedUS))
                strcpy(found.region, "US");
            else if (!strcmp(found.boot, expectedJP))
                strcpy(found.region, "JP");
            else if (!strcmp(found.boot, "XENOGEAR.EXE")) {
                strcpy(found.region, "US");
                megera = 1;
            } else
                problem = N_("The boot executable does not match a supported US/JP Xenogears disc identity.");
            strcpy(found.exe, found.boot);
        }
    }
    for (int i = 0; !problem && i < 16; i++)
        if (!user(d, 24 + i, table + 2048 * i))
            problem = N_("Cannot read the complete Xenogears file table.");
    if (!problem && !user(d, 40, dirs))
        problem = N_("Cannot read the Xenogears directory table.");
    if (!problem && megera) {
        if (megeraIndex(d, &found, table, dirs)) {
            found.megeraRussian = 1;
            found.mod = "RGR Studio's Russian translation (Megera)";
            found.language = "ru";
        }
        else
            problem = N_("The boot executable does not match a supported US/JP Xenogears disc identity.");
    }
    if (!problem) {
        /* A known mod's edition is named, and its code in retail-empty slots masked, for a text source and a
         * game disc alike: a game disc plays the mod's data on the port's code (gamedata.c, xg-mrj.4.9), and
         * the game never reads those slots. */
        const char* pwName;
        if (atelierIndex(&found, table, dirs)) {
            /* The patch occupies retail-empty entries 280 through 381. */
            memset(table + 280 * 7, 0, 102 * 7);
            found.atelierFrench = 1;
            found.mod = "Atelier Traduction's French translation 1.1";
            found.language = "fr";
        } else if (undubIndex(&found, table, dirs)) {
            memset(table + 280 * 7, 0, 102 * 7);
            found.mod = "Atelier Traduction's undub 1.01";
            found.language = "en"; /* the English text, the Japanese voices */
        } else if ((pwName = perfectWorksIndex(&found, table, dirs)) != NULL) {
            for (int i = 0; i < CD_FILE_TABLE_BYTES / 7; i++) {
                uint8_t* e = table + i * 7;
                unsigned sector = e[0] | (unsigned)e[1] << 8 | (unsigned)e[2] << 16;
                if (sector == 0xFFFFFF) break;
                int32_t bytes = (int32_t)u32(e + 3);
                if (bytes != 0 && (bytes < 0 || sector >= (unsigned)found.sectors ||
                                   ((uint32_t)bytes + 2047u) / 2048u > (unsigned)found.sectors - sector))
                    memset(e, 0, 7);
            }
            found.perfectWorks = 1;
            found.mod = pwName;
            found.modPlays = 1; /* its party, items, enemies, arena and battle rules */
        } else if (j2cIndex(&found, table, dirs)) {
            memset(table + 280 * 7, 0, 81 * 7);
            found.j2cChinese = 1;
            found.mod = "737's Chinese translation (J2C 1.21)";
            found.language = "zh-Hans";
            if (found.disc == 1) strcpy(found.exe, J2C_EXE);
        } else if (found.mod == NULL) { /* Megera's is named already */
            translationName(&found, table, dirs);
        }
        found.release = found.mod == NULL && releaseIndex(&found, table, dirs);
        if (found.mod == NULL && !strcmp(found.region, "US")) {
            /* A mod no table above knows yet (a newer Perfect Works, whose every release so far keeps its code in
             * entries 283 to 376, 57 of them past the image): entries 280 to 381, which both US discs leave empty,
             * read past the image by the dozen only as code, as every known edition's do. Then they are masked, as
             * a known edition's are, and its data plays on the port's code, unnamed. A few past the image (a file
             * of the mod's own in an image cut short) or one anywhere else still say the image is cut. */
            enum { CODE_ENTRIES = 16 };
            int past[382 - 280], pastCount = 0;
            for (int i = 280; i < 382; i++) {
                const uint8_t* e = table + i * 7;
                unsigned sector = e[0] | (unsigned)e[1] << 8 | (unsigned)e[2] << 16;
                if (sector == 0xFFFFFF) break;
                int32_t bytes = (int32_t)u32(e + 3);
                if (bytes > 0 && (sector >= (unsigned)found.sectors ||
                                  ((uint32_t)bytes + 2047u) / 2048u > (unsigned)found.sectors - sector))
                    past[pastCount++] = i;
            }
            for (int k = 0; pastCount >= CODE_ENTRIES && k < pastCount; k++) memset(table + past[k] * 7, 0, 7);
        }
        int count = 0;
        for (; count < CD_FILE_TABLE_BYTES / 7; count++) {
            const uint8_t* e = table + count * 7;
            unsigned sector = e[0] | (unsigned)e[1] << 8 | (unsigned)e[2] << 16;
            if (sector == 0xFFFFFF)
                break;
            int32_t bytes = (int32_t)u32(e + 3);
            if (bytes > 0 && (sector >= (unsigned)found.sectors ||
                              ((uint32_t)bytes + 2047u) / 2048u > (unsigned)found.sectors - sector)) {
                problem =
                    N_("A file-table entry extends beyond the image. Check that all .cue BINARY files are complete.");
                break;
            }
        }
        found.entries = count;
        if (!problem &&
            (count == 0 || count == CD_FILE_TABLE_BYTES / 7 || u16(dirs) == 0xFFFF || u16(dirs + 120) != (unsigned)found.disc))
            problem = N_("Invalid Xenogears file/directory table or disc-number mismatch.");
        for (int i = 0; !problem && i < 60; i++) {
            unsigned entry = u16(dirs + 2 * i);
            if (entry != 0xFFFF && (entry == 0 || entry > (unsigned)count))
                problem = N_("A directory points outside the Xenogears file table.");
        }
    }
    if (problem)
        return error(why, size, problem);
    *info = found;
    return 1;
}
/* The tables the disc's game executable (CdImageInfo.exe) embeds, which the kernel keeps (cd/boot.c): the file
 * table at +0x804 (CD_FILE_TABLE_BYTES) and the directory table at +0x8804 (CD_EXE_DIRECTORY_BYTES). */
int cdReadExeTables(CdDisc* d, uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]) {
    enum { TABLE_AT = 0x804, DIRS_AT = 0x8804, END = DIRS_AT + CD_EXE_DIRECTORY_BYTES, SECTORS = (END + 2047) / 2048 };
    CdImageInfo info;
    char why[256];
    uint32_t file = 0, length = 0;
    uint8_t* index = malloc(CD_FILE_TABLE_BYTES + CD_DIRECTORY_BYTES);
    uint8_t* exe = malloc((size_t)SECTORS * 2048);
    int ok = index != NULL && exe != NULL &&
             cdReadImageIndex(d, 0, &info, index, index + CD_FILE_TABLE_BYTES, why, sizeof why) &&
             rootFile(d, info.exe, &file, &length) && length >= END;
    for (int i = 0; ok && i < SECTORS; i++)
        ok = user(d, (int)file + i, exe + 2048 * i);
    if (ok) {
        memcpy(table, exe + TABLE_AT, CD_FILE_TABLE_BYTES);
        memcpy(dirs, exe + DIRS_AT, CD_EXE_DIRECTORY_BYTES);
    }
    free(index);
    free(exe);
    return ok;
}
static int verifyAs(const char* path, int textSource, int quiet, CdImageInfo* info, char* why, size_t size,
                    CdCueFiles* files) {
    memset(info, 0, sizeof(*info));
    if (!path || !*path)
        return error(why, size, N_("Choose a Xenogears .cue image (or a raw 2352-byte .bin)."));
    CdDisc* d = quiet ? discOpenQuiet(path, files) : discOpen(path);
    if (!d) return error(why, size, discLastError());
    uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES];
    int ok = cdReadImageIndex(d, textSource, info, table, dirs, why, size);
    discClose(d);
    return ok;
}
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    return verifyAs(path, 0, 0, info, why, size, NULL);
}
int cdProbeSheet(const char* path, CdImageInfo* info, char* why, size_t size, CdCueFiles* files, int* kind) {
    size_t first = files->count;
    int ok = verifyAs(path, 0, 1, info, why, size, files);
    if (!ok && kind) *kind = sheetKind(files, first);
    return ok;
}
int cdProbeImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    return verifyAs(path, 0, 1, info, why, size, NULL);
}
int cdVerifyImageQuiet(const char* path, CdImageInfo* info) {
    return verifyAs(path, 0, 1, info, NULL, 0, NULL);
}
int cdVerifyTextImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    return verifyAs(path, 1, 1, info, why, size, NULL);
}
int cdVerifyPair(const char* first, const char* other, const char* region, CdImageInfo info[2], char* why,
                 size_t size) {
    memset(info, 0, 2 * sizeof(*info));
    if (!cdProbeImage(first, &info[0], why, size))
        return 0;
    /* (whole sentences, not one with the releases put in: a translation is found by the whole text) */
    if (region && strcmp(region, info[0].region))
        return error(why, size, !strcmp(info[0].region, "US")
                                    ? N_("This is a US disc; this game build requires JP images.")
                                    : N_("This is a JP disc; this game build requires US images."));
    if (!other || !*other)
        return 1;
    if (!cdProbeImage(other, &info[1], why, size))
        return 0;
    if (strcmp(info[0].region, info[1].region))
        return error(why, size,
                     N_("The two images have different regions. Choose both discs from the same release."));
    if (info[0].disc == info[1].disc)
        return error(why, size, N_("Both images are the same disc number. Choose Disc 1 and Disc 2."));
    return 1;
}
/* The disc digit of a delimited "cd1"/"disc2" (either case) at `p` in a file name, after a '-', '_' or ' ' and
 * followed by no letter or digit ("pw-all_50_exp-cd1.cue", "game_Disc2.bin", "x CD1 (fix).cue"); NULL if not one. */
static char* delimitedDiscDigit(const char* name, char* p) {
    if (p == name || (p[-1] != '-' && p[-1] != '_' && p[-1] != ' ')) return NULL;
    size_t word = SDL_strncasecmp(p, "cd", 2) == 0 ? 2 : SDL_strncasecmp(p, "disc", 4) == 0 ? 4 : 0;
    if (word == 0 || (p[word] != '1' && p[word] != '2')) return NULL;
    char after = p[word + 1];
    if ((after >= '0' && after <= '9') || (after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z')) return NULL;
    return p + word;
}
int cdImageSibling(const char* path, char* out, size_t size) {
    size_t n = strlen(path);
    if (n + 1 > size)
        return 0;
    memcpy(out, path, n + 1);
    int changed = 0;
    for (char* p = out; (p = strstr(p, "Disc ")) != NULL; p += 5) {
        if (p[5] == '1' || p[5] == '2') {
            p[5] = p[5] == '1' ? '2' : '1';
            changed = 1;
        }
    }
    /* The file name's last delimited disc suffix ("-cd1", "_disc2", " CD1"), the rest of the name (a patched
     * image's preset, digits and all) kept as it is. */
    char* name = strrchr(out, '/');
#ifdef _WIN32
    char* name2 = strrchr(out, '\\');
    if (name2 > name) name = name2;
#endif
    name = name != NULL ? name + 1 : out;
    char* digit = NULL;
    for (char* p = name; *p != '\0'; p++) {
        char* d = delimitedDiscDigit(name, p);
        if (d != NULL) digit = d;
    }
    if (digit != NULL) {
        *digit = *digit == '1' ? '2' : '1';
        changed = 1;
    }
    return changed;
}
/* The folder `path` is in, cut at its last separator; 0 when it has none. */
static int folderOf(char* path) {
    char* cut = strrchr(path, '/');
#ifdef _WIN32
    char* cut2 = strrchr(path, '\\');
    if (cut2 > cut) cut = cut2;
#endif
    if (cut == NULL) return 0;
    *cut = '\0';
    return 1;
}
/* Whether the search below has a use for `name` in the folder `dir`. */
typedef int (*Wanted)(const char* dir, const char* name);
/* One folder's names that `wanted` takes, that folder only (however many, sorted, no hidden
 * ones; the caller frees `names`). Not SDL_GlobDirectory, which walks the whole tree under it:
 * every file in the home folder for an image in ~/Downloads, and without end for Android's
 * picked images (/proc/self/fd/N: /proc/self/root is /), xg-upqh. */
typedef struct {
    const char* dir;
    Wanted wanted;
    char (*names)[256];
    int count;
    size_t room;
} Names;
static SDL_EnumerationResult SDLCALL nameOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    Names* l = (Names*)user;
    if (fname[0] == '.' || strlen(fname) >= 256 || !l->wanted(l->dir, fname)) return SDL_ENUM_CONTINUE;
    if ((size_t)l->count == l->room) {
        size_t room = l->room ? 2 * l->room : 16;
        void* names = SDL_realloc(l->names, room * sizeof l->names[0]);
        if (names == NULL) return SDL_ENUM_FAILURE; /* (the old block stays the list's, for the caller to free) */
        l->names = names;
        l->room = room;
    }
    snprintf(l->names[l->count++], 256, "%s", fname);
    return SDL_ENUM_CONTINUE;
}
static int byListedName(const void* a, const void* b) {
    return SDL_strcmp((const char*)a, (const char*)b);
}
/* Empty when the folder cannot be read to its end or the memory runs out. */
static Names namesIn(const char* dir, Wanted wanted) {
    Names l = {.dir = dir, .wanted = wanted};
    if (!SDL_EnumerateDirectory(dir, nameOne, &l)) l.count = 0;
    if (l.count > 0) SDL_qsort(l.names, (size_t)l.count, sizeof l.names[0], byListedName);
    return l;
}
static int pathIs(const char* path, SDL_PathType type) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == type;
}
static int endsWith(const char* name, const char* ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && SDL_strcasecmp(name + n - e, ext) == 0;
}
static int isRawName(const char* name) {
    return endsWith(name, ".bin") || endsWith(name, ".iso") || endsWith(name, ".img");
}
static int isContainerName(const char* name) {
    return endsWith(name, ".chd") || endsWith(name, ".pbp");
}
/* (by the name alone: findBeside asks the system about the ones it takes) */
static int wantImage(const char* dir, const char* name) {
    (void)dir;
    return endsWith(name, ".cue") || isRawName(name) || isContainerName(name);
}
static int wantFolder(const char* dir, const char* name) {
    char path[4096];
    return snprintf(path, sizeof path, "%s/%s", dir, name) < (int)sizeof path && pathIs(path, SDL_PATHTYPE_DIRECTORY);
}
/* The descriptor in the first `n` characters of `item`: decimal digits alone, 1 to 65535 (as android.c's fopen takes
 * them); 0 for anything else. */
static int listedDescriptor(const char* item, size_t n) {
    int fd = 0;
    if (n == 0) return 0;
    for (size_t i = 0; i < n; i++) {
        if (item[i] < '0' || item[i] > '9') return 0;
        fd = fd * 10 + (item[i] - '0');
        if (fd > 65535) return 0;
    }
    return fd;
}
/* Android's picked images are open file descriptors (/proc/self/fd/N) in no folder on the filesystem; the loader
 * lists every image opened from the player's disc folder in XG_ANDROID_IMAGES (comma-separated descriptor numbers).
 * Search those, including each disc of a multi-disc container (.pbp), never walking /proc/self/ (xg-upqh). */
static int findInAndroidImages(const char* region, int disc, int releaseOnly, char* out, size_t size) {
    const char* list = envTextOf(SDL_getenv("XG_ANDROID_IMAGES"));
    if (list == NULL || region == NULL || out == NULL || size == 0) return 0;
    for (const char* item = list; *item;) {
        size_t n = strcspn(item, ",");
        int fd = listedDescriptor(item, n);
        for (const char* p = list; fd != 0 && p < item; p += strcspn(p, ",") + 1)
            if (listedDescriptor(p, strcspn(p, ",")) == fd) fd = 0; /* checked already */
        item += n + (item[n] == ',');
        if (fd == 0) continue;
        char file[64];
        snprintf(file, sizeof file, "/proc/self/fd/%d", fd);
        int discs = cdImageDiscs(file);
        for (int k = 1; k <= discs; k++) {
            char path[80];
            CdImageInfo info;
            snprintf(path, sizeof path, k == 1 ? "%s" : "%s#%d", file, k);
            if (cdVerifyImageQuiet(path, &info) && !strcmp(info.region, region) &&
                info.disc == disc && (!releaseOnly || info.release)) {
                if (snprintf(out, size, "%s", path) >= (int)size) {
                    out[0] = '\0';
                    return 0;
                }
                return 1;
            }
        }
    }
    return 0;
}
static int findBeside(const char* image, const char* region, int disc, int releaseOnly, char* out, size_t size) {
    char dir[4096], parent[4096];
    if (image == NULL || image[0] == '\0') return 0;
    /* An image given as an open file (Android's picker: /proc/self/fd/N) is in no folder to look in; search the
     * descriptors the Android loader opened from the same disc folder instead. */
    if (SDL_strncmp(image, "/proc/", 6) == 0)
        return findInAndroidImages(region, disc, releaseOnly, out, size);
    if (snprintf(dir, sizeof dir, "%s", image) >= (int)sizeof dir || !folderOf(dir))
        return 0;
    snprintf(parent, sizeof parent, "%s", dir);
    const char* roots[2] = {dir, parent};
    int rootCount = folderOf(parent) && parent[0] ? 2 : 1;
    for (int r = 0; r < rootCount; r++) {
        Names sub = {0};
        CdCueFiles files = {0};
        for (int k = -1; k < sub.count; k++) {
            char where[4096];
            if (k < 0) snprintf(where, sizeof where, "%s", roots[r]);
            else snprintf(where, sizeof where, "%s/%s", roots[r], sub.names[k]); /* (it fits: wantFolder) */
            if (r && !strcmp(where, dir)) continue; /* the first root, already searched */
            Names list = namesIn(where, wantImage);
            /* Prefer a sheet to a loose copy of the same disc, as before. */
            char file[4096 - 8];
            for (int f = 0; f < 2 * list.count; f++) {
                char path[4096];
                CdImageInfo info;
                const char* name = list.names[f % list.count];
                int container = isContainerName(name);
                if (!*name || isRawName(name) != (f >= list.count) ||
                    snprintf(file, sizeof file, "%s/%s", where, name) >= (int)sizeof file ||
                    (isRawName(name) && cdIsCueTrack(&files, file)) || !pathIs(file, SDL_PATHTYPE_FILE))
                    continue;
                int discs = container ? cdImageDiscs(file) : 1;
                for (int k = 1; k <= discs; k++) {
                    snprintf(path, sizeof path, k == 1 ? "%s" : "%s#%d", file, k);
                    int ok = endsWith(name, ".cue") ? cdProbeSheet(path, &info, NULL, 0, &files, NULL)
                                                    : cdVerifyImageQuiet(path, &info);
                    if (ok && !strcmp(info.region, region) &&
                        info.disc == disc && (!releaseOnly || info.release)) {
                        snprintf(out, size, "%s", path);
                        SDL_free(list.names);
                        cdFreeCueFiles(&files);
                        SDL_free(sub.names);
                        return 1;
                    }
                }
            }
            SDL_free(list.names);
            /* Listed after the folder itself is searched: it asks the system about every name. */
            if (k < 0) sub = namesIn(roots[r], wantFolder);
        }
        SDL_free(sub.names);
        cdFreeCueFiles(&files);
    }
    return 0;
}

int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    return findBeside(image, region, disc, 0, out, size);
}

int cdFindReleaseBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    return findBeside(image, region, disc, 1, out, size);
}

/* ---- PS1 disc MD5 fingerprint (cd.h cdDiscFingerprint, verify.h cdImageFingerprint) ---- */

typedef struct {
    int (*readRaw)(void* ctx, int lba, uint8_t out[CD_RAW_SECTOR]);
    void* ctx;
    int sectors;
} RawSource;

static int sourceUser(const RawSource* src, int lba, uint8_t out[2048]) {
    uint8_t raw[CD_RAW_SECTOR];
    if (lba < 0 || lba >= src->sectors || !src->readRaw(src->ctx, lba, raw)) return 0;
    if (raw[15] == 2 && !(raw[18] & 0x20)) {
        memcpy(out, raw + 24, 2048);
        return 1;
    }
    if (raw[15] == 1) {
        memcpy(out, raw + 16, 2048);
        return 1;
    }
    return 0;
}

static int isoFindInDir(const RawSource* src, uint32_t dirLba, uint32_t dirBytes, const char* name, size_t nameLen,
                        uint32_t* outLba, uint32_t* outSize) {
    uint8_t dir[2048];
    if (dirLba >= (uint32_t)src->sectors || dirBytes == 0 || dirBytes > 128u * 1024u || nameLen == 0) return 0;
    for (uint32_t done = 0; done < dirBytes; done += 2048) {
        if (!sourceUser(src, (int)(dirLba + done / 2048u), dir)) return 0;
        unsigned limit = dirBytes - done < 2048u ? (unsigned)(dirBytes - done) : 2048u;
        for (unsigned at = 0; at < limit && dir[at] != 0; at += dir[at]) {
            unsigned n = dir[at];
            if (n < 34 || n > limit - at || dir[at + 32] > n - 33) return 0;
            unsigned idLen = dir[at + 32];
            const char* id = (const char*)(dir + at + 33);
            if (idLen < nameLen || SDL_strncasecmp(id, name, nameLen) != 0) continue;
            if (idLen != nameLen && id[nameLen] != ';') continue;
            uint32_t lba = u32(dir + at + 2);
            if (lba >= (uint32_t)src->sectors) return 0;
            *outLba = lba;
            if (outSize != NULL) *outSize = u32(dir + at + 10);
            return 1;
        }
    }
    return 0;
}

static int isoFindPath(const RawSource* src, const char* path, uint32_t* outLba, uint32_t* outSize) {
    uint8_t pvd[2048];
    if (!sourceUser(src, 16, pvd) || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) return 0;
    uint32_t dirLba = u32(pvd + 158);
    uint32_t dirBytes = u32(pvd + 166);
    while (*path == '\\' || *path == '/') path++;
    if (*path == '\0') return 0;
    while (*path != '\0') {
        const char* sep = path;
        while (*sep != '\0' && *sep != '\\' && *sep != '/') sep++;
        size_t len = (size_t)(sep - path);
        uint32_t entryLba = 0, entrySize = 0;
        if (!isoFindInDir(src, dirLba, dirBytes, path, len, &entryLba, &entrySize)) return 0;
        while (*sep == '\\' || *sep == '/') sep++;
        if (*sep == '\0') {
            *outLba = entryLba;
            if (outSize != NULL) *outSize = entrySize;
            return 1;
        }
        dirLba = entryLba;
        dirBytes = entrySize;
        path = sep;
    }
    return 0;
}

static int isCnfSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

/* Parse "BOOT = cdrom:\NAME;1" from SYSTEM.CNF: strips "cdrom:" and leading '\' or '/',
 * stopping at the first whitespace or ';'. Returns 1 with name in out on success. */
static int parseBootExe(const char* cnf, char out[64]) {
    for (const char* p = cnf; *p != '\0';) {
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "BOOT", 4) == 0 && (isCnfSpace((unsigned char)p[4]) || p[4] == '=')) {
            p += 4;
            while (isCnfSpace((unsigned char)*p)) p++;
            if (*p == '=') {
                p++;
                while (isCnfSpace((unsigned char)*p)) p++;
                if (SDL_strncasecmp(p, "cdrom:", 6) == 0) p += 6;
                while (*p == '\\' || *p == '/') p++;
                unsigned k = 0;
                while (p[k] != '\0' && !isCnfSpace((unsigned char)p[k]) && p[k] != ';' && k < 63) {
                    out[k] = p[k];
                    k++;
                }
                out[k] = '\0';
                return k > 0;
            }
        }
        while (*p != '\0' && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    return 0;
}

int cdFingerprintSectors(int (*readRaw)(void* ctx, int lba, uint8_t out[CD_RAW_SECTOR]), void* ctx, int sectors,
                         char out[33]) {
    enum { MAX_EXE_BYTES = 64u * 1024u * 1024u };
    if (out == NULL) return 0;
    out[0] = '\0';
    if (readRaw == NULL || sectors <= 16) return 0;

    RawSource src = {readRaw, ctx, sectors};
    char exeName[64] = "";
    uint32_t exeLba = 0, exeSize = 0;
    int found = 0;

    uint32_t cnfLba = 0, cnfSize = 0;
    if (isoFindPath(&src, "SYSTEM.CNF", &cnfLba, &cnfSize) && cnfSize > 0) {
        uint8_t sec[2048];
        if (sourceUser(&src, (int)cnfLba, sec)) {
            char cnf[2049];
            uint32_t take = cnfSize < 2048u ? cnfSize : 2048u;
            memcpy(cnf, sec, take);
            cnf[take] = '\0';
            if (parseBootExe(cnf, exeName)) {
                found = isoFindPath(&src, exeName, &exeLba, &exeSize);
            }
        }
    }
    if (!found) {
        strcpy(exeName, "PSX.EXE");
        found = isoFindPath(&src, exeName, &exeLba, &exeSize);
    }
    if (!found) return 0;

    uint8_t sectorBuf[2048];
    if (!sourceUser(&src, (int)exeLba, sectorBuf)) return 0;

    uint32_t hashSize;
    if (memcmp(sectorBuf, "PS-X EXE", 8) == 0) {
        uint32_t bodyLen = u32(sectorBuf + 28);
        if (bodyLen > MAX_EXE_BYTES - 2048u) bodyLen = MAX_EXE_BYTES - 2048u;
        hashSize = bodyLen + 2048u;
    } else {
        hashSize = exeSize > MAX_EXE_BYTES ? MAX_EXE_BYTES : exeSize;
    }
    if (hashSize == 0) return 0;

    md5_state_t md5;
    md5_init(&md5);
    md5_append(&md5, (const md5_byte_t*)exeName, (int)strlen(exeName));

    uint32_t remaining = hashSize;
    uint32_t firstChunk = remaining < 2048u ? remaining : 2048u;
    md5_append(&md5, sectorBuf, (int)firstChunk);
    remaining -= firstChunk;

    for (uint32_t lba = exeLba + 1u; remaining > 0; lba++) {
        if (!sourceUser(&src, (int)lba, sectorBuf)) return 0;
        uint32_t chunk = remaining < 2048u ? remaining : 2048u;
        md5_append(&md5, sectorBuf, (int)chunk);
        remaining -= chunk;
    }

    md5_byte_t digest[16];
    md5_finish(&md5, digest);
    for (int i = 0; i < 16; i++) {
        unsigned hi = (unsigned)(digest[i] >> 4);
        unsigned lo = (unsigned)(digest[i] & 0x0F);
        out[2 * i] = (char)(hi < 10u ? '0' + hi : 'a' + (hi - 10u));
        out[2 * i + 1] = (char)(lo < 10u ? '0' + lo : 'a' + (lo - 10u));
    }
    out[32] = '\0';
    return 1;
}

static int discReadAdapter(void* ctx, int lba, uint8_t out[CD_RAW_SECTOR]) {
    return discRead((CdDisc*)ctx, lba, out);
}

int cdImageFingerprint(const char* path, char out[33]) {
    if (out != NULL) out[0] = '\0';
    if (path == NULL || path[0] == '\0' || out == NULL) return 0;
    CdDisc* d = discOpen(path);
    if (d == NULL) return 0;
    int ok = cdFingerprintSectors(discReadAdapter, d, discSectorCount(d), out);
    discClose(d);
    return ok;
}
