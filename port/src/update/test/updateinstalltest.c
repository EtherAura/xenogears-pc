/* The one-click update (update/update_install.c, update_archive.c; xg-4oq.14.4),
 * disc-free and with no network, in a folder of its own (updateinstalltest-work):
 *
 *   - archives made here (zip and tar.gz, their deflate in stored blocks, which
 *     puff inflates as any other) read back: names, bytes, execute bits, the
 *     top folder, a pax path; refused: .., an absolute path, a backslash, two
 *     top folders, a name twice (in any case), a link, an encrypted file, a
 *     changed byte (CRC-32), a cut archive, something else;
 *   - an install of a tarball copy and a zip copy, with a fake fetcher (a
 *     manifest signed with the FIXTURE key of updatemanifesttest) and a fake
 *     download: unpacked beside the copy as .new, nothing installed changed;
 *     swapped, .old beside; tidied at the next start; a player's own file in
 *     the folder untouched;
 *   - refused, nothing changed: a download that is not the manifest's file, an
 *     archive whose release.txt names another version or kind, one without the
 *     running executable, a release that is not newer, a manifest dated before
 *     the newest one read (a replay), one whose min= is above this copy; a swap
 *     that fails half-way undone (POSIX: a folder made read-only); a swap a
 *     crash interrupted, finished at the next start; a setup only downloaded;
 *     the thread's progress, and a cancelled download;
 *   - a swap that fails and whose undo is refused a rename: no name left empty
 *     where a copy can be put there, the list kept at swapping, the swap
 *     finished at the next start; a file there only as its .old put back;
 *   - release.txt names the old or new release after every rename, even
 *     during an undo and when finishing an interrupted swap;
 *   - at the game's vblank: a swap that fails leaves the stage FAILED with why
 *     (never READY, which the menu shows as starting), and the next install
 *     goes in; a setup that does not start (here: not on Windows) the same;
 *   - a cancel after the download: while it is checked, or once READY and before
 *     the vblank takes it: FAILED, "cancelled", nothing installed or left behind;
 *     after the vblank took it: nothing changes;
 *   - Check now reads a newer manifest during an install: the vblank gives up
 *     the staged update without restarting. An equal date still installs;
 *   - the game quit during the download (not on Windows): the install stopped
 *     and its thread over once updateShutdown returns;
 *   - the bytes hashed are the bytes used: an archive replaced on disk after
 *     its hash is not what is unpacked; a setup replaced or changed after its
 *     hash is refused just before its use (Windows: it cannot be, while held);
 *   - update/files.txt naming another folder than the copy's: never acted on
 *     (no file there moved or deleted, the list left as it is). A second copy
 *     sharing the downloads cannot install until the first finishes its swap
 *     and tidies up.
 *   - POSIX: another process cannot tidy or replace a live download or a
 *     READY install. After cancellation, failure, swap or an abrupt exit,
 *     the next process can install or clean up at once.
 *   - Android's answers in the player's words (updateInstallRefusal), the corner
 *     note's and the menu's: a refusal by developer verification says what to do,
 *     never that the player cancelled, and neither text is cut; the other
 *     failures as they were.
 *
 *     updateinstalltest                  the checks above
 *     updateinstalltest --unpack ARCHIVE each file as the updater reads it: "path size crc32 x", then "top NAME"
 *                                        (tools/test_update_install.py compares Python's own archives) */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <SDL3/SDL.h>

#include "monocypher-ed25519.h"
#include "system/settings.h"
#include "test/env.h"
#include "update/update_archive.h"
#include "update/update_install.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define NOTICE_MAX 160 /* the note's English line with its end (gpu/notice.h Notice), the smallest it passes through */
static int restarts, notices;
static char lastNotice[NOTICE_MAX];

/* Count the request and return, as when the new executable cannot start. */
void quitAndStart(const char* exe) {
    (void)exe;
    restarts++;
}

unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...) {
    (void)seconds, (void)why;
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastNotice, sizeof lastNotice, fmt, args);
    va_end(args);
    notices++;
    return 1;
}

void presentNotice(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(lastNotice, sizeof lastNotice, fmt, args);
    va_end(args);
    notices++;
}

/* ---- archives made here -------------------------------------------------------------------------- */

typedef struct {
    uint8_t* b;
    size_t n, cap;
} Buf;

static void put(Buf* o, const void* data, size_t n) {
    if (o->n + n > o->cap) {
        o->cap = (o->n + n) * 2 + 1024;
        o->b = realloc(o->b, o->cap);
    }
    memcpy(o->b + o->n, data, n);
    o->n += n;
}

