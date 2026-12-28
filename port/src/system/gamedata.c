/*
 * The game modules' initialised data from the player's disc (gamedata.h).
 *
 * tools/pc_link.py declares every data object the game C does not define
 * (the PS1 build's data assembly) with its PC size and layout, as zero
 * storage in the module's data section (xgdata_<module>), and writes per
 * module the copies that fill it: (object + offset, offset in the module's
 * file, size), plus where the file is on the disc, its size as the game
 * loads it and a hash of the bytes copied (build/.../gen/modules.c,
 * portModuleData). Pointers and the PC's widened fields are initialisers of
 * their own; only the bytes the PS1 and the PC lay out alike are copied.
 *
 * Here, at every launch and before anything reads the data (main.c: before
 * portModulesInit keeps the overlays' pristine copies and the extras keep
 * theirs), each module's file is read from the image through the image
 * reader (cd/disc.c, not the drive): the boot executable from the ISO root
 * (SYSTEM.CNF names it), the overlays from the game's own file table (16
 * sectors at LBA 0x18; directory table at LBA 0x28: file F of directory D is
 * entry dirs[D] - 1 + F - 1), LZSS-decompressed where the game decompresses
 * them. The game C's own initialised bytes that are the retail module's
 * (tables and strings as C initialisers) are zeroed in the module's object
 * when it is linked (tools/pc_srcdata.py) and put back from the same file
 * (portSrcData, with a hash of its own). The image must be the build's
 * region (SYSTEM.CNF). Main's embedded file and directory tables are each
 * disc's own (cd/boot.c): they are copied from the disc read and left out of
 * the hash, so either disc of the release can start the game.
 *
 * A modified disc (a mod, or a translation patch) plays too (xg-mrj.4.9): its
 * modules' data is copied from it as the PS1 would read it, whatever the mod
 * changed there. Its changes to the game's code cannot apply, since the port
 * runs its own C: each module's code is compared with the release's
 * fingerprints (modsig.h) and the changes are reported (portDataReport), not
 * refused. A module the port copies data from is refused only when its data
 * can no longer be where the release has it: the file is shorter than the
 * release's, or its copied data differs while most of its code does too (the
 * mod laid it out anew). Nothing is written unless every module checks out.
 */

#include "gamedata.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd_internal.h"
#include "cd/verify.h"
#include "modsig.h"
#include "perfectworks.h"
#include "perfectworks_internal.h"

/* build/.../gen/modules.c (tools/pc_link.py): the same structs there. */
typedef struct {
    void* dst;
    unsigned int src;
    unsigned int size; /* | DISC_SPECIFIC */
} XgDataCopy;

typedef struct {
    const char* name;
    int dir, file, lzss; /* dir -1: the boot executable */
    unsigned int size;   /* the file's size as loaded */
    unsigned long long hash;
    const XgDataCopy* copies;
    int count;
} PortModuleData;

extern const PortModuleData portModuleData[];
extern const int portModuleCount;

/* build/.../gen/modules.c and <module>.src.c (tools/pc_srcdata.py): module i's game C bytes. */
typedef struct {
    const XgDataCopy* copies;
    const int* count;
    const unsigned long long* hash;
} PortSrcData;

extern const PortSrcData portSrcData[];
extern const char portDataRegion[];

#define DISC_SPECIFIC 0x80000000u
#define USER_OFFSET 24 /* Mode 2 Form 1: sync, header, subheader */
#define USER_SIZE 2048
#define TABLE_LBA 0x18
#define TABLE_SIZE 0x8000
#define DIRS_LBA 0x28
#define DIR_COUNT 0x3C

const char* portDataRegionName(void) {
    return portDataRegion;
}

