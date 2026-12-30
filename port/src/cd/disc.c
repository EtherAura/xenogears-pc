/*
 * Disc images: a .cue sheet and its BINARY files of raw 2352-byte sectors
 * (redump style, any number of files and tracks), a raw .bin alone, or a
 * container (container.c): a .chd, or a PSP .pbp of one disc or of several
 * ("<file>#2" its second), each of its tracks one of the files here. A
 * data track may also be a MODE2/2336 file (each sector without its sync and
 * header: nothing of the game lost) or a 2048-byte one, a "cooked" .iso
 * (each sector's user data alone): discRead rebuilds whole sectors from both
 * (cooked below).
 *
 * Positions are kept in "cue time": sectors from the start of the first file,
 * with virtual PREGAP/POSTGAP sectors (not stored in any file) inserted where
 * the sheet puts them. LBA 0 is the first track's INDEX 01, which the drive
 * reports as MSF 00:02:00.
 */

#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include "cd_internal.h"
#include "../system/cores.h"
#include "../system/l10n.h" /* N_: a container's reason, translated where it is shown (setup.c) */

#include <SDL3/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <limits.h>

#ifdef _WIN32
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#define fseek64 fseeko
#define ftell64 ftello
#endif

/* The calling thread's own (xg-89ft.38): the menu's probe threads open
 * images too (movievideo.c compareMovies), and each caller reads it right
 * after its own discOpen. */
static _Thread_local char lastError[CD_ERROR_SIZE];
static _Thread_local int quietOpen;
const char* discLastError(void) { return lastError; }
static void imageError(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(lastError, sizeof(lastError), fmt, ap);
    va_end(ap);
    size_t n = strlen(lastError);
    if (n && lastError[n - 1] == '\n') lastError[n - 1] = 0;
    if (!quietOpen) fprintf(stderr, "%s\n", lastError);
}

#define MAX_FILES 99
#define MAX_TRACKS 99
#define MAX_EXTENTS (MAX_TRACKS * 3 + MAX_FILES)

typedef struct {
    int start;  /* cue time of the extent's first sector */
    int length;
    int file;   /* index into files, or -1 for a virtual gap */
    int offset; /* first sector within the file */
} Extent;

typedef struct {
    int number;
    int audio;
    int index0; /* cue time of INDEX 00 (pregap start); == index1 if none */
    int index1; /* cue time of INDEX 01 */
} Track;

struct CdDisc {
    FILE* files[MAX_FILES];
    char* paths[MAX_FILES]; /* the files' paths (discWarm) */
    int64_t bytes[MAX_FILES];
    int sectorBytes[MAX_FILES]; /* 2352, 2336 or 2048 (0: no track has said yet) */
    CdContainer* container;     /* a .chd or .pbp: each file one of its tracks (trackOf), files[] NULL */
    int trackOf[MAX_FILES];
    uint8_t* kinds[MAX_FILES];  /* a 2048-byte file's sectors told apart (cooked), as found */
    int fileCount;
    Extent extents[MAX_EXTENTS];
    int extentCount;
    Track tracks[MAX_TRACKS];
    int trackCount;
    int origin; /* cue time of LBA 0 */
    int end;    /* cue time of the lead-out */
};

void discClose(CdDisc* disc) {
    if (disc == NULL) {
        return;
    }
    for (int i = 0; i < disc->fileCount; i++) {
        if (disc->files[i] != NULL) {
            fclose(disc->files[i]);
        }
        free(disc->paths[i]);
        free(disc->kinds[i]);
    }
    cdContainerClose(disc->container);
    free(disc);
}

static int addFile(CdDisc* disc, const char* path, FILE* fp) {
    if (disc->fileCount >= MAX_FILES) {
        if (fp) fclose(fp);
        imageError("cd: too many FILEs in the cue sheet\n");
        return -1;
    }
    if (!fp) fp = fopen(path, "rb");
    if (fp == NULL) {
        imageError("cd: cannot open %s: %s\n", path, strerror(errno));
        return -1;
    }
    int64_t size = 0;
    if (fseek64(fp, 0, SEEK_END) == 0) {
        size = ftell64(fp);
    }
    if (size <= 0) {
        imageError("cd: %s is empty or unreadable\n", path);
        fclose(fp);
        return -1;
    }
    disc->files[disc->fileCount] = fp;
    disc->paths[disc->fileCount] = strdup(path);
    disc->bytes[disc->fileCount] = size;
    return disc->fileCount++;
}

/* File `file` holds sectors of `bytes` each: its sector count, or -1 (an error said) when its size is not a whole
 * number of them, or a track before said otherwise. */