static void put16(Buf* o, uint32_t v) {
    uint8_t p[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
    put(o, p, 2);
}

static void put32(Buf* o, uint32_t v) {
    put16(o, v & 0xffff);
    put16(o, v >> 16);
}

/* Deflate data of stored blocks (RFC 1951 3.2.4): BFINAL on the last, LEN and NLEN, the bytes. */
static void deflateStored(Buf* o, const uint8_t* data, size_t n) {
    size_t at = 0;
    do {
        size_t len = n - at > 65535 ? 65535 : n - at;
        uint8_t head = at + len == n ? 1 : 0;
        put(o, &head, 1);
        put16(o, (uint32_t)len);
        put16(o, (uint32_t)~len & 0xffff);
        put(o, data + at, len);
        at += len;
    } while (at < n);
}

typedef struct {
    const char* name; /* the whole name, top folder and all */
    const char* text;
    int executable;
    char type; /* tar: '0' a file (default), '5' a folder, '2' a link */
} Item;

static void tarHeader(Buf* o, const char* name, size_t size, int mode, char type) {
    uint8_t h[512];
    memset(h, 0, sizeof h);
    snprintf((char*)h, 100, "%s", name);
    snprintf((char*)h + 100, 8, "%07o", mode);
    snprintf((char*)h + 108, 8, "%07o", 0);
    snprintf((char*)h + 116, 8, "%07o", 0);
    snprintf((char*)h + 124, 12, "%011o", (unsigned)size);
    snprintf((char*)h + 136, 12, "%011o", 0);
    h[156] = (uint8_t)type;
    memcpy(h + 257, "ustar", 6);
    memcpy(h + 263, "00", 2);
    memset(h + 148, ' ', 8);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += h[i];
    snprintf((char*)h + 148, 8, "%06o", sum);
    put(o, h, 512);
}

static void tarPad(Buf* o, size_t size) {
    static const uint8_t zero[512];
    if (size % 512) put(o, zero, 512 - size % 512);
}

/* A pax record "<length> key=value\n", its length counting its own digits. */
static void paxRecord(Buf* o, const char* key, const char* value) {
    char rec[600];
    int body = (int)(strlen(key) + strlen(value)) + 3, len = body + 1; /* " ", "=" and "\n" */
    while (snprintf(NULL, 0, "%d", len) + body != len) len = snprintf(NULL, 0, "%d", len) + body;
    snprintf(rec, sizeof rec, "%d %s=%s\n", len, key, value);
    put(o, rec, strlen(rec));
}

/* A tar in a gzip member (RFC 1952) whose header has gzFlags' optional fields: FHCRC (2), FEXTRA (4), FNAME
 * (8), FCOMMENT (16). The tar is freed. */
static Buf gzipOf(Buf t, uint8_t gzFlags) {
    Buf g = {0};
    uint8_t head[10] = {0x1f, 0x8b, 8, gzFlags, 0, 0, 0, 0, 0, 255};
    put(&g, head, 10);
    if (gzFlags & 4) {
        put16(&g, 8);
        put(&g, "XG\4\0data", 8); /* one subfield: SI1 SI2, LEN 4, its bytes */
    }
    if (gzFlags & 8) put(&g, "xg-1.tar", 9);
    if (gzFlags & 16) put(&g, "a comment\nof two lines", 23);
    if (gzFlags & 2) put16(&g, updateCrc32(0, g.b, g.n) & 0xffff);
    deflateStored(&g, t.b, t.n);
    put32(&g, updateCrc32(0, t.b, t.n));
    put32(&g, (uint32_t)t.n);
    free(t.b);
    return g;
}

static Buf targzFlags(const Item* items, int count, const char* paxLong, uint8_t gzFlags);

/* A tar of items (paxLong: one more file whose name only a pax header holds), in a gzip member. */
static Buf targz(const Item* items, int count, const char* paxLong) {
    return targzFlags(items, count, paxLong, 0);
}

static Buf targzFlags(const Item* items, int count, const char* paxLong, uint8_t gzFlags) {
    Buf t = {0};
    for (int i = 0; i < count; i++) {
        size_t size = items[i].text ? strlen(items[i].text) : 0;
        char type = items[i].type ? items[i].type : '0';
        tarHeader(&t, items[i].name, type == '0' ? size : 0, items[i].executable ? 0755 : 0644, type);
        if (type == '0') {
            put(&t, items[i].text, size);
            tarPad(&t, size);
        }
    }
    if (paxLong != NULL) {
        char rec[600];
        int body = (int)strlen(paxLong) + 7, len = body + 1; /* " path=...\n" and the length's own digits */
        while (snprintf(NULL, 0, "%d", len) + body != len) len = snprintf(NULL, 0, "%d", len) + body;
        snprintf(rec, sizeof rec, "%d path=%s\n", len, paxLong);
        tarHeader(&t, "././@PaxHeader", strlen(rec), 0644, 'x');
        put(&t, rec, strlen(rec));
        tarPad(&t, strlen(rec));
        tarHeader(&t, "short-name-replaced", 4, 0644, '0');
        put(&t, "long", 4);
        tarPad(&t, 4);
    }
    static const uint8_t zero[1024];
    put(&t, zero, 1024);
    return gzipOf(t, gzFlags);
}

/* A tar.gz of xg-1/sized.txt ("pax-sized", 9 bytes) whose ustar size field says 0 and whose pax header says
 * size=sizeValue, then xg-1/after.txt ("after", sized by its ustar header alone). */
static Buf targzPaxSize(const char* sizeValue) {
    Buf t = {0}, rec = {0};
    paxRecord(&rec, "size", sizeValue);
    tarHeader(&t, "././@PaxHeader", rec.n, 0644, 'x');
    put(&t, rec.b, rec.n);
    tarPad(&t, rec.n);
    free(rec.b);
    tarHeader(&t, "xg-1/sized.txt", 0, 0644, '0');
    put(&t, "pax-sized", 9);
    tarPad(&t, 9);
    tarHeader(&t, "xg-1/after.txt", 5, 0644, '0');
    put(&t, "after", 5);
    tarPad(&t, 5);
    static const uint8_t zero[1024];
    put(&t, zero, 1024);
    return gzipOf(t, 0);
}

/* How zipWith packs: every file's method (8: deflate in stored blocks; anything else: the bytes as they are,
 * the method number written), packedExtra added to each file's compressed size, an archive comment. */
typedef struct {
    uint32_t method;
    uint32_t packedExtra;
    const char* comment;
} ZipOpts;

/* A zip of items, flags on every entry (1: encrypted). An item of type '5' is a folder entry: stored, empty. */
static Buf zipWith(const Item* items, int count, uint32_t flags, ZipOpts o) {
    Buf z = {0}, cd = {0};
    for (int i = 0; i < count; i++) {
        const uint8_t* data = (const uint8_t*)(items[i].text ? items[i].text : "");
        size_t size = strlen((const char*)data), nameLen = strlen(items[i].name);
        int folder = items[i].type == '5';
        uint32_t method = folder ? 0 : o.method;
        Buf d = {0};
        if (method == 8) {
            deflateStored(&d, data, size);
        } else {
            put(&d, data, size);
        }
        uint32_t crc = updateCrc32(0, data, size), local = (uint32_t)z.n;
        uint32_t packed = (uint32_t)d.n + (folder ? 0 : o.packedExtra);
        put32(&z, 0x04034b50);
        put16(&z, 20), put16(&z, flags), put16(&z, method), put16(&z, 0), put16(&z, 0);
        put32(&z, crc), put32(&z, packed), put32(&z, (uint32_t)size);
        put16(&z, (uint32_t)nameLen), put16(&z, 0);
        put(&z, items[i].name, nameLen);
        if (d.n) put(&z, d.b, d.n);
        put32(&cd, 0x02014b50);
        put16(&cd, 20), put16(&cd, 20), put16(&cd, flags), put16(&cd, method), put16(&cd, 0), put16(&cd, 0);
        put32(&cd, crc), put32(&cd, packed), put32(&cd, (uint32_t)size);
        put16(&cd, (uint32_t)nameLen), put16(&cd, 0), put16(&cd, 0), put16(&cd, 0), put16(&cd, 0);
        put32(&cd, folder ? 0x10 : 0), put32(&cd, local); /* external attributes: MS-DOS directory bit */
        put(&cd, items[i].name, nameLen);
        free(d.b);
    }
    uint32_t at = (uint32_t)z.n;
    size_t commentLen = o.comment != NULL ? strlen(o.comment) : 0;
    put(&z, cd.b, cd.n);
    put32(&z, 0x06054b50);
    put16(&z, 0), put16(&z, 0), put16(&z, (uint32_t)count), put16(&z, (uint32_t)count);
    put32(&z, (uint32_t)cd.n), put32(&z, at), put16(&z, (uint32_t)commentLen);
    if (commentLen) put(&z, o.comment, commentLen);
    free(cd.b);
    return z;
}

/* A zip of items (method 8, stored blocks), flags on every entry (1: encrypted). */
static Buf zip(const Item* items, int count, uint32_t flags) {
    ZipOpts o = {8, 0, NULL};
    return zipWith(items, count, flags, o);
}

/* ---- reading them back ----------------------------------------------------------------------------- */

typedef struct {
    int count;
    char paths[16][128];
    char data[16][128];
    int executable[16];
} Seen;

static int seeFile(void* user, const UpdateArchiveFile* f, char* why, size_t whySize) {
    (void)why, (void)whySize;
    Seen* s = (Seen*)user;
    if (s->count < 16) {
        snprintf(s->paths[s->count], 128, "%s", f->path);
        snprintf(s->data[s->count], 128, "%.*s", (int)f->size, (const char*)f->data);
        s->executable[s->count] = f->executable;
    }
    s->count++;
    return 1;
}

static int reads(Buf b, Seen* s, char* top, char* why) {
    memset(s, 0, sizeof *s);
    int ok = updateArchiveRead(b.b, b.n, seeFile, s, top, 128, why, 200);
    free(b.b);
    return ok;
}

static int refused(Buf b, const char* needle) {
    Seen s;
    char top[128], why[200] = "";
    int ok = reads(b, &s, top, why);
    if (ok || strstr(why, needle) == NULL) printf("  refusal: %s (wanted \"%s\")\n", ok ? "none" : why, needle);
    return !ok && s.count == 0 && strstr(why, needle) != NULL;
}

static void archiveTests(void) {
    static const Item files[] = {
        {"xg-1/", NULL, 0, '5'},
        {"xg-1/bin/xenogears", "new game", 1, 0},
        {"xg-1/share/xenogears-pc/release.txt", "version=2026.12.03.0\nkind=tarball\n", 0, 0},
        {"xg-1/empty.txt", "", 0, 0},
    };
    Seen s;
    char top[128], why[200] = "";
    CHECK(reads(targz(files, 4, "xg-1/share/doc/xenogears-pc/a-name-longer-than-the-hundred-bytes-a-ustar-name-"
                                "holds-without-its-prefix-field-xxxxxxxxxxxxxxxxxx.txt"),
                &s, top, why));
    CHECK(strcmp(top, "xg-1") == 0 && s.count == 4);
    CHECK(strcmp(s.paths[0], "bin/xenogears") == 0 && strcmp(s.data[0], "new game") == 0 && s.executable[0]);
    CHECK(strcmp(s.paths[1], "share/xenogears-pc/release.txt") == 0 && !s.executable[1]);
    CHECK(strcmp(s.paths[2], "empty.txt") == 0 && s.data[2][0] == '\0');
    CHECK(strncmp(s.paths[3], "share/doc/xenogears-pc/a-name-longer", 36) == 0 && strcmp(s.data[3], "long") == 0);
    CHECK(reads(zip(files + 1, 3, 0), &s, top, why));
    CHECK(strcmp(top, "xg-1") == 0 && s.count == 3 && strcmp(s.data[1], "version=2026.12.03.0\nkind=tarball\n") == 0);
    CHECK(!s.executable[0]); /* a zip's files are never executable here */
    {
        static uint8_t big[200000]; /* more than one stored block */
        for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i * 7);
        char* text = malloc(sizeof big + 1);
        memcpy(text, big, sizeof big);
        for (size_t i = 0; i < sizeof big; i++) text[i] = (char)(text[i] ? text[i] : 1);
        text[sizeof big] = '\0';
        Item one = {"top/big.bin", text, 0, 0};
        CHECK(reads(zip(&one, 1, 0), &s, top, why) && s.count == 1);
        CHECK(reads(targz(&one, 1, NULL), &s, top, why) && s.count == 1);
        free(text);
    }

    Item bad[2] = {{"xg-1/ok.txt", "x", 0, 0}, {NULL, "y", 0, 0}};
    static const char* const BAD_NAMES[][2] = {
        {"xg-1/../escape.txt", ". or .."},       {"/etc/passwd", "absolute"},
        {"xg-1/sub\\file.txt", "character"},    {"xg-2/other.txt", "more than one top folder"},
        {"xg-1/OK.TXT", "twice"},               {"xg-1/c:stream", "character"},
        {"xg-1//double.txt", ". or .."},
    };
    for (size_t i = 0; i < sizeof BAD_NAMES / sizeof BAD_NAMES[0]; i++) {
        bad[1].name = BAD_NAMES[i][0];
        CHECK(refused(zip(bad, 2, 0), BAD_NAMES[i][1]));
        CHECK(refused(targz(bad, 2, NULL), BAD_NAMES[i][1]));
    }
    /* The refusal names the entry exactly: a zip's name has no terminator, so nothing past it may show. */
    bad[1].name = "xg-1/../escape.txt";
    CHECK(refused(zip(bad, 2, 0), "(xg-1/../escape.txt)"));
    CHECK(refused(targz(bad, 2, NULL), "(xg-1/../escape.txt)"));
    Item link[2] = {{"xg-1/ok.txt", "x", 0, 0}, {"xg-1/link", NULL, 0, '2'}};
    CHECK(refused(targz(link, 2, NULL), "not a plain file"));
    CHECK(refused(zip(files + 1, 3, 1), "encrypted"));
    {
        Buf z = zip(files + 1, 3, 0);
        z.b[60] ^= 1; /* a byte of the first file's data */
        CHECK(refused(z, "CRC-32"));
        Buf g = targz(files, 4, NULL);
        g.b[g.n - 300] ^= 1; /* a byte of the tar */
        CHECK(refused(g, "CRC-32"));
        Buf cut = targz(files, 4, NULL);
        cut.n -= 40;
        CHECK(refused(cut, "gzip"));
        Buf zcut = zip(files + 1, 3, 0);
        zcut.n -= 5;
        CHECK(refused(zcut, "end record"));
        Buf other = {0};
        put(&other, "not an archive at all", 21);
        CHECK(refused(other, "neither"));
    }

    /* A gzip header's optional fields (FHCRC 2, FEXTRA 4, FNAME 8, FCOMMENT 16), alone and together, skipped:
     * the same files as the plain member. */
    {
        Seen plain;
        CHECK(reads(targz(files, 4, NULL), &plain, top, why) && plain.count == 3);
        static const uint8_t GZ_FLAGS[] = {2, 4, 8, 16, 4 | 8, 8 | 16, 2 | 4 | 8 | 16};
        for (size_t i = 0; i < sizeof GZ_FLAGS; i++) {
            int same = reads(targzFlags(files, 4, NULL, GZ_FLAGS[i]), &s, top, why) && s.count == plain.count &&
                       strcmp(top, "xg-1") == 0;
            for (int k = 0; same && k < plain.count; k++) {
                same = strcmp(s.paths[k], plain.paths[k]) == 0 && strcmp(s.data[k], plain.data[k]) == 0 &&
                       s.executable[k] == plain.executable[k];
            }
            if (!same) printf("  gzip flags %u: %s\n", GZ_FLAGS[i], why);
            CHECK(same);
        }
        /* An FNAME with no terminator before the trailer, an FEXTRA longer than the file: the header refused. */
        Buf name = {0};
        static const uint8_t NAMED[10] = {0x1f, 0x8b, 8, 8, 0, 0, 0, 0, 0, 255};
        put(&name, NAMED, 10);
        put(&name, "a-name-with-no-end-xx", 21);
        put(&name, "\0\0\0\0\0\0\0\0", 8);
        CHECK(refused(name, "the gzip header is damaged"));
        Buf extra = {0};
        static const uint8_t EXTRA[10] = {0x1f, 0x8b, 8, 4, 0, 0, 0, 0, 0, 255};
        put(&extra, EXTRA, 10);
        put16(&extra, 4000);
        put(&extra, "short extra field\0\0\0\0\0\0\0\0", 25);
        CHECK(refused(extra, "the gzip header is damaged"));
        /* A reserved flag bit, a method other than deflate: not a gzip member. */
        Buf reserved = targz(files, 4, NULL);
        reserved.b[3] = 0x20;
        CHECK(refused(reserved, "not a gzip file"));
        Buf method = targz(files, 4, NULL);
        method.b[2] = 7;
        CHECK(refused(method, "not a gzip file"));
    }

    /* A zip's stored (method 0) entries read back; one whose compressed size is not its size is refused. */
    {
        ZipOpts stored = {0, 0, NULL};
        CHECK(reads(zipWith(files + 1, 3, 0, stored), &s, top, why));
        CHECK(strcmp(top, "xg-1") == 0 && s.count == 3 && strcmp(s.paths[0], "bin/xenogears") == 0 &&
              strcmp(s.data[0], "new game") == 0 && strcmp(s.data[1], "version=2026.12.03.0\nkind=tarball\n") == 0 &&
              s.data[2][0] == '\0');
        ZipOpts mismatched = {0, 1, NULL};
        CHECK(refused(zipWith(files + 1, 3, 0, mismatched), "bin/xenogears is zip64 or packed in a way no release "
                                                             "is (method 0)"));
        /* An unsupported method (12, bzip2): refused, the method named. */
        ZipOpts bzip2 = {12, 0, NULL};
        CHECK(refused(zipWith(files + 1, 3, 0, bzip2), "bin/xenogears is zip64 or packed in a way no release is "
                                                       "(method 12)"));
    }

    /* A zip's folder entries (names ending in '/', the top folder's too): passed over, never visited as files;
     * a zip of folders only holds no file. */
    {
        static const Item withFolders[] = {
            {"xg-1/", NULL, 0, '5'},
            {"xg-1/bin/", NULL, 0, '5'},
            {"xg-1/bin/xenogears", "new game", 0, 0},
            {"xg-1/share/empty-folder/", NULL, 0, '5'},
            {"xg-1/share/readme.txt", "read me", 0, 0},
        };
        CHECK(reads(zip(withFolders, 5, 0), &s, top, why));
        CHECK(strcmp(top, "xg-1") == 0 && s.count == 2 && strcmp(s.paths[0], "bin/xenogears") == 0 &&
              strcmp(s.data[0], "new game") == 0 && strcmp(s.paths[1], "share/readme.txt") == 0 &&
              strcmp(s.data[1], "read me") == 0);
        CHECK(refused(zip(withFolders, 2, 0), "the archive holds no file"));
        /* A folder entry still has its name checked. */
        static const Item badFolder[] = {{"xg-1/ok.txt", "x", 0, 0}, {"xg-1/../up/", NULL, 0, '5'}};
        CHECK(refused(zip(badFolder, 2, 0), ". or .."));
    }

    /* A zip comment after the end record: the end record found before it (a false signature inside the
     * comment, whose length field does not reach the end, passed over), the files read. */
    {
        char comment[400];
        snprintf(comment, sizeof comment, "%s", "a release's comment PK\x05\x06 with a false end signature, ");
        size_t len = strlen(comment);
        while (len < sizeof comment - 1) comment[len++] = 'c';
        comment[len] = '\0';
        ZipOpts commented = {8, 0, comment};
        CHECK(reads(zipWith(files + 1, 3, 0, commented), &s, top, why));
        CHECK(strcmp(top, "xg-1") == 0 && s.count == 3 && strcmp(s.data[0], "new game") == 0);
        ZipOpts storedCommented = {0, 0, "short"};
        CHECK(reads(zipWith(files + 1, 3, 0, storedCommented), &s, top, why) && s.count == 3);
        /* The comment cut: its length field runs past the end, so no end record is found. */
        Buf cut = zipWith(files + 1, 3, 0, commented);
        cut.n -= 1;
        CHECK(refused(cut, "the zip has no end record"));
    }

    /* A pax size= record overrides the ustar size (here 0) for the next file only; one that is not a number
     * (or is empty) is refused. */
    {
        CHECK(reads(targzPaxSize("9"), &s, top, why));
        CHECK(strcmp(top, "xg-1") == 0 && s.count == 2 && strcmp(s.paths[0], "sized.txt") == 0 &&
              strcmp(s.data[0], "pax-sized") == 0 && strcmp(s.paths[1], "after.txt") == 0 &&
              strcmp(s.data[1], "after") == 0);
        CHECK(refused(targzPaxSize("9x"), "a pax size is not a size"));
        CHECK(refused(targzPaxSize("-9"), "a pax size is not a size"));
        CHECK(refused(targzPaxSize(""), "a pax size is not a size"));
    }
}

/* ---- an install -------------------------------------------------------------------------------------- */

static const char* const FIXTURE_SEED = "aab593a535cad866a4ee538be640cb87ea2ef32f54bdb19c54cb73ca5ca19f76";
static uint8_t secretKey[64], publicKey[32];
static uint8_t trusted[1][32];