static int fail(char* why, size_t size, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
static int fail(char* why, size_t size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (size > 0) {
        vsnprintf(why, size, fmt, ap);
    }
    va_end(ap);
    return 0;
}

static uint32_t u32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* `bytes` from LBA `lba` on, whole sectors (an LZSS stream may run into the
 * last one's padding); malloc'd, NULL on a read error. */
static uint8_t* readUser(CdDisc* d, int lba, uint32_t bytes, uint32_t* got) {
    uint32_t sectors = (bytes + USER_SIZE - 1) / USER_SIZE;
    uint8_t raw[CD_RAW_SECTOR];
    uint8_t* out = malloc((size_t)sectors * USER_SIZE + 1);
    if (out == NULL || lba < 0 || (uint64_t)lba + sectors > (uint64_t)discSectorCount(d)) {
        free(out);
        return NULL;
    }
    for (uint32_t i = 0; i < sectors; i++) {
        if (!discRead(d, lba + (int)i, raw) || raw[15] != 2) {
            free(out);
            return NULL;
        }
        memcpy(out + (size_t)i * USER_SIZE, raw + USER_OFFSET, USER_SIZE);
    }
    *got = sectors * USER_SIZE;
    return out;
}

/* A file of the ISO root directory (the boot executable). */
static int isoFind(CdDisc* d, const char* name, int* lba, uint32_t* size) {
    uint32_t n;
    uint8_t* pvd = readUser(d, 16, USER_SIZE, &n);
    if (pvd == NULL || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) {
        free(pvd);
        return 0;
    }
    uint32_t dirLba = u32(pvd + 158), dirBytes = u32(pvd + 166);
    free(pvd);
    if (dirBytes == 0 || dirBytes > 128 * 1024) {
        return 0;
    }
    uint8_t* dir = readUser(d, (int)dirLba, dirBytes, &n);
    if (dir == NULL) {
        return 0;
    }
    size_t len = strlen(name);
    int found = 0;
    for (uint32_t at = 0; at < dirBytes && !found;) {
        uint32_t rec = dir[at];
        if (rec == 0) { /* records never straddle sectors */
            at = (at / USER_SIZE + 1) * USER_SIZE;
            continue;
        }
        if (rec < 34 || at + rec > dirBytes || 33u + dir[at + 32] > rec) {
            break;
        }
        uint32_t nameLen = dir[at + 32];
        const char* recName = (const char*)dir + at + 33;
        if (nameLen >= len && memcmp(recName, name, len) == 0 && (nameLen == len || recName[len] == ';')) {
            *lba = (int)u32(dir + at + 2);
            *size = u32(dir + at + 10);
            found = 1;
        }
        at += rec;
    }
    free(dir);
    return found;
}

/* The game's LZSS: u32 output size, then groups of 8 items after a flag byte
 * (bit 0 first): 0 a literal byte, 1 a u16 reference (distance: low 12 bits,
 * length: high 4 bits + 3). NULL if the stream is not one. */
static uint8_t* lzss(const uint8_t* in, uint32_t inSize, uint32_t* outSize) {
    if (inSize < 4) {
        return NULL;
    }
    uint32_t size = u32(in), pos = 4, done = 0;
    if (size == 0 || size > 16 * 1024 * 1024) {
        return NULL;
    }
    uint8_t* out = malloc(size);
    if (out == NULL) {
        return NULL;
    }
    while (done < size && pos < inSize) {
        uint8_t flags = in[pos++];
        for (int bit = 0; bit < 8 && done < size; bit++, flags >>= 1) {
            if (flags & 1) {
                if (pos + 2 > inSize) {
                    free(out);
                    return NULL;
                }
                uint32_t ref = in[pos] | (uint32_t)in[pos + 1] << 8;
                uint32_t dist = ref & 0xFFF, count = (ref >> 12) + 3;
                pos += 2;
                if (dist == 0 || dist > done) {
                    free(out);
                    return NULL;
                }
                for (uint32_t k = 0; k < count && done < size; k++, done++) {
                    out[done] = out[done - dist]; /* may overlap the bytes being written */
                }
            } else {
                if (pos >= inSize) {
                    free(out);
                    return NULL;
                }
                out[done++] = in[pos++];
            }
        }
    }
    if (done != size) {
        free(out);
        return NULL;
    }
    *outSize = size;
    return out;
}

static uint64_t fnv1a64(uint64_t h, const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x100000001B3ull;
    }
    return h;
}

static uint8_t* readBoot(CdDisc* d, const char* exe, uint32_t limit, uint32_t* bytes, char* why, size_t size) {
    int lba;
    uint32_t length, got;
    if (!isoFind(d, exe, &lba, &length)) {
        fail(why, size, "Cannot find the game's executable %s on the disc.", exe);
        return NULL;
    }
    if (length > limit || length > UINT32_MAX - (USER_SIZE - 1)) {
        fail(why, size, "The disc's executable is too large.");
        return NULL;
    }
    uint8_t* file = readUser(d, lba, length, &got);
    if (file == NULL) {
        fail(why, size, "Cannot read main from the disc (LBA %d, %u bytes).", lba, (unsigned)length);
        return NULL;
    }
    *bytes = length;
    return file;
}

uint8_t* portDataReadBoot(const char* image, const char* exe, uint32_t limit, uint32_t* bytes) {
    CdDisc* d = discOpen(image);
    if (d == NULL) return NULL;
    uint8_t* file = readBoot(d, exe, limit, bytes, NULL, 0);
    discClose(d);
    return file;
}

/* Module i's file as the game loads it; malloc'd, NULL with *why on failure. */
static uint8_t* readModule(CdDisc* d, const CdImageInfo* info, const uint8_t* table, const uint8_t* dirs,
                           const PortModuleData* m, uint32_t* loaded, char* why, size_t size) {
    int lba;
    uint32_t bytes, got;
    if (m->dir < 0) {
        return readBoot(d, info->exe, UINT32_MAX, loaded, why, size);
    } else {
        unsigned first = m->dir < DIR_COUNT ? (unsigned)(dirs[2 * m->dir] | dirs[2 * m->dir + 1] << 8) : 0xFFFF;
        unsigned entry = first - 1 + (unsigned)m->file - 1;
        if (first == 0 || first == 0xFFFF || entry >= TABLE_SIZE / 7) {
            fail(why, size, "The disc's file table has no file %X of directory %X (%s).", m->file, m->dir, m->name);
            return NULL;
        }
        const uint8_t* e = table + 7 * entry;
        lba = e[0] | e[1] << 8 | e[2] << 16;
        int32_t n = (int32_t)u32(e + 3);
        if (n <= 0) {
            fail(why, size, "The disc's file %X of directory %X (%s) is empty.", m->file, m->dir, m->name);
            return NULL;
        }
        bytes = (uint32_t)n;
    }
    uint8_t* file = readUser(d, lba, bytes, &got);
    if (file == NULL) {
        fail(why, size, "Cannot read %s from the disc (LBA %d, %u bytes).", m->name, lba, (unsigned)bytes);
        return NULL;
    }
    if (m->lzss) {
        uint32_t outSize = 0;
        uint8_t* image = lzss(file, got, &outSize);
        free(file);
        if (image == NULL) {
            fail(why, size, "The disc's %s is not the compressed file this build expects.", m->name);
            return NULL;
        }
        file = image;
        bytes = outSize;
    }
    *loaded = bytes;
    return file;
}

uint8_t* portDataReadModule(const char* image, const char* name, uint32_t* bytes) {
    *bytes = 0;
    for (int i = 0; i < portModuleCount; i++) {
        const PortModuleData* m = &portModuleData[i];
        if (m->dir < 0 || strcmp(m->name, name)) continue;
        CdDisc* d = discOpen(image);
        if (!d) return NULL;
        CdImageInfo info;
        uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES], exeDirs[CD_EXE_DIRECTORY_BYTES];
        uint8_t* file = NULL;
        if (cdReadImageIndex(d, 0, &info, table, dirs, NULL, 0) && !strcmp(info.region, portDataRegion)) {
            cdReadExeTables(d, table, exeDirs);
            file = readModule(d, &info, table, dirs, m, bytes, NULL, 0);
        }
        discClose(d);
        return file;
    }
    return NULL;
}

