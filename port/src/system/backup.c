/*
 * Saves backup (backup.h; xg-mrj.3.7). The archive is a plain .zip (stored
 * entries, no compression: card images and states are small, and any unzip
 * tool opens it), written from the format's published description (PKWARE's
 * APPNOTE.TXT: local headers, the central directory, its end record).
 * Restoring reads every entry and checks its CRC before it writes any file,
 * so a damaged or foreign archive changes nothing; names that would leave
 * the save folder (absolute, "..") are refused. It then writes them all
 * beside the old files before it replaces the first, so a full disk changes
 * nothing either. Backing up lists every file before it opens the archive,
 * and says which files it had to leave out.
 */

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backup.h"
#include "cores.h"
#include "settings.h"

#define MAX_ENTRY (1024u * 1024u * 1024u) /* 1 GB: far above any save file */
#define MAX_FILES 65535 /* the archive counts its files in 16 bits */
#define NAME_ROOM 1024  /* backupRead's buffer for a name, its ending 0 included */

/* Only this worker can extend the quit's grace. The diagnostic report uses the same zip writer
 * on another thread. No data travels with the counter, the watchdog only compares two polls. */
static _Thread_local int inWorker;
static atomic_uint progress;

unsigned backupProgress(void) {
    return atomic_load_explicit(&progress, memory_order_relaxed);
}

static void advanced(void) {
    if (inWorker) atomic_fetch_add_explicit(&progress, 1, memory_order_relaxed);
}

/* One large state can itself take longer than the watchdog waits. Count each block as it
 * finishes, still returning a short read or write to the caller on the first one. */
#define IO_BLOCK (64u * 1024u)

static size_t readBlocks(SDL_IOStream* in, void* data, size_t n) {
    size_t at = 0;
    while (at < n) {
        size_t block = SDL_min(n - at, IO_BLOCK);
        size_t got = SDL_ReadIO(in, (Uint8*)data + at, block);
        if (got) advanced();
        at += got;
        if (got != block) break;
    }
    return at;
}

static size_t writeBlocks(SDL_IOStream* out, const void* data, size_t n) {
    size_t at = 0;
    while (at < n) {
        size_t block = SDL_min(n - at, IO_BLOCK);
        size_t wrote = SDL_WriteIO(out, (const Uint8*)data + at, block);
        if (wrote) advanced();
        at += wrote;
        if (wrote != block) break;
    }
    return at;
}

static int fail(char* why, size_t size, const char* fmt, const char* what) {
    snprintf(why, size, fmt, what != NULL ? what : "");
    return 0;
}

/* ---- the save folder's files --------------------------------------------------------- */

typedef struct {
    char** names; /* below root, '/' between folders; backupWrite frees them */
    int count, room;
    const char* root;   /* the save folder, with its '/' */
    const char* folder; /* the one being listed, below root: "" or "states/" */
    char* why;
    size_t size;
    int refused; /* *why says why there is no list */
} FileList;

static int refuse(FileList* l, const char* reason) {
    l->refused = 1;
    return fail(l->why, l->size, "%s", reason);
}

/* a and b as one text (SDL_free it), NULL when the memory runs out. */
static char* join(const char* a, const char* b) {
    char* text = NULL;
    return SDL_asprintf(&text, "%s%s", a, b) < 0 ? NULL : text;
}

typedef struct {
    const char* name;
    int found;
} Look;

static SDL_EnumerationResult SDLCALL lookOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    Look* look = user;
    look->found = strcmp(fname, look->name) == 0;
    return look->found ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
}

/* Whether `name` (below root, a folder's without its last '/') is still there. SDL_GetPathInfo fails alike for
 * a file that is gone and for one it cannot look at (a link to nothing, a folder without permission), so then its
 * folder's listing tells. A folder that cannot be listed counts as holding it, unless that folder is gone too. */
static int stillThere(const char* root, const char* name) {
    char* path = join(root, name);
    if (path == NULL) return 1;
    int there = SDL_GetPathInfo(path, NULL);
    if (!there) {
        const char* slash = strrchr(name, '/');
        char* folder = path + strlen(root);
        folder[slash != NULL ? slash - name : 0] = '\0';
        Look look = {slash != NULL ? slash + 1 : name, 0};
        if (SDL_EnumerateDirectory(path, lookOne, &look)) there = look.found;
        else there = folder[0] == '\0' || stillThere(root, folder);
    }
    SDL_free(path);
    return there;
}