static void keys(void) {
    uint8_t seed[32];
    for (int i = 0; i < 32; i++) {
        unsigned v;
        sscanf(FIXTURE_SEED + 2 * i, "%2x", &v);
        seed[i] = (uint8_t)v;
    }
    crypto_ed25519_key_pair(secretKey, publicKey, seed);
    memcpy(trusted[0], publicKey, 32);
}

static void base64(const uint8_t* in, size_t n, char* out) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = T[v >> 18 & 63];
        out[o++] = T[v >> 12 & 63];
        out[o++] = i + 1 < n ? T[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? T[v & 63] : '=';
    }
    out[o] = '\0';
}

typedef struct {
    char manifest[2048], sig[256];
} Response;

static void signResponse(Response* r) {
    uint8_t sig[64];
    char b64[96];
    crypto_ed25519_sign(sig, secretKey, (const uint8_t*)r->manifest, strlen(r->manifest));
    base64(sig, 64, b64);
    snprintf(r->sig, sizeof r->sig, "ed25519 %02x%02x%02x%02x%02x%02x%02x%02x %s\n", publicKey[0], publicKey[1],
             publicKey[2], publicKey[3], publicKey[4], publicKey[5], publicKey[6], publicKey[7], b64);
}

static long respond(const Response* r, const char* url, char* buf, size_t max) {
    const char* body = strstr(url, ".sig") != NULL ? r->sig : r->manifest;
    size_t n = strlen(body);
    if (n > max) return -1;
    memcpy(buf, body, n);
    return (long)n;
}

/* What the fake fetcher and download serve. */
static struct {
    Response reply;
    Buf asset;
    int downloads;
    int slow; /* the download in small pieces, a pause between */
    void (*halfway)(void); /* while the first half is on disk and the file still open */
    char down[128]; /* a folder (URL prefix) whose requests fail */
} S;

#define MADE 1796083200LL /* the served manifests' date= (seconds since 1970) */
#define LATER 1796169600LL

static void serveWith(const char* version, const char* kind, const char* platform, const char* name, Buf asset,
                      long long date, const char* min) {
    free(S.asset.b);
    S.asset = asset;
    uint8_t sum[64];
    crypto_sha512(sum, asset.b, asset.n);
    char hex[129], legacy[16], names[96];
    for (int i = 0; i < 64; i++) snprintf(hex + 2 * i, 3, "%02x", sum[i]);
    /* as packaging/update_manifest.py names a release: a day release's version= its legacy form, then release= */
    CHECK(releaseLegacyVersion(version, legacy, sizeof legacy));
    if (strcmp(legacy, version) == 0) {
        snprintf(names, sizeof names, "version=%s\n", version);
    } else {
        snprintf(names, sizeof names, "version=%s\nrelease=%s\n", legacy, version);
    }
    size_t at = strlen(names);
    if (date > 0) snprintf(names + at, sizeof names - at, "date=%lld\n", date);
    at = strlen(names);
    if (min != NULL) snprintf(names + at, sizeof names - at, "min=%s\n", min);
    snprintf(S.reply.manifest, sizeof S.reply.manifest,
             "format=1\n%spage=https://github.com/EtherAura/xenogears-pc/releases/tag/v%s\n"
             "download=https://example.invalid/download/v%s/\nupdates=on\nasset=%s %s %zu %s %s\n",
             names, version, version, kind, platform, asset.n, hex, name);
    signResponse(&S.reply);
}

static void serve(const char* version, const char* kind, const char* platform, const char* name, Buf asset) {
    serveWith(version, kind, platform, name, asset, MADE, NULL);
}

static long fakeFetch(const char* url, char* buf, size_t max, char* why, size_t whySize) {
    if (S.down[0] != '\0' && strncmp(url, S.down, strlen(S.down)) == 0) {
        snprintf(why, whySize, "Could not resolve host");
        return -1;
    }
    return respond(&S.reply, url, buf, max);
}

static int fakeDownload(const char* url, const char* path, uint64_t size, UpdateProgress progress, void* user,
                        char* why, size_t whySize) {
    (void)url;
    S.downloads++;
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io == NULL) return 0;
    size_t piece = S.slow ? 128 : S.asset.n;
    if (S.halfway != NULL) piece = (S.asset.n + 1) / 2;
    for (size_t at = 0; at < S.asset.n; at += piece) {
        size_t n = S.asset.n - at < piece ? S.asset.n - at : piece;
        SDL_WriteIO(io, S.asset.b + at, n);
        if (at == 0 && S.halfway != NULL) {
            CHECK(SDL_FlushIO(io));
            S.halfway();
        }
        if (S.slow) SDL_Delay(20);
        if (!progress(user, at + n, size)) {
            SDL_CloseIO(io);
            snprintf(why, whySize, "cancelled");
            return 0;
        }
    }
    SDL_CloseIO(io);
    if (S.asset.n != size) {
        snprintf(why, whySize, "the download is %zu bytes, not %llu", S.asset.n, (unsigned long long)size);
        return 0;
    }
    return 1;
}

static char work[512];

/* What a program of the player's (or anything else that can write the pref folder) might do between the
 * hash of a download and its use: the tests' UpdateInstallPlace.hashed. */
static Buf evil;
static int tampered; /* 1: the file was replaced; 2: changed in place; -1: refused (Windows: held) */

static void replaceDownload(const char* path) {
    char other[1100];
    snprintf(other, sizeof other, "%s.other", path);
    SDL_IOStream* io = SDL_IOFromFile(other, "wb");
    if (io == NULL) return;
    SDL_WriteIO(io, evil.b, evil.n);
    SDL_CloseIO(io);
    tampered = SDL_RenamePath(other, path) ? 1 : -1;
    if (tampered < 0) SDL_RemovePath(other);
}

static void changeDownload(const char* path) {
    SDL_IOStream* io = SDL_IOFromFile(path, "r+b");
    tampered = -1;
    if (io == NULL) return;
    uint8_t x = 'X';
    tampered = SDL_WriteIO(io, &x, 1) == 1 ? 2 : -1;
    SDL_CloseIO(io);
}

#ifndef _WIN32
/* The player's cancel while the menu says "Checking the download...". */
static void cancelChecked(const char* path) {
    (void)path;
    updateInstallCancel();
}

/* A download that never ends by itself: it says it has begun, then waits for its progress to stop it. */
static SDL_AtomicInt downloadBegun;

static int endlessDownload(const char* url, const char* path, uint64_t size, UpdateProgress progress, void* user,
                           char* why, size_t whySize) {
    (void)url, (void)path;
    SDL_SetAtomicInt(&downloadBegun, 1);
    while (progress(user, 1, size)) SDL_Delay(5);
    snprintf(why, whySize, "cancelled");
    return 0;
}
#endif

static void writeText(const char* rel, const char* text) {
    char path[1024], folder[1024];
    snprintf(path, sizeof path, "%s%s", work, rel);
    snprintf(folder, sizeof folder, "%s", path);
    char* slash = strrchr(folder, '/');
    if (slash != NULL) {
        *slash = '\0';
        SDL_CreateDirectory(folder);
    }
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io != NULL) {
        SDL_WriteIO(io, text, strlen(text));
        SDL_CloseIO(io);
    }
}

static int textIs(const char* rel, const char* want) {
    char path[1024];
    snprintf(path, sizeof path, "%s%s", work, rel);
    size_t n = 0;
    char* t = (char*)SDL_LoadFile(path, &n);
    int same = want == NULL ? t == NULL : t != NULL && n == strlen(want) && memcmp(t, want, n) == 0;
    SDL_free(t);
    return same;
}

static int there(const char* rel) {
    char path[1024];
    snprintf(path, sizeof path, "%s%s", work, rel);
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info);
}

static void removeTree(const char* path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) return;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        char** names = SDL_GlobDirectory(path, "*", 0, NULL);
        for (char** n = names; n != NULL && *n != NULL; n++) {
            char child[1024];
            snprintf(child, sizeof child, "%s/%s", path, *n);
            removeTree(child);
        }
        SDL_free(names);
    }
    SDL_RemovePath(path);
}

/* A tarball copy of 2026.11.27 in work/copy/, its pref folder work/pref/. */
#define MARKER "copy/share/xenogears-pc/release.txt"
#define OLD_TARBALL_RELEASE "version=2026.11.27\nkind=tarball\n"

static void tarballPlace(UpdateInstallPlace* p) {
    memset(p, 0, sizeof *p);
    snprintf(p->root, sizeof p->root, "%scopy/", work);
    snprintf(p->exe, sizeof p->exe, "bin/xenogears");
    snprintf(p->downloads, sizeof p->downloads, "%spref/update/", work);
    p->kind = RELEASE_TARBALL;
    snprintf(p->version, sizeof p->version, "2026.11.27");
    snprintf(p->platform, sizeof p->platform, "linux-x86_64");
    snprintf(p->base, sizeof p->base, "https://example.invalid/latest/");
    p->fetch = fakeFetch;
    p->download = fakeDownload;
    p->keys = (const uint8_t (*)[32])trusted;
    p->keyCount = 1;
}

static void tarballCopy(UpdateInstallPlace* p) {
    removeTree(work);
    SDL_CreateDirectory(work);
    writeText("copy/bin/xenogears", "old game");
    writeText("copy/share/xenogears-pc/release.txt", OLD_TARBALL_RELEASE);
    writeText("copy/share/doc/xenogears-pc/COPYING", "old licence");
    writeText("copy/disc.cue", "the player's own");
    tarballPlace(p);
}

/* A day release's tarball names it as packaging/linux_release.py does: version= the legacy form (what the
 * updaters before the day form install by), release= the version. */
#define NEW_TARBALL_RELEASE "version=2026.12.300\nrelease=2026.12.03.0\nkind=tarball\n"
static const Item NEW_TARBALL[] = {
    {"xenogears-pc-2026.12.03.0-linux-x86_64/", NULL, 0, '5'},
    {"xenogears-pc-2026.12.03.0-linux-x86_64/bin/xenogears", "new game", 1, 0},
    {"xenogears-pc-2026.12.03.0-linux-x86_64/bin/xenogears-enhanced", "new enhanced", 1, 0},
    {"xenogears-pc-2026.12.03.0-linux-x86_64/share/xenogears-pc/release.txt", NEW_TARBALL_RELEASE, 0, 0},
    {"xenogears-pc-2026.12.03.0-linux-x86_64/share/doc/xenogears-pc/COPYING", "new licence", 0, 0},
};
#define TARBALL_NAME "xenogears-pc-2026.12.03.0-linux-x86_64.tar.gz"

/* The Steam Deck's archive (packaging/steamdeck_release.py): the same files, an SDL of its own, and its name. */
#define NEW_DECK_RELEASE NEW_TARBALL_RELEASE "platform=steamdeck-x86_64\n"
static const Item NEW_DECK[] = {
    {"xenogears-pc-2026.12.03.0-steamdeck-x86_64/", NULL, 0, '5'},
    {"xenogears-pc-2026.12.03.0-steamdeck-x86_64/bin/xenogears", "new game", 1, 0},
    {"xenogears-pc-2026.12.03.0-steamdeck-x86_64/lib/libSDL3.so.0", "new library", 0, 0},
    {"xenogears-pc-2026.12.03.0-steamdeck-x86_64/share/xenogears-pc/release.txt", NEW_DECK_RELEASE, 0, 0},
};
#define DECK_NAME "xenogears-pc-2026.12.03.0-steamdeck-x86_64.tar.gz"

static int unchanged(void) {
    return textIs("copy/bin/xenogears", "old game") && textIs("copy/share/doc/xenogears-pc/COPYING", "old licence") &&
           !there("copy/bin/xenogears.new") && !there("copy/bin/xenogears-enhanced") && !there("pref/update/files.txt") &&
           textIs("copy/disc.cue", "the player's own");
}

/* An install on its thread: READY or FAILED (5 seconds at most). */
static UpdateInstallStatus waitInstall(void) {
    UpdateInstallStatus now = updateInstallStatus();
    for (int i = 0; i < 500 && now.stage != INSTALL_READY && now.stage != INSTALL_FAILED; i++) {
        SDL_Delay(10);
        now = updateInstallStatus();
    }
    return now;
}

static UpdateInstallStatus installed(const UpdateInstallPlace* p) {
    CHECK(updateInstallStart(p));
    return waitInstall();
}

static void checkDuringInstall(ReleaseKind kind, long long installDate, long long checkDate);

/* Even when the folder's name is too long, the player gets the advice and as much of the name as fits. */
static void checkConflict(const UpdateInstallStatus* st, const char* root) {
    CHECK(st->stage == INSTALL_FAILED);
    CHECK(strstr(st->why, "another copy") != NULL && strstr(st->why, "unfinished update") != NULL);
    CHECK(strstr(st->why, "Start that copy once") != NULL && strstr(st->why, "try again") != NULL);
    const char* folder = strstr(st->why, "Its folder is ");
    CHECK(folder != NULL);
    if (folder == NULL) return;
    folder += strlen("Its folder is ");
    size_t room = sizeof st->why - 1 - (size_t)(folder - st->why);
    CHECK(room > 0 && strncmp(folder, root, room) == 0);
}