static const ModSig* sigOf(const char* name) {
    for (int i = 0; i < modSigCount; i++) {
        if (strcmp(modSig[i].name, name) == 0) {
            return &modSig[i];
        }
    }
    return NULL;
}

/* How many of the release's code blocks (modsig.h) the module's file does not
 * hold; -1 when it cannot say (no fingerprints, or a file shorter than the
 * release's code). */
static int changedCode(const ModSig* s, const uint8_t* file, uint32_t bytes) {
    if (s == NULL || s->blockCount == 0) {
        return -1;
    }
    int k = 0, changed = 0;
    for (int r = 0; r < s->rangeCount; r++) {
        const ModSigRange* g = &s->ranges[r];
        if (g->end > bytes) {
            return -1;
        }
        for (uint32_t a = g->start; a < g->end; a += MODSIG_BLOCK, k++) {
            uint32_t n = g->end - a < MODSIG_BLOCK ? g->end - a : MODSIG_BLOCK;
            if (k >= s->blockCount) {
                return -1;
            }
            if ((uint32_t)fnv1a64(0xCBF29CE484222325ull, file + a, n) != s->blocks[k]) {
                changed++;
            }
        }
    }
    return k == s->blockCount ? changed : -1;
}

/* The module's file into the disc's fingerprint (PortDataReport.fingerprint): its name, size and bytes, but for
 * main's file and directory tables (0x80010004..0x80018084), each disc's own: the two discs' executables differ
 * nowhere else (measured, US and JP). The bytes as the disc holds them, not the build's copies of them, which
 * differ between platforms (netplay plays Linux against Windows). */
