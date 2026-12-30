/* Saves backup (system/backup.c): a save folder into a .zip and back, byte
 * for byte, its subfolders too; an empty folder backs up as an archive of no
 * files; a damaged archive, one without settings.ini (an empty folder's too)
 * and one naming a file outside the folder restore nothing.
 *
 * However many files there are, all go in. A file that cannot go in is left
 * out, and backupWrite names the first and says how many: a name the reader
 * refuses (not on Windows, which has no such names), a file that opens but
 * cannot be read, a link to nothing, a name too long for the reader (Linux
 * only). A save folder that is missing, has a subfolder that cannot be listed
 * or holds more files than a .zip counts (both Linux only) is refused, and an
 * older archive stays as it was.
 *
 * A restore that cannot write one of its files (something in the way, or, not
 * on Windows, no room for it) replaces none and leaves no .new file; one that
 * cannot put a written file in its place says how many it replaced.
 *
 * A restore into the run's own save folder (backupRestore): its settings.ini stays the backup's, whatever this run
 * sets and saves after it; after one that replaced nothing, settings are saved as before.
 *
 * On Linux, quit or restart while the worker is partway through an export or restore, and quit with
 * the file picker still open. Only the worker must delay the quit.
 *
 * A bug report's ZIP holds the texts given and nothing else, and is no backup. */
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdatomic.h>
#include <sys/wait.h>
#endif

#include <SDL3/SDL.h>

#include "system/backup.h"
#include "system/settings.h"
#include "system/statecodec.h"
#include "system/statefile.h"
#include "../third_party/monocypher/monocypher-ed25519.h"
#ifdef __linux__
#include "system/system.h"
#endif
#include "test/env.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void put(const char* path, const void* data, size_t n) {
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    CHECK(io != NULL && SDL_WriteIO(io, data, n) == n);
    if (io != NULL) SDL_CloseIO(io);
}

static int same(const char* a, const char* b) {
    size_t na = 0, nb = 0;
    void* da = SDL_LoadFile(a, &na);
    void* db = SDL_LoadFile(b, &nb);
    int r = da != NULL && db != NULL && na == nb && memcmp(da, db, na) == 0;
    SDL_free(da);
    SDL_free(db);
    return r;
}

static SDL_EnumerationResult SDLCALL removeOne(void* user, const char* dirname, const char* fname) {
    (void)user;
    char path[4096]; /* (longNames' files are over 1024 bytes below the base) */
    snprintf(path, sizeof path, "%s%s", dirname, fname);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) SDL_EnumerateDirectory(path, removeOne, NULL);
    SDL_RemovePath(path);
    return SDL_ENUM_CONTINUE;
}

static void removeAll(const char* dir) {
    SDL_EnumerateDirectory(dir, removeOne, NULL);
    SDL_RemovePath(dir);
}

static void le16(unsigned char* p, unsigned v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void le32(unsigned char* p, Uint32 v) {
    le16(p, v & 0xffff);
    le16(p + 2, v >> 16);
}

/* A stored (uncompressed) zip of the given entries, written by hand; its length. */
static size_t storedZip(unsigned char* out, int count, const char* const* names, const size_t* nameLens,
                        const char* const* datas, const size_t* dataLens) {
    size_t at = 0, offsets[4];
    for (int i = 0; i < count; i++) {
        unsigned char* h = out + at;
        memset(h, 0, 30);
        le32(h, 0x04034b50);
        le16(h + 4, 20);
        le32(h + 14, SDL_crc32(0, datas[i], dataLens[i]));
        le32(h + 18, (Uint32)dataLens[i]);
        le32(h + 22, (Uint32)dataLens[i]);
        le16(h + 26, (unsigned)nameLens[i]);
        offsets[i] = at;
        at += 30;
        memcpy(out + at, names[i], nameLens[i]);
        at += nameLens[i];
        memcpy(out + at, datas[i], dataLens[i]);
        at += dataLens[i];
    }
    size_t directory = at;
    for (int i = 0; i < count; i++) {
        unsigned char* c = out + at;
        memset(c, 0, 46);
        le32(c, 0x02014b50);
        le16(c + 4, 20);
        le16(c + 6, 20);
        le32(c + 16, SDL_crc32(0, datas[i], dataLens[i]));
        le32(c + 20, (Uint32)dataLens[i]);
        le32(c + 24, (Uint32)dataLens[i]);
        le16(c + 28, (unsigned)nameLens[i]);
        le32(c + 42, (Uint32)offsets[i]);
        at += 46;
        memcpy(out + at, names[i], nameLens[i]);
        at += nameLens[i];
    }
    unsigned char* e = out + at;
    memset(e, 0, 22);
    le32(e, 0x06054b50);
    le16(e + 8, (unsigned)count);
    le16(e + 10, (unsigned)count);
    le32(e + 12, (Uint32)(at - directory));
    le32(e + 16, (Uint32)directory);
    return at + 22;
}

static unsigned rd16(const unsigned char* p) {
    return p[0] | (unsigned)p[1] << 8;
}

static Uint32 rd32(const unsigned char* p) {
    return rd16(p) | (Uint32)rd16(p + 2) << 16;
}

/* The end record of a zip in memory (found from the back), or NULL. */
static unsigned char* endRecord(unsigned char* z, size_t n) {
    for (size_t i = n >= 22 ? n - 22 + 1 : 0; i-- > 0;) {
        if (rd32(z + i) == 0x06054b50) return z + i;
    }
    return NULL;
}

/* 1 when the archive holds these texts and nothing else, in this order: by its directory, and by the header and the
 * stored bytes that each entry there points to. */
static int zipHolds(const char* zip, const BackupReportFile* files, int count) {
    size_t size = 0;
    unsigned char* z = SDL_LoadFile(zip, &size);
    unsigned char* end = z != NULL ? endRecord(z, size) : NULL;
    int ok = end != NULL && rd16(end + 10) == (unsigned)count;
    const unsigned char* entry = ok ? z + rd32(end + 16) : NULL;
    for (int i = 0; ok && i < count; i++) {
        const BackupReportFile* f = &files[i];
        size_t name = strlen(f->name);
        const unsigned char* local = z + rd32(entry + 42);
        ok = rd32(entry) == 0x02014b50 && rd16(entry + 28) == name && memcmp(entry + 46, f->name, name) == 0 &&
             rd32(entry + 24) == f->size && rd32(entry + 16) == SDL_crc32(0, f->data, f->size) &&
             rd32(local) == 0x04034b50 && rd16(local + 26) == name && memcmp(local + 30, f->name, name) == 0 &&
             rd32(local + 14) == rd32(entry + 16) && memcmp(local + 30 + name, f->data, f->size) == 0;
        entry += 46 + name;
    }
    ok = ok && entry == end;
    SDL_free(z);
    return ok;
}

static int emptyFolder(const char* dir) {
    int entries = 0;
    char** list = SDL_GlobDirectory(dir, NULL, 0, &entries);
    SDL_free(list);
    return list != NULL && entries == 0;
}

/* ---- files left out, folders refused ------------------------------------------------- */

typedef struct {
    char from[1200], to[1200], zip[1200]; /* a save folder holding settings.ini, an empty folder, an archive's path */
} Case;

static void makeCase(Case* c, const char* base, const char* name) {
    char path[1300];
    snprintf(c->from, sizeof c->from, "%s/%s", base, name);
    snprintf(c->to, sizeof c->to, "%s/%s-to", base, name);
    snprintf(c->zip, sizeof c->zip, "%s/%s.zip", base, name);
    CHECK(SDL_CreateDirectory(c->from) && SDL_CreateDirectory(c->to));
    snprintf(path, sizeof path, "%s/settings.ini", c->from);
    put(path, "speedup=0\n", 10);
}

/* 4100 small files and settings.ini: all of them go in and come back. */
static void manyFiles(const char* base) {
    Case c;
    char path[1300], other[1300], why[1200] = "";
    makeCase(&c, base, "many");
    for (int i = 0; i < 4100; i++) {
        snprintf(path, sizeof path, "%s/f%04d", c.from, i);
        put(path, &i, sizeof i);
    }
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why));
    if (files != 4101) printf("many files: %d backed up\n", files);
    CHECK(files == 4101);
    files = -1;
    int restored = backupRead(c.zip, c.to, &files, why, sizeof why);
    if (!restored || files != 4101) printf("many files: restored %d, %d files, why \"%s\"\n", restored, files, why);
    CHECK(restored);
    CHECK(files == 4101);
    snprintf(path, sizeof path, "%s/f4099", c.from);
    snprintf(other, sizeof other, "%s/f4099", c.to);
    CHECK(same(path, other));
}