/* A start after any rename must still be able to find this copy's root. */
static struct {
    char path[1024];
    ReleaseKind kind;
    int installed, restored;
    int interrupt, refused;
} marker;

static void watchMarker(ReleaseKind kind) {
    memset(&marker, 0, sizeof marker);
    marker.kind = kind;
    snprintf(marker.path, sizeof marker.path, "%s%s", work, kind == RELEASE_ZIP ? "copy/release.txt" : MARKER);
}

static int moveWatchingMarker(const char* from, const char* to) {
    if (marker.interrupt && (marker.refused || strcmp(to, marker.path) == 0)) {
        if (!marker.refused) CHECK(strcmp(from + strlen(work), MARKER ".new") == 0);
        marker.refused++; /* the replacement, then every rename of the undo */
        return SDL_SetError("interrupted by the test");
    }
    if (!SDL_RenamePath(from, to)) return 0;
    char version[16];
    ReleaseKind kind;
    char* text = SDL_LoadFile(marker.path, NULL);
    int parsed = releaseParse(text, version, sizeof version, &kind);
    SDL_free(text);
    int old = strcmp(version, "2026.11.27") == 0, fresh = strcmp(version, "2026.12.03.0") == 0;
    if (!parsed) printf("  no release after %s -> %s\n", from, to);
    CHECK(parsed && kind == marker.kind && (old || fresh));
    if (strcmp(to, marker.path) == 0) {
        marker.installed += fresh;
        marker.restored += old;
    }
    return 1;
}

static void installTests(void) {
    UpdateInstallPlace p;
    UpdateInstallStatus st;
    char why[256] = "";

    /* A tarball copy updated: prepared, swapped, tidied. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY && strcmp(st.version, "2026.12.03.0") == 0);
    CHECK(st.done == st.total && st.total == S.asset.n);
    CHECK(textIs("copy/bin/xenogears", "old game") && textIs("copy/bin/xenogears.new", "new game"));
    CHECK(textIs("copy/bin/xenogears-enhanced.new", "new enhanced") && there("pref/update/" TARBALL_NAME));
#ifndef _WIN32
    {
        char path[1024];
        struct stat sb;
        snprintf(path, sizeof path, "%scopy/bin/xenogears.new", work);
        CHECK(stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0755);
        snprintf(path, sizeof path, "%scopy/share/doc/xenogears-pc/COPYING.new", work);
        CHECK(stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0644);
    }
#endif
    CHECK(updateInstallSwap(&p, why, sizeof why));
    CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/bin/xenogears.old", "old game"));
    CHECK(textIs("copy/bin/xenogears-enhanced", "new enhanced") && !there("copy/bin/xenogears-enhanced.old"));
    CHECK(textIs("copy/share/xenogears-pc/release.txt", NEW_TARBALL_RELEASE));
    CHECK(textIs("copy/disc.cue", "the player's own") && !there("copy/bin/xenogears.new"));
    CHECK(!updateInstallSwap(&p, why, sizeof why) && strstr(why, "nothing is ready") != NULL); /* once only */
    updateInstallTidy(&p);
    CHECK(!there("copy/bin/xenogears.old") && !there("copy/share/doc/xenogears-pc/COPYING.old"));
    CHECK(!there("pref/update/files.txt") && !there("pref/update/" TARBALL_NAME));
    CHECK(textIs("copy/bin/xenogears", "new game"));

    CHECK(st.date == MADE); /* the manifest's date, kept once READY (updateInstallVBlank) */

    /* The Steam Deck's copy takes its own archive, library and all, and neither copy takes the other's. */
    tarballCopy(&p);
    snprintf(p.own, sizeof p.own, "steamdeck-x86_64");
    snprintf(p.platform, sizeof p.platform, "%s", p.own);
    writeText("copy/lib/libSDL3.so.0", "old library");
    serve("2026.12.03.0", "tarball", "steamdeck-x86_64", DECK_NAME, targz(NEW_DECK, 4, NULL));
    CHECK(updateInstallPrepare(&p, &st) && updateInstallSwap(&p, why, sizeof why));
    CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/lib/libSDL3.so.0", "new library"));
    CHECK(textIs("copy/share/xenogears-pc/release.txt", NEW_DECK_RELEASE));
    tarballCopy(&p);
    snprintf(p.own, sizeof p.own, "steamdeck-x86_64");
    snprintf(p.platform, sizeof p.platform, "%s", p.own);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "has no tarball for steamdeck-x86_64") != NULL && unchanged());
    serve("2026.12.03.0", "tarball", "steamdeck-x86_64", DECK_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "is for any system, not steamdeck-x86_64") != NULL);
    CHECK(unchanged());
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_DECK, 4, NULL));
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "is for steamdeck-x86_64, not any system") != NULL);
    CHECK(unchanged());

    /* A stale .old from an earlier install: removed by the swap, so .old holds the version just replaced. */
    tarballCopy(&p);
    writeText("copy/bin/xenogears.old", "older game");
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
    CHECK(updateInstallSwap(&p, why, sizeof why));
    CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/bin/xenogears.old", "old game"));
#ifndef _WIN32
    /* An .old that cannot be removed yet (copy/bin read-only): the list and the archive kept with it; a later
     * tidy removes all three. */
    if (geteuid() != 0) { /* root removes from a read-only folder anyway */
        char bin[1024];
        snprintf(bin, sizeof bin, "%scopy/bin", work);
        chmod(bin, 0555);
        updateInstallTidy(&p);
        chmod(bin, 0755);
        CHECK(textIs("copy/bin/xenogears.old", "old game"));
        CHECK(there("pref/update/files.txt") && there("pref/update/" TARBALL_NAME));
    }
#endif
    updateInstallTidy(&p);
    CHECK(!there("copy/bin/xenogears.old") && !there("pref/update/files.txt") && !there("pref/update/" TARBALL_NAME));
    CHECK(textIs("copy/bin/xenogears", "new game"));

    /* A download that went no further (a .part, no list): removed by the tidy, the copy as it was. */
    tarballCopy(&p);
    writeText("pref/update/x.part", "partial download");
    updateInstallTidy(&p);
    CHECK(!there("pref/update/x.part") && unchanged());

    /* The archive replaced on disk after its hash: what is unpacked is what was hashed (read once). */
    {
        static const Item EVIL[] = {
            {"xenogears-pc-2026.12.03.0-linux-x86_64/bin/xenogears", "not the release", 1, 0},
            {"xenogears-pc-2026.12.03.0-linux-x86_64/share/xenogears-pc/release.txt", NEW_TARBALL_RELEASE, 0, 0},
        };
        tarballCopy(&p);
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
        evil = targz(EVIL, 2, NULL);
        tampered = 0;
        p.hashed = replaceDownload;
        CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY && tampered == 1);
        CHECK(textIs("copy/bin/xenogears.new", "new game") && textIs("copy/bin/xenogears", "old game"));
        CHECK(textIs("copy/bin/xenogears-enhanced.new", "new enhanced"));
        p.hashed = NULL;
        free(evil.b);
        memset(&evil, 0, sizeof evil);
    }

    /* A manifest dated before the newest this copy has read (a host serving an older signed one again), and
     * one for copies from a later release on: refused, nothing changed. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    p.seen = MADE + 1;
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "older than one this copy has read") != NULL);
    CHECK(unchanged() && !there("pref/update/" TARBALL_NAME));
    p.seen = MADE;
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY); /* the same one again: taken */
    tarballCopy(&p);
    serveWith("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL), 0, NULL);
    p.seen = MADE;
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "has no date") != NULL && unchanged());
    p.seen = 0;
    serveWith("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL), MADE,
              "2026.12.01.0");
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "from 2026.12.01.0 on only") != NULL && unchanged());
    serveWith("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL), MADE,
              "2026.11.27");
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY); /* min= this copy itself */

    /* update/files.txt names another folder (another copy's, or written by something else): never acted on. */
    {
        tarballCopy(&p);
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
        CHECK(updateInstallPrepare(&p, &st));
        UpdateInstallPlace other = p;
        snprintf(other.root, sizeof other.root, "%sanother-copy/", work);
        CHECK(!updateInstallSwap(&other, why, sizeof why) && strstr(why, "names another folder") != NULL);
        updateInstallTidy(&other);
        CHECK(!updateInstallPrepare(&other, &st));
        checkConflict(&st, p.root);
        CHECK(textIs("copy/bin/xenogears", "old game") && textIs("copy/bin/xenogears.new", "new game"));
        CHECK(there("pref/update/files.txt") && there("pref/update/" TARBALL_NAME)); /* left for its copy */
        other.root[0] = '\0'; /* a copy that does not install itself */
        updateInstallTidy(&other);
        CHECK(there("pref/update/files.txt") && textIs("copy/bin/xenogears.new", "new game"));
        updateInstallTidy(&p); /* its own copy: undone as usual */
        CHECK(unchanged());
        /* A list written to swap the player's files elsewhere: nothing there touched. */
        writeText("victim/notes.txt", "the player's notes");
        writeText("victim/notes.txt.new", "something else");
        char list[1400];
        snprintf(list, sizeof list, "root=%svictim/\nstate=swapping\nfile=notes.txt\n", work);
        writeText("pref/update/files.txt", list);
        updateInstallTidy(&p);
        CHECK(textIs("victim/notes.txt", "the player's notes") && textIs("victim/notes.txt.new", "something else"));
        CHECK(!there("victim/notes.txt.old") && there("pref/update/files.txt"));
        CHECK(!updateInstallSwap(&p, why, sizeof why) && strstr(why, "names another folder") != NULL);
    }

    /* The latest release's folder with no answer: the manifest from the backup address. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    snprintf(S.down, sizeof S.down, "%s", p.base);
    CHECK(!updateInstallPrepare(&p, &st) && st.stage == INSTALL_FAILED && unchanged()); /* none set */
    snprintf(p.fallback, sizeof p.fallback, "https://backup.invalid/update/");
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY && strcmp(st.version, "2026.12.03.0") == 0);
    S.down[0] = '\0'; /* the next test starts from a fresh copy (tarballCopy) */

    /* Refused, and nothing changed. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    S.asset.b[S.asset.n / 2] ^= 1; /* the download is not the manifest's file */
    CHECK(!updateInstallPrepare(&p, &st) && st.stage == INSTALL_FAILED && strstr(st.why, "SHA-512") != NULL);
    CHECK(unchanged() && !there("pref/update/" TARBALL_NAME) && !there("pref/update/" TARBALL_NAME ".part"));
    {
        Item other[5];
        memcpy(other, NEW_TARBALL, sizeof other);
        other[3].text = "version=2026.12.03.0\nkind=deb\n"; /* the .deb's */
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(other, 5, NULL));
        CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "names 2026.12.03.0 (deb)") != NULL && unchanged());
        other[3].text = "version=2026.12.02.0\nkind=tarball\n";
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(other, 5, NULL));
        CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "names 2026.12.02.0") != NULL && unchanged());
        other[3].text = "version=2026.12.300\nkind=tarball\n"; /* the legacy form without release= */
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(other, 5, NULL));
        CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "names no release") != NULL && unchanged());
        other[3].text = "version=2026.12.03.0\nkind=tarball\n"; /* the version alone, as a .deb writes it: read */
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(other, 5, NULL));
        CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
        tarballCopy(&p);
        memcpy(other, NEW_TARBALL, sizeof other);
        other[1].name = "xenogears-pc-2026.12.03.0-linux-x86_64/bin/something-else";
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(other, 5, NULL));
        CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "has no bin/xenogears") != NULL && unchanged());
    }
    serve("2026.11.27", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "latest release") != NULL && unchanged());
    serve("2026.12.03.0", "zip", "windows-x64", "x.zip", targz(NEW_TARBALL, 5, NULL));
    CHECK(!updateInstallPrepare(&p, &st) && strstr(st.why, "has no tarball for linux-x86_64") != NULL && unchanged());

#ifndef _WIN32
    /* A swap that fails half-way (share/doc read-only): every file back as it was. */
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&p, &st));
    char doc[1024];
    snprintf(doc, sizeof doc, "%scopy/share/doc/xenogears-pc", work);
    chmod(doc, 0555);
    int swapped = updateInstallSwap(&p, why, sizeof why);
    chmod(doc, 0755);
    if (geteuid() != 0) { /* root writes a read-only folder anyway */
        CHECK(!swapped && strstr(why, "COPYING") != NULL);
        CHECK(textIs("copy/bin/xenogears", "old game") && textIs("copy/bin/xenogears.new", "new game"));
        CHECK(!there("copy/bin/xenogears.old") && !there("copy/bin/xenogears-enhanced"));
        CHECK(textIs("copy/share/xenogears-pc/release.txt", "version=2026.11.27\nkind=tarball\n"));
        CHECK(updateInstallSwap(&p, why, sizeof why) && textIs("copy/bin/xenogears", "new game")); /* again: done */
    }