static int64_t fileSectors(CdDisc* disc, int file, int bytes) {
    if (disc->sectorBytes[file] != 0 && disc->sectorBytes[file] != bytes) {
        imageError("cd: %s holds tracks of %d- and %d-byte sectors\n", disc->paths[file], disc->sectorBytes[file],
                   bytes);
        return -1;
    }
    if (disc->bytes[file] % bytes != 0 || disc->bytes[file] / bytes > INT_MAX) {
        imageError("cd: %s is not a whole number of %d-byte sectors\n", disc->paths[file], bytes);
        return -1;
    }
    disc->sectorBytes[file] = bytes;
    return disc->bytes[file] / bytes;
}

/* Whether the file read as `bytes`-byte sectors has an ISO 9660 volume descriptor ("\1CD001") at sector 16. */
static int volumeAt(FILE* fp, int64_t size, int bytes) {
    int64_t at = 16 * (int64_t)bytes + (bytes == CD_RAW_SECTOR ? 24 : bytes == 2336 ? 8 : 0);
    uint8_t v[6];
    if (size % bytes != 0 || at + 6 > size || fseek64(fp, at, SEEK_SET) != 0 || fread(v, 6, 1, fp) != 1) return 0;
    if (bytes == CD_RAW_SECTOR && v[1] != 'C') { /* a Mode 1 sector's user data starts at 16 */
        if (fseek64(fp, at - 8, SEEK_SET) != 0 || fread(v, 6, 1, fp) != 1) return 0;
    }
    return !memcmp(v, "\1CD001", 6);
}

/* An image file alone: the sector size its volume descriptor is found with (raw 2352 bytes first, then a cooked
 * 2048 and MODE2/2336), else raw when its size allows (an image of no file system). */
static int64_t loneFileSectors(CdDisc* disc, int file) {
    static const int sizes[3] = {CD_RAW_SECTOR, 2048, 2336};
    for (int i = 0; i < 3; i++) {
        if (volumeAt(disc->files[file], disc->bytes[file], sizes[i])) return fileSectors(disc, file, sizes[i]);
    }
    if (disc->bytes[file] % CD_RAW_SECTOR == 0) return fileSectors(disc, file, CD_RAW_SECTOR);
    imageError("cd: %s is not a disc image (no ISO 9660 volume in sectors of 2352, 2336 or 2048 bytes)\n",
               disc->paths[file]);
    return -1;
}

static int addExtent(CdDisc* disc, int start, int length, int file, int offset) {
    if (start < 0 || length < 0 || offset < 0 || length > INT_MAX - start) {
        imageError("cd: cue sector range is invalid or too large");
        return 0;
    }
    if (length <= 0) {
        return 1;
    }
    if (disc->extentCount >= MAX_EXTENTS) {
        imageError("cd: cue sheet too complex\n");
        return 0;
    }
    disc->extents[disc->extentCount++] = (Extent){ start, length, file, offset };
    return 1;
}

/* Next whitespace-separated token of a cue line, honouring double quotes. */
static char* nextToken(char** cursor) {
    char* p = *cursor;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0') {
        *cursor = p;
        return NULL;
    }
    char* tok;
    if (*p == '"') {
        tok = ++p;
        while (*p != '\0' && *p != '"') {
            p++;
        }
    } else {
        tok = p;
        while (*p != '\0' && !isspace((unsigned char)*p)) {
            p++;
        }
    }
    if (*p != '\0') {
        *p++ = '\0';
    }
    *cursor = p;
    return tok;
}

static int parseMsf(const char* s) {
    const int limits[3] = {99, 59, 74};
    int parts[3];
    if (s == NULL) return -1;
    for (int i = 0; i < 3; i++) {
        char* end;
        errno = 0;
        long n = strtol(s, &end, 10);
        if (errno == ERANGE || end == s || n < 0 || n > limits[i] || *end != (i == 2 ? '\0' : ':')) return -1;
        parts[i] = (int)n;
        s = end + (i != 2);
    }
    return (parts[0] * 60 + parts[1]) * 75 + parts[2];
}

/* State of the sheet's current FILE while extents are emitted. */
typedef struct {
    int file;
    int64_t sectors;
    int consumed; /* file sectors already covered by extents */
    int time;     /* cue time where the next extent starts */
    int pregap;   /* pending PREGAP of the current track */
    int postgap;  /* pending POSTGAP of the previous track */
    int pendingIndex0;
} Sheet;