/* No save folder, and an older backup at the archive's path: refused, the older one untouched. */
static void missingFolder(const char* base, const char* good) {
    char from[1200], zip[1200], why[1200] = "";
    snprintf(from, sizeof from, "%s/no-such-folder", base);
    snprintf(zip, sizeof zip, "%s/older.zip", base);
    CHECK(SDL_CopyFile(good, zip));
    int files = 12345;
    int wrote = backupWrite(from, zip, &files, why, sizeof why);
    if (wrote || why[0] == '\0') printf("missing folder: wrote %d, %d files, why \"%s\"\n", wrote, files, why);
    CHECK(!wrote);
    CHECK(why[0] != '\0');
    CHECK(files == 12345);
    CHECK(same(zip, good));
}

#ifndef _WIN32
/* Names the reader refuses, with a colon and with a backslash: left out, and what went in restores. */
static void refusedNames(const char* base) {
    Case c;
    char path[1300], why[1200] = "", cut[8] = "";
    makeCase(&c, base, "names");
    snprintf(path, sizeof path, "%s/a:b.mcs", c.from);
    put(path, "one", 3);
    snprintf(path, sizeof path, "%s/c\\d.mcs", c.from);
    put(path, "two", 3);
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why));
    if (files != 1 || strstr(why, "2 left out") == NULL) printf("refused names: %d files, why \"%s\"\n", files, why);
    CHECK(files == 1);
    CHECK(strstr(why, "a:b.mcs") != NULL || strstr(why, "c\\d.mcs") != NULL);
    CHECK(strstr(why, "2 left out") != NULL);
    files = -1;
    int restored = backupRead(c.zip, c.to, &files, why, sizeof why);
    if (!restored) printf("refused names: not restored, why \"%s\"\n", why);
    CHECK(restored);
    CHECK(files == 1);
    /* The number holds in a text cut short. */
    CHECK(backupWrite(c.from, c.zip, &files, cut, sizeof cut));
    CHECK(strncmp(cut, "2 left", 6) == 0);
}
#endif

/* ---- restores that fail part way, names that meet -------------------------------------- */

static const char oldCard[] = "an older card", oldIni[] = "speedup=1\nolder=1\n";

static int there(const char* dir, const char* name) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return SDL_GetPathInfo(path, NULL);
}

static int holds(const char* dir, const char* name, const char* text) {
    char path[1400];
    size_t n = 0;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    char* data = SDL_LoadFile(path, &n);
    int r = data != NULL && n == strlen(text) && memcmp(data, text, n) == 0;
    SDL_free(data);
    return r;
}

/* How many files and folders anywhere below `dir` have a name ending in ".new". */
static int countNew(const char* dir) {
    int entries = 0, found = 0;
    char** list = SDL_GlobDirectory(dir, NULL, 0, &entries);
    CHECK(list != NULL);
    for (int i = 0; list != NULL && i < entries; i++) {
        size_t n = strlen(list[i]);
        found += n >= 4 && strcmp(list[i] + n - 4, ".new") == 0;
    }
    SDL_free(list);
    return found;
}

/* A save folder with a card1.mcd and a settings.ini of its own. */
static void olderFolder(char* dir, size_t size, const char* base, const char* name) {
    char path[1400];
    snprintf(dir, size, "%s/%s", base, name);
    CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/card1.mcd", dir);
    put(path, oldCard, sizeof oldCard - 1);
    snprintf(path, sizeof path, "%s/settings.ini", dir);
    put(path, oldIni, sizeof oldIni - 1);
}

/* That folder after a restore that could not write `what`: as it was. */
static void checkUntouched(const char* dir, const char* what, int restored, int files, const char* why) {
    int before = failures;
    CHECK(restored == 0);
    CHECK(strstr(why, "cannot write") != NULL && strstr(why, what) != NULL);
    CHECK(files == 0);
    CHECK(holds(dir, "card1.mcd", oldCard));
    CHECK(holds(dir, "settings.ini", oldIni));
    CHECK(!there(dir, "empty.txt"));
    CHECK(countNew(dir) == 0);
    if (failures != before) printf("%s not writable: restored %d, %d files, why \"%s\"\n", what, restored, files, why);
}

/* 'states' is a file, so the archive's last file has no folder to go to; with that file gone all four restore. */
static void fileInTheWay(const char* base, const char* good) {
    char dir[1200], from[1200], path[1400], other[1400], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "filestates");
    snprintf(path, sizeof path, "%s/states", dir);
    put(path, "a file", 6);
    int files = -1;
    int restored = backupRead(good, dir, &files, why, sizeof why);
    checkUntouched(dir, "states/US/slot1.xgs", restored, files, why);
    CHECK(holds(dir, "states", "a file"));

    CHECK(SDL_RemovePath(path));
    files = -1;
    CHECK(backupRead(good, dir, &files, why, sizeof why));
    CHECK(files == 4);
    CHECK(countNew(dir) == 0);
    static const char* const names[] = {"card1.mcd", "empty.txt", "settings.ini", "states/US/slot1.xgs"};
    snprintf(from, sizeof from, "%s/from", base);
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s/%s", from, names[i]);
        snprintf(other, sizeof other, "%s/%s", dir, names[i]);
        CHECK(same(path, other));
    }
}

/* A folder named empty.txt.new: not the restore's, so it stays, while the card1.mcd.new written before it goes. */
static void folderNamedNew(const char* base, const char* good) {
    char dir[1200], path[1400], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "foldernew");
    snprintf(path, sizeof path, "%s/empty.txt.new", dir);
    CHECK(SDL_CreateDirectory(path));
    int files = -1;
    int restored = backupRead(good, dir, &files, why, sizeof why);
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    SDL_RemovePath(path);
    checkUntouched(dir, "empty.txt", restored, files, why);
}

#ifndef _WIN32
/* backupRead while no file may grow over `bytes` bytes: its result, -1 when the limit was not set or not put back.
 * It prints nothing itself, since a message may go to a file too. */
static int readLimited(rlim_t bytes, const char* zip, const char* dir, int* files, char* why, size_t size) {
    struct rlimit usual;
    void (*handler)(int) = signal(SIGXFSZ, SIG_IGN);
    if (handler == SIG_ERR || getrlimit(RLIMIT_FSIZE, &usual) != 0) return -1;
    struct rlimit tight = usual;
    tight.rlim_cur = bytes;
    if (setrlimit(RLIMIT_FSIZE, &tight) != 0) return -1;
    int restored = backupRead(zip, dir, files, why, size);
    int back = setrlimit(RLIMIT_FSIZE, &usual) == 0;
    signal(SIGXFSZ, handler);
    return back ? restored : -1;
}

/* The state, 300000 bytes and the archive's last file, does not fit; the card does. */
static void noRoom(const char* base, const char* good) {
    char dir[1200], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "noroom");
    int files = -1;
    int restored = readLimited(200000, good, dir, &files, why, sizeof why);
    checkUntouched(dir, "states/US/slot1.xgs", restored, files, why);
    CHECK(!there(dir, "states/US/slot1.xgs"));
    CHECK(!there(dir, "states/US/slot1.xgs.new"));
}
#endif

/* An archive of short texts at `zip`, its entries in the order given. */
static void putZip(const char* zip, int count, const char* const* names, const char* const* texts) {
    unsigned char built[1024];
    size_t nameLens[4], textLens[4];
    for (int i = 0; i < count; i++) {
        nameLens[i] = strlen(names[i]);
        textLens[i] = strlen(texts[i]);
    }
    put(zip, built, storedZip(built, count, names, nameLens, texts, textLens));
}

/* An archive with a file `a` and a file in a folder `a`: both can be written, but a.new cannot take the folder's
 * place. The one file replaced by then is counted, and no .new file stays. */
static void renameFails(const char* base) {
    static const char* const names[] = {"settings.ini", "a", "a/b"};
    static const char* const texts[] = {"speedup=0\n", "one", "two"};
    char dir[1200], zip[1200], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "norename");
    snprintf(zip, sizeof zip, "%s/norename.zip", base);
    putZip(zip, 3, names, texts);
    int files = -1;
    int restored = backupRead(zip, dir, &files, why, sizeof why);
    if (restored || files != 1) printf("rename fails: restored %d, %d files, why \"%s\"\n", restored, files, why);
    CHECK(restored == 0);
    CHECK(strstr(why, "cannot write") != NULL && strstr(why, "norename/a") != NULL && strstr(why, "a/b") == NULL);
    CHECK(files == 1);
    CHECK(holds(dir, "settings.ini", texts[0]));
    CHECK(holds(dir, "card1.mcd", oldCard));
    CHECK(countNew(dir) == 0);
}