#endif

    /* A swap a crash interrupted: finished at the next start. A prepare a crash interrupted: undone. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&p, &st));
    {
        char list[1024], text[4096] = "";
        snprintf(list, sizeof list, "%sfiles.txt", p.downloads);
        size_t n = 0;
        char* t = (char*)SDL_LoadFile(list, &n);
        CHECK(t != NULL && strstr(t, "state=unpacked\n") != NULL);
        if (t != NULL) {
            snprintf(text, sizeof text, "%s", t);
            char* s = strstr(text, "state=unpacked");
            if (s != NULL) memcpy(s, "state=swapping", 14);
        }
        SDL_free(t);
        writeText("pref/update/files.txt", text); /* as if the swap had begun */
        char from[1024], to[1024]; /* the first file done, the crash came then */
        snprintf(from, sizeof from, "%scopy/bin/xenogears", work);
        snprintf(to, sizeof to, "%scopy/bin/xenogears.old", work);
        SDL_RenamePath(from, to);
        snprintf(to, sizeof to, "%scopy/bin/xenogears.new", work);
        SDL_RenamePath(to, from);
#ifndef _WIN32
        if (geteuid() != 0) { /* a rename that fails (share/doc read-only): kept as it is, finished next time */
            chmod(doc, 0555);
            updateInstallTidy(&p);
            chmod(doc, 0755);
            t = (char*)SDL_LoadFile(list, &n);
            CHECK(t != NULL && strstr(t, "state=swapping\n") != NULL);
            SDL_free(t);
            CHECK(textIs("copy/share/doc/xenogears-pc/COPYING", "old licence"));
            CHECK(there("copy/share/doc/xenogears-pc/COPYING.new"));
        }