static uint64_t modulePrint(uint64_t print, const PortModuleData* m, const uint8_t* file, uint32_t bytes) {
    print = fnv1a64(print, (const uint8_t*)m->name, strlen(m->name) + 1);
    print = fnv1a64(print, (const uint8_t*)&bytes, sizeof bytes);
    if (m->dir < 0 && bytes >= 0x8884) {
        return fnv1a64(fnv1a64(print, file, 0x804), file + 0x8884, bytes - 0x8884);
    }
    return fnv1a64(print, file, bytes);
}

/* What the image last loaded differs in from the release (portDataReport). */
static PortDataReport report;

const PortDataReport* portDataReport(void) {
    return &report;
}

const char* portDataDiscName(void) {
    return report.mod[0] ? report.mod : report.changes > 0 ? "a modified disc" : "the release";
}

/* The verifier recognizes full presets and translations. Only infer an edition for an unnamed disc,
 * and only from a part beyond the battle fixes and Japanese controls that translations also carry. */
static int isPerfectWorks(const CdImageInfo* info) {
    if (info->perfectWorks) return 1;
    if (info->mod != NULL) return 0;
    for (int p = 0; p < PWP_PARTS; p++) {
        if (p != PWP_BATTLE_FIXES && p != PWP_JP_CONTROLS && perfectWorksPartOnDisc(p)) return 1;
    }
    return 0;
}

/* The player's word for where a module's code runs. */
static const char* partName(const char* module) {
    static const struct {
        const char* prefix;
        const char* part;
    } parts[] = {
        {"main", "the main program"}, {"battling", "Battling"},   {"battle_event", "battle dialogue"},
        {"battle", "battles"},        {"field", "fields"},        {"worldmap", "the world map"},
        {"menu", "menus"},            {"movie", "movies"},        {"video_player", "movies"},
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        if (strncmp(module, parts[i].prefix, strlen(parts[i].prefix)) == 0) {
            return parts[i].part;
        }
    }
    return module;
}

/* Build both lists directly in the notice so neither has a smaller limit of its own. */
static void appendText(char* out, size_t size, const char* text) {
    if (size > 0) {
        size_t at = strlen(out);
        snprintf(out + at, size - at, "%s", text);
    }
}

static void appendNames(char* out, size_t size, const char* const* names, int count) {
    for (int i = 0; i < count; i++) {
        if (i) appendText(out, size, i == count - 1 ? " and " : ", ");
        appendText(out, size, names[i]);
    }
}