/* An archive that names one file twice: the last copy wins, and both count. */
static void namedTwice(const char* base) {
    static const char* const names[] = {"card1.mcd", "settings.ini", "card1.mcd"};
    static const char* const texts[] = {"the first copy", "speedup=0\n", "the last"};
    char dir[1200], zip[1200], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "twice");
    snprintf(zip, sizeof zip, "%s/twice.zip", base);
    putZip(zip, 3, names, texts);
    int files = -1;
    int restored = backupRead(zip, dir, &files, why, sizeof why);
    if (!restored) printf("named twice: not restored, why \"%s\"\n", why);
    CHECK(restored);
    CHECK(files == 3);
    CHECK(holds(dir, "card1.mcd", texts[2]));
    CHECK(holds(dir, "settings.ini", texts[1]));
    CHECK(countNew(dir) == 0);
}

/* A leftover card1.mcd.new beside card1.mcd is a local temporary file: excluded on backup and skipped on restore. */
static void leftoverNew(const char* base) {
    static const char* const names[] = {"settings.ini", "card1.mcd.new", "card1.mcd"};
    static const char* const texts[] = {"speedup=0\n", "a cut", "a whole card"};
    Case c;
    char dir[1200], path[1300], why[1200] = "";
    makeCase(&c, base, "leftover");
    for (int i = 1; i < 3; i++) {
        snprintf(path, sizeof path, "%s/%s", c.from, names[i]);
        put(path, texts[i], strlen(texts[i]));
    }
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why) && files == 2 && why[0] == '\0');
    files = -1;
    int restored = backupRead(c.zip, c.to, &files, why, sizeof why);
    if (!restored) printf("leftover: not restored, why \"%s\"\n", why);
    CHECK(restored);
    CHECK(files == 2);
    CHECK(holds(c.to, "settings.ini", texts[0]));
    CHECK(holds(c.to, "card1.mcd", texts[2]));
    CHECK(!there(c.to, "card1.mcd.new"));
    CHECK(countNew(c.to) == 0);

    olderFolder(dir, sizeof dir, base, "leftoverfirst");
    putZip(c.zip, 3, names, texts);
    files = -1;
    restored = backupRead(c.zip, dir, &files, why, sizeof why);
    if (!restored) printf("leftover first: not restored, why \"%s\"\n", why);
    CHECK(restored);
    CHECK(files == 2);
    CHECK(holds(dir, "card1.mcd", texts[2]));
    CHECK(holds(dir, "settings.ini", texts[0]));
    CHECK(!there(dir, "card1.mcd.new"));
    CHECK(countNew(dir) == 0);
}

/* Local trust anchors and temporary files are never exported in a backup and never created or overwritten on restore
 * (case-insensitively). */
static void localOnlyFiles(const char* base) {
    static const char* const localNames[] = {
        "state.key",
        "devices",
        "states-own",
        "pending-load.bin",
        "states/US/schemas/0123456789abcdef.xgschema.mac",
        "states/US/slot1.xgs.tmp",
        "states/US/slot1.xgs.new",
        "states/US/slots.lock",
        "settings.ini.lock",
    };
    Case c;
    char path[1300], why[1200] = "";
    makeCase(&c, base, "localonly");
    snprintf(path, sizeof path, "%s/states/US/schemas", c.from);
    CHECK(SDL_CreateDirectory(path));
    for (size_t i = 0; i < sizeof localNames / sizeof localNames[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", c.from, localNames[i]);
        put(path, "secret-local", 12);
    }
    snprintf(path, sizeof path, "%s/states/US/schemas/0123456789abcdef.xgschema", c.from);
    put(path, "schema-bytes", 12);
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why));
    CHECK(files == 2 && why[0] == '\0'); /* settings.ini + .xgschema only */
    files = -1;
    CHECK(backupRead(c.zip, c.to, &files, why, sizeof why) && files == 2);
    CHECK(holds(c.to, "states/US/schemas/0123456789abcdef.xgschema", "schema-bytes"));
    for (size_t i = 0; i < sizeof localNames / sizeof localNames[0]; i++) {
        CHECK(!there(c.to, localNames[i]));
    }

    /* A hand-packed archive holding local-only entries (mixed case too) must not create or overwrite them. */
    char dest[1200];
    olderFolder(dest, sizeof dest, base, "localdest");
    snprintf(path, sizeof path, "%s/states/US/schemas", dest);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/state.key", dest);
    put(path, "own-key-bytes", 13);
    snprintf(path, sizeof path, "%s/states/US/schemas/a.xgschema.mac", dest);
    put(path, "own-mac-bytes", 13);
    snprintf(path, sizeof path, "%s/states/US/slots.lock", dest);
    put(path, "held", 4);
    snprintf(path, sizeof path, "%s/settings.ini.lock", dest);
    put(path, "busy", 4);
    static const char* const mixedCases[][4] = {
        {"settings.ini", "settings.ini.lock", "states/US/slots.lock", "other.INI.LOCK"},
        {"settings.ini", "state.key", "STATE.KEY", "states/US/schemas/a.xgschema.mac"},
        {"settings.ini", "devices", "Devices", "states/US/schemas/b.xgschema.MAC"},
        {"settings.ini", "states-own", "pending-load.bin", "PENDING-LOAD"},
        {"settings.ini", "slot1.xgs.tmp", "SLOT1.XGS.TMP", "slot1.xgs.NEW"},
    };
    static const char* const payloads[4] = {"speedup=0\n", "attacker-1", "attacker-2", "attacker-3"};
    for (size_t k = 0; k < sizeof mixedCases / sizeof mixedCases[0]; k++) {
        putZip(c.zip, 4, mixedCases[k], payloads);
        files = -1;
        CHECK(backupRead(c.zip, dest, &files, why, sizeof why) && files == 1);
    }
    CHECK(holds(dest, "settings.ini", "speedup=0\n"));
    CHECK(holds(dest, "state.key", "own-key-bytes"));
    CHECK(holds(dest, "settings.ini.lock", "busy"));
    CHECK(holds(dest, "states/US/slots.lock", "held"));
    CHECK(!there(dest, "other.INI.LOCK"));
    CHECK(holds(dest, "states/US/schemas/a.xgschema.mac", "own-mac-bytes"));
    CHECK(!there(dest, "STATE.KEY"));
    CHECK(!there(dest, "devices"));
    CHECK(!there(dest, "Devices"));
    CHECK(!there(dest, "states-own"));
    CHECK(!there(dest, "pending-load.bin"));
    CHECK(!there(dest, "PENDING-LOAD"));
    CHECK(!there(dest, "states/US/schemas/b.xgschema.MAC"));
    CHECK(!there(dest, "slot1.xgs.tmp"));
    CHECK(!there(dest, "SLOT1.XGS.TMP"));
    CHECK(!there(dest, "slot1.xgs.NEW"));

    /* Windows strips trailing dots and spaces on rename: archives carrying such names must be refused cleanly
     * without touching state.key or creating alternate files. */
    static const char* const trailingBad[] = {
        "state.key.",
        "state.key ",
        "devices.",
        "states/US/schemas/a.xgschema.mac.",
        "states/US/slot1.xgs. ",
    };
    for (size_t k = 0; k < sizeof trailingBad / sizeof trailingBad[0]; k++) {
        const char* pair[2] = {"settings.ini", trailingBad[k]};
        const char* body[2] = {"speedup=0\n", "attacker"};
        putZip(c.zip, 2, pair, body);
        files = -1;
        CHECK(!backupRead(c.zip, dest, &files, why, sizeof why));
        CHECK(holds(dest, "state.key", "own-key-bytes"));
        CHECK(holds(dest, "states/US/schemas/a.xgschema.mac", "own-mac-bytes"));
    }
}

/* ---- the settings of the run that restores ---------------------------------------------- */

static int setting(const char* key, const char* want) {
    const char* value = settingsGet(key);
    return value != NULL && strcmp(value, want) == 0;
}

/* backupRestore under settings this run has read and changed. The save folder is worked out once per process: this
 * makes the first settings call, with the folder in `base`. The key left unsaved at the end is for the save at exit,
 * which must not write either (by then the folder is gone: it would print an error). */