#endif
        updateInstallTidy(&p);
        CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/bin/xenogears-enhanced", "new enhanced"));
        CHECK(textIs("copy/share/doc/xenogears-pc/COPYING", "new licence") && !there("copy/bin/xenogears.old"));
        CHECK(!there("pref/update/files.txt"));
    }
    tarballCopy(&p);
    CHECK(updateInstallPrepare(&p, &st));
    updateInstallTidy(&p); /* the game started again without finishing */
    CHECK(unchanged() && !there("pref/update/" TARBALL_NAME));

    /* A zip copy (Windows's layout, on any system). */
    {
        removeTree(work);
        SDL_CreateDirectory(work);
        writeText("copy/xenogears.exe", "old exe");
        writeText("copy/SDL3.dll", "old dll");
        writeText("copy/release.txt", "version=2026.11.27\nkind=zip\n");
        snprintf(p.root, sizeof p.root, "%scopy/", work);
        snprintf(p.exe, sizeof p.exe, "xenogears.exe");
        p.kind = RELEASE_ZIP;
        snprintf(p.platform, sizeof p.platform, "windows-x64");
        static const Item NEW_ZIP[] = {
            {"xenogears-pc-2026.12.03.0-windows-x64/xenogears.exe", "new exe", 0, 0},
            {"xenogears-pc-2026.12.03.0-windows-x64/SDL3.dll", "new dll", 0, 0},
            {"xenogears-pc-2026.12.03.0-windows-x64/release.txt", "version=2026.12.300\nrelease=2026.12.03.0\nkind=zip\n",
             0, 0},
        };
        serve("2026.12.03.0", "zip", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64.zip", zip(NEW_ZIP, 3, 0));
        watchMarker(p.kind);
        p.move = moveWatchingMarker;
        CHECK(updateInstallPrepare(&p, &st) && updateInstallSwap(&p, why, sizeof why));
        CHECK(marker.installed == 1 && textIs("copy/release.txt.old", "version=2026.11.27\nkind=zip\n"));
        CHECK(textIs("copy/xenogears.exe", "new exe") && textIs("copy/xenogears.exe.old", "old exe"));
        CHECK(textIs("copy/SDL3.dll", "new dll") &&
              textIs("copy/release.txt", "version=2026.12.300\nrelease=2026.12.03.0\nkind=zip\n"));
        updateInstallTidy(&p);
        CHECK(!there("copy/release.txt.old") && !there("copy/release.txt.new"));
        CHECK(!there("copy/release.txt.update-tmp") && !there("pref/update/files.txt"));
        CHECK(!there("copy/xenogears.exe.old") && !there("copy/SDL3.dll.old"));

        /* Another zip's folder may be on a drive that is not mounted. */
        char root[900], list[1024];
        snprintf(root, sizeof root, "%soffline/%0150d/%0150d/", work, 0, 0);
        snprintf(list, sizeof list, "root=%s\nstate=unpacking\nfile=xenogears.exe\n", root);
        writeText("pref/update/files.txt", list);
        int downloads = S.downloads;
        CHECK(!updateInstallPrepare(&p, &st));
        checkConflict(&st, root);
        CHECK(S.downloads == downloads);
        CHECK(textIs("pref/update/files.txt", list) && !there("copy/xenogears.exe.new"));
    }

    /* A setup copy: the setup only downloaded and checked. */
    {
        tarballCopy(&p);
        p.kind = RELEASE_SETUP;
        snprintf(p.platform, sizeof p.platform, "windows-x64");
        Buf setup = {0};
        put(&setup, "MZ a setup", 10);
        serve("2026.12.03.0", "setup", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64-setup.exe", setup);
        CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
        CHECK(textIs("pref/update/xenogears-pc-2026.12.03.0-windows-x64-setup.exe", "MZ a setup"));
        CHECK(textIs("copy/bin/xenogears", "old game") && !there("pref/update/files.txt"));
        CHECK(updateInstallCheckHeld(why, sizeof why)); /* held, and still the manifest's: started */

        /* Replaced after its hash, or changed in place: refused just before Windows (or Android) opens it by its
         * path. On Windows it is held without write or delete sharing, so neither can happen. */
        const char* SETUP = "pref/update/xenogears-pc-2026.12.03.0-windows-x64-setup.exe";
        Buf again = {0};
        put(&again, "MZ a setup", 10);
        serve("2026.12.03.0", "setup", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64-setup.exe", again);
        put(&evil, "MZ another program", 18);
        tampered = 0;
        p.hashed = replaceDownload;
        CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
#ifdef _WIN32
        CHECK(tampered == -1 && textIs(SETUP, "MZ a setup") && updateInstallCheckHeld(why, sizeof why));
#else
        CHECK(tampered == 1 && textIs(SETUP, "MZ another program"));
        CHECK(!updateInstallCheckHeld(why, sizeof why) && strstr(why, "no longer the file that was checked") != NULL);
#endif
        free(evil.b);
        memset(&evil, 0, sizeof evil);
        Buf third = {0};
        put(&third, "MZ a setup", 10);
        serve("2026.12.03.0", "setup", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64-setup.exe", third);
        tampered = 0;
        p.hashed = changeDownload;
        CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
#ifdef _WIN32
        CHECK(tampered == -1 && textIs(SETUP, "MZ a setup") && updateInstallCheckHeld(why, sizeof why));
#else
        CHECK(tampered == 2 && textIs(SETUP, "XZ a setup"));
        CHECK(!updateInstallCheckHeld(why, sizeof why) && strstr(why, "changed since it was checked") != NULL);
#endif
        p.hashed = NULL;
        p.kind = RELEASE_TARBALL; /* a later tarball install gives the held setup up */
        snprintf(p.platform, sizeof p.platform, "linux-x86_64");
        serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
        CHECK(updateInstallPrepare(&p, &st) && !updateInstallCheckHeld(why, sizeof why));
        CHECK(strstr(why, "no checked download is held") != NULL);
    }

    /* On its thread: the progress, and a cancel. */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallStart(&p));
    UpdateInstallStatus now = updateInstallStatus();
    for (int i = 0; i < 500 && now.stage != INSTALL_READY && now.stage != INSTALL_FAILED; i++) {
        SDL_Delay(10);
        now = updateInstallStatus();
    }
    CHECK(now.stage == INSTALL_READY && strcmp(now.version, "2026.12.03.0") == 0 && now.done == now.total);
    CHECK(updateInstallFinish(why, sizeof why) && textIs("copy/bin/xenogears", "new game"));
    tarballCopy(&p);
    S.slow = 1;
    CHECK(updateInstallStart(&p));
    for (int i = 0; i < 200 && updateInstallStatus().done == 0; i++) SDL_Delay(5);
    CHECK(updateInstallStatus().stage == INSTALL_DOWNLOADING);
    updateInstallCancel();
    now = updateInstallStatus();
    for (int i = 0; i < 500 && now.stage != INSTALL_FAILED; i++) {
        SDL_Delay(10);
        now = updateInstallStatus();
    }
    CHECK(now.stage == INSTALL_FAILED && strstr(now.why, "cancelled") != NULL && unchanged());
    CHECK(!updateInstallFinish(why, sizeof why));
    S.slow = 0;

    /* At the vblank, a swap that fails (COPYING.old a folder with a file in it: not removed, whoever runs this):
     * FAILED with why, every file as it was, so the menu offers the install again. */
    tarballCopy(&p);
    writeText("copy/share/doc/xenogears-pc/COPYING.old/kept.txt", "in the way");
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(installed(&p).stage == INSTALL_READY);
    updateInstallVBlank();
    now = updateInstallStatus();
    CHECK(now.stage == INSTALL_FAILED && strstr(now.why, "COPYING.old") != NULL);
    CHECK(textIs("copy/bin/xenogears", "old game") && textIs("copy/share/doc/xenogears-pc/COPYING", "old licence"));
    {
        /* Nothing in the way any more: the next install goes in. READY still, as the files are in place
         * even though quitAndStart returned. */
        int before = restarts;
        char old[1024];
        snprintf(old, sizeof old, "%scopy/share/doc/xenogears-pc/COPYING.old", work);
        removeTree(old);
        CHECK(installed(&p).stage == INSTALL_READY);
        updateInstallVBlank();
        CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/share/doc/xenogears-pc/COPYING", "new licence"));
        CHECK(updateInstallStatus().stage == INSTALL_READY);
        CHECK(restarts == before + 1);
    }

    checkDuringInstall(RELEASE_TARBALL, MADE, LATER);
    checkDuringInstall(RELEASE_TARBALL, MADE, MADE);
    checkDuringInstall(RELEASE_TARBALL, LATER, MADE);
    checkDuringInstall(RELEASE_TARBALL, 0, LATER);
    checkDuringInstall(RELEASE_TARBALL, 0, 0);
#ifndef _WIN32
    /* A setup that does not start: FAILED with why. */
    {
        tarballCopy(&p);
        p.kind = RELEASE_SETUP;
        snprintf(p.platform, sizeof p.platform, "windows-x64");
        Buf setup = {0};
        put(&setup, "MZ a setup", 10);
        serve("2026.12.03.0", "setup", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64-setup.exe", setup);
        CHECK(installed(&p).stage == INSTALL_READY);
        updateInstallVBlank();
        now = updateInstallStatus();
        CHECK(now.stage == INSTALL_FAILED && strstr(now.why, "the setup can only run on Windows") != NULL);
    }

    /* A setup cancelled while it is checked (0), or once READY (1): never started, the held file given up and
     * the download removed. */
    for (int ready = 0; ready < 2; ready++) {
        int before = notices;
        tarballCopy(&p);
        p.kind = RELEASE_SETUP;
        snprintf(p.platform, sizeof p.platform, "windows-x64");
        p.hashed = ready ? NULL : cancelChecked;
        Buf setup = {0};
        put(&setup, "MZ a setup", 10);
        serve("2026.12.03.0", "setup", "windows-x64", "xenogears-pc-2026.12.03.0-windows-x64-setup.exe", setup);
        CHECK(installed(&p).stage == (ready ? INSTALL_READY : INSTALL_FAILED));
        if (ready) updateInstallCancel();
        updateInstallVBlank();
        now = updateInstallStatus();
        CHECK(now.stage == INSTALL_FAILED && strcmp(now.why, "cancelled") == 0);
        CHECK(notices == before);
        CHECK(!there("pref/update/xenogears-pc-2026.12.03.0-windows-x64-setup.exe") && unchanged());
        CHECK(!updateInstallCheckHeld(why, sizeof why) && strstr(why, "no checked download is held") != NULL);
    }
    checkDuringInstall(RELEASE_SETUP, MADE, LATER);
#endif

    /* An unpacked archive cancelled before the vblank takes it: nothing installed, nothing left. */
    int beforeCancel = notices;
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(installed(&p).stage == INSTALL_READY && textIs("copy/bin/xenogears.new", "new game"));
    updateInstallCancel();
    updateInstallVBlank();
    now = updateInstallStatus();
    CHECK(now.stage == INSTALL_FAILED && strcmp(now.why, "cancelled") == 0);
    CHECK(notices == beforeCancel);
    CHECK(unchanged() && !there("pref/update/" TARBALL_NAME) && !there("pref/update/files.txt"));
    CHECK(!there("copy/bin/xenogears.new") && !there("copy/bin/xenogears-enhanced.new"));
    CHECK(!there("copy/share/xenogears-pc/release.txt.new") && !there("copy/share/doc/xenogears-pc/COPYING.new"));
    updateInstallVBlank(); /* given up: a later vblank installs nothing */
    CHECK(updateInstallStatus().stage == INSTALL_FAILED && unchanged());

    /* The same without the cancel: installed. A cancel after that changes nothing. */
    CHECK(installed(&p).stage == INSTALL_READY);
    updateInstallVBlank();
    CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/share/doc/xenogears-pc/COPYING", "new licence"));
    CHECK(updateInstallStatus().stage == INSTALL_READY);
    updateInstallCancel();
    updateInstallVBlank();
    CHECK(textIs("copy/bin/xenogears", "new game") && textIs("copy/bin/xenogears.old", "old game"));
    CHECK(updateInstallStatus().stage == INSTALL_READY && there("pref/update/files.txt"));

    /* Cancelled while update/files.txt names another folder: no file there removed, the list left as it is. */
    tarballCopy(&p);
    CHECK(installed(&p).stage == INSTALL_READY);
    {
        char list[1400];
        writeText("victim/notes.txt.new", "something else");
        snprintf(list, sizeof list, "root=%svictim/\nstate=unpacked\nfile=notes.txt\n", work);
        writeText("pref/update/files.txt", list);
        updateInstallCancel();
        updateInstallVBlank();
        now = updateInstallStatus();
        CHECK(now.stage == INSTALL_FAILED && strcmp(now.why, "cancelled") == 0);
        CHECK(textIs("victim/notes.txt.new", "something else") && textIs("pref/update/files.txt", list));
        CHECK(textIs("copy/bin/xenogears", "old game"));
    }

#ifndef _WIN32
    /* The game quit during the download: the install is over once updateShutdown returns, with no wait here
     * (Windows lets the thread go instead). */
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    p.download = endlessDownload;
    CHECK(updateInstallStart(&p));
    for (int i = 0; i < 500 && SDL_GetAtomicInt(&downloadBegun) == 0; i++) SDL_Delay(10);
    CHECK(SDL_GetAtomicInt(&downloadBegun) == 1);
    updateShutdown();
    now = updateInstallStatus();
    CHECK(now.stage == INSTALL_FAILED && strcmp(now.why, "cancelled") == 0);
    if (now.stage != INSTALL_FAILED) printf("  after the shutdown: stage %d, not %d\n", now.stage, INSTALL_FAILED);
    CHECK(unchanged());
    updateInstallCancel(); /* one the shutdown left running ends here, so the test does too */
    for (int i = 0; i < 500 && now.stage != INSTALL_FAILED; i++) {
        SDL_Delay(10);
        now = updateInstallStatus();
    }
#endif
    removeTree(work);
}

/* ---- a swap whose undo fails too --------------------------------------------------------------------- */

#define EXE "copy/bin/xenogears"
#define ENHANCED "copy/bin/xenogears-enhanced"
#define LICENCE "copy/share/doc/xenogears-pc/COPYING"

/* A rename refused to the swap and its undo, as Windows refuses one while another program holds the file. */
typedef struct {
    const char *from, *to; /* in work */
    int times;             /* how often it is refused */
} Refusal;

static Refusal refusals[2];

static int moveUnlessRefused(const char* from, const char* to) {
    size_t n = strlen(work); /* every file of the copy is in it */
    for (int i = 0; i < 2; i++) {
        Refusal* r = &refusals[i];
        if (r->times > 0 && strcmp(from + n, r->from) == 0 && strcmp(to + n, r->to) == 0) {
            r->times--;
            SDL_SetError("refused by the test");
            return 0;
        }
    }
    return moveWatchingMarker(from, to);
}

static const Refusal NONE = {NULL, NULL, 0};
static const Refusal EXE_TO_NEW = {EXE, EXE ".new", 9}, EXE_FROM_OLD = {EXE ".old", EXE, 9};

/* A fresh copy's install, prepared, then swapped with a and b refused: it fails, with needle in why. inTheWay:
 * COPYING.old is a folder with a file in it (not removed, whoever runs this) until the swap has failed. */
static void failSwap(UpdateInstallPlace* p, Refusal a, Refusal b, int inTheWay, const char* needle) {
    UpdateInstallStatus st;
    char why[256] = "", old[1024];
    tarballCopy(p);
    if (inTheWay) writeText(LICENCE ".old/kept.txt", "in the way");
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(p, &st) && st.stage == INSTALL_READY);
    refusals[0] = a;
    refusals[1] = b;
    watchMarker(p->kind);
    p->move = moveUnlessRefused;
    CHECK(!updateInstallSwap(p, why, sizeof why) && strstr(why, needle) != NULL);
    p->move = NULL;
    snprintf(old, sizeof old, "%s" LICENCE ".old", work);
    if (inTheWay) removeTree(old);
}

static int listSays(const char* state) {
    char path[1100], line[32];
    snprintf(path, sizeof path, "%spref/update/files.txt", work);
    snprintf(line, sizeof line, "\nstate=%s\n", state);
    char* t = (char*)SDL_LoadFile(path, NULL);
    int says = t != NULL && strstr(t, line) != NULL;
    if (!says) printf("  files.txt: %s\n", t != NULL ? t : "none");
    SDL_free(t);
    return says;
}

/* No .new, .old, temporary copy or list. */
static int nothingLeft(void) {
    static const char* const FILES[] = {EXE, ENHANCED, "copy/share/xenogears-pc/release.txt", LICENCE};
    char path[256];
    for (size_t i = 0; i < sizeof FILES / sizeof FILES[0]; i++) {
        snprintf(path, sizeof path, "%s.new", FILES[i]);
        if (there(path)) return 0;
        snprintf(path, sizeof path, "%s.old", FILES[i]);
        if (there(path)) return 0;
    }
    return !there(MARKER ".update-tmp") && !there("pref/update/files.txt.tmp") && !there("pref/update/files.txt");
}

/* Every file the new release's, and nothing else of the install left. */
static int allNew(void) {
    return textIs(EXE, "new game") && textIs(ENHANCED, "new enhanced") && textIs(LICENCE, "new licence") &&
           textIs("copy/share/xenogears-pc/release.txt", NEW_TARBALL_RELEASE) && nothingLeft() &&
           textIs("copy/disc.cue", "the player's own");
}

/* The file and both its neighbours, NULL where there must be no file. */
static int fileIs(const char* rel, const char* now, const char* old, const char* fresh) {
    char path[256];
    snprintf(path, sizeof path, "%s.old", rel);
    if (!textIs(path, old)) return 0;
    snprintf(path, sizeof path, "%s.new", rel);
    return textIs(path, fresh) && textIs(rel, now);
}

static void failedUndoTests(void) {
    UpdateInstallPlace p;
    UpdateInstallStatus st;
    char why[256] = "";

    /* Every undo works: as before the swap, the new files still ready. */
    failSwap(&p, NONE, NONE, 1, "COPYING.old");
    CHECK(listSays("unpacked"));
    CHECK(textIs(EXE, "old game") && textIs(EXE ".new", "new game") && !there(EXE ".old"));
    CHECK(textIs(LICENCE, "old licence") && !there(ENHANCED));
    CHECK(marker.installed == 1 && marker.restored == 1);
    CHECK(fileIs(MARKER, OLD_TARBALL_RELEASE, NULL, NEW_TARBALL_RELEASE) && !there(MARKER ".update-tmp"));
    p.move = moveWatchingMarker;
    CHECK(updateInstallSwap(&p, why, sizeof why) && marker.installed == 2);
    updateInstallTidy(&p);
    CHECK(allNew());

    /* The new executable neither back to .new nor its .old to its name: left as they are, for the next start. */
    failSwap(&p, EXE_TO_NEW, EXE_FROM_OLD, 1, "COPYING.old");
    CHECK(listSays("swapping"));
    CHECK(textIs(EXE, "new game") && textIs(EXE ".old", "old game"));
    updateInstallTidy(&p);
    CHECK(allNew());

    /* Only the .old refused: the new executable under its name again, never none. */
    failSwap(&p, EXE_FROM_OLD, NONE, 1, "COPYING.old");
    CHECK(listSays("swapping"));
    CHECK(textIs(EXE, "new game") && textIs(EXE ".old", "old game"));
    updateInstallTidy(&p);
    CHECK(allNew());

    /* Only the way back to .new refused: the .old not put over the new file, its only copy. */
    failSwap(&p, EXE_TO_NEW, NONE, 1, "COPYING.old");
    CHECK(listSays("swapping"));
    CHECK(textIs(EXE, "new game") && textIs(EXE ".old", "old game"));
    updateInstallTidy(&p);
    CHECK(allNew());

    /* The file the swap fails at: its .old put back; when that is refused, its .new tried once more; when that
     * is too, both kept beside the empty name. */
    Refusal in = {LICENCE ".new", LICENCE, 1}, back = {LICENCE ".old", LICENCE, 9};
    failSwap(&p, in, NONE, 0, "in place");
    CHECK(listSays("unpacked") && textIs(EXE, "old game"));
    CHECK(textIs(LICENCE, "old licence") && textIs(LICENCE ".new", "new licence") && !there(LICENCE ".old"));
    failSwap(&p, in, back, 0, "in place");
    CHECK(listSays("swapping") && textIs(EXE, "old game"));
    CHECK(textIs(LICENCE, "new licence") && textIs(LICENCE ".old", "old licence"));
    updateInstallTidy(&p);
    CHECK(allNew());
    in.times = 9;
    failSwap(&p, in, back, 0, "in place");
    CHECK(listSays("swapping") && textIs(EXE, "old game"));
    CHECK(textIs(LICENCE ".new", "new licence") && textIs(LICENCE ".old", "old licence"));
    updateInstallTidy(&p);
    CHECK(allNew());

    /* A swap interrupted, and COPYING there only as its .old: put back, the other files new. */
    {
        char list[1400], from[1024], to[1024];
        tarballCopy(&p);
        CHECK(updateInstallPrepare(&p, &st));
        snprintf(list, sizeof list,
                 "root=%s\nstate=swapping\nfile=bin/xenogears\nfile=bin/xenogears-enhanced\n"
                 "file=share/xenogears-pc/release.txt\nfile=share/doc/xenogears-pc/COPYING\n",
                 p.root);
        writeText("pref/update/files.txt", list);
        snprintf(from, sizeof from, "%s" LICENCE, work);
        snprintf(to, sizeof to, "%s" LICENCE ".old", work);
        CHECK(SDL_RenamePath(from, to));
        snprintf(from, sizeof from, "%s" LICENCE ".new", work);
        CHECK(SDL_RemovePath(from));
#ifndef _WIN32
        if (geteuid() != 0) { /* not put back yet (its folder read-only): kept, and tried again at the next start */
            char doc[1024];
            snprintf(doc, sizeof doc, "%scopy/share/doc/xenogears-pc", work);
            chmod(doc, 0555);
            updateInstallTidy(&p);
            chmod(doc, 0755);
            CHECK(listSays("swapping") && textIs(LICENCE ".old", "old licence"));
        }
#endif
        updateInstallTidy(&p);
        CHECK(textIs(LICENCE, "old licence"));
        CHECK(textIs(EXE, "new game") && textIs(ENHANCED, "new enhanced") && nothingLeft());
    }
    removeTree(work);
}

/* ---- Check now during an install --------------------------------------------------------------------- */

static char* replaceEnv(const char* name, const char* value) {
    const char* given = getenv(name);
    char* saved = given != NULL ? SDL_strdup(given) : NULL;
    CHECK(testSetEnv(name, value) == 0);
    return saved;
}

static void restoreEnv(const char* name, char* saved) {
    if (saved != NULL) {
        CHECK(testSetEnv(name, saved) == 0);
        SDL_free(saved);
    } else {
#ifdef _WIN32
        CHECK(_putenv_s(name, "") == 0);
        CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name));
#else
        CHECK(SDL_unsetenv_unsafe(name) == 0);
#endif
    }
}

static Response checkReply;
static SDL_AtomicInt fetchEntered, releaseFetch;

static long checkFetch(const char* url, char* buf, size_t max, char* why, size_t whySize) {
    (void)why, (void)whySize;
    return respond(&checkReply, url, buf, max);
}

/* Hold the install's manifest until the game thread has taken the check's answer. */
static long pausedFetch(const char* url, char* buf, size_t max, char* why, size_t whySize) {
    if (strstr(url, ".sig") == NULL) {
        SDL_SetAtomicInt(&fetchEntered, 1);
        for (int i = 0; i < 1000 && !SDL_GetAtomicInt(&releaseFetch); i++) SDL_Delay(10);
        if (!SDL_GetAtomicInt(&releaseFetch)) {
            snprintf(why, whySize, "timed out waiting for Check now");
            return -1;
        }
    }
    return fakeFetch(url, buf, max, why, whySize);
}