/* Cover the current file up to file sector `pos`, then a pending gap. */
static int advanceTo(CdDisc* disc, Sheet* s, int pos, int gap) {
    if (pos > s->consumed) {
        if (!addExtent(disc, s->time, pos - s->consumed, s->file, s->consumed)) {
            return 0;
        }
        s->time += pos - s->consumed;
        s->consumed = pos;
    }
    if (gap > 0) {
        if (!addExtent(disc, s->time, gap, -1, 0)) {
            return 0;
        }
        s->time += gap;
    }
    return 1;
}

static int finishFile(CdDisc* disc, Sheet* s) {
    if (s->file < 0) {
        return 1;
    }
    int ok = advanceTo(disc, s, (int)s->sectors, s->postgap);
    s->postgap = 0;
    s->file = -1;
    return ok;
}

/* A name copied from a file system that ignores case must identify just one entry in this folder. */
typedef struct {
    const char* want;
    char* found;
    int count;
} Component;

static SDL_EnumerationResult SDLCALL componentOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    Component* m = user;
    if (!SDL_strcasecmp(fname, m->want) && ++m->count == 1) m->found = SDL_strdup(fname);
    return SDL_ENUM_CONTINUE;
}

int cdResolveImagePath(const char* source, const char* name, char* path, size_t size) {
    int absolute = name[0] == '/';
    const char* slash = strrchr(source, '/');
#ifdef _WIN32
    absolute |= name[0] == '\\' || (isalpha((unsigned char)name[0]) && name[1] == ':');
    const char* back = strrchr(source, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    if (absolute) return SDL_strlcpy(path, name, size) < size;
    size_t prefix = slash ? (size_t)(slash + 1 - source) : 0;
#ifdef _WIN32
    if (!prefix && source[0] && source[1] == ':') prefix = 2;
#endif
    size_t len = strlen(name);
    if (prefix >= size || len >= size - prefix) return 0;
    memcpy(path, source, prefix);
    memcpy(path + prefix, name, len + 1);
    /* On systems where a backslash can be part of the file name, the literal name wins. */
    if (SDL_GetPathInfo(path, NULL)) return 1;

    size_t used = prefix;
    const char* p = name;
    while (*p) {
        size_t n = strcspn(p, "/\\");
        if (n >= size - used) return 0;
        char* part = path + used;
        memcpy(part, p, n);
        part[n] = '\0';
        if (n && strcmp(part, ".") && strcmp(part, "..") && !SDL_GetPathInfo(path, NULL)) {
            char* dir = used ? SDL_strndup(path, used) : SDL_strdup(".");
            if (!dir) return 0;
            Component m = {.want = part};
            int ok = SDL_EnumerateDirectory(dir, componentOne, &m);
            SDL_free(dir);
            if (!ok || !m.count) {
                SDL_free(m.found);
                /* Let the ordinary open report the name as written, not a partly corrected path. */
                memcpy(path + prefix, name, len + 1);
                return 1;
            }
            ok = m.count == 1 && m.found && SDL_strlcpy(part, m.found, size - used) < size - used;
            SDL_free(m.found);
            if (!ok) return 0;
        }
        used += strlen(part);
        p += n;
        if (*p) {
            if (used && used + 1 >= size) return 0;
            if (used) path[used++] = '/';
            p++;
        }
    }
    path[used] = '\0';
    return 1;
}

static void rememberTrack(CdCueFiles* files, const char* path) {
    if (files->count == files->room) {
        size_t room = files->room ? 2 * files->room : 16;
        char** paths = realloc(files->paths, room * sizeof *paths);
        if (!paths) return;
        files->paths = paths;
        files->room = room;
    }
    char* name = strdup(path);
    if (!name) return;
    /* A sheet can name ./track.bin while the directory lists track.bin. */
    for (char* p = name; *p; p++) {
#ifdef _WIN32
        if (*p == '\\') *p = '/';
#endif
        if (*p == '/') {
            while (p[1] == '.' && p[2] == '/') memmove(p + 1, p + 3, strlen(p + 3) + 1);
        }
    }
    files->paths[files->count++] = name;
    files->sorted = 0;
}

static int parseCue(CdDisc* disc, const char* cuePath, CdCueFiles* files) {
    FILE* fp = fopen(cuePath, "r");
    if (files) files->unreadable = !fp;
    if (fp == NULL) {
        imageError("cd: cannot open %s: %s\n", cuePath, strerror(errno));
        return 0;
    }
    if (strlen(cuePath) >= 1024) {
        imageError("cd: cue path is longer than 1023 bytes");
        fclose(fp);
        return 0;
    }

    Sheet s = { .file = -1 };
    Track* track = NULL;
    char line[1024];
    int ok = 1;
    int lineNo = 0;
    while (ok && fgets(line, sizeof line, fp) != NULL) {
        lineNo++;
        char* cursor = line;
        if (lineNo == 1 && !strncmp(line, "\xEF\xBB\xBF", 3)) cursor += 3;
        char* cmd = nextToken(&cursor);
        if (cmd == NULL) {
            continue;
        }
        if (SDL_strcasecmp(cmd, "FILE") == 0) {
            char* name = nextToken(&cursor);
            char* kind = nextToken(&cursor);
            if (name == NULL || (kind != NULL && SDL_strcasecmp(kind, "BINARY") != 0)) {
                imageError("cd: %s:%d: only BINARY files are supported\n", cuePath, lineNo);
                ok = 0;
                break;
            }
            ok = finishFile(disc, &s);
            char path[2048];
            if (!cdResolveImagePath(cuePath, name, path, sizeof path)) {
                imageError("cd: %s:%d: cannot resolve %s (ambiguous or overlong path)", cuePath, lineNo, name);
                ok = 0;
                break;
            }
            if (files) rememberTrack(files, path);
            s.file = addFile(disc, path, NULL);
            s.sectors = 0; /* its first TRACK says how big its sectors are */
            s.consumed = 0;
            ok = ok && s.file >= 0;
        } else if (SDL_strcasecmp(cmd, "TRACK") == 0) {
            char* num = nextToken(&cursor);
            char* type = nextToken(&cursor);
            if (num == NULL || type == NULL || disc->trackCount >= MAX_TRACKS || s.file < 0) {
                imageError("cd: %s:%d: bad TRACK\n", cuePath, lineNo);
                ok = 0;
                break;
            }
            int audio = SDL_strcasecmp(type, "AUDIO") == 0;
            int bytes;
            if (audio || !SDL_strcasecmp(type, "MODE2/2352") || !SDL_strcasecmp(type, "MODE1/2352")) {
                bytes = CD_RAW_SECTOR;
            } else if (!SDL_strcasecmp(type, "MODE2/2336")) {
                bytes = 2336;
            } else if (!SDL_strcasecmp(type, "MODE1/2048") || !SDL_strcasecmp(type, "MODE2/2048")) {
                bytes = 2048;
            } else {
                imageError("cd: %s:%d: track type %s not supported (2352-, 2336- or 2048-byte sectors)\n", cuePath,
                           lineNo, type);
                ok = 0;
                break;
            }
            s.sectors = fileSectors(disc, s.file, bytes);
            if (s.sectors < 0) {
                ok = 0;
                break;
            }
            track = &disc->tracks[disc->trackCount++];
            *track = (Track){ atoi(num), audio, -1, -1 };
            s.pregap = 0;
            s.pendingIndex0 = -1;
        } else if (SDL_strcasecmp(cmd, "PREGAP") == 0) {
            int len = parseMsf(nextToken(&cursor));
            if (track == NULL || len < 0) {
                imageError("cd: %s:%d: bad PREGAP\n", cuePath, lineNo);
                ok = 0;
                break;
            }
            s.pregap = len;
        } else if (SDL_strcasecmp(cmd, "POSTGAP") == 0) {
            int len = parseMsf(nextToken(&cursor));
            if (track == NULL || len < 0) {
                imageError("cd: %s:%d: bad POSTGAP\n", cuePath, lineNo);
                ok = 0;
                break;
            }
            s.postgap = len;
        } else if (SDL_strcasecmp(cmd, "INDEX") == 0) {
            char* num = nextToken(&cursor);
            int pos = parseMsf(nextToken(&cursor));
            if (track == NULL || num == NULL || pos < 0 || pos > s.sectors) {
                imageError("cd: %s:%d: bad INDEX\n", cuePath, lineNo);
                ok = 0;
                break;
            }
            int index = atoi(num);
            if (index == 0 || (index == 1 && track->index1 < 0)) {
                /* The first INDEX of a track: the previous track's postgap
                 * and this track's pregap go in front of it. */
                if (track->index0 < 0) {
                    ok = advanceTo(disc, &s, pos, s.postgap);
                    s.postgap = 0;
                    int gapStart = s.time;
                    ok = ok && advanceTo(disc, &s, pos, s.pregap);
                    track->index0 = s.pregap > 0 ? gapStart : s.time;
                    s.pregap = 0;
                } else {
                    ok = advanceTo(disc, &s, pos, 0);
                }
                if (index == 1) {
                    track->index1 = s.time;
                }
            }
        }
        /* REM, CATALOG, FLAGS, ISRC, PERFORMER, TITLE...: not needed. */
    }
    /* A failed track ends verification. The rest of the sheet can still name audio files
     * the search should leave out, and a cooked image that explains the failure. */
    if (files) {
        while (!ok && lineNo++ < 4096 && fgets(line, sizeof line, fp)) {
            char* cursor = line;
            const char* cmd = nextToken(&cursor);
            const char* name = cmd && !SDL_strcasecmp(cmd, "FILE") ? nextToken(&cursor) : NULL;
            char path[2048];
            if (name && *name && cdResolveImagePath(cuePath, name, path, sizeof path)) rememberTrack(files, path);
        }
        files->unreadable = ferror(fp) != 0;
    }
    fclose(fp);
    ok = ok && finishFile(disc, &s);
    if (ok && disc->trackCount == 0) {
        imageError("cd: %s has no tracks\n", cuePath);
        ok = 0;
    }
    for (int i = 0; ok && i < disc->trackCount; i++) {
        if (disc->tracks[i].index1 < 0) {
            imageError("cd: %s: track %d has no INDEX 01\n", cuePath, disc->tracks[i].number);
            ok = 0;
        }
    }
    if (ok) {
        disc->origin = disc->tracks[0].index1;
        disc->end = s.time;
    }
    return ok;
}

static int endsWith(const char* s, const char* suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    if (n < m) {
        return 0;
    }
    for (size_t i = 0; i < m; i++) {
        if (tolower((unsigned char)s[n - m + i]) != suffix[i]) {
            return 0;
        }
    }
    return 1;
}

/* A container's tracks as files, its gaps as a cue sheet's (parseCue): a pregap not stored before the track's
 * sectors, a postgap after them. */
static int openContainer(CdDisc* disc, const char* file, int number) {
    char why[512];
    FILE* fp = fopen(file, "rb");
    if (fp == NULL) {
        imageError("cd: cannot open %s: %s\n", file, strerror(errno));
        return 0;
    }
    disc->container = cdContainerOpen(fp, number, why, sizeof why);
    if (disc->container == NULL) {
        imageError("cd: %s: %s\n", file, why);
        return 0;
    }
    int time = 0;
    for (int i = 0; i < cdContainerTrackCount(disc->container); i++) {
        const CdContainerTrack* t = cdContainerTrack(disc->container, i);
        if (disc->fileCount >= MAX_FILES || disc->trackCount >= MAX_TRACKS ||
            (int64_t)time + t->pregap + t->sectors + t->postgap > INT_MAX / 2) {
            imageError("cd: %s: %s\n", file, N_("the disc image has too many or too long tracks"));
            return 0;
        }
        int f = disc->fileCount++;
        disc->paths[f] = strdup(file);
        disc->sectorBytes[f] = t->sectorBytes;
        disc->bytes[f] = (int64_t)t->sectors * t->sectorBytes;
        disc->trackOf[f] = i;
        Track* track = &disc->tracks[disc->trackCount++];
        *track = (Track){ t->number, t->audio, time, time };
        int ok;
        if (t->pregapStored) {
            ok = addExtent(disc, time, t->sectors, f, 0);
            track->index1 = time + t->pregap;
            time += t->sectors;
        } else {
            ok = addExtent(disc, time, t->pregap, -1, 0);
            time += t->pregap;
            track->index1 = time;
            ok = ok && addExtent(disc, time, t->sectors, f, 0);
            time += t->sectors;
        }
        ok = ok && addExtent(disc, time, t->postgap, -1, 0);
        time += t->postgap;
        if (!ok) return 0;
    }
    disc->origin = disc->tracks[0].index1;
    disc->end = time;
    return 1;
}

/* The container a path names, CD_CONTAINER_NONE for another image: the file itself, or "<file>#N" disc N of it
 * (into file and *number). Leave a loose image open for addFile, so a search probes it only once.
 * -1 (an error said) for a disc number of a file that is not a container. */
static int containerOf(const char* path, char* file, size_t size, int* number, FILE** raw) {
    *number = 1;
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) *number = cdImagePathDisc(path, file, size);
    else SDL_strlcpy(file, path, size);
    /* One extra byte lets us detect truncation after splitting off a disc selector. Never open a prefix. */
    if (strlen(file) == size - 1) {
        if (fp) fclose(fp);
        imageError("cd: disc image path is too long");
        return -1;
    }
    if (fp == NULL) {
        if (strcmp(file, path) == 0) return CD_CONTAINER_NONE;
        fp = fopen(file, "rb");
        if (fp == NULL) return CD_CONTAINER_NONE; /* addFile says why */
    }
    int kind = cdContainerKind(fp);
    if (kind == CD_CONTAINER_NONE && !strcmp(file, path)) {
        *raw = fp;
        return kind;
    }
    fclose(fp);
    if (kind == CD_CONTAINER_NONE) {
        imageError("cd: %s is not a .pbp of several discs, so it has no disc %s\n", file, strrchr(path, '#') + 1);
        return -1;
    }
    if (*number == 0) {
        imageError("cd: %s: no disc %s (a .pbp holds 5 at most)\n", file, strrchr(path, '#') + 1);
        return -1;
    }
    return kind;
}