/* Takes `name`: the list's from now on, or freed. */
static int addName(FileList* l, char* name) {
    if (l->count == MAX_FILES) {
        SDL_free(name);
        return refuse(l, "the save folder holds more than 65535 files, too many for one backup");
    }
    if (l->count == l->room) {
        int room = l->room ? 2 * l->room : 64;
        char** names = SDL_realloc(l->names, (size_t)room * sizeof *names);
        if (names == NULL) { /* (the old block stays the list's) */
            SDL_free(name);
            return refuse(l, "out of memory");
        }
        l->names = names;
        l->room = room;
    }
    l->names[l->count++] = name;
    return 1;
}

static SDL_EnumerationResult SDLCALL listOne(void* user, const char* dirname, const char* fname);

/* Adds the files in `folder` (below root: "" or "states/") and in its subfolders. 0 and *why when one of them
 * cannot be listed; a subfolder that is gone by now is no error. */
static int listFolder(FileList* l, const char* folder) {
    char* path = join(l->root, folder);
    if (path == NULL) return refuse(l, "out of memory");
    const char* outer = l->folder;
    l->folder = folder;
    int ok = SDL_EnumerateDirectory(path, listOne, l);
    l->folder = outer;
    if (!ok && !l->refused) { /* (refused: listOne stopped it) */
        char error[512]; /* before stillThere's calls replace it */
        snprintf(error, sizeof error, "%s", SDL_GetError());
        if (folder[0] != '\0') {
            path[strlen(path) - 1] = '\0';
            ok = !stillThere(l->root, path + strlen(l->root));
        }
        if (!ok) {
            l->refused = 1;
            snprintf(l->why, l->size, "cannot list the save folder%s%s: %s", folder[0] != '\0' ? "'s " : "", folder, error);
        }
    }
    SDL_free(path);
    return ok;
}

static int localOnly(const char* name);

/* Every name but a folder's goes into the list, one that SDL_GetPathInfo fails for too: backupWrite finds out
 * whether it can be read. The names are made from l->folder: dirname ends in '\\' on Windows, and backupRead
 * refuses that in a name. */
static SDL_EnumerationResult SDLCALL listOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    FileList* l = user;
    char* name = join(l->folder, fname);
    char* path = name != NULL ? join(l->root, name) : NULL;
    if (path == NULL) {
        SDL_free(name);
        refuse(l, "out of memory");
        return SDL_ENUM_FAILURE;
    }
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) info.type = SDL_PATHTYPE_NONE;
    advanced();
    SDL_free(path);
    int ok = 1;
    if (info.type != SDL_PATHTYPE_FILE && l->folder[0] == '\0' && strcmp(fname, "cache") == 0) {
        /* The save folder's cache/ is what the program can make again (the Vulkan pipelines' cache,
         * gpu/vk_pipelinecache.c: megabytes that only this device and driver can use): not a save. */
        SDL_free(name);
    } else if (localOnly(name)) {
        /* Local trust anchors (state.key, devices, states-own, pending-load*, *.mac) and temporary write
         * files (*.tmp, *.new) belong to this installation alone: never exported in a backup. */
        SDL_free(name);
    } else if (info.type == SDL_PATHTYPE_DIRECTORY) {
        char* folder = join(name, "/");
        ok = folder != NULL ? listFolder(l, folder) : refuse(l, "out of memory");
        SDL_free(folder);
        SDL_free(name);
    } else {
        ok = addName(l, name);
    }
    return ok ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}

static int byName(const void* a, const void* b) {
    return strcmp(*(char* const*)a, *(char* const*)b);
}

/* ---- little-endian fields ----------------------------------------------------------- */

static void put16(Uint8* p, unsigned v) {
    p[0] = (Uint8)v;
    p[1] = (Uint8)(v >> 8);
}
static void put32(Uint8* p, Uint32 v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}
static unsigned get16(const Uint8* p) {
    return p[0] | p[1] << 8;
}
static Uint32 get32(const Uint8* p) {
    return get16(p) | (Uint32)get16(p + 2) << 16;
}