static void checkDuringInstall(ReleaseKind kind, long long installDate, long long checkDate) {
    static const char* const SETTINGS[] = {"update_check", "update_last", "update_skip", "update_available",
                                           "update_page", "update_manifest_date"};
    char* saved[SDL_arraysize(SETTINGS)];
    updateReset();
    for (size_t i = 0; i < SDL_arraysize(SETTINGS); i++) {
        const char* old = settingsGet(SETTINGS[i]);
        saved[i] = old != NULL ? SDL_strdup(old) : NULL;
        settingsUnset(SETTINGS[i]);
    }
    settingsSet("update_check", "on");
    UpdateInstallPlace p;
    tarballCopy(&p);
    char path[1024], why[256] = "";
    snprintf(path, sizeof path, "%s" MARKER, work);
    char* release = replaceEnv("XG_RELEASE_FILE", path);
    char* launcher = replaceEnv("RECOMPLAUNCHER", "0");
    char* headless = replaceEnv("XG_HEADLESS", "0");
    releaseForget();
    CHECK(updateBlocked() == NULL && updateSetting() == UPDATE_ON);

    if (kind == RELEASE_SETUP) {
        p.kind = kind;
        snprintf(p.platform, sizeof p.platform, "windows-x64");
        Buf setup = {0};
        put(&setup, "MZ a setup", 10);
        serveWith("2026.12.03.0", "setup", p.platform, "setup.exe", setup, installDate, NULL);
    } else {
        serveWith("2026.12.03.0", "tarball", p.platform, TARBALL_NAME, targz(NEW_TARBALL, 5, NULL), installDate, NULL);
    }
    char date[32] = "";
    if (checkDate) snprintf(date, sizeof date, "date=%lld\n", checkDate);
    snprintf(checkReply.manifest, sizeof checkReply.manifest,
             "format=1\nversion=2026.12.04.0\n%spage=https://example.invalid/\nupdates=on\n", date);
    signResponse(&checkReply);
    updateTestWith(checkFetch, p.keys, p.keyCount);

    int starts = restarts, notes = notices;
    SDL_SetAtomicInt(&fetchEntered, 0);
    SDL_SetAtomicInt(&releaseFetch, 0);
    p.fetch = pausedFetch;
    p.seen = updateSeenDate();
    CHECK(p.seen == 0);
    CHECK(updateInstallStart(&p));
    for (int i = 0; i < 500 && !SDL_GetAtomicInt(&fetchEntered); i++) SDL_Delay(10);
    CHECK(SDL_GetAtomicInt(&fetchEntered));
    CHECK(updateStart(1) == 1);
    for (int i = 0; i < 500 && updateStatus()->running; i++) SDL_Delay(10);
    const UpdateStatus* check = updateStatus();
    CHECK(!check->running && check->forced && check->outcome == UPDATE_NEWER);
    CHECK(strcmp(check->version, "2026.12.04.0") == 0 && check->date == checkDate);
    CHECK(updateSeenDate() == checkDate);
    CHECK(updateInstallStatus().stage == INSTALL_CHECKING);
    SDL_SetAtomicInt(&releaseFetch, 1);

    UpdateInstallStatus now = waitInstall();
    CHECK(now.stage == INSTALL_READY && strcmp(now.version, "2026.12.03.0") == 0);
    if (kind == RELEASE_SETUP) {
        CHECK(there("pref/update/setup.exe") && updateInstallCheckHeld(why, sizeof why));
    } else {
        CHECK(listSays("unpacked") && there("pref/update/" TARBALL_NAME) && textIs(EXE ".new", "new game"));
    }
    for (int v = 0; v < 2; v++) { /* the next vblank must do nothing */
        updateInstallVBlank();
        now = updateInstallStatus();
        if (installDate < checkDate) {
            CHECK(now.stage == INSTALL_FAILED);
            CHECK(strstr(now.why, "newer update manifest") != NULL && strstr(now.why, "out of date") != NULL);
            CHECK(notices == notes + 1 && strstr(lastNotice, "The update stopped\n") == lastNotice &&
                  strstr(lastNotice, now.why) != NULL);
            CHECK(updateSeenDate() == checkDate);
            CHECK(restarts == starts);
            CHECK(unchanged() && textIs(MARKER, OLD_TARBALL_RELEASE));
            CHECK(nothingLeft());
            CHECK(!there("pref/update/" TARBALL_NAME));
            if (kind == RELEASE_SETUP) {
                CHECK(!there("pref/update/setup.exe"));
                CHECK(!updateInstallCheckHeld(why, sizeof why) && strstr(why, "no checked download is held") != NULL);
            }
        } else {
            CHECK(now.stage == INSTALL_READY && restarts == starts + 1);
            CHECK(updateSeenDate() == installDate);
            CHECK(fileIs(EXE, "new game", "old game", NULL) && textIs(ENHANCED, "new enhanced"));
            CHECK(textIs(MARKER, NEW_TARBALL_RELEASE) && textIs(LICENCE, "new licence"));
        }
    }

    updateReset();
    updateTestWith(NULL, NULL, 0);
    restoreEnv("XG_HEADLESS", headless);
    restoreEnv("RECOMPLAUNCHER", launcher);
    restoreEnv("XG_RELEASE_FILE", release);
    releaseForget();
    for (size_t i = 0; i < SDL_arraysize(SETTINGS); i++) {
        if (saved[i] != NULL) settingsSet(SETTINGS[i], saved[i]);
        else settingsUnset(SETTINGS[i]);
        SDL_free(saved[i]);
    }
    removeTree(work);
}

/* ---- the release file across a restart --------------------------------------------------------------- */

static void markerTests(void) {
    UpdateInstallPlace p;
    UpdateInstallStatus st;
    char why[256] = "";
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&p, &st));
    watchMarker(p.kind);
    p.move = moveWatchingMarker;
    marker.interrupt = 1;
    CHECK(!updateInstallSwap(&p, why, sizeof why) && strstr(why, "interrupted by the test") != NULL);
    CHECK(marker.refused > 1 && listSays("swapping"));
    CHECK(fileIs(MARKER, OLD_TARBALL_RELEASE, OLD_TARBALL_RELEASE, NEW_TARBALL_RELEASE));

    /* The next start knows the layout. Finish in the same root, then read the release afresh. */
    char* saved = replaceEnv("XG_RELEASE_FILE", marker.path);
    releaseForget();
    p.kind = releaseKind();
    CHECK(p.kind == RELEASE_TARBALL && strcmp(releaseVersion(), "2026.11.27") == 0);
    marker.interrupt = 0;
    updateInstallTidy(&p);
    releaseForget();
    CHECK(releaseKind() == RELEASE_TARBALL && strcmp(releaseVersion(), "2026.12.03.0") == 0);
    CHECK(marker.installed == 1);
    CHECK(allNew() && !there("pref/update/" TARBALL_NAME));

    CHECK(SDL_RemovePath(marker.path));
    releaseForget();
    CHECK(releaseKind() == RELEASE_DEV);
    writeText(MARKER ".old", OLD_TARBALL_RELEASE);
    writeText(MARKER ".new", NEW_TARBALL_RELEASE);
    releaseForget();
    CHECK(releaseKind() == RELEASE_DEV); /* neither neighbour is a release file */
    restoreEnv("XG_RELEASE_FILE", saved);
    releaseForget();

    /* The backup cannot be written. The old release is still live and the swap can be tried again. */
    tarballCopy(&p);
    CHECK(updateInstallPrepare(&p, &st));
    watchMarker(p.kind);
    p.move = moveWatchingMarker;
    writeText(MARKER ".update-tmp/kept.txt", "in the way");
    CHECK(!updateInstallSwap(&p, why, sizeof why) && strstr(why, "cannot back up") != NULL);
    CHECK(listSays("unpacked") && fileIs(MARKER, OLD_TARBALL_RELEASE, NULL, NEW_TARBALL_RELEASE));

    /* Refuse the rename to .old and an earlier file's undo. Leave a short copy as a crash could. */
    Refusal backup = {MARKER ".update-tmp", MARKER ".old", 1};
    failSwap(&p, backup, EXE_TO_NEW, 0, "refused by the test");
    CHECK(listSays("swapping") && fileIs(MARKER, OLD_TARBALL_RELEASE, NULL, NEW_TARBALL_RELEASE));
    writeText(MARKER ".update-tmp", "version=2");
    CHECK(textIs(MARKER ".update-tmp", "version=2"));
    p.move = moveWatchingMarker;
    updateInstallTidy(&p);
    CHECK(marker.installed == 1 && allNew());

    /* Interrupted while recreating .new on undo. Only the live file holds the new release. */
    Refusal fresh = {MARKER ".update-tmp", MARKER ".new", 1};
    failSwap(&p, fresh, NONE, 1, "COPYING.old");
    CHECK(listSays("swapping") && fileIs(MARKER, NEW_TARBALL_RELEASE, OLD_TARBALL_RELEASE, NULL));
    writeText(MARKER ".update-tmp", "version=2");
    CHECK(textIs(MARKER ".update-tmp", "version=2"));
    p.move = moveWatchingMarker;
    updateInstallTidy(&p);
    CHECK(allNew());

    /* The new copy made, but .old cannot replace the live file. Both releases are complete. */
    Refusal restore = {MARKER ".old", MARKER, 1};
    failSwap(&p, restore, NONE, 1, "COPYING.old");
    CHECK(listSays("swapping") && fileIs(MARKER, NEW_TARBALL_RELEASE, OLD_TARBALL_RELEASE, NEW_TARBALL_RELEASE));
    p.move = moveWatchingMarker;
    updateInstallTidy(&p);
    CHECK(allNew());
    removeTree(work);
}

/* ---- two copies sharing the pref folder -------------------------------------------------------------- */

/* The executable moved aside and its replacement put in place, then no more renames, even to undo it. */
static int movesLeft;

static int moveFirstFile(const char* from, const char* to) {
    if (movesLeft == 0) return SDL_SetError("refused by the test");
    movesLeft--;
    return SDL_RenamePath(from, to);
}

static void checkOtherCopy(int updated) {
    CHECK(fileIs("other/bin/xenogears", updated ? "new game" : "old game", NULL, NULL));
    CHECK(fileIs("other/bin/xenogears-enhanced", updated ? "new enhanced" : NULL, NULL, NULL));
    const char* release = updated ? NEW_TARBALL_RELEASE : OLD_TARBALL_RELEASE;
    CHECK(fileIs("other/share/xenogears-pc/release.txt", release, NULL, NULL));
    CHECK(fileIs("other/share/doc/xenogears-pc/COPYING", updated ? "new licence" : "old licence", NULL, NULL));
    CHECK(textIs("other/disc.cue", "the player's own"));
}

/* A stopped after the first file or after the whole swap. B is still as it was. */
static void checkPending(int swapped, const char* list) {
    CHECK(textIs("pref/update/files.txt", list));
    char path[1024];
    snprintf(path, sizeof path, "%spref/update/" TARBALL_NAME, work);
    size_t n = 0;
    void* archive = SDL_LoadFile(path, &n);
    CHECK(archive != NULL && n == S.asset.n && memcmp(archive, S.asset.b, n) == 0);
    SDL_free(archive);
    CHECK(!there("pref/update/" TARBALL_NAME ".part"));

    CHECK(fileIs(EXE, "new game", "old game", NULL));
    if (swapped) {
        CHECK(fileIs(ENHANCED, "new enhanced", NULL, NULL));
        CHECK(fileIs("copy/share/xenogears-pc/release.txt", NEW_TARBALL_RELEASE, OLD_TARBALL_RELEASE, NULL));
        CHECK(fileIs(LICENCE, "new licence", "old licence", NULL));
    } else {
        CHECK(fileIs(ENHANCED, NULL, NULL, "new enhanced"));
        CHECK(fileIs("copy/share/xenogears-pc/release.txt", OLD_TARBALL_RELEASE, NULL, NEW_TARBALL_RELEASE));
        CHECK(fileIs(LICENCE, "old licence", NULL, "new licence"));
    }
    CHECK(textIs("copy/disc.cue", "the player's own"));
    checkOtherCopy(0);
}