static CdDisc* openImage(const char* path, CdCueFiles* files) {
    snprintf(lastError, sizeof(lastError), "Cannot open disc image");
    if (!path || !*path) { imageError("Choose a disc image: .cue or raw .bin, .chd or .pbp"); return NULL; }
    CdDisc* disc = calloc(1, sizeof *disc);
    if (disc == NULL) {
        imageError("Out of memory opening the disc image");
        return NULL;
    }
    int ok, number, kind = CD_CONTAINER_NONE;
    FILE* raw = NULL;
    char file[2048 + 1]; /* containerOf checks the extra byte */
    if (endsWith(path, ".cue")) {
        ok = parseCue(disc, path, files);
    } else if ((kind = containerOf(path, file, sizeof file, &number, &raw)) != CD_CONTAINER_NONE) {
        ok = kind > 0 && openContainer(disc, file, number);
    } else {
        /* An image file alone: one data track. */
        int file = addFile(disc, path, raw);
        int64_t sectors = file >= 0 ? loneFileSectors(disc, file) : -1;
        ok = sectors >= 0 && addExtent(disc, 0, (int)sectors, file, 0);
        if (ok) {
            disc->tracks[0] = (Track){ 1, 0, 0, 0 };
            disc->trackCount = 1;
            disc->origin = 0;
            disc->end = (int)sectors;
        }
    }
    if (!ok) {
        discClose(disc);
        return NULL;
    }
    return disc;
}