/* ---- writing ----------------------------------------------------------------------- */

typedef struct {
    const char* name;
    Uint32 crc, size, offset;
    unsigned time, date;
} Written;

static int zipEntry(SDL_IOStream* out, Written* e, Uint64* at, const char* name,
                    const void* data, size_t n, unsigned time, unsigned date) {
    size_t nameLen = strlen(name);
    Uint8 h[30];
    *e = (Written){name, SDL_crc32(0, data, n), (Uint32)n, (Uint32)*at, time, date};
    put32(h, 0x04034b50);
    put16(h + 4, 20);      /* version needed: 2.0 */
    put16(h + 6, 0x0800);  /* names in UTF-8 */
    put16(h + 8, 0);       /* stored */
    put16(h + 10, time);
    put16(h + 12, date);
    put32(h + 14, e->crc);
    put32(h + 18, e->size);
    put32(h + 22, e->size);
    put16(h + 26, (unsigned)nameLen);
    put16(h + 28, 0);
    *at += sizeof h + nameLen + n;
    return writeBlocks(out, h, sizeof h) == sizeof h && writeBlocks(out, name, nameLen) == nameLen &&
           writeBlocks(out, data, n) == n;
}

static int zipFinish(SDL_IOStream* out, const Written* entries, unsigned count, Uint64 at) {
    Uint64 directory = at;
    for (unsigned i = 0; i < count; i++) {
        const Written* e = &entries[i];
        size_t nameLen = strlen(e->name);
        Uint8 h[46] = {0};
        put32(h, 0x02014b50);
        put16(h + 4, 0x031E);  /* made by: Unix, 3.0 */
        put16(h + 6, 20);
        put16(h + 8, 0x0800);
        put16(h + 12, e->time);
        put16(h + 14, e->date);
        put32(h + 16, e->crc);
        put32(h + 20, e->size);
        put32(h + 24, e->size);
        put16(h + 28, (unsigned)nameLen);
        put32(h + 38, 0100644u << 16); /* rw-r--r-- */
        put32(h + 42, e->offset);
        if (writeBlocks(out, h, sizeof h) != sizeof h || writeBlocks(out, e->name, nameLen) != nameLen) return 0;
        at += sizeof h + nameLen;
    }
    Uint8 end[22] = {0};
    put32(end, 0x06054b50);
    put16(end + 8, count);
    put16(end + 10, count);
    put32(end + 12, (Uint32)(at - directory));
    put32(end + 16, (Uint32)directory);
    return writeBlocks(out, end, sizeof end) == sizeof end;
}

int backupWriteReport(const char* zip, const char* report, size_t n) {
    if (n > MAX_ENTRY) return SDL_SetError("The diagnostic report is too large");
    /* A native document picker can return a document URI on Android. Its
     * grant only applies to that document, so there is no sibling to rename. */
    char* tmp = NULL;
    if (strncmp(zip, "content://", 10) != 0 &&
        SDL_asprintf(&tmp, "%s.%" SDL_PRIu64 ".part", zip, SDL_GetPerformanceCounter()) < 0) return 0;
    SDL_IOStream* out = SDL_IOFromFile(tmp != NULL ? tmp : zip, "wb");
    if (out == NULL) {
        SDL_free(tmp);
        return 0;
    }
    Written entry;
    Uint64 at = 0;
    int ok = zipEntry(out, &entry, &at, "report.txt", report, n, 0, 0x21) && zipFinish(out, &entry, 1, at);
    ok = SDL_CloseIO(out) && ok;
    if (tmp != NULL) {
        if (ok) ok = SDL_RenamePath(tmp, zip);
        if (!ok) SDL_RemovePath(tmp);
        SDL_free(tmp);
    }
    return ok;
}

static int safeName(const char* name);

/* A file's contents (SDL_free them) and its info. NULL and *reason when it cannot be opened or read to its end,
 * or is above MAX_ENTRY. (Not SDL_LoadFile: it returns what came before a read error, and even SDL_LoadFile_IO's
 * stream does not always tell of one, /proc/self/mem's for one. A read that returns nothing sets the status.) */