int portDataNotice(char* out, size_t size) {
    if (size > 0) {
        out[0] = '\0';
    }
    if (report.changes == 0) {
        return 0;
    }
    const char* who = report.mod[0] ? report.mod : "This disc";
    int enabled = perfectWorksSetting();
    if (report.perfectWorks && enabled) {
        snprintf(out, size,
                 "%s plays as Perfect Works. The port uses the disc's data and its own code for the features "
                 "it detects (F1 > Gameplay > Perfect Works).",
                 who);
        return 1;
    }
    const char* seen[PORT_DATA_CHANGES];
    int count = 0;
    for (int i = 0; i < report.changes; i++) {
        const PortDataChange* c = &report.change[i];
        if (c->code == 0 && c->grown == 0) {
            continue;
        }
        const char* part = partName(c->name);
        int again = 0;
        for (int k = 0; k < count; k++) {
            again |= strcmp(seen[k], part) == 0;
        }
        if (again) {
            continue;
        }
        seen[count++] = part;
    }
    const char* shared[PWP_PARTS];
    int features = enabled ? perfectWorksPartNames(report.perfectWorks, shared) : 0;
    if (features) {
        snprintf(out, size, "%s is modified. The port uses the disc's data and provides ", who);
        appendNames(out, size, shared, features);
        appendText(out, size, " in its own code. It does not run the disc's modified code");
        if (count) {
            appendText(out, size, " for ");
            appendNames(out, size, seen, count);
        }
        appendText(out, size, ".");
        if (perfectWorksPartOnDisc(PWP_JP_CONTROLS)) appendText(out, size, " Your control settings still apply.");
    } else if (count == 0) {
        snprintf(out, size, "%s is modified. The port plays its changes, all of them data, as the mod made them.",
                 who);
    } else {
        snprintf(out, size,
                 "%s is modified. The port plays its data (text, places, enemies, items) as the mod made it. "
                 "The mod's changes to the program code of ", who);
        appendNames(out, size, seen, count);
        appendText(out, size, " do not apply: the port runs its own code.");
    }
    return 1;
}

/* gameModes in both retail boot headers (matched boot_header.rodata.s).
 * Keep layout offsets here; load the actual addresses from the player's image. */
static uint32_t retailHeapStarts[7];
uint32_t portRetailHeapStart(int mode) {
    return mode >= 0 && mode < 7 ? retailHeapStarts[mode] : 0;
}

/* perfectworks.h PwModuleBytes over a disc being loaded: its modules' files, and one copy of a module read on
 * demand (the field menu's 10/05). */
typedef struct {
    CdDisc* d;
    const CdImageInfo* info;
    const uint8_t* table;
    const uint8_t* dirs;
    uint8_t** files;
    const uint32_t* sizes;
    uint8_t* copy;
    uint32_t copySize;
    int copyDir, copyFile;
} PwLookup;

static const unsigned char* pwModuleBytes(const char* module, int dir, int file, unsigned* size, void* ctx) {
    PwLookup* l = ctx;
    if (dir < 0) {
        for (int i = 0; i < portModuleCount; i++) {
            if (l->files[i] != NULL && strcmp(portModuleData[i].name, module) == 0) {
                *size = l->sizes[i];
                return l->files[i];
            }
        }
        return NULL;
    }
    if (l->copy == NULL || l->copyDir != dir || l->copyFile != file) {
        PortModuleData copy = {module, dir, file, 0, 0, 0, NULL, 0};
        char why[256];
        free(l->copy);
        l->copySize = 0;
        l->copy = readModule(l->d, l->info, l->table, l->dirs, &copy, &l->copySize, why, sizeof why);
        l->copyDir = dir;
        l->copyFile = file;
    }
    *size = l->copySize;
    return l->copy;
}

static const unsigned char* noModuleBytes(const char* module, int dir, int file, unsigned* size, void* ctx) {
    (void)module, (void)dir, (void)file, (void)size, (void)ctx;
    return NULL;
}