CdDisc* discOpen(const char* path) {
    return openImage(path, NULL);
}

CdDisc* discOpenQuiet(const char* path, CdCueFiles* files) {
    quietOpen++;
    CdDisc* disc = openImage(path, files);
    quietOpen--;
    return disc;
}

/* Each image file read once on a low-priority thread of its own, into the
 * system's file cache (xg-2fy.2): the drive's reads then never wait for the
 * disk. Most of an image is read only now and then, so it was not in the
 * cache, and a read that found the SSD in a deep power-saving state blocked
 * the game thread for 60-85 ms (in readSector at a room change, at a
 * cutscene's first Japanese audio), each a gap in the sound. Once per path
 * for the process; the thread opens the file itself and keeps nothing. */
int quitRequested(void) __attribute__((weak));

static int SDLCALL warmRun(void* arg) {
    char* path = arg;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    FILE* fp = fopen(path, "rb");
    char* buffer = malloc(1 << 20);
    uint64_t began = SDL_GetTicksNS(), bytes = 0;
    size_t n;
    int aborted = 0;
    while (fp != NULL && buffer != NULL) {
        if (quitRequested != NULL && quitRequested()) {
            aborted = 1;
            break;
        }
        n = fread(buffer, 1, 1 << 20, fp);
        if (n == 0) break;
        bytes += n;
    }
    if (fp != NULL) {
        if (!aborted) {
            const char* name = path;
            for (const char* c = path; *c != '\0'; c++) {
                if (*c == '/' || *c == '\\') name = c + 1;
            }
            fprintf(stderr, "cd: %s in the file cache (%.0f MB in %.1f s)\n", name,
                    (double)bytes / (1 << 20), (double)(SDL_GetTicksNS() - began) * 1e-9);
        }
        fclose(fp);
    }
    free(buffer);
    free(path);
    return 0;
}