static void* readWhole(const char* path, size_t* n, SDL_PathInfo* info, const char** reason) {
    *reason = "it cannot be read";
    if (!SDL_GetPathInfo(path, info) || info->type != SDL_PATHTYPE_FILE) return NULL; /* (opening a pipe would wait) */
    SDL_IOStream* in = SDL_IOFromFile(path, "rb");
    if (in == NULL) return NULL;
    Sint64 length = SDL_GetIOSize(in); /* (below 0 when the system does not tell) */
    int large = length > (Sint64)MAX_ENTRY;
    size_t room = length > 0 && !large ? (size_t)length + 1 : 4096; /* (1 more: the last read finds the end) */
    Uint8* data = large ? NULL : SDL_malloc(room);
    int more = data != NULL;
    *n = 0;
    while (more) {
        if (*n == room) { /* (a log can grow while it is read) */
            Uint8* grown = SDL_realloc(data, 2 * room);
            if (grown == NULL) break;
            data = grown;
            room *= 2;
        }
        /* Stop on the very read that returned nothing, with its EOF or error status intact. */
        size_t got = SDL_ReadIO(in, data + *n, SDL_min(room - *n, IO_BLOCK));
        if (got) advanced();
        *n += got;
        large = *n > MAX_ENTRY;
        more = got > 0 && !large;
    }
    int whole = data != NULL && !more && !large && SDL_GetIOStatus(in) == SDL_IO_STATUS_EOF && (Sint64)*n >= length;
    SDL_CloseIO(in);
    advanced();
    if (whole) return data;
    if (large) *reason = "it is too large";
    SDL_free(data);
    return NULL;
}

int backupWrite(const char* dir, const char* zip, int* files, char* why, size_t size) {
    char root[4096];
    snprintf(root, sizeof root, "%s%s", dir, dir[0] != '\0' && dir[strlen(dir) - 1] != '/' ? "/" : "");
    FileList l = {.root = root, .folder = "", .why = why, .size = size};
    int ok = listFolder(&l, "");
    if (l.count > 1) qsort(l.names, (size_t)l.count, sizeof l.names[0], byName);
    Written* w = calloc(l.count > 0 ? (size_t)l.count : 1, sizeof *w);
    if (ok && w == NULL) ok = fail(why, size, "out of memory", NULL);
    /* Opened only now: a refusal above leaves an older archive as it was. */
    SDL_IOStream* out = ok ? SDL_IOFromFile(zip, "wb") : NULL;
    if (ok && out == NULL) ok = fail(why, size, "cannot write the backup: %s", SDL_GetError());
    Uint64 at = 0;
    int written = 0, left = 0;
    const char *first = NULL, *firstReason = NULL; /* of the files left out */
    for (int i = 0; ok && i < l.count; i++) {
        const char* name = l.names[i];
        char path[sizeof root + NAME_ROOM];
        size_t n = 0;
        SDL_PathInfo info;
        void* data = NULL;
        const char* reason = "its name cannot be restored";
        if (strlen(name) < NAME_ROOM && safeName(name)) {
            snprintf(path, sizeof path, "%s%s", root, name);
            data = readWhole(path, &n, &info, &reason);
        }
        if (data == NULL) {
            if (stillThere(root, name) && left++ == 0) {
                first = name;
                firstReason = reason;
            }
            advanced();
            continue; /* (gone meanwhile: nothing to report) */
        }
        SDL_DateTime t;
        unsigned time = 0, date = 0x21; /* 1980-01-01 */
        if (SDL_TimeToDateTime(info.modify_time, &t, true) && t.year >= 1980) {
            time = (unsigned)(t.hour << 11 | t.minute << 5 | t.second / 2);
            date = (unsigned)((t.year - 1980) << 9 | t.month << 5 | t.day);
        }
        ok = zipEntry(out, &w[written], &at, name, data, n, time, date);
        SDL_free(data);
        if (at >= 0xFFFFFFFFull) {
            ok = fail(why, size, "the save folder is too large for one backup (4 GB)", NULL);
        } else if (!ok) {
            fail(why, size, "cannot write the backup: %s", SDL_GetError());
        } else {
            written++;
        }
    }
    if (ok && !zipFinish(out, w, (unsigned)written, at)) ok = fail(why, size, "cannot write the backup: %s", SDL_GetError());
    if (out != NULL && !SDL_CloseIO(out) && ok) ok = fail(why, size, "cannot write the backup: %s", SDL_GetError());
    if (ok) {
        /* (the number first: a long name is cut, not the number) */
        if (left > 0) snprintf(why, size, "%d left out%s %s (%s)", left, left > 1 ? ", first" : ":", first, firstReason);
        else if (size > 0) why[0] = '\0';
        if (files != NULL) *files = written;
    }
    for (int i = 0; i < l.count; i++) SDL_free(l.names[i]);
    SDL_free(l.names);
    free(w);
    return ok;
}