static void restoredSettings(const char* base) {
    static const char* const names[] = {"settings.ini", "card1.mcd"};
    static const char* const texts[] = {"fixture=backup\n", "a restored card"};
    char dir[1200], zip[1200], path[1400], why[1200] = "";
    olderFolder(dir, sizeof dir, base, "savefolder");
    snprintf(path, sizeof path, "%s/settings.ini", dir);
    put(path, "fixture=old\n", 12);
    CHECK(testSetEnv("XG_SETTINGS", "") == 0 && testSetEnv("XG_DATA_DIR", dir) == 0);
    const char* named = settingsPath();
    int inside = named != NULL && strncmp(named, dir, strlen(dir)) == 0;
    CHECK(inside);
    if (!inside) return; /* (never the player's own settings) */
    CHECK(setting("fixture", "old"));

    /* One byte of the card changed: nothing is replaced, and a key set after it is saved. */
    unsigned char built[1024];
    size_t nameLens[2], textLens[2];
    for (int i = 0; i < 2; i++) {
        nameLens[i] = strlen(names[i]);
        textLens[i] = strlen(texts[i]);
    }
    size_t n = storedZip(built, 2, names, nameLens, texts, textLens);
    built[30 + nameLens[0] + textLens[0] + 30 + nameLens[1]] ^= 1;
    snprintf(zip, sizeof zip, "%s/savefolder.zip", base);
    put(zip, built, n);
    int files = -1;
    CHECK(!backupRestore(zip, &files, why, sizeof why) && strstr(why, "damaged") != NULL);
    CHECK(files == 0);
    settingsSet("fixture_after", "1");
    CHECK(settingsSave() == 1);
    CHECK(holds(dir, "settings.ini", "fixture=old\nfixture_after=1\n"));

    /* The whole archive, with one change saved before it and one still to be saved. */
    settingsSet("fixture", "before");
    CHECK(settingsSave() == 1);
    CHECK(holds(dir, "settings.ini", "fixture=before\nfixture_after=1\n"));
    settingsSet("fixture_pending", "1");
    putZip(zip, 2, names, texts);
    int restored = backupRestore(zip, &files, why, sizeof why);
    if (!restored) printf("restored settings: not restored, why \"%s\"\n", why);
    CHECK(restored);
    CHECK(files == 2);
    CHECK(holds(dir, "card1.mcd", texts[1]));
    CHECK(settingsSave() == 0);
    settingsSet("fixture_later", "2");
    CHECK(settingsSave() == 0);
    CHECK(holds(dir, "settings.ini", texts[0]));
    CHECK(!there(dir, "settings.ini.tmp"));
    const char* still = settingsPath();
    CHECK(still != NULL && strcmp(still, named) == 0 && same(still, path));
    CHECK(setting("fixture", "before") && setting("fixture_pending", "1") && setting("fixture_later", "2"));
}

#if defined(__linux__) && !defined(__ANDROID__)
/* ---- quitting with the picker or the worker still up --------------------------------- */

typedef enum { NO_PAUSE, EXPORT, IMPORT, OPEN_PICKER, LATE_ANSWER, RESTART } QuitCase;
static QuitCase action;
static SDL_DialogFileCallback picked;
static void* pickerData;
static int events, resume, late;
static atomic_int paused;
static unsigned atQuit;

void SDLCALL __wrap_SDL_ShowSaveFileDialog(SDL_DialogFileCallback callback, void* data, SDL_Window* window,
                                           const SDL_DialogFileFilter* filters, int n, const char* location) {
    (void)window;
    (void)filters;
    (void)n;
    (void)location;
    picked = callback;
    pickerData = data;
}

void SDLCALL __wrap_SDL_ShowOpenFileDialog(SDL_DialogFileCallback callback, void* data, SDL_Window* window,
                                           const SDL_DialogFileFilter* filters, int n, const char* location, bool many) {
    (void)many;
    __wrap_SDL_ShowSaveFileDialog(callback, data, window, filters, n, location);
}

static void answer(const char* zip) {
    const char* paths[] = {zip, NULL};
    if (!picked) _exit(2);
    picked(pickerData, paths, 0);
    picked = NULL;
}

/* Catch even an attempt to start work after shutdown, before the child can exit and hide it. */
SDL_Thread* SDLCALL __real_SDL_CreateThreadRuntime(SDL_ThreadFunction, const char*, void*, SDL_FunctionPointer,
                                                   SDL_FunctionPointer);
SDL_Thread* SDLCALL __wrap_SDL_CreateThreadRuntime(SDL_ThreadFunction fn, const char* name, void* data,
                                                   SDL_FunctionPointer begin, SDL_FunctionPointer end) {
    if (late) _exit(3);
    return __real_SDL_CreateThreadRuntime(fn, name, data, begin, end);
}

/* The worker tells the game thread when to quit, then waits for the parent to close its pipe. */
static void pauseWorker(void) {
    char byte;
    paused = 1;
    if (read(resume, &byte, 1) != 0) _exit(4);
}

size_t SDLCALL __real_SDL_WriteIO(SDL_IOStream*, const void*, size_t);
size_t SDLCALL __wrap_SDL_WriteIO(SDL_IOStream* stream, const void* data, size_t n) {
    size_t wrote = __real_SDL_WriteIO(stream, data, n);
    if ((action == EXPORT || action == RESTART) && wrote == n && n == sizeof oldCard - 1 &&
        memcmp(data, oldCard, n) == 0) pauseWorker();
    return wrote;
}

bool SDLCALL __real_SDL_RenamePath(const char*, const char*);
bool SDLCALL __wrap_SDL_RenamePath(const char* from, const char* to) {
    bool ok = __real_SDL_RenamePath(from, to);
    const char* name = strrchr(from, '/');
    if (action == IMPORT && ok && name && strcmp(name, "/card1.mcd.new") == 0) pauseWorker();
    return ok;
}

/* The parent sees the first step of shutdown, and the handoff to the next program, if any. */
void stateWriteQuit(void) {
    atQuit = backupProgress();
    if (write(events, "Q", 1) != 1) _exit(5);
}
void secondWindowClose(void) {
    /* The real worker reported progress both before the pause and after its release. */
    if (paused && (!atQuit || backupProgress() == atQuit)) _exit(11);
}
void gpuShutdown(void) {}
void rumbleStopAll(void) {}
int engineStartAfter(const char* exe) {
    char text[128];
    int error;
    if (strcmp(exe, "next") != 0 || backupStatus(text, sizeof text, &error) || error ||
        write(events, "S", 1) != 1) _exit(6);
    return 1;
}

static void quitChild(QuitCase which, const char* dir, const char* zip) {
    char path[1400];
    snprintf(path, sizeof path, "%s/settings.ini", dir);
    if (testSetEnv("XG_SETTINGS", "") || testSetEnv("XG_DATA_DIR", dir) ||
        !settingsPath() || strcmp(settingsPath(), path) != 0 || !setting("older", "1")) _exit(7);
    quitInit(); /* the real watchdog */
    if (which == RESTART) {
        /* Also exercise a second backup in one run. Remove the first so it cannot pass for the second. */
        char text[128];
        int error;
        backupExport(NULL);
        answer(zip);
        while (backupStatus(text, sizeof text, &error)) SDL_Delay(1);
        if (error || !SDL_RemovePath(zip)) _exit(8);
    }
    action = which;
    if (which == IMPORT) backupImport(NULL);
    else backupExport(NULL);
    if (!picked) _exit(9);
    if (which == LATE_ANSWER) {
        quitShutdown(0);
        late = 1;
        answer(zip);
        exit(0);
    }
    if (which != OPEN_PICKER) {
        settingsSet("pending", "1"); /* a real save at shutdown unless the restore supersedes it */
        answer(zip);
        while (!paused) SDL_Delay(1);
        if (which == RESTART) {
            quitAndStart("next");
            _exit(10);
        }
    }
    quitRequest();
    quitPoll(0);
    _exit(10);
}