static void sharedDownloads(int swapped) {
    UpdateInstallPlace a;
    UpdateInstallStatus st;
    char why[256] = "", path[1024];
    tarballCopy(&a);
    UpdateInstallPlace b = a;
    snprintf(b.root, sizeof b.root, "%sother/", work);
    writeText("other/bin/xenogears", "old game");
    writeText("other/share/xenogears-pc/release.txt", OLD_TARBALL_RELEASE);
    writeText("other/share/doc/xenogears-pc/COPYING", "old licence");
    writeText("other/disc.cue", "the player's own");

    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    CHECK(updateInstallPrepare(&a, &st) && st.stage == INSTALL_READY);
    if (!swapped) {
        movesLeft = 2;
        a.move = moveFirstFile;
    }
    CHECK(updateInstallSwap(&a, why, sizeof why) == swapped);
    a.move = NULL;
    CHECK(listSays(swapped ? "swapped" : "swapping"));
    snprintf(path, sizeof path, "%spref/update/files.txt", work);
    char* list = (char*)SDL_LoadFile(path, NULL);
    CHECK(list != NULL && strstr(list, a.root) != NULL);
    int downloads = S.downloads;
    checkPending(swapped, list);
    updateInstallTidy(&b);
    checkPending(swapped, list);
    CHECK(!updateInstallPrepare(&b, &st));
    checkConflict(&st, a.root);
    CHECK(S.downloads == downloads);
    checkPending(swapped, list);
    SDL_free(list);

    updateInstallTidy(&a);
    CHECK(allNew() && !there("pref/update/" TARBALL_NAME));
    checkOtherCopy(0);
    CHECK(updateInstallPrepare(&b, &st) && st.stage == INSTALL_READY);
    CHECK(S.downloads == downloads + 1);
    CHECK(updateInstallSwap(&b, why, sizeof why));
    updateInstallTidy(&b);
    checkOtherCopy(1);
    CHECK(allNew() && !there("pref/update/" TARBALL_NAME));
    removeTree(work);
}

#ifndef _WIN32
/* Start this test again so the other game has its own updater state and opens the lock for itself. */
static const char* program;

static int anotherGame(const char* mode) {
    const char* args[] = {program, "--game", mode, NULL};
    SDL_Process* game = SDL_CreateProcess(args, false);
    if (game == NULL) return 0;
    int code = -1;
    SDL_WaitProcess(game, true, &code);
    SDL_DestroyProcess(game);
    return code == 0;
}

static void quitHalfway(void) {
    _exit(0);
}

static int game(const char* mode) {
    alarm(10); /* a blocking lock would wait forever for the parent, which is waiting for us */
    UpdateInstallPlace p;
    tarballPlace(&p);
    if (strcmp(mode, "tidy") == 0 || strcmp(mode, "tidy-other") == 0) {
        if (strcmp(mode, "tidy-other") == 0) snprintf(p.root, sizeof p.root, "%sother/", work);
        updateInstallTidy(&p);
        return 0;
    }
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    if (strcmp(mode, "quit-halfway") == 0) S.halfway = quitHalfway;
    UpdateInstallStatus st;
    int ready = updateInstallPrepare(&p, &st);
    if (strcmp(mode, "quit-ready") == 0 && ready && st.stage == INSTALL_READY) _exit(0);
    if (strcmp(mode, "busy") == 0) {
        CHECK(!ready && st.stage == INSTALL_FAILED && strstr(st.why, "another copy") && strstr(st.why, "try again"));
        CHECK(S.downloads == 0);
        return failures != 0;
    }
    return 1; /* a quit that never reached its point */
}

static int downloaded(int half) {
    char path[1024];
    snprintf(path, sizeof path, "%spref/update/" TARBALL_NAME "%s", work, half ? ".part" : "");
    size_t n = 0;
    void* bytes = SDL_LoadFile(path, &n);
    int same = bytes != NULL && n == (half ? (S.asset.n + 1) / 2 : S.asset.n) && memcmp(bytes, S.asset.b, n) == 0;
    SDL_free(bytes);
    return same;
}

static void tidyHalfway(void) {
    CHECK(downloaded(1));
    CHECK(anotherGame("tidy-other"));
    CHECK(downloaded(1));
    CHECK(anotherGame("tidy"));
    CHECK(downloaded(1));
}

static void checkReady(void) {
    CHECK(listSays("unpacked") && downloaded(0) && !there("pref/update/" TARBALL_NAME ".part"));
    CHECK(fileIs(EXE, "old game", NULL, "new game"));
    CHECK(fileIs(ENHANCED, NULL, NULL, "new enhanced"));
    CHECK(fileIs(MARKER, OLD_TARBALL_RELEASE, NULL, NEW_TARBALL_RELEASE));
    CHECK(fileIs(LICENCE, "old licence", NULL, "new licence"));
}

static void liveInstallTests(void) {
    UpdateInstallPlace p;
    UpdateInstallStatus st;
    char why[256] = "";
    tarballCopy(&p);
    serve("2026.12.03.0", "tarball", "linux-x86_64", TARBALL_NAME, targz(NEW_TARBALL, 5, NULL));
    S.halfway = tidyHalfway;
    CHECK(updateInstallPrepare(&p, &st) && st.stage == INSTALL_READY);
    S.halfway = NULL;
    checkReady();
    CHECK(updateInstallSwap(&p, why, sizeof why));
    CHECK(anotherGame("tidy") && allNew());

    /* A cancel at the vblank lets another game prepare immediately. It dies at READY. */
    tarballCopy(&p);
    CHECK(installed(&p).stage == INSTALL_READY);
    updateInstallCancel();
    updateInstallVBlank();
    st = updateInstallStatus();
    CHECK(st.stage == INSTALL_FAILED && strcmp(st.why, "cancelled") == 0 && unchanged() && nothingLeft());
    CHECK(!there("pref/update/" TARBALL_NAME));
    CHECK(anotherGame("quit-ready"));
    checkReady();
    updateInstallTidy(&p);
    CHECK(unchanged() && textIs(MARKER, OLD_TARBALL_RELEASE) && nothingLeft() && !there("pref/update/" TARBALL_NAME));

    /* The same after a failure, this time with the other game's partial download still open at exit. */
    S.asset.b[0] ^= 1;
    st = installed(&p);
    S.asset.b[0] ^= 1;
    CHECK(st.stage == INSTALL_FAILED && strstr(st.why, "SHA-512") && !there("pref/update/" TARBALL_NAME ".part"));
    CHECK(anotherGame("quit-halfway"));
    CHECK(downloaded(1) && !there("pref/update/files.txt"));
    updateInstallTidy(&p);
    CHECK(unchanged() && textIs(MARKER, OLD_TARBALL_RELEASE) && nothingLeft());
    CHECK(!there("pref/update/" TARBALL_NAME ".part"));

    /* READY survives another install attempt and both starts. The successor can tidy the swap. */
    CHECK(installed(&p).stage == INSTALL_READY);
    CHECK(anotherGame("busy"));
    checkReady();
    CHECK(anotherGame("tidy-other"));
    checkReady();
    CHECK(anotherGame("tidy"));
    checkReady();
    CHECK(updateInstallFinish(why, sizeof why));
    CHECK(listSays("swapped") && textIs(EXE ".old", "old game"));
    CHECK(anotherGame("tidy"));
    CHECK(allNew() && !there("pref/update/" TARBALL_NAME));

    /* A failed swap leaves its staging for a retry or the next start. */
    failSwap(&p, NONE, NONE, 1, "COPYING.old");
    CHECK(listSays("unpacked") && anotherGame("tidy"));
    CHECK(unchanged() && nothingLeft() && !there("pref/update/" TARBALL_NAME));
    removeTree(work);
}
#endif

/* ---- Android's answers in words ---------------------------------------------------------------------- */

/* The corner note's English text and the menu's reason for what Android said; 0 when either is cut. */
static int refusalSays(const char* said, char notice[512], char why[256]) {
    UpdateInstallRefusal r;
    updateInstallRefusal(said, &r);
    int n = snprintf(notice, 512, r.notice, r.detail); /* as presentNoticeInTurn formats it */
    snprintf(why, 256, "%s", r.why);
    int whole = n + 1 < NOTICE_MAX && strlen(why) < sizeof r.why - 1; /* + 1: the log joins the lines with ": " */
    if (!whole) printf("  cut: %s\n  or: %s\n", notice, why);
    return whole;
}

static int bothSay(const char* notice, const char* why, const char* needle) {
    int say = strstr(notice, needle) != NULL && strstr(why, needle) != NULL;
    if (!say) printf("  no \"%s\" in both: %s\n  and: %s\n", needle, notice, why);
    return say;
}

static void refusalTests(void) {
    char notice[512], why[256];

    /* Developer verification: the developer blocked (2), unknown (0), a number not known here, none, no number. */
    static const char* const UNVERIFIED[] = {"developer-verification:2",  "developer-verification:0",
                                             "developer-verification:7",  "developer-verification:-1",
                                             "developer-verification:10", "developer-verification:",
                                             "developer-verification:x"};
    for (size_t i = 0; i < sizeof UNVERIFIED / sizeof UNVERIFIED[0]; i++) {
        CHECK(refusalSays(UNVERIFIED[i], notice, why));
        CHECK(bothSay(notice, why, "developer is not verified"));
        CHECK(bothSay(notice, why, "advanced flow"));
        CHECK(bothSay(notice, why, "adb install -r"));
        CHECK(strstr(why, "install page") != NULL);
        CHECK(strstr(notice, "cancelled") == NULL && strstr(why, "cancelled") == NULL);
    }

    /* No network to check the developer over (1). */
    CHECK(refusalSays("developer-verification:1", notice, why));
    CHECK(bothSay(notice, why, "without a network connection"));
    CHECK(bothSay(notice, why, "ry again"));
    CHECK(strstr(notice, "cancelled") == NULL && strstr(why, "cancelled") == NULL);
    CHECK(strstr(notice, "not verified") == NULL && strstr(why, "not verified") == NULL);

    /* Every other failure, word for word as before. */
    CHECK(refusalSays("INSTALL_FAILED_UPDATE_INCOMPATIBLE: signatures do not match", notice, why));
    CHECK(strcmp(notice, "Android did not install the update\nIt is signed with another key than this app") == 0);
    CHECK(strcmp(why, "Android did not install it: it is signed with another key than this app") == 0);
    CHECK(refusalSays("INSTALL_FAILED_ABORTED: User rejected permissions", notice, why));
    CHECK(strcmp(notice, "Android did not install the update\nIt was cancelled") == 0);
    CHECK(strcmp(why, "Android did not install it: it was cancelled") == 0);
    CHECK(refusalSays("INSTALL_FAILED_INSUFFICIENT_STORAGE: 100% full", notice, why));
    CHECK(strcmp(notice, "Android did not install the update\nINSTALL_FAILED_INSUFFICIENT_STORAGE: 100% full") == 0);
    CHECK(strcmp(why, "Android did not install it: INSTALL_FAILED_INSUFFICIENT_STORAGE: 100% full") == 0);
}

/* ---- --unpack ---------------------------------------------------------------------------------------- */

static int listFile(void* user, const UpdateArchiveFile* f, char* why, size_t whySize) {
    (void)user, (void)why, (void)whySize;
    printf("%s %zu %08x %d\n", f->path, f->size, updateCrc32(0, f->data, f->size), f->executable);
    return 1;
}

/* Started by a launcher that updates this copy: never installed from here, whatever the copy could do itself. */
static void launcherTests(void) {
    const char* path = "updateinstalltest-release.txt";
    static const char text[] = "version=2026.11.27\nkind=tarball\n";
    CHECK(SDL_SaveFile(path, text, sizeof text - 1));
    testSetEnv("XG_RELEASE_FILE", path);
    releaseForget();
    UpdateInstallPlace place;
    char why[256] = "";
    testSetEnv("RECOMPLAUNCHER", "1");
    CHECK(!updateInstallPlace(&place, why, sizeof why) && strstr(why, "launcher") != NULL);
    testSetEnv("RECOMPLAUNCHER", "0");
    why[0] = '\0';
    updateInstallPlace(&place, why, sizeof why); /* (it may have another reason here, such as no way to download) */
    CHECK(strstr(why, "launcher") == NULL);
    testSetEnv("XG_RELEASE_FILE", "none");
    releaseForget();
    SDL_RemovePath(path);
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[1], "--unpack") == 0) {
        char top[256], why[256] = "";
        if (!updateArchiveReadFile(argv[2], listFile, NULL, top, sizeof top, why, sizeof why)) {
            printf("refused: %s\n", why);
            return 1;
        }
        printf("top %s\n", top);
        return 0;
    }
    testSetEnv("XG_SETTINGS", "none"); /* updateInstallVBlank keeps the manifest's date in the settings */
    char* here = SDL_GetCurrentDirectory();
    snprintf(work, sizeof work, "%supdateinstalltest-work/", here != NULL ? here : "");
    SDL_free(here);
    keys();
#ifndef _WIN32
    if (argc == 3 && strcmp(argv[1], "--game") == 0) return game(argv[2]);
    program = argv[0];
#endif
    if (argc != 1) {
        printf("usage: updateinstalltest [--unpack ARCHIVE]\n");
        return 2;
    }
    archiveTests();
    refusalTests();
    markerTests();
    failedUndoTests();
    sharedDownloads(0);
    sharedDownloads(1);
#ifndef _WIN32
    liveInstallTests();
#endif
    installTests();
    launcherTests();
    free(S.asset.b);
    if (failures) {
        printf("updateinstalltest: %d failure(s)\n", failures);
        return 1;
    }
    printf("updateinstalltest: ok\n");
    return 0;
}