/* ---- reading ----------------------------------------------------------------------- */

/* Local trust anchors and temporary files that belong only to this installation: excluded from exports and
 * skipped on restore (case-insensitive for Windows and macOS; trailing dots/spaces stripped for Windows). */
static int localOnly(const char* name) {
    for (const char* p = name; *p != '\0';) {
        const char* slash = strchr(p, '/');
        size_t n = slash != NULL ? (size_t)(slash - p) : strlen(p);
        while (n > 0 && (p[n - 1] == '.' || p[n - 1] == ' ')) {
            n--;
        }
        if ((n == 9 && SDL_strncasecmp(p, "state.key", 9) == 0) ||
            (n == 7 && SDL_strncasecmp(p, "devices", 7) == 0) ||
            (n == 10 && SDL_strncasecmp(p, "states-own", 10) == 0) ||
            (n >= 12 && SDL_strncasecmp(p, "pending-load", 12) == 0)) {
            return 1;
        }
        if (slash == NULL) {
            if ((n >= 4 && SDL_strncasecmp(p + n - 4, ".mac", 4) == 0) ||
                (n >= 4 && SDL_strncasecmp(p + n - 4, ".tmp", 4) == 0) ||
                (n >= 4 && SDL_strncasecmp(p + n - 4, ".new", 4) == 0)) {
                return 1;
            }
            break;
        }
        p = slash + 1;
    }
    return 0;
}

/* A name that stays inside the save folder (also rejecting trailing dots/spaces Windows strips on rename). */
static int safeName(const char* name) {
    if (name[0] == '\0' || name[0] == '/' || strchr(name, '\\') != NULL || strchr(name, ':') != NULL) return 0;
    for (const char* p = name; *p != '\0';) {
        const char* slash = strchr(p, '/');
        size_t n = slash != NULL ? (size_t)(slash - p) : strlen(p);
        if (n == 0 || (n == 2 && p[0] == '.' && p[1] == '.') || (n == 1 && p[0] == '.') ||
            p[n - 1] == '.' || p[n - 1] == ' ') return 0;
        p += n + (slash != NULL);
    }
    return name[strlen(name) - 1] != '/';
}

/* Entry i's data (a malloc'd copy), checked against its CRC. */
static Uint8* entryData(SDL_IOStream* in, const Uint8* central, Uint32* n, char* why, size_t size) {
    Uint8 h[30];
    Uint32 offset = get32(central + 42);
    *n = get32(central + 24);
    if (get16(central + 10) != 0 || get32(central + 20) != *n) {
        fail(why, size, "the backup holds a compressed entry (not one of this game's backups)", NULL);
        return NULL;
    }
    if (*n > MAX_ENTRY || SDL_SeekIO(in, offset, SDL_IO_SEEK_SET) < 0 || readBlocks(in, h, sizeof h) != sizeof h ||
        get32(h) != 0x04034b50 || SDL_SeekIO(in, get16(h + 26) + get16(h + 28), SDL_IO_SEEK_CUR) < 0) {
        fail(why, size, "the backup is damaged (a file's header)", NULL);
        return NULL;
    }
    Uint8* data = malloc(*n ? *n : 1);
    if (data == NULL || readBlocks(in, data, *n) != *n || SDL_crc32(0, data, *n) != get32(central + 16)) {
        free(data);
        fail(why, size, "the backup is damaged (a file's contents)", NULL);
        return NULL;
    }
    return data;
}

