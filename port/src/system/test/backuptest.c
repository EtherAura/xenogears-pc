/* Saves backup (system/backup.c): a save folder into a .zip and back, byte
 * for byte, its subfolders too; an empty folder backs up as an archive of no
 * files; a damaged archive, one without settings.ini (an empty folder's too)
 * and one naming a file outside the folder restore nothing. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "system/backup.h"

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
    char path[1400];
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

static int emptyFolder(const char* dir) {
    int entries = 0;
    char** list = SDL_GlobDirectory(dir, NULL, 0, &entries);
    SDL_free(list);
    return list != NULL && entries == 0;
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

    int files = -1;
    CHECK(backupWrite(from, zip, &files, why, sizeof why));
    CHECK(files == 4);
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
     * the restore fails with "cannot write" and the folder stays a folder. */
    snprintf(other, sizeof other, "%s/clash", base);
    snprintf(path, sizeof path, "%s/card1.mcd", other);
    CHECK(SDL_CreateDirectory(path));
    why[0] = '\0';
    int restored = backupRead(zip, other, &files, why, sizeof why);
    if (restored || strstr(why, "cannot write") == NULL) printf("folder in the way: restored %d, why \"%s\"\n", restored, why);
    CHECK(!restored && strstr(why, "cannot write") != NULL);
    CHECK(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY);

    /* A diagnostic export contains only the caller's text and cannot be imported as saves. */
    const char report[] = "engine=enhanced\nfield=285\n";
    snprintf(zip, sizeof zip, "%s/diagnostic.zip", base);
    CHECK(backupWriteReport(zip, report, sizeof report - 1));
    size_t diagnosticSize = 0;
    unsigned char* diagnostic = SDL_LoadFile(zip, &diagnosticSize);
    CHECK(diagnostic != NULL && diagnosticSize >= 30 + 10 + sizeof report - 1 + 46 + 10 + 22);
    if (diagnostic != NULL && diagnosticSize >= 30 + 10 + sizeof report - 1 + 46 + 10 + 22) {
        unsigned char* end = endRecord(diagnostic, diagnosticSize);
        CHECK(end != NULL && rd16(end + 10) == 1);
        CHECK(rd32(diagnostic) == 0x04034b50 && rd16(diagnostic + 26) == 10);
        CHECK(memcmp(diagnostic + 30, "report.txt", 10) == 0);
        CHECK(memcmp(diagnostic + 40, report, sizeof report - 1) == 0);
        CHECK(rd32(diagnostic + 14) == SDL_crc32(0, report, sizeof report - 1));
    }
    SDL_free(diagnostic);
    CHECK(!backupRead(zip, to, &files, why, sizeof why));
    CHECK(!backupWriteReport(other, report, sizeof report - 1));
    CHECK(SDL_GetPathInfo(other, &info) && info.type == SDL_PATHTYPE_DIRECTORY);

    removeAll(base);
    printf(failures ? "backuptest: %d failures\n" : "backuptest: ok\n", failures);
    return failures != 0;
}