static char* warmed[16];
static int warmedCount;
static int warmDeferred;
static char* deferredWarm[16];
static int deferredWarmCount;

static void warmStartPath(const char* path) {
    char* copy = strdup(path);
    SDL_Thread* t = copy != NULL ? hostThreadCreate(warmRun, "disc cache", copy) : NULL;
    if (t == NULL) {
        free(copy);
        return;
    }
    SDL_DetachThread(t);
}

void cdWarmDefer(int on) {
    warmDeferred = on != 0;
    if (!warmDeferred && deferredWarmCount > 0) {
        for (int i = 0; i < deferredWarmCount; i++) {
            if (deferredWarm[i] != NULL) {
                warmStartPath(deferredWarm[i]);
                free(deferredWarm[i]);
                deferredWarm[i] = NULL;
            }
        }
        deferredWarmCount = 0;
    }
}

void discWarm(const CdDisc* disc) {
    for (int i = 0; disc != NULL && i < disc->fileCount; i++) {
        const char* path = disc->paths[i];
        int seen = path == NULL;
        for (int k = 0; !seen && k < warmedCount; k++) {
            seen = strcmp(warmed[k], path) == 0;
        }
        if (seen || warmedCount == (int)(sizeof(warmed) / sizeof(warmed[0]))) {
            continue;
        }
        warmed[warmedCount++] = strdup(path);
        if (warmed[warmedCount - 1] == NULL) {
            warmedCount--;
            continue;
        }
        if (warmDeferred && deferredWarmCount < (int)(sizeof(deferredWarm) / sizeof(deferredWarm[0]))) {
            deferredWarm[deferredWarmCount++] = strdup(path);
        } else {
            warmStartPath(path);
        }
    }
}