/* Where the directory entry c goes, and the file beside that place which it is written to first. */
static void entryPaths(const char* dir, const Uint8* c, char path[4096], char temp[4100]) {
    snprintf(path, 4096, "%s/%.*s", dir, (int)get16(c + 28), (const char*)c + 46);
    snprintf(temp, 4100, "%s.new", path);
}

/* Whether one of the entries at made[from] to made[to - 1] has this name of n bytes. */
static int named(const Uint8* central, const Uint32* made, int from, int to, const char* name, unsigned n, int anyCase) {
    for (int i = from; i < to; i++) {
        const Uint8* c = central + made[i];
        const char* other = (const char*)c + 46;
        if (get16(c + 28) == n && (anyCase ? SDL_strncasecmp(other, name, n) : memcmp(other, name, n)) == 0) return 1;
    }
    return 0;
}

/* Removes the .new files of the entries at made[from] to made[to - 1]. */
static void removeNew(const char* dir, const Uint8* central, const Uint32* made, int from, int to) {
    char path[4096], temp[4100];
    for (int i = from; i < to; i++) {
        entryPaths(dir, central + made[i], path, temp);
        SDL_RemovePath(temp);
        advanced();
    }
}

/* Renames the .new files of the entries at made[0] to made[count - 1] into their places, in that order. When one
 * cannot be, 0 and *why, and the .new files left are removed. *files as backupRead's. */
static int replaceFiles(const char* dir, const Uint8* central, const Uint32* made, int count, int* files, char* why,
                        size_t size) {
    char path[4096], temp[4100];
    int replaced = 0, doubles = 0, ok = 1;
    for (int i = 0; ok && i < count; i++) {
        const Uint8* c = central + made[i];
        const char* name = (const char*)c + 46;
        unsigned n = get16(c + 28);
        entryPaths(dir, c, path, temp);
        if (n > 4 && memcmp(name + n - 4, ".new", 4) == 0 && named(central, made, i + 1, count, name, n - 4, 0)) {
            /* Its place is the .new file of a later entry, which has yet to move: that one's bytes come first
             * (backupWrite's order never does this; an archive packed by hand can). */
            SDL_RemovePath(temp);
            doubles++;
        } else if (SDL_RenamePath(temp, path)) {
            replaced++;
        } else if (!SDL_GetPathInfo(temp, NULL) && named(central, made, 0, i, name, n, 1)) {
            /* The archive names the file twice (or in capitals too, one file on Windows and macOS): both were
             * written to one .new file, the last copy's bytes, and it has moved already. */
            doubles++;
        } else {
            ok = fail(why, size, "cannot write %s", path);
            removeNew(dir, central, made, i, count);
        }
        advanced();
    }
    if (files != NULL) *files = ok ? replaced + doubles : replaced;
    return ok;
}