static void quitCase(const char* base, const char* name, QuitCase which) {
    static const char* const names[] = {"card1.mcd", "settings.ini"};
    static const char* const texts[] = {"a restored card", "fixture=backup\n"};
    char dir[1200], zip[1200], to[1200], why[1200] = "";
    int before = failures;
    olderFolder(dir, sizeof dir, base, name);
    snprintf(zip, sizeof zip, "%s/%s.zip", base, name);
    if (which == IMPORT) putZip(zip, 2, names, texts);

    int eventPipe[2], releasePipe[2];
    if (pipe(eventPipe) != 0) {
        CHECK(0);
        return;
    }
    if (pipe(releasePipe) != 0) {
        CHECK(0);
        close(eventPipe[0]);
        close(eventPipe[1]);
        return;
    }
    fflush(NULL);
    pid_t child = fork(); /* before the parent's first settings call, with no other threads */
    if (child == 0) {
        close(eventPipe[0]);
        close(releasePipe[1]);
        events = eventPipe[1];
        resume = releasePipe[0];
        quitChild(which, dir, zip);
    }
    close(eventPipe[1]);
    close(releasePipe[0]);
    CHECK(child > 0);
    if (child > 0) {
        struct pollfd event = {eventPipe[0], POLLIN, 0};
        char byte;
        int begun = poll(&event, 1, 5000) == 1 && read(event.fd, &byte, 1) == 1 && byte == 'Q';
        CHECK(begun);
        if (begun && (which == EXPORT || which == IMPORT || which == RESTART)) {
            /* A handoff or an exit (pipe closed) here is too soon. Outwait the normal 3 s grace once. */
            CHECK(poll(&event, 1, which == EXPORT ? 3500 : 200) == 0);
        }
    }
    close(releasePipe[1]);
    if (child > 0) {
        int status = 0;
        pid_t done;
        Uint64 deadline = SDL_GetTicks() + 2000;
        do {
            done = waitpid(child, &status, WNOHANG);
            if (done == child) break;
            SDL_Delay(5);
        } while (SDL_GetTicks() < deadline);
        if (done != child) {
            kill(child, SIGKILL);
            while (waitpid(child, &status, 0) == -1 && errno == EINTR) {}
        }
        CHECK(done == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        if (which == RESTART) {
            char byte;
            CHECK(read(eventPipe[0], &byte, 1) == 1 && byte == 'S');
        }
        if (failures != before) printf("%s: child status %d\n", name, status);
    }
    close(eventPipe[0]);

    if (which == IMPORT) {
        CHECK(holds(dir, names[0], texts[0]));
        CHECK(holds(dir, names[1], texts[1]));
    } else if (which == EXPORT || which == RESTART) {
        int files = -1;
        snprintf(to, sizeof to, "%s/%s-to", base, name);
        CHECK(SDL_CreateDirectory(to));
        CHECK(backupRead(zip, to, &files, why, sizeof why) && files == 2);
        CHECK(holds(to, names[0], oldCard));
        CHECK(holds(to, names[1], oldIni));
        CHECK(countNew(to) == 0);
        CHECK(holds(dir, names[1], "speedup=1\nolder=1\npending=1\n"));
    } else {
        CHECK(!SDL_GetPathInfo(zip, NULL));
    }
    CHECK(countNew(dir) == 0);
    if (failures != before) printf("%s failed: %s\n", name, why);
}
#endif

#ifdef __linux__
/* A file that is a link: it is left out, named, and a restore makes no file of it. */
static void leftOutLink(const char* base, const char* folder, const char* target, const char* name) {
    Case c;
    char path[1300], why[1200] = "";
    makeCase(&c, base, folder);
    snprintf(path, sizeof path, "%s/%s", c.from, name);
    CHECK(symlink(target, path) == 0);
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why));
    if (files != 1 || strstr(why, name) == NULL) printf("link to %s: %d files, why \"%s\"\n", target, files, why);
    CHECK(files == 1);
    CHECK(strstr(why, name) != NULL);
    CHECK(strstr(why, "1 left out") != NULL);
    CHECK(backupRead(c.zip, c.to, &files, why, sizeof why) && files == 1);
    snprintf(path, sizeof path, "%s/%s", c.to, name);
    CHECK(!SDL_GetPathInfo(path, NULL));
}

/* Names of 1023 bytes, the reader's longest, and of 1024: the first goes in and restores, the other is left out. */
static void longNames(const char* base) {
    Case c;
    char name[1025], path[2300], why[1200] = "";
    makeCase(&c, base, "longnames");
    memset(name, 'n', sizeof name);
    name[1024] = '\0';
    for (int i = 100; i < 1000; i += 101) name[i] = '/';
    char* last = strrchr(name, '/');
    *last = '\0';
    snprintf(path, sizeof path, "%s/%s", c.from, name);
    CHECK(SDL_CreateDirectory(path));
    *last = '/';
    snprintf(path, sizeof path, "%s/%s", c.from, name);
    put(path, "1024", 4);
    name[1023] = '\0';
    snprintf(path, sizeof path, "%s/%s", c.from, name);
    put(path, "1023", 4);
    int files = -1;
    CHECK(backupWrite(c.from, c.zip, &files, why, sizeof why));
    CHECK(files == 2);
    CHECK(strstr(why, "1 left out") != NULL && strstr(why, name) != NULL);
    int restored = backupRead(c.zip, c.to, &files, why, sizeof why);
    if (!restored) printf("long names: not restored, why \"%.80s\"\n", why);
    CHECK(restored && files == 2);
    snprintf(path, sizeof path, "%s/%s", c.to, name);
    CHECK(SDL_GetPathInfo(path, NULL));
}

/* A subfolder that is there but cannot be listed: refused, the older archive untouched. The process may open just
 * one more file, which the save folder's own listing takes (a limit that holds for root too). */
static void unlistableSubfolder(const char* base, const char* good) {
    Case c;
    char path[1300], why[1200] = "";
    makeCase(&c, base, "unlistable");
    CHECK(SDL_CopyFile(good, c.zip));
    snprintf(path, sizeof path, "%s/states", c.from);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/states/slot1.xgs", c.from);
    put(path, "state", 5);
    struct rlimit usual;
    int next = open("/dev/null", O_RDONLY);
    CHECK(next >= 0 && getrlimit(RLIMIT_NOFILE, &usual) == 0);
    if (next < 0) return;
    close(next);
    struct rlimit tight = usual;
    tight.rlim_cur = (rlim_t)next + 1;
    CHECK(setrlimit(RLIMIT_NOFILE, &tight) == 0);
    int files = 12345;
    int wrote = backupWrite(c.from, c.zip, &files, why, sizeof why);
    CHECK(setrlimit(RLIMIT_NOFILE, &usual) == 0);
    if (wrote || strstr(why, "states") == NULL) printf("unlistable subfolder: wrote %d, why \"%s\"\n", wrote, why);
    CHECK(!wrote);
    CHECK(strstr(why, "states") != NULL);
    CHECK(files == 12345);
    CHECK(same(c.zip, good));
}

/* 65537 files, more than a .zip counts, from 256 links to one folder of 256: refused, the older archive untouched. */
static void tooManyFiles(const char* base, const char* good) {
    Case c;
    char path[1300], why[1200] = "";
    makeCase(&c, base, "crowd");
    CHECK(SDL_CopyFile(good, c.zip));
    for (int i = 0; i < 256; i++) {
        snprintf(path, sizeof path, "%s/f%03d", c.to, i);
        put(path, "", 0);
        snprintf(path, sizeof path, "%s/l%03d", c.from, i);
        CHECK(symlink("../crowd-to", path) == 0);
    }
    int files = 12345;
    int wrote = backupWrite(c.from, c.zip, &files, why, sizeof why);
    if (wrote || strstr(why, "65535") == NULL) printf("too many files: wrote %d, %d files, why \"%s\"\n", wrote, files, why);
    CHECK(!wrote);
    CHECK(strstr(why, "65535") != NULL);
    CHECK(files == 12345);
    CHECK(same(c.zip, good));
    for (int i = 0; i < 256; i++) { /* (removeAll would go through them) */
        snprintf(path, sizeof path, "%s/l%03d", c.from, i);
        CHECK(unlink(path) == 0);
    }
}
#endif