int discSectorCount(const CdDisc* disc) {
    return disc->end - disc->origin;
}

int discTrackCount(const CdDisc* disc) {
    return disc->trackCount;
}

int discTrackNumber(const CdDisc* disc, int i) {
    return disc->tracks[i].number;
}

int discTrackStart(const CdDisc* disc, int i) {
    return disc->tracks[i].index1 - disc->origin;
}

int discTrackIsAudio(const CdDisc* disc, int i) {
    return disc->tracks[i].audio;
}

int discTrackAt(const CdDisc* disc, int lba) {
    int t = lba + disc->origin;
    int found = 0;
    for (int i = 0; i < disc->trackCount; i++) {
        if (disc->tracks[i].index0 <= t) {
            found = i;
        }
    }
    return found;
}

static uint8_t toBcd(int v) {
    return (uint8_t)((v / 10) * 16 + v % 10);
}

void discWriteHeader(uint8_t* raw, int lba, int mode) {
    static const uint8_t sync[12] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    int a = lba + 150;
    memcpy(raw, sync, sizeof sync);
    raw[12] = toBcd(a / 4500);
    raw[13] = toBcd(a / 75 % 60);
    raw[14] = toBcd(a % 75);
    raw[15] = (uint8_t)mode;
}

/* Sector `sector` of file `file`, its bytes as the file keeps them. */
static int fileRead(CdDisc* disc, int file, int sector, uint8_t* out) {
    if (disc->container != NULL) return cdContainerRead(disc->container, disc->trackOf[file], sector, out);
    int bytes = disc->sectorBytes[file];
    return fseek64(disc->files[file], (int64_t)sector * bytes, SEEK_SET) == 0 &&
           fread(out, (size_t)bytes, 1, disc->files[file]) == 1;
}

/* ---- a cooked image (2048-byte sectors) ----
 * Its sectors are the user data alone: the subheaders are gone, and of each Form 2 sector the 2048 bytes kept are
 * the first of its 2324. On Xenogears' discs every Form 2 sector but four empty ones in the system area is movie
 * audio, XA-ADPCM of file 1 channel 1, stereo 37.8 kHz 4-bit, in the 8th sector of each 8 of a movie (measured on
 * the four retail discs); its 2048 bytes keep 16 of the 18 sound groups. A sector is told to be such audio when
 * its groups' headers have ADPCM's form (each sound parameter twice, filters 0-3, shifts 0-12), it is not all
 * zeros, it is not a movie picture's sector (the STR frame header 60 01 01 80), and a movie picture's sector is
 * next to it or such audio 8 sectors away (an audio-only stretch of a movie). That finds every audio sector of a
 * retail disc and no other. A picture's sector gets the subheader the discs give those (file 1, channel 1, video,
 * real time), every other sector that of a Form 1 data sector; the end-of-file marks are lost. */
enum { KIND_UNKNOWN, KIND_DATA, KIND_AUDIO, KIND_ANCHOR /* audio next to a picture */ };

static int adpcmForm(const uint8_t* d) {
    int any = 0;
    for (int i = 0; i < 2048 && !any; i++) any = d[i] != 0;
    if (!any) return 0;
    for (int g = 0; g < 16; g++) {
        const uint8_t* h = d + g * 128;
        if (memcmp(h, h + 4, 4) || memcmp(h + 8, h + 12, 4)) return 0;
        for (int k = 0; k < 8; k++) {
            if ((h[k] >> 4) > 3 || (h[k] & 15) > 12) return 0;
        }
    }
    return 1;
}

static int pictureSector(CdDisc* disc, int file, int sector) {
    uint8_t d[2048];
    int count = (int)(disc->bytes[file] / 2048);
    return sector >= 0 && sector < count && fileRead(disc, file, sector, d) && d[0] == 0x60 && d[1] == 0x01 &&
           d[2] == 0x01 && d[3] == 0x80;
}