int backupRead(const char* zip, const char* dir, int* files, char* why, size_t size) {
    if (files != NULL) *files = 0;
    SDL_IOStream* in = SDL_IOFromFile(zip, "rb");
    if (in == NULL) return fail(why, size, "cannot read the backup: %s", SDL_GetError());
    Sint64 total = SDL_GetIOSize(in);
    Uint8 tail[22 + 65535];
    Sint64 tailLen = total < (Sint64)sizeof tail ? total : (Sint64)sizeof tail;
    const Uint8* end = NULL;
    if (tailLen >= 22 && SDL_SeekIO(in, total - tailLen, SDL_IO_SEEK_SET) >= 0 &&
        readBlocks(in, tail, (size_t)tailLen) == (size_t)tailLen) {
        for (Sint64 i = tailLen - 22; i >= 0 && end == NULL; i--) {
            if (get32(tail + i) == 0x06054b50) end = tail + i;
        }
    }
    if (end == NULL) {
        SDL_CloseIO(in);
        return fail(why, size, "not a .zip backup", NULL);
    }
    unsigned count = get16(end + 10);
    Uint32 dirSize = get32(end + 12), dirAt = get32(end + 16);
    Uint8* central = dirSize <= 64u * 1024 * 1024 ? malloc(dirSize ? dirSize : 1) : NULL;
    int ok = central != NULL && (Sint64)dirAt + dirSize <= total && SDL_SeekIO(in, dirAt, SDL_IO_SEEK_SET) >= 0 &&
             readBlocks(in, central, dirSize) == dirSize;
    if (!ok) fail(why, size, "the backup is damaged (its directory)", NULL);
    /* The entries whose .new file this restore made, by their place in the directory. */
    Uint32* made = malloc((count ? count : 1) * sizeof *made);
    int written = 0;
    if (ok && made == NULL) ok = fail(why, size, "out of memory", NULL);
    /* Every entry first: its name, its header, its CRC. Then every file, as <name>.new. */
    int settings = 0;
    for (int pass = 0; ok && pass < 2; pass++) {
        Uint32 at = 0;
        for (unsigned i = 0; ok && i < count; i++) {
            if (at + 46 > dirSize || get32(central + at) != 0x02014b50) {
                ok = fail(why, size, "the backup is damaged (its directory)", NULL);
                break;
            }
            const Uint8* c = central + at;
            unsigned nameLen = get16(c + 28);
            Uint32 next = at + 46 + nameLen + get16(c + 30) + get16(c + 32);
            if (next > dirSize) {
                ok = fail(why, size, "the backup is damaged (its directory)", NULL);
                break;
            }
            char name[1024];
            snprintf(name, sizeof name, "%.*s", (int)nameLen, (const char*)c + 46);
            at = next;
            if (nameLen >= sizeof name) { /* (refused before name[nameLen - 1] is read) */
                ok = fail(why, size, "the backup names a file outside the save folder: %s", name);
                break;
            }
            if (nameLen > 0 && name[nameLen - 1] == '/') continue; /* a folder's own entry */
            if (strlen(name) != nameLen || !safeName(name)) {
                ok = fail(why, size, "the backup names a file outside the save folder: %s", name);
                break;
            }
            settings |= strcmp(name, "settings.ini") == 0;
            Uint32 n;
            Uint8* data = entryData(in, c, &n, why, size);
            if (data == NULL) {
                ok = 0;
                break;
            }
            if (pass == 1 && !localOnly(name)) {
                char path[4096], temp[4100];
                entryPaths(dir, c, path, temp);
                char* slash = strrchr(path, '/');
                *slash = '\0';
                SDL_CreateDirectory(path);
                *slash = '/';
                /* (a folder in the file's place would stop the rename, after others had been done) */
                SDL_PathInfo info;
                int folder = SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
                SDL_IOStream* out = folder ? NULL : SDL_IOFromFile(temp, "wb");
                if (out != NULL) made[written++] = (Uint32)(c - central); /* (not opened: not ours to remove) */
                ok = out != NULL && writeBlocks(out, data, n) == n;
                ok = out != NULL && SDL_CloseIO(out) && ok;
                advanced();
                if (!ok) fail(why, size, "cannot write %s", path);
            }
            free(data);
        }
        if (ok && pass == 0 && !settings) ok = fail(why, size, "not a backup of this game's saves (no settings.ini)", NULL);
    }
    if (ok) ok = replaceFiles(dir, central, made, written, files, why, size);
    else removeNew(dir, central, made, 0, written);
    free(made);
    free(central);
    SDL_CloseIO(in);
    return ok;
}

int backupRestore(const char* zip, int* files, char* why, size_t size) {
    int replaced = 0; /* (counted here: files may be NULL) */
    char* pref = userFolder();
    int ok = pref != NULL ? backupRead(zip, pref, &replaced, why, size) : fail(why, size, "no save folder: %s", SDL_GetError());
    if (replaced > 0) settingsReplaced();
    if (files != NULL) *files = replaced;
    SDL_free(pref);
    return ok;
}

/* ---- the menu's actions ------------------------------------------------------------ */

static SDL_SpinLock lock;
static char status[1200];
static int statusError, running, stopping;
static int exporting; /* set before the picker opens, unchanged until the worker clears running */
static SDL_Thread* worker; /* joinable until the next start or shutdown, NULL for a picker alone */

/* With lock held. */
static void setStatusLocked(int error, const char* text) {
    snprintf(status, sizeof status, "%s", text);
    statusError = error;
    running = 0;
}