static int load(const char* image, int apply, char* why, size_t size) {
    CdImageInfo info;
    if (size > 0) {
        why[0] = '\0';
    }
    if (image == NULL || !cdVerifyImage(image, &info, why, size)) {
        return 0;
    }
    if (strcmp(info.region, portDataRegion) != 0) {
        return fail(why, size, "This is a %s disc; this game build needs the %s release.", info.region, portDataRegion);
    }
    CdDisc* d = discOpen(image);
    if (d == NULL) {
        return fail(why, size, "%s", discLastError());
    }
    uint32_t got;
    uint8_t* table = readUser(d, TABLE_LBA, TABLE_SIZE, &got);
    uint8_t* dirs = readUser(d, DIRS_LBA, USER_SIZE, &got);
    uint8_t** files = calloc((size_t)portModuleCount, sizeof(*files));
    uint32_t* sizes = calloc((size_t)portModuleCount, sizeof(*sizes));
    int ok = table != NULL && dirs != NULL && files != NULL && sizes != NULL;
    if (!ok) {
        fail(why, size, "Cannot read the disc's file table.");
    }
    /* The game reads its files through the table its executable keeps (cd/boot.c): Megera's Russian moved its files
     * and wrote where in that one only. Every other disc's is the same as the sectors', or differs in its font. */
    uint8_t exeDirs[CD_EXE_DIRECTORY_BYTES];
    if (ok) {
        cdReadExeTables(d, table, exeDirs);
    }
    size_t total = 0;
    PortDataReport found;
    memset(&found, 0, sizeof found);
    uint64_t print = 0xCBF29CE484222325ull;
    if (info.mod != NULL) {
        snprintf(found.mod, sizeof found.mod, "%s", info.mod);
        found.modPlays = info.modPlays;
    }
    if (info.language != NULL) {
        snprintf(found.language, sizeof found.language, "%s", info.language);
    }
    for (int i = 0; ok && i < portModuleCount; i++) {
        const PortModuleData* m = &portModuleData[i];
        const PortSrcData* src = &portSrcData[i];
        const ModSig* sig = sigOf(m->name);
        int copied = m->count != 0 || *src->count != 0;
        if (!copied && sig == NULL) {
            continue;
        }
        uint32_t bytes = 0;
        files[i] = readModule(d, &info, table, dirs, m, &bytes, why, size);
        if (files[i] == NULL && !copied) {
            /* A module the port takes nothing from: only compared, when it can be read. */
            if (size > 0) {
                why[0] = '\0';
            }
            continue;
        }
        if (files[i] == NULL) {
            ok = 0;
            break;
        }
        sizes[i] = bytes;
        print = modulePrint(print, m, files[i], bytes);
        int code = changedCode(sig, files[i], bytes);
        unsigned grown = bytes > m->size ? (unsigned)(bytes - m->size) : 0;
        if (!copied) {
            if (bytes < m->size) {
                code = -1; /* shorter than the release's: not compared */
            }
            if (code != 0 || bytes != m->size) {
                if (found.changes < PORT_DATA_CHANGES) {
                    found.change[found.changes++] = (PortDataChange){m->name, 0, code, grown};
                }
            }
            free(files[i]);
            files[i] = NULL;
            continue;
        }
        if (bytes < m->size) {
            ok = fail(why, size,
                      "The disc's %s is %u bytes, the release's %u: it was laid out anew (a mod or another "
                      "release), and the port cannot find the data it reads from it.",
                      m->name, (unsigned)bytes, m->size);
            break;
        }
        uint64_t h = 0xCBF29CE484222325ull;
        for (int k = 0; k < m->count; k++) {
            const XgDataCopy* c = &m->copies[k];
            uint32_t n = c->size & ~DISC_SPECIFIC;
            if ((uint64_t)c->src + n > m->size) {
                ok = fail(why, size, "This build's copy list for %s runs past its file.", m->name);
                break;
            }
            if (!(c->size & DISC_SPECIFIC)) {
                h = fnv1a64(h, files[i] + c->src, n);
            }
            total += n;
        }
        uint64_t hs = 0xCBF29CE484222325ull;
        for (int k = 0; ok && k < *src->count; k++) {
            const XgDataCopy* c = &src->copies[k];
            if ((uint64_t)c->src + c->size > m->size) {
                ok = fail(why, size, "This build's copy list for %s's game C runs past its file.", m->name);
                break;
            }
            hs = fnv1a64(hs, files[i] + c->src, c->size);
            total += c->size;
        }
        int data = h != m->hash || hs != *src->hash;
        if (ok && data && sig != NULL && (code < 0 || code * 2 > sig->blockCount)) {
            ok = fail(why, size,
                      "The disc's %s has most of its code changed and its data elsewhere: it was laid out anew "
                      "(a mod or another release), and the port cannot find the data it reads from it.",
                      m->name);
        }
        if (ok && (data || code != 0 || grown != 0) && found.changes < PORT_DATA_CHANGES) {
            found.change[found.changes++] = (PortDataChange){m->name, data, code, grown};
        }
    }
    if (ok && apply) {
        for (int i = 0; i < portModuleCount; i++) {
            if (strcmp(portModuleData[i].name, "main") != 0 || !files[i]) continue;
            for (int mode = 0; mode < 7; mode++) {
                uint32_t offset = 0x888C + (uint32_t)mode * 16 + 8;
                uint32_t end = offset + 4 <= portModuleData[i].size ? u32(files[i] + offset) : 0;
                retailHeapStarts[mode] = end >= 0x80000000u && end < 0x801FBFF0u && !(end & 3) ? end + 4 : 0;
            }
        }
        for (int i = 0; i < portModuleCount; i++) {
            const PortModuleData* m = &portModuleData[i];
            for (int k = 0; k < m->count; k++) {
                const XgDataCopy* c = &m->copies[k];
                memcpy(c->dst, files[i] + c->src, c->size & ~DISC_SPECIFIC);
            }
            for (int k = 0; files[i] != NULL && k < *portSrcData[i].count; k++) {
                const XgDataCopy* c = &portSrcData[i].copies[k];
                memcpy(c->dst, files[i] + c->src, c->size);
            }
        }
        fprintf(stderr, "gamedata: %zu bytes of module data from %s Disc %d (%s)\n", total, info.region, info.disc,
                info.boot);
        /* Parts can affect play even on a disc whose edition we cannot name. */
        PwLookup look = {d, &info, table, dirs, files, sizes, NULL, 0, -1, -1};
        perfectWorksDetect(found.changes > 0 ? pwModuleBytes : noModuleBytes, &look);
        free(look.copy);
        found.perfectWorks = isPerfectWorks(&info);
        if (found.perfectWorks && found.mod[0] == '\0') {
            snprintf(found.mod, sizeof found.mod, "Perfect Works Build");
        }
        found.modPlays |= perfectWorksPlaysDifferently();
        found.fingerprint = print;
        report = found;
        fprintf(stderr, "gamedata: the disc's modules: %016llx\n", (unsigned long long)print);
        if (found.changes > 0) {
            fprintf(stderr, "gamedata: a modified disc%s%s:\n", found.mod[0] ? ", " : "", found.mod);
        }
        for (int i = 0; i < found.changes; i++) {
            const PortDataChange* c = &found.change[i];
            const ModSig* sig = sigOf(c->name);
            char code[96] = "";
            if (c->code < 0) {
                snprintf(code, sizeof code, "; its code not compared");
            } else if (c->code > 0) {
                snprintf(code, sizeof code, "; code changed in %d of %d blocks (not applied)", c->code,
                         sig ? sig->blockCount : 0);
            }
            char line[256];
            snprintf(line, sizeof line, "%s%s%s", c->data ? "; data changed (the disc's is used)" : "", code,
                     c->grown ? "; bytes added at its end (not applied)" : "");
            fprintf(stderr, "gamedata:   %s: %s\n", c->name, line + 2);
        }
    }
    for (int i = 0; files != NULL && i < portModuleCount; i++) {
        free(files[i]);
    }
    free(files);
    free(sizes);
    free(table);
    free(dirs);
    discClose(d);
    return ok;
}

int portDataLoad(const char* image, char* why, size_t size) {
    return load(image, 1, why, size);
}

int portDataCheck(const char* image, char* why, size_t size) {
    return load(image, 0, why, size);
}