/* The kind of sector `sector` (its bytes `d`): KIND_DATA, KIND_AUDIO or KIND_ANCHOR, remembered. */
static int cookedKind(CdDisc* disc, int file, int sector, const uint8_t* d) {
    int count = (int)(disc->bytes[file] / 2048);
    if (disc->kinds[file] == NULL && (disc->kinds[file] = calloc((size_t)count, 1)) == NULL) return KIND_DATA;
    uint8_t* kind = disc->kinds[file];
    if (kind[sector] != KIND_UNKNOWN) return kind[sector];
    kind[sector] = KIND_DATA;
    if (!adpcmForm(d) || (d[0] == 0x60 && d[1] == 0x01 && d[2] == 0x01 && d[3] == 0x80)) return KIND_DATA;
    if (pictureSector(disc, file, sector - 1) || pictureSector(disc, file, sector + 1)) {
        return kind[sector] = KIND_ANCHOR;
    }
    /* an audio-only stretch: such sectors 8 apart up to one next to a picture */
    for (int step = -8; step <= 8; step += 16) {
        uint8_t o[2048];
        for (int k = 1, s = sector + step; k <= 64 && s >= 0 && s < count; k++, s += step) {
            int known = kind[s];
            if (known == KIND_DATA) break;
            if (known == KIND_ANCHOR || known == KIND_AUDIO) return kind[sector] = KIND_AUDIO;
            if (!fileRead(disc, file, s, o) || !adpcmForm(o) ||
                (o[0] == 0x60 && o[1] == 0x01 && o[2] == 0x01 && o[3] == 0x80)) break;
            if (pictureSector(disc, file, s - 1) || pictureSector(disc, file, s + 1)) {
                kind[s] = KIND_ANCHOR;
                return kind[sector] = KIND_AUDIO;
            }
        }
    }
    return KIND_DATA;
}

/* A whole sector rebuilt from a cooked image's: Mode 2, with the subheader of movie audio, of a movie picture's
 * sector or of a Form 1 data sector. Audio misses its last two sound groups: marked (CD_XA_LOST_MARK) for the
 * decoder to fill (xa.c). */
static int cookedSector(CdDisc* disc, int file, int sector, int lba, uint8_t* out) {
    memset(out, 0, CD_RAW_SECTOR);
    discWriteHeader(out, lba, 2);
    if (!fileRead(disc, file, sector, out + 24)) return 0;
    static const uint8_t audio[4] = {1, 1, 0x64, 0x01}, picture[4] = {1, 1, 0x42, 0x80}, data[4] = {0, 0, 0x08, 0};
    const uint8_t* d = out + 24;
    const uint8_t* sub = cookedKind(disc, file, sector, d) != KIND_DATA                     ? audio
                         : d[0] == 0x60 && d[1] == 0x01 && d[2] == 0x01 && d[3] == 0x80 ? picture
                                                                                        : data;
    memcpy(out + 16, sub, 4);
    memcpy(out + 20, sub, 4);
    if (sub == audio) memcpy(out + 24 + 18 * 128, CD_XA_LOST_MARK, sizeof CD_XA_LOST_MARK - 1);
    return 1;
}

int discCooked(const CdDisc* disc) {
    for (int i = 0; i < disc->fileCount; i++) {
        if (disc->sectorBytes[i] == 2048) return 1;
    }
    return 0;
}

int discRead(CdDisc* disc, int lba, uint8_t* out) {
    int t = lba + disc->origin;
    if (t < 0 || t >= disc->end) {
        return 0;
    }
    for (int i = 0; i < disc->extentCount; i++) {
        const Extent* e = &disc->extents[i];
        if (t < e->start || t >= e->start + e->length) {
            continue;
        }
        if (e->file >= 0) {
            int sector = e->offset + (t - e->start);
            if (disc->sectorBytes[e->file] == 2048) return cookedSector(disc, e->file, sector, lba, out);
            if (disc->sectorBytes[e->file] == 2336) {
                discWriteHeader(out, lba, 2);
                return fileRead(disc, e->file, sector, out + 16);
            }
            return fileRead(disc, e->file, sector, out);
        }
        break;
    }
    /* A virtual gap: silence, or an empty data sector with a valid header. */
    memset(out, 0, CD_RAW_SECTOR);
    const Track* track = &disc->tracks[discTrackAt(disc, lba)];
    if (!track->audio) {
        discWriteHeader(out, lba, 2);
    }
    return 1;
}