/* Helper: build a valid foreign signed .xgs state (n=0, no XGMAC) signed by seed[32]. */
static unsigned char* makeForeignSignedState(const uint8_t seed[32], uint32_t kind, const char* version,
                                             size_t* outSize) {
    uint8_t sk[64], pk[32];
    uint8_t sCopy[32];
    memcpy(sCopy, seed, 32);
    crypto_ed25519_key_pair(sk, pk, sCopy);
    uint8_t body[64] = {0x42, 0x13, 0x37, 0x01};
    uint8_t packedBody[128];
    size_t packedBodyLen = statePack(body, sizeof body, packedBody);
    size_t signLen = 160;
    size_t total = 256 + signLen + packedBodyLen;
    unsigned char* buf = calloc(1, total);
    if (buf == NULL) return NULL;
    memcpy(buf, "XGSTATE\0", 8);
    buf[8] = STATE_FORMAT;
    buf[12] = 0;
    buf[13] = 1; /* headerSize = 256 */
    memcpy(buf + 32, "US", 2);
    buf[36] = 1; /* disc = 1 */
    uint32_t fl = STATE_FLAG_SIGNED;
    for (int i = 0; i < 4; i++) buf[180 + i] = (uint8_t)(fl >> (8 * i));
    uint64_t bsz = sizeof body;
    uint64_t bh = stateHash(body, sizeof body, 0);
    for (int i = 0; i < 8; i++) {
        buf[200 + i] = (uint8_t)(bsz >> (8 * i));
        buf[208 + i] = (uint8_t)(bh >> (8 * i));
    }
    for (int i = 0; i < 4; i++) buf[216 + i] = (uint8_t)(signLen >> (8 * i));
    for (int i = 0; i < 8; i++) buf[224 + i] = (uint8_t)(packedBodyLen >> (8 * i));
    snprintf((char*)(buf + 240), 16, "%s", version);
    uint8_t* sg = buf + 256;
    memcpy(sg, "XGSIGN\0\0", 8);
    sg[8] = 1; /* version = 1 */
    for (int i = 0; i < 4; i++) sg[12 + i] = (uint8_t)(kind >> (8 * i));
    memcpy(sg + 16, pk, 32);
    /* schemaDigest = 0 (non-portable), n = 0 */
    uint64_t sl = signLen;
    for (int i = 0; i < 8; i++) sg[152 + i] = (uint8_t)(sl >> (8 * i));
    memcpy(buf + 256 + signLen, packedBody, packedBodyLen);

    /* Sign SIGN_STATE_DOMAIN (28 bytes incl. NUL) || BLAKE2b-256(whole file with sig[64] zeroed). */
    static const char domain[] = "xenogears-pc shared state 1";
    uint8_t fileDigest[STATE_MAC_SIZE];
    stateDigest(buf, total, fileDigest); /* sg[88..152) is already zero */
    uint8_t msg[28 + STATE_MAC_SIZE];
    memcpy(msg, domain, 28);
    memcpy(msg + 28, fileDigest, STATE_MAC_SIZE);
    crypto_ed25519_sign(sg + 88, sk, msg, sizeof msg);
    *outSize = total;
    return buf;
}

/* Restore signer scan (T-08) and bad-signature .xgs skip in backupRead(). */
static void signerScanChecks(const char* base) {
    char dirA[1200], zip[1200], dst[1200], why[1200] = "", sOwn[1300];
    olderFolder(dirA, sizeof dirA, base, "scanA");
    olderFolder(dst, sizeof dst, base, "scandst");
    snprintf(sOwn, sizeof sOwn, "%s/slot1.xgs", dirA);

    uint8_t body[64] = {1, 2, 3, 4};
    StateHeader h = {0};
    memcpy(h.region, "US", 3);
    h.disc = 1;
    snprintf(h.appVersion, sizeof h.appVersion, "2026.12.26.0");
    h.bodySize = sizeof body;
    h.bodyHash = stateHash(body, sizeof body, 0);
    CHECK(stateFileWrite(sOwn, &h, NULL, body, why, sizeof why));

    size_t nOwn = 0;
    unsigned char* bOwn = SDL_LoadFile(sOwn, &nOwn);
    uint8_t seedA[32], seedB[32];
    memset(seedA, 0x31, 32);
    memset(seedB, 0x52, 32);
    size_t nA = 0, nB = 0;
    unsigned char* bA = makeForeignSignedState(seedA, STATE_DEVICE_ANDROID_PHONE, "2026.12.26.0", &nA);
    unsigned char* bB = makeForeignSignedState(seedB, STATE_DEVICE_WINDOWS, "2026.12.26.1", &nB);
    CHECK(bOwn != NULL && bA != NULL && bB != NULL);
    if (bOwn && bA && bB) {
        /* 1. Single foreign signer (2 states from A) -> signerCount == 1, singleSignerStates == 2. */
        static const char ini[] = "speedup=0\n";
        const char* names1[3] = {"settings.ini", "states/US/slot1.xgs", "states/US/slot2.xgs"};
        size_t nl1[3] = {12, 19, 19};
        const char* pl1[3] = {ini, (const char*)bA, (const char*)bA};
        size_t ll1[3] = {sizeof ini - 1, nA, nA};
        unsigned char* zbuf = malloc(nOwn + 2 * nA + nB + 8192);
        CHECK(zbuf != NULL);
        if (zbuf != NULL) {
            size_t zn = storedZip(zbuf, 3, names1, nl1, pl1, ll1);
            snprintf(zip, sizeof zip, "%s/scan-single.zip", base);
            put(zip, zbuf, zn);
            BackupStateScan scan;
            CHECK(backupScanStates(zip, &scan, why, sizeof why));
            CHECK(scan.signerCount == 1 && scan.singleSignerStates == 2 && scan.unsignedCount == 0 &&
                  scan.badSigCount == 0 && scan.singleKind == STATE_DEVICE_ANDROID_PHONE &&
                  strcmp(scan.singleVersion, "2026.12.26.0") == 0);

            /* 2. Two distinct foreign signers (A + B) -> signerCount == 2 (no bulk accept). */
            const char* pl2[3] = {ini, (const char*)bA, (const char*)bB};
            size_t ll2[3] = {sizeof ini - 1, nA, nB};
            zn = storedZip(zbuf, 3, names1, nl1, pl2, ll2);
            snprintf(zip, sizeof zip, "%s/scan-two.zip", base);
            put(zip, zbuf, zn);
            CHECK(backupScanStates(zip, &scan, why, sizeof why));
            CHECK(scan.signerCount == 2 && scan.unsignedCount == 0 && scan.badSigCount == 0);

            /* 3. Own + bad-signature foreign state -> backupScanStates counts badSigCount == 1 and
             * backupRead skips the tampered .xgs while restoring settings.ini and slot1.xgs. */
            unsigned char* bBad = malloc(nA);
            CHECK(bBad != NULL);
            if (bBad != NULL) {
                memcpy(bBad, bA, nA);
                bBad[nA - 1] ^= 1;
                const char* pl3[3] = {ini, (const char*)bOwn, (const char*)bBad};
                size_t ll3[3] = {sizeof ini - 1, nOwn, nA};
                zn = storedZip(zbuf, 3, names1, nl1, pl3, ll3);
                snprintf(zip, sizeof zip, "%s/scan-bad.zip", base);
                put(zip, zbuf, zn);
                CHECK(backupScanStates(zip, &scan, why, sizeof why));
                CHECK(scan.ownCount == 1 && scan.badSigCount == 1 && scan.signerCount == 0);
                int files = -1;
                CHECK(backupRead(zip, dst, &files, why, sizeof why));
                CHECK(files == 2);
                CHECK(there(dst, "settings.ini"));
                CHECK(there(dst, "states/US/slot1.xgs"));
                CHECK(!there(dst, "states/US/slot2.xgs"));
#ifndef _WIN32
                /* 4. Pre-existing symlink at <name>.new must never be followed by backupRead(). */
                {
                    char victim[1300], newLink[1300];
                    snprintf(victim, sizeof victim, "%s/symlink-victim.txt", base);
                    snprintf(newLink, sizeof newLink, "%s/settings.ini.new", dst);
                    static const char sentinel[] = "UNTOUCHED";
                    put(victim, sentinel, sizeof sentinel - 1);
                    unlink(newLink);
                    if (symlink(victim, newLink) == 0) {
                        int files2 = -1;
                        CHECK(backupRead(zip, dst, &files2, why, sizeof why));
                        size_t vn = 0;
                        void* vd = SDL_LoadFile(victim, &vn);
                        CHECK(vd != NULL && vn == sizeof sentinel - 1 && memcmp(vd, sentinel, vn) == 0);
                        SDL_free(vd);
                    }
                    SDL_RemovePath(victim);
                }
#endif
                free(bBad);
            }
            free(zbuf);
        }
    }
    SDL_free(bOwn);
    free(bA);
    free(bB);
}