static int SDLCALL work(void* arg) {
    inWorker = 1;
    char* zip = arg;
    char* pref = userFolder();
    char why[1100] = "", text[1200];
    int files = 0, ok = 0;
    if (pref == NULL) {
        snprintf(text, sizeof text, "No save folder: %s", SDL_GetError());
    } else if (exporting) {
        ok = backupWrite(pref, zip, &files, why, sizeof why);
        if (!ok) snprintf(text, sizeof text, "Backup failed: %s", why);
        else if (why[0] != '\0') snprintf(text, sizeof text, "Backed up %d files, %s", files, why);
        else snprintf(text, sizeof text, "Backed up %d files", files);
    } else {
        ok = backupRestore(zip, &files, why, sizeof why);
        if (ok) snprintf(text, sizeof text, "Restored %d files: quit and start the game again to use them", files);
        else if (files > 0) snprintf(text, sizeof text, "Restored only %d files: %s", files, why);
        else snprintf(text, sizeof text, "Nothing restored: %s", why);
    }
    SDL_free(pref);
    SDL_free(zip);
    fprintf(stderr, "backup: %s\n", text);
    SDL_LockSpinlock(&lock);
    setStatusLocked(!ok || why[0] != '\0', text); /* (files left out show as an error too) */
    SDL_UnlockSpinlock(&lock);
    return 0;
}

/* SDL may answer on another thread, even after shutdown. Check before using any of SDL's
 * services and keep the lock through publication of the handle so shutdown cannot miss it. */
static void SDLCALL chosen(void* user, const char* const* list, int filter) {
    (void)user;
    (void)filter;
    SDL_LockSpinlock(&lock);
    if (stopping) {
        SDL_UnlockSpinlock(&lock);
        return;
    }
    char text[1200];
    if (list == NULL || list[0] == NULL) {
        if (list == NULL) snprintf(text, sizeof text, "No file dialog: %s", SDL_GetError());
        else text[0] = '\0'; /* cancelled */
        setStatusLocked(list == NULL, text);
    } else {
        char* zip = SDL_strdup(list[0]);
        worker = zip != NULL ? hostThreadCreate(work, "backup", zip) : NULL;
        if (worker != NULL) {
            SDL_UnlockSpinlock(&lock);
            return;
        }
        snprintf(text, sizeof text, "No backup thread: %s", SDL_GetError());
        SDL_free(zip);
        setStatusLocked(1, text);
    }
    SDL_UnlockSpinlock(&lock);
    fprintf(stderr, "backup: %s\n", text);
}

static const SDL_DialogFileFilter zipFilter[] = {{"Zip archive", "zip"}};

/* Both on the game thread. Take the handle once under the lock and join outside it:
 * the worker needs the lock to post its result. */
void backupShutdown(void) {
    SDL_LockSpinlock(&lock);
    stopping = 1;
    SDL_Thread* t = worker;
    worker = NULL;
    if (t == NULL) running = 0; /* an unanswered picker */
    SDL_UnlockSpinlock(&lock);
    if (t != NULL) SDL_WaitThread(t, NULL);
}

static int start(int write) {
    SDL_LockSpinlock(&lock);
    if (running || stopping) {
        SDL_UnlockSpinlock(&lock);
        return 0;
    }
    SDL_Thread* done = worker;
    worker = NULL;
    running = 1;
    exporting = write;
    status[0] = '\0';
    SDL_UnlockSpinlock(&lock);
    if (done != NULL) SDL_WaitThread(done, NULL);
    return 1;
}

void backupExport(SDL_Window* window) {
    if (!start(1)) return;
    SDL_ShowSaveFileDialog(chosen, NULL, window, zipFilter, 1, "xenogears-saves.zip");
}

void backupImport(SDL_Window* window) {
    if (!start(0)) return;
    SDL_ShowOpenFileDialog(chosen, NULL, window, zipFilter, 1, NULL, false);
}

int backupStatus(char* text, size_t size, int* error) {
    SDL_LockSpinlock(&lock);
    snprintf(text, size, "%s", status);
    *error = statusError;
    int r = running;
    SDL_UnlockSpinlock(&lock);
    return r;
}