int main(int argc, char** argv) {
    char base[1024], from[1100], to[1100], zip[1100], path[1200], other[1200], why[1200];
    snprintf(base, sizeof base, "%s/xg-backuptest-%u", argc > 1 ? argv[1] : SDL_GetCurrentDirectory(),
             (unsigned)SDL_GetTicksNS());
    snprintf(from, sizeof from, "%s/from", base);
    snprintf(to, sizeof to, "%s/to", base);
    snprintf(zip, sizeof zip, "%s/saves.zip", base);
    snprintf(path, sizeof path, "%s/states/US", from);
    CHECK(SDL_CreateDirectory(path) && SDL_CreateDirectory(to));

    static unsigned char card[131072], state[300000];
    for (size_t i = 0; i < sizeof card; i++) card[i] = (unsigned char)(i * 7 + (i >> 9));
    for (size_t i = 0; i < sizeof state; i++) state[i] = (unsigned char)(i * 13 ^ (i >> 5));
    const char ini[] = "speedup=0\ncard1=\n";
    snprintf(path, sizeof path, "%s/settings.ini", from);
    put(path, ini, sizeof ini - 1);
    snprintf(path, sizeof path, "%s/card1.mcd", from);
    put(path, card, sizeof card);
    snprintf(path, sizeof path, "%s/states/US/slot1.xgs", from);
    put(path, state, sizeof state);
    snprintf(path, sizeof path, "%s/empty.txt", from);
    put(path, "", 0);
    /* The save folder's own cache/ is not a save (the Vulkan pipelines' cache); one further in is a file as any. */
    snprintf(path, sizeof path, "%s/cache", from);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/cache/vulkan-pipelines.bin", from);
    put(path, state, 4096);
    /* Nor are the bug reports' ZIPs in its reports/. */
    snprintf(path, sizeof path, "%s/reports", from);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/reports/xenogears-report.zip", from);
    put(path, state, 4096);
    /* Private sign-in credentials, transient pending queue, and badge cache must never enter a save backup. */
    const char fakeKey[] = "v1\ntester\nsecret-token-never-backup\n";
    snprintf(path, sizeof path, "%s/achievements.key", from);
    put(path, fakeKey, sizeof fakeKey - 1);
    const char fakePending[] = "# achievements pending 1\n11111111111111111111111111111111 101 1700000000 tester\n";
    snprintf(path, sizeof path, "%s/achievements-pending.txt", from);
    put(path, fakePending, sizeof fakePending - 1);
    snprintf(path, sizeof path, "%s/achievements-badges", from);
    CHECK(SDL_CreateDirectory(path));
    snprintf(path, sizeof path, "%s/achievements-badges/00101.png", from);
    put(path, "\x89PNG\r\n\x1a\n", 8);

    int files = -1;
    snprintf(why, sizeof why, "an older text");
    CHECK(backupWrite(from, zip, &files, why, sizeof why));
    CHECK(files == 4);
    CHECK(why[0] == '\0'); /* (nothing left out: cache/, reports/, and achievements files are not reported as such) */
    files = -1;
    CHECK(backupRead(zip, to, &files, why, sizeof why));
    CHECK(files == 4);
    static const char* const names[] = {"settings.ini", "card1.mcd", "states/US/slot1.xgs", "empty.txt"};
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s/%s", from, names[i]);
        snprintf(other, sizeof other, "%s/%s", to, names[i]);
        CHECK(same(path, other));
    }
    snprintf(other, sizeof other, "%s/cache", to);
    CHECK(!SDL_GetPathInfo(other, NULL)); /* (not in the archive, so not restored) */
    snprintf(other, sizeof other, "%s/reports", to);
    CHECK(!SDL_GetPathInfo(other, NULL));
    snprintf(other, sizeof other, "%s/achievements.key", to);
    CHECK(!SDL_GetPathInfo(other, NULL)); /* (token file never enters the archive) */
    snprintf(other, sizeof other, "%s/achievements-pending.txt", to);
    CHECK(!SDL_GetPathInfo(other, NULL)); /* (pending queue never enters the archive) */
    snprintf(other, sizeof other, "%s/achievements-badges", to);
    CHECK(!SDL_GetPathInfo(other, NULL)); /* (re-downloadable badge cache never enters the archive) */
    CHECK(countNew(to) == 0);

    /* Even a hand-crafted archive carrying achievements.key or badge cache must never restore them. */
    {
        static const char* const handNames[] = {"settings.ini", "achievements.key", "achievements-pending.txt",
                                                "achievements-badges/00101.png"};
        static const char* const handTexts[] = {"speedup=0\n", "v1\nevil\nstolen-token\n", "# pending\n", "png"};
        char handZip[1200], handTo[1200];
        snprintf(handZip, sizeof handZip, "%s/hand-cred.zip", base);
        snprintf(handTo, sizeof handTo, "%s/hand-cred-to", base);
        CHECK(SDL_CreateDirectory(handTo));
        putZip(handZip, 4, handNames, handTexts);
        int handFiles = -1;
        CHECK(backupRead(handZip, handTo, &handFiles, why, sizeof why));
        CHECK(handFiles == 1);
        CHECK(holds(handTo, "settings.ini", "speedup=0\n"));
        CHECK(!there(handTo, "achievements.key"));
        CHECK(!there(handTo, "achievements-pending.txt"));
        CHECK(!there(handTo, "achievements-badges/00101.png"));
    }

    /* A damaged copy: one byte of the card changed. Nothing is written. */
    size_t n = 0;
    unsigned char* z = SDL_LoadFile(zip, &n);
    CHECK(z != NULL && n > sizeof card);
    char bad[1200];
    snprintf(bad, sizeof bad, "%s/bad.zip", base);
    size_t flipped = 0;
    for (size_t i = 0; z != NULL && i + 9 < n; i++) {
        if (memcmp(z + i, "card1.mcd", 9) == 0) {
            flipped = i + 9 + 1000;
            z[flipped] ^= 1;
            break;
        }
    }
    put(bad, z, n);
    if (z != NULL) z[flipped] ^= 1;
    snprintf(other, sizeof other, "%s/again", base);
    CHECK(SDL_CreateDirectory(other));
    CHECK(!backupRead(bad, other, &files, why, sizeof why) && strstr(why, "damaged") != NULL);
    snprintf(path, sizeof path, "%s/again/settings.ini", base);
    SDL_PathInfo info;
    CHECK(!SDL_GetPathInfo(path, &info)); /* the check comes before any file is written */

    /* A name that leaves the folder: refused. */
    for (size_t i = 0; z != NULL && i + 12 < n; i++) {
        if (memcmp(z + i, "settings.ini", 12) == 0) memcpy(z + i, "../ettings.i", 12);
    }
    put(bad, z, n);
    CHECK(!backupRead(bad, other, &files, why, sizeof why) && strstr(why, "outside") != NULL);
    SDL_free(z);

    /* Not a zip. */
    put(bad, ini, sizeof ini - 1);
    CHECK(!backupRead(bad, other, &files, why, sizeof why) && strstr(why, "not a .zip") != NULL);

    /* Copies of the backup patched by walking its structure: a compressed entry (method 8), a file's header
     * without its signature, a directory offset past the end of the file and a directory entry without its
     * signature. Each is refused with its reason, into a folder of its own that stays without settings.ini. */
    z = SDL_LoadFile(zip, &n);
    unsigned char* e = z != NULL ? endRecord(z, n) : NULL;
    CHECK(e != NULL && rd16(e + 10) == 4);
    Uint32 dirAt = e != NULL ? rd32(e + 16) : 0;
    unsigned char* c = e != NULL && dirAt + 46 <= (size_t)(e - z) ? z + dirAt : NULL;
    CHECK(c != NULL && rd32(c) == 0x02014b50 && rd16(c + 10) == 0);
    Uint32 local = c != NULL ? rd32(c + 42) : 0;
    unsigned char* h = c != NULL && local + 30 <= dirAt ? z + local : NULL;
    CHECK(h != NULL && rd32(h) == 0x04034b50);
    static const char* const reasons[] = {"compressed", "a file's header", "its directory", "its directory"};
    for (int k = 0; h != NULL && k < 4; k++) {
        unsigned char* field = k == 0 ? c + 10 : k == 1 ? h : k == 2 ? e + 16 : c;
        unsigned char saved[4];
        memcpy(saved, field, 4);
        if (k == 0) le16(field, 8);
        else if (k == 2) le32(field, (Uint32)n);
        else field[0] ^= 0xff;
        put(bad, z, n);
        memcpy(field, saved, 4);
        snprintf(other, sizeof other, "%s/refused%d", base, k);
        CHECK(SDL_CreateDirectory(other));
        why[0] = '\0';
        files = -1;
        int restored = backupRead(bad, other, &files, why, sizeof why);
        if (restored || strstr(why, reasons[k]) == NULL) printf("case %d: restored %d, why \"%s\"\n", k, restored, why);
        CHECK(!restored && strstr(why, reasons[k]) != NULL);
        snprintf(path, sizeof path, "%s/settings.ini", other);
        CHECK(!SDL_GetPathInfo(path, &info));
        CHECK(emptyFolder(other));
    }
    SDL_free(z);

    /* A name longer than the reader's 1024-byte buffer: refused before its last byte is read, ending in a
     * letter or in '/' (not skipped as a folder), and nothing written. A short name in the same archive
     * restores, so the archive itself is sound. */
    static unsigned char built[8192];
    static char longName[1500];
    memset(longName, 'a', sizeof longName);
    const char* entryNames[2] = {"settings.ini", longName};
    const char* entryDatas[2] = {ini, "x"};
    size_t dataLens[2] = {sizeof ini - 1, 1};
    size_t nameLens[2] = {12, 5};
    size_t builtLen = storedZip(built, 2, entryNames, nameLens, entryDatas, dataLens);
    put(bad, built, builtLen);
    snprintf(other, sizeof other, "%s/short", base);
    CHECK(SDL_CreateDirectory(other));
    files = -1;
    CHECK(backupRead(bad, other, &files, why, sizeof why) && files == 2);
    snprintf(path, sizeof path, "%s/short/aaaaa", base);
    CHECK(SDL_GetPathInfo(path, &info));
    nameLens[1] = sizeof longName;
    for (int last = 0; last < 2; last++) {
        longName[sizeof longName - 1] = last ? '/' : 'z';
        builtLen = storedZip(built, 2, entryNames, nameLens, entryDatas, dataLens);
        put(bad, built, builtLen);
        snprintf(other, sizeof other, "%s/long%d", base, last);
        CHECK(SDL_CreateDirectory(other));
        why[0] = '\0';
        CHECK(!backupRead(bad, other, &files, why, sizeof why) && strstr(why, "outside") != NULL);
        CHECK(emptyFolder(other));
    }

    /* Beside settings.ini, a name that is absolute, holds a backslash or a colon, has a '.' or an empty
     * part, or is empty: each refused as outside the folder, and nothing written. */
    static const char* const unsafe[] = {"/abs", "a\\b", "a:b", "a/.", "a//b", ""};
    for (int k = 0; k < (int)(sizeof unsafe / sizeof unsafe[0]); k++) {
        entryNames[1] = unsafe[k];
        nameLens[1] = strlen(unsafe[k]);
        builtLen = storedZip(built, 2, entryNames, nameLens, entryDatas, dataLens);
        put(bad, built, builtLen);
        snprintf(other, sizeof other, "%s/unsafe%d", base, k);
        CHECK(SDL_CreateDirectory(other));
        why[0] = '\0';
        int restored = backupRead(bad, other, &files, why, sizeof why);
        if (restored || strstr(why, "outside") == NULL) printf("name \"%s\": restored %d, why \"%s\"\n", unsafe[k], restored, why);
        CHECK(!restored && strstr(why, "outside") != NULL);
        CHECK(emptyFolder(other));
    }

    /* A folder's own entry (a name ending in '/'): skipped, not counted, and no file made of it. */
    entryNames[1] = "states/";
    entryDatas[1] = "";
    nameLens[1] = 7;
    dataLens[1] = 0;
    builtLen = storedZip(built, 2, entryNames, nameLens, entryDatas, dataLens);
    put(bad, built, builtLen);
    snprintf(other, sizeof other, "%s/folder", base);
    CHECK(SDL_CreateDirectory(other));
    files = -1;
    CHECK(backupRead(bad, other, &files, why, sizeof why) && files == 1);
    snprintf(path, sizeof path, "%s/folder/settings.ini", base);
    CHECK(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE);
    snprintf(path, sizeof path, "%s/folder/states", base);
    CHECK(!SDL_GetPathInfo(path, &info) || info.type == SDL_PATHTYPE_DIRECTORY);

    /* A folder holding only a card (no settings.ini), then an empty folder: each backs up (the empty one as
     * an archive of no files), and neither restores anything, the refusal coming before any file is written. */
    char only[1200];
    snprintf(only, sizeof only, "%s/cardonly", base);
    CHECK(SDL_CreateDirectory(only));
    snprintf(path, sizeof path, "%s/card1.mcd", only);
    put(path, card, sizeof card);
    snprintf(only, sizeof only, "%s/nothing", base);
    CHECK(SDL_CreateDirectory(only));
    static const char* const unsaved[] = {"cardonly", "nothing"};
    for (int k = 0; k < 2; k++) {
        snprintf(only, sizeof only, "%s/%s", base, unsaved[k]);
        files = -1;
        CHECK(backupWrite(only, bad, &files, why, sizeof why));
        CHECK(files == 1 - k);
        snprintf(other, sizeof other, "%s/%s-to", base, unsaved[k]);
        CHECK(SDL_CreateDirectory(other));
        why[0] = '\0';
        CHECK(!backupRead(bad, other, &files, why, sizeof why) && strstr(why, "no settings.ini") != NULL);
        CHECK(emptyFolder(other));
        snprintf(path, sizeof path, "%s/card1.mcd", other);
        CHECK(!SDL_GetPathInfo(path, &info));
        snprintf(path, sizeof path, "%s/card1.mcd.new", other);
        CHECK(!SDL_GetPathInfo(path, &info));
    }

    /* A backup whose archive cannot be opened (its folder does not exist): refused with the open's reason,
     * the file count left alone and no archive made. */
    snprintf(other, sizeof other, "%s/missing/dir/x.zip", base);
    files = 12345;
    why[0] = '\0';
    int wrote = backupWrite(from, other, &files, why, sizeof why);
    if (wrote || strstr(why, "cannot write the backup") == NULL || strstr(why, "x.zip") == NULL)
        printf("unopenable archive: wrote %d, why \"%s\"\n", wrote, why);
    CHECK(!wrote && strstr(why, "cannot write the backup") != NULL);
    CHECK(strstr(why, "x.zip") != NULL); /* the open's own error, not a later write's */
    CHECK(files == 12345);
    CHECK(!SDL_GetPathInfo(other, &info));

    /* A restore whose card1.mcd is already a folder in the save folder: the file cannot take its place, so
     * the restore fails with "cannot write", the folder stays a folder and no card1.mcd.new is left. */
    snprintf(other, sizeof other, "%s/clash", base);
    snprintf(path, sizeof path, "%s/card1.mcd", other);
    CHECK(SDL_CreateDirectory(path));
    why[0] = '\0';
    int restored = backupRead(zip, other, &files, why, sizeof why);
    if (restored || strstr(why, "cannot write") == NULL) printf("folder in the way: restored %d, why \"%s\"\n", restored, why);
    CHECK(!restored && strstr(why, "cannot write") != NULL);
    CHECK(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    CHECK(files == 0);
    CHECK(countNew(other) == 0);

    fileInTheWay(base, zip);
    folderNamedNew(base, zip);
    renameFails(base);
    namedTwice(base);
    leftoverNew(base);
    localOnlyFiles(base);
#if defined(__linux__) && !defined(__ANDROID__)
    quitCase(base, "quit-export", EXPORT);
    quitCase(base, "quit-import", IMPORT);
    quitCase(base, "quit-picker", OPEN_PICKER);
    quitCase(base, "quit-late", LATE_ANSWER);
    quitCase(base, "quit-restart", RESTART);
#endif
    restoredSettings(base);
    signerScanChecks(base);
    manyFiles(base);
    missingFolder(base, zip);
#ifndef _WIN32
    noRoom(base, zip);
    refusedNames(base);
#endif
#ifdef __linux__
    leftOutLink(base, "unreadable", "/proc/self/mem", "broken.mcd"); /* nothing is mapped at its start: the first read fails */
    leftOutLink(base, "dangling", "no-such-card", "away.mcd");
    longNames(base);
    unlistableSubfolder(base, zip);
    tooManyFiles(base, zip);
#endif

    /* A bug report's ZIP: one text, then three, one of them empty, over it. */
    static const char report[] = "engine=enhanced\nfield=285\n", log[] = "xenogears: a message\n";
    const BackupReportFile texts[9] = {{"report.txt", report, sizeof report - 1}, {"last-run.log", log, sizeof log - 1},
                                       {"last-crash.log", "", 0}};
    snprintf(zip, sizeof zip, "%s/report.zip", base);
    CHECK(backupWriteReport(zip, report, sizeof report - 1));
    CHECK(zipHolds(zip, texts, 1));
    CHECK(backupWriteReportFiles(zip, texts, 3));
    CHECK(zipHolds(zip, texts, 3));
    CHECK(!backupRead(zip, to, &files, why, sizeof why)); /* (no saves in it) */
    /* One that cannot be written leaves what is there: with too many texts, or too much in all of them together
     * (that is known before any is read). */
    const BackupReportFile large[2] = {{"report.txt", report, 600u << 20}, {"last-run.log", log, 600u << 20}};
    CHECK(!backupWriteReportFiles(zip, texts, 9) && zipHolds(zip, texts, 3));
    CHECK(!backupWriteReportFiles(zip, large, 2) && zipHolds(zip, texts, 3));
    snprintf(other, sizeof other, "%s/clash", base);
    CHECK(!backupWriteReportFiles(other, texts, 3));
    CHECK(SDL_GetPathInfo(other, &info) && info.type == SDL_PATHTYPE_DIRECTORY);

    removeAll(base);
    printf(failures ? "backuptest: %d failures\n" : "backuptest: ok\n", failures);
    return failures != 0;
}
