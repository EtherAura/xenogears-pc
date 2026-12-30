#include "setup.h"
#include "verify.h"
#include "cd_internal.h" /* cdImageDiscs: the discs in a .pbp */
#include "../system/env.h"
#include "../ui/l10n.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

int cdSetupPath(const char* path, char* out, size_t size) {
    if (!*path) {
        if (size)
            out[0] = 0;
        return size != 0;
    }
    int absolute = path[0] == '/';
#ifdef _WIN32
    absolute = (path[0] == '\\' && path[1] == '\\') ||
               (strlen(path) > 2 && path[1] == ':' && (path[2] == '/' || path[2] == '\\'));
    if (strlen(path) > 1 && path[1] == ':' && !absolute)
        return 0;
#endif
    char* cwd = absolute ? NULL : SDL_GetCurrentDirectory();
    if (!absolute && !cwd)
        return 0;
    int n;
#ifdef _WIN32
    if (!absolute && (path[0] == '/' || path[0] == '\\'))
        n = snprintf(out, size, "%.2s%s", cwd, path);
    else
#endif
        n = snprintf(out, size, "%s%s", cwd ? cwd : "", path);
    SDL_free(cwd);
    return n >= 0 && (size_t)n < size;
}

int cdSetupInteractive(void) {
    return !envFlagOf(SDL_getenv("XG_HEADLESS")) || envTextOf(SDL_getenv("XG_UI_SCRIPT")) != NULL;
}

/* ---- discovery ---- */

enum { MIN_REPORT_BYTES = 100000000 };

static int hasExtension(const char* name, const char* ext) {
    size_t n = strlen(name), e = strlen(ext);
    return n > e && name[n - e - 1] == '.' && SDL_strcasecmp(name + n - e, ext) == 0;
}

static int isDirectory(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

static int isFile(const char* path, Sint64* size) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return 0;
    if (size) *size = (Sint64)info.size;
    return 1;
}

/* `dir` and a separator (if it has none at its end). */
static int joinPath(char* out, size_t size, const char* dir, const char* name) {
    size_t n = strlen(dir);
    int sep = n > 0 && (dir[n - 1] == '/' || dir[n - 1] == '\\');
    int len = snprintf(out, size, "%s%s%s", dir, sep || n == 0 ? "" : "/", name);
    return len >= 0 && (size_t)len < size;
}

/* Whether a search has a use for `name` in the folder `dir`. */
typedef int (*Wanted)(const char* dir, const char* name);

/* The names in one folder that `wanted` takes, however many (no hidden ones). The caller frees `names` (SDL_free). */
typedef struct {
    const char* dir;
    Wanted wanted;
    char (*names)[256];
    int count;
    size_t room;
} Listing;

static SDL_EnumerationResult SDLCALL listOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    Listing* l = user;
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

static int byName(const void* a, const void* b) {
    return SDL_strcasecmp((const char*)a, (const char*)b);
}

/* Sorted by name; empty when the folder cannot be read to its end or the memory runs out. */
static Listing list(const char* dir, Wanted wanted) {
    Listing l = {.dir = dir, .wanted = wanted};
    if (!SDL_EnumerateDirectory(dir, listOne, &l)) l.count = 0;
    if (l.count > 0) qsort(l.names, (size_t)l.count, sizeof l.names[0], byName);
    return l;
}

typedef int (*Verify)(const char* path, CdImageInfo* info, char* why, size_t size);

/* An image file's name: .bin, or .iso/.img as some dumps name a raw 2352-byte image (or a cooked 2048-byte or a
 * MODE2/2336 one). `verify` opens any of them as one data track (disc.c) and keeps only an image that identifies
 * as a Xenogears disc. */
static int isRawName(const char* name) {
    return hasExtension(name, "bin") || hasExtension(name, "iso") || hasExtension(name, "img");
}

/* A container's name (container.c): a .chd, or a PSP .pbp of one disc or several. Each holds its whole disc, so a
 * folder takes one whether it has cue sheets or not. */
static int isContainerName(const char* name) {
    return hasExtension(name, "chd") || hasExtension(name, "pbp");
}

/* (by the name alone: imagesIn asks the system about the ones it takes) */
static int wantImage(const char* dir, const char* name) {
    (void)dir;
    return hasExtension(name, "cue") || isRawName(name) || isContainerName(name);
}

static int wantFolder(const char* dir, const char* name) {
    char path[4096];
    joinPath(path, sizeof path, dir, name);
    return isDirectory(path);
}

const char* cdRefusedImageText(int kind) {
    switch (kind) {
    case CD_REFUSED_COOKED:
        return l10nText("%s: Incomplete 2048-byte ISO. Make a raw CUE/BIN copy (2352 bytes per sector) to keep "
                        "all the video and sound in movies and cutscenes.");
    case CD_REFUSED_FOREIGN:
        return l10nText("%s: Not a Xenogears disc. Choose a Xenogears CUE or BIN file.");
    case CD_REFUSED_UNREADABLE:
        return l10nText("%s was left out: it cannot be read. Check that the file is there and can be opened.");
    default:
        return NULL;
    }
}

#ifndef __ANDROID__
/* The current search, and the image explicitly given at launch if setup had to start on a different one. */
static CdSetupSkip launch;
static Sint64 reportFrom;
static CdSetupSkip skipped[CD_SETUP_SKIP_MAX];
static int skippedCount, skippedMore, recording;

static void report(const char* path, int kind, const char* why) {
    const char* text = cdRefusedImageText(kind);
    fputs("disc setup: ", stderr);
    if (text) fprintf(stderr, text, path);
    else fprintf(stderr, "%s: %s", path, l10nText(why));
    fputc('\n', stderr);
}

static void noteSkipped(const char* path, int kind, const char* why) {
    if (!recording) return;
    for (int i = 0; i < skippedCount; i++)
        if (!strcmp(skipped[i].path, path)) return;
    if (skippedCount == CD_SETUP_SKIP_MAX) {
        skippedMore++; /* (each folder is opened once per search: a file comes here once) */
        return;
    }
    if (recording == 1 && strcmp(path, launch.path)) report(path, kind, why);
    CdSetupSkip* s = &skipped[skippedCount++];
    snprintf(s->path, sizeof s->path, "%s", path);
    s->kind = kind;
    snprintf(s->why, sizeof s->why, "%s", why ? why : "");
}

int cdSetupSkipped(const CdSetupSkip** out, int* more) {
    if (out) *out = skipped;
    if (more) *more = skippedMore;
    return skippedCount;
}
#endif

void cdSetupSkipLine(const char* path, int kind, const char* why, char* out, size_t size) {
    if (out == NULL || size == 0) return;
    const char* name = path ? path : "";
    for (const char* p = name; *p; p++)
        if (*p == '/' || *p == '\\') name = p + 1;
    const char* text = cdRefusedImageText(kind);
    if (text != NULL) snprintf(out, size, text, name);
    else snprintf(out, size, "%s: %s", name, why ? l10nText(why) : ""); /* (a reason no catalog has: as it is) */
}

/* ---- the images given as descriptors (setup.h cdSetupLeftOut) ---- */

/* The number in the first `n` characters: 1 to 65535 for a descriptor, negative for a name
 * the provider could not open. Zero means no entry. */
static int listedDescriptor(const char* item, size_t n) {
    int fd = 0;
    int missing = n && *item == '-';
    for (size_t i = missing; i < n; i++) {
        if (item[i] < '0' || item[i] > '9') return 0;
        fd = fd * 10 + (item[i] - '0');
        if (fd > 65535) return 0;
    }
    return missing ? -fd : fd;
}

/* The container reader's own reason in `why`, the disc reader's "cd: FILE: ..." about the container `file` (without a
 * "#N"): the text a catalog has. NULL when `why` is no such message. */
static const char* containerReason(const char* file, const char* why) {
    size_t n = strlen(file);
    if (strncmp(why, "cd: ", 4) != 0 || strncmp(why + 4, file, n) != 0) return NULL;
    return strncmp(why + 4 + n, ": ", 2) == 0 ? why + 4 + n + 2 : NULL;
}

/* Use the same diagnosis for a folder, a picked image, a command-line path and a descriptor.
 * The reader includes paths and system errors in its log. Keep those out of the translated line. */
static int refusal(const char* path, const char** why) {
    char file[4096];
    const char* reason = containerReason(path, *why);
    if (!reason) {
        cdImagePathDisc(path, file, sizeof file);
        reason = containerReason(file, *why);
    }
    if (hasExtension(path, "cue")) {
        int kind = cdRefusedImageKind(path);
        if (kind != CD_REFUSED_OTHER) return kind;
        if (!strncmp(*why, "cd: ", 4))
            *why = N_("Check the CUE sheet and put the BIN files it names beside it.");
    } else if (reason) {
        *why = reason;
        if (SDL_strncmp(reason, "the .chd's track ", 17) == 0 ||
            (SDL_strncmp(reason, "the .chd cannot be read (", 25) == 0 && !strstr(reason, "chdman")))
            *why = N_("Cannot read the tracks in this CHD. Make a raw BIN image from your disc.");
        else if (strstr(reason, "not a disc ") || !strncmp(reason, "no disc ", 8))
            *why = N_("This image does not contain the selected disc. Choose another disc.");
    } else {
        int kind = cdRefusedImageKind(path);
        if (kind != CD_REFUSED_OTHER) return kind;
        if (!strncmp(*why, "cd: ", 4)) *why = N_("The image is incomplete or malformed.");
    }
    return CD_REFUSED_OTHER;
}

void cdSetupRefusalText(const char* first, const char* other, const CdImageInfo* info, const char* why,
                        const char* (*nameOf)(const char* path), char* out, size_t size) {
    if (out == NULL || size == 0) return;
    /* A mismatch of two valid discs belongs to the pair. A release mismatch belongs to the first disc. */
    if (!first || !*first || (other && *other && info && info[1].region[0])) {
        snprintf(out, size, "%s", l10nText(why));
        return;
    }
    int region = info && info[0].region[0] && strstr(why, "this game build requires");
    const char* path = !region && other && *other && info && info[0].region[0] ? other : first;
    int kind = region ? CD_REFUSED_OTHER : refusal(path, &why);
    cdSetupSkipLine(nameOf ? nameOf(path) : path, kind, why, out, size);
}

/* Whether the image at `path` (each disc of a .pbp) is of no use to a game of `region`: *kind and `why` say why, as
 * cdSetupSkipLine takes them. 0 when one of its discs is. */
static int imageRefused(const char* path, const char* region, int* kind, char* why, size_t size) {
    int discs = cdImageDiscs(path);
    for (int k = 1; k == 1 || k <= discs; k++) {
        CdImageInfo info[2];
        char disc[64], reason[1024];
        snprintf(disc, sizeof disc, k == 1 ? "%s" : "%s#%d", path, k);
        if (cdVerifyPair(disc, NULL, region, info, reason, sizeof reason)) return 0;
        if (k > 1 || !kind) continue; /* only the first disc's reason, if displayed */
        /* A disc that verifies is the other release's: the reason says so, and the image's kind would not. */
        const char* rest = reason;
        *kind = info[0].region[0] ? CD_REFUSED_OTHER : refusal(path, &rest);
        snprintf(why, size, "%s", rest);
    }
    return 1;
}

/* The first `n` bytes of `s` less a UTF-8 character cut at their end. (SDL_utf8strlcpy keeps one that `s` begins
 * with.) */
static size_t wholeCharacters(const char* s, size_t n) {
    size_t lead = n;
    while (lead > 0 && n - lead < 3 && ((unsigned char)s[lead - 1] & 0xC0) == 0x80) lead--;
    if (lead == 0) return n;
    unsigned char c = (unsigned char)s[lead - 1];
    size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    return n - (lead - 1) < length ? lead - 1 : n;
}

/* `line` added to the text in `out`: 0 when it was cut (between characters). */
static int addText(char* out, size_t size, const char* line) {
    size_t at = strlen(out), length = strlen(line), room = size - at - 1;
    size_t n = wholeCharacters(line, length < room ? length : room);
    memcpy(out + at, line, n);
    out[at + n] = 0;
    return n == length;
}

int cdSetupLeftOut(const char* list, const char* region, const char* (*nameOf)(const char* path), char* out,
                   size_t size) {
    int left = 0, whole = out != NULL && size > 0;
    if (whole) out[0] = 0;
    if (list == NULL) return 0;
    for (const char* item = list; *item;) {
        size_t n = strcspn(item, ",");
        int fd = listedDescriptor(item, n);
        for (const char* p = list; fd != 0 && p < item; p += strcspn(p, ",") + 1)
            if (listedDescriptor(p, strcspn(p, ",")) == fd) fd = 0; /* told already */
        item += n + (item[n] == ',');
        char path[32], why[1024] = "", line[2048];
        int kind = CD_REFUSED_OTHER;
        snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
        const char* name = fd != 0 ? nameOf(path) : NULL;
        /* One with no name but its descriptor's has nothing to call it by. */
        if (name == NULL || !*name || !strcmp(name, path)) continue;
        if (fd < 0) kind = CD_REFUSED_UNREADABLE;
        else if (!imageRefused(path, region, left < CD_SETUP_SKIP_MAX ? &kind : NULL, why, sizeof why)) continue;
        if (++left > CD_SETUP_SKIP_MAX) continue; /* counted below */
        cdSetupSkipLine(name, kind, why, line, sizeof line);
        whole = whole && (left == 1 || addText(out, size, "\n")) && addText(out, size, line);
    }
    if (left > CD_SETUP_SKIP_MAX && whole) {
        char more[32];
        snprintf(more, sizeof more, "\n(+%d)", left - CD_SETUP_SKIP_MAX);
        addText(out, size, more);
    }
    return left;
}

/* A cue takes the place of its tracks, leaving unrelated images visible. A .pbp may hold several discs. */
static int imagesIn(const char* dir, Verify verify, CdSetupImage* out, int count, int max, CdCueFiles* files) {
    Listing l = list(dir, wantImage);
    char file[4096 - 8];
    /* Read the sheets before probing loose tracks, even when a track sorts first. */
    for (int f = 0; f < 2 * l.count && count < max; f++) {
        const char* name = l.names[f % l.count];
        int raw = isRawName(name);
        if (raw != (f >= l.count) || !joinPath(file, sizeof file, dir, name) ||
            (raw && cdIsCueTrack(files, file))) continue;
        Sint64 bytes;
        if (!isFile(file, &bytes)) continue;
        int sheet = hasExtension(name, "cue"), kind = CD_REFUSED_OTHER;
        int explain = 0;
#ifndef __ANDROID__
        int listFailure = recording && verify == cdProbeImage && (bytes >= reportFrom || sheet);
        explain = listFailure && skippedCount < CD_SETUP_SKIP_MAX;
#endif
        /* A loose image needs whole sectors. Past the displayed refusals, a size that cannot
         * be any supported sector format is enough to count it without opening it. */
        int possible = !raw || explain || (bytes >= 24 * 2048 &&
                       (bytes % CD_RAW_SECTOR == 0 || bytes % 2336 == 0 || bytes % 2048 == 0));
        int discs = isContainerName(name) ? cdImageDiscs(file) : 1;
        if (discs < 1) discs = 1; /* a .pbp its reader refuses: `verify` gives the reason */
        char path[4096], why[CD_ERROR_SIZE] = "";
        int accepted = 0;
        for (int k = 1; possible && k <= discs && count + accepted < max; k++) {
            int n = snprintf(path, sizeof path, k == 1 ? "%s" : "%s#%d", file, k);
            if (n < 0 || (size_t)n >= sizeof path) break;
            CdSetupImage* image = &out[count + accepted];
            size_t size = explain && k == 1 ? sizeof why : 0;
            int ok = sheet ? cdProbeSheet(path, &image->info, why, size, files, explain ? &kind : NULL)
                           : verify(path, &image->info, why, size);
            if (!ok) continue;
            snprintf(image->path, sizeof image->path, "%s", path);
            accepted++;
        }
#ifndef __ANDROID__
        if (!accepted && listFailure) {
            const char* reason = why;
            if (explain && !sheet) kind = refusal(file, &reason);
            if (sheet && !strncmp(why, "cd: ", 4))
                reason = N_("Check the CUE sheet and put the BIN files it names beside it.");
            noteSkipped(file, kind, kind == CD_REFUSED_OTHER ? reason : NULL);
        }
#endif
        count += accepted;
    }
    SDL_free(l.names);
    return count;
}

static int byDisc(const CdImageInfo* x, const CdImageInfo* y) {
    int r = strcmp(y->region, x->region);
    return r != 0 ? r : x->disc - y->disc;
}

static int byRelease(const void* a, const void* b) {
    const CdSetupImage *x = a, *y = b;
    int r = byDisc(&x->info, &y->info);
    if (r != 0) return r;
    int sheets = hasExtension(y->path, "cue") - hasExtension(x->path, "cue");
    return sheets != 0 ? sheets : strcmp(x->path, y->path);
}

/* How deep the search goes below a folder the player chose (a folder of releases, each with a folder per disc,
 * under a folder of games), and how many folders it opens at most, the chosen one included: a folder such as a home
 * or a whole drive costs a bounded time, not a walk of everything on it. The folders are opened level by level, by
 * name within a level: one large folder (music, documents) cannot use up the limit before the folders beside it are
 * opened, and an image near the chosen folder comes before one further down. The launch's own look near the last
 * image (cdSetupDiscover) stays one level down. */
enum { SEARCH_DEPTH = 3, SEARCH_FOLDERS = 400 };

/* Whether the search has met the folder at `path` before, by another path: a link to it (one to a folder above would
 * bring the same images again on every level, and use up the limits before the others are opened). `seen` holds the
 * folders met so far. Windows has such links too, but tells no folder's number here: there it is always a new one. */
typedef struct {
    unsigned long long device, number;
} FolderId;
static int metBefore(const char* path, FolderId* seen, int* count) {
#ifndef _WIN32
    struct stat info;
    if (stat(path, &info) != 0) return 0;
    FolderId id = {(unsigned long long)info.st_dev, (unsigned long long)info.st_ino};
    for (int i = 0; i < *count; i++)
        if (seen[i].device == id.device && seen[i].number == id.number) return 1;
    if (*count < SEARCH_FOLDERS) seen[(*count)++] = id;
#else
    (void)path, (void)seen, (void)count;
#endif
    return 0;
}

static int imagesUnder(const char* dir, Verify verify, CdSetupImage* out, int max, int depth) {
    char* queue[SEARCH_FOLDERS] = {NULL}; /* the folders in the order they are opened; the first is `dir` itself */
    CdCueFiles files = {0};
    FolderId seen[SEARCH_FOLDERS];
    int count = 0, queued = 1, levelEnd = 1, met = 0;
    metBefore(dir, seen, &met);
    for (int i = 0; i < queued && count < max; i++) {
        if (i == levelEnd) { /* the first folder of the next level: all of that level are queued */
            levelEnd = queued;
            depth--;
        }
        const char* folder = i == 0 ? dir : queue[i];
        count = imagesIn(folder, verify, out, count, max, &files);
        /* (Listing the folders asks the system about every name: not when none would be opened.) */
        if (depth == 0 || count >= max || queued == SEARCH_FOLDERS) continue;
        Listing l = list(folder, wantFolder); /* hidden folders (a leading dot) are left out */
        for (int k = 0; k < l.count && queued < SEARCH_FOLDERS; k++) {
            char sub[4096];
            if (!joinPath(sub, sizeof sub, folder, l.names[k]) || metBefore(sub, seen, &met)) continue;
            queue[queued] = SDL_strdup(sub);
            if (queue[queued] != NULL) queued++; /* (out of memory: the search goes on without this one) */
        }
        SDL_free(l.names);
    }
    cdFreeCueFiles(&files);
    for (int i = 1; i < queued; i++) SDL_free(queue[i]);
    return count;
}

static int findImages(const char* dir, Verify verify, CdSetupImage* out, int max, int depth) {
    if (dir == NULL || !isDirectory(dir)) return 0;
    int count = imagesUnder(dir, verify, out, max, depth);
    qsort(out, (size_t)count, sizeof *out, byRelease); /* US first, then JP; Disc 1 first */
    return count;
}

#ifndef __ANDROID__
static int wantPlaylist(const char* dir, const char* name) {
    (void)dir;
    return cdIsPlaylist(name);
}

static int mergePlaylistPair(const char* dir, CdSetupImage* out, int count, int max) {
    Listing l = list(dir, wantPlaylist);
    for (int i = 0; i < l.count; i++) {
        char path[PLAYLIST_PATH_SIZE];
        CdPlaylist pair;
        if (!joinPath(path, sizeof path, dir, l.names[i]) || !isFile(path, NULL) ||
            !cdResolvePlaylist(path, NULL, &pair)) continue;
        int add[2] = {1, 1};
        for (int j = 0; j < 2; j++)
            for (int k = 0; k < count; k++)
                if (!strcmp(out[k].path, pair.paths[j])) add[j] = 0;
        if (add[0] + add[1] > max - count) break;

        /* Preserve the loose scan's order and first choice within each disc. */
        for (int j = 0; j < 2; j++) {
            if (!add[j]) continue;
            int k = count;
            while (k > 0 && byDisc(&out[k - 1].info, &pair.info[j]) > 0) {
                out[k] = out[k - 1];
                k--;
            }
            snprintf(out[k].path, sizeof out[k].path, "%s", pair.paths[j]);
            out[k].info = pair.info[j];
            count++;
        }
        break;
    }
    SDL_free(l.names);
    return count;
}
#endif

int cdSetupFindImages(const char* dir, CdSetupImage* out, int max) {
    return cdSetupScan(dir, out, max, MIN_REPORT_BYTES);
}

int cdSetupScan(const char* dir, CdSetupImage* out, int max, Sint64 minReportBytes) {
#ifndef __ANDROID__
    skippedCount = skippedMore = 0;
    recording = 1;
    reportFrom = minReportBytes;
    if (launch.path[0]) {
        noteSkipped(launch.path, launch.kind, launch.why);
        launch.path[0] = 0;
    }
#else
    (void)minReportBytes;
#endif
    int count = findImages(dir, cdProbeImage, out, max, SEARCH_DEPTH);
#ifndef __ANDROID__
    recording = 0;
    if (max < 2 || count == max || dir == NULL || !isDirectory(dir)) return count;
    /* The loose scan sorts by release and disc, so a complete pair has an
     * adjacent Disc 1 / Disc 2 boundary within the same release. */
    for (int i = 1; i < count; i++)
        if (out[i - 1].info.disc != out[i].info.disc && !strcmp(out[i - 1].info.region, out[i].info.region))
            return count;
    count = mergePlaylistPair(dir, out, count, max);
#endif
    return count;
}

int cdSetupFindTextImages(const char* dir, CdSetupImage* out, int max) {
    return findImages(dir, cdVerifyTextImage, out, max, SEARCH_DEPTH);
}

int cdSetupPartner(const CdSetupImage* found, int count, int i) {
    const CdSetupImage* f = &found[i];
    int partner = -1;
    size_t best = 0;
    for (int j = 0; j < count; j++) {
        const CdSetupImage* g = &found[j];
        if (g->info.disc == f->info.disc || strcmp(g->info.region, f->info.region) != 0 ||
            (f->info.mod == NULL) != (g->info.mod == NULL) ||
            (f->info.mod != NULL && strcmp(f->info.mod, g->info.mod) != 0))
            continue;
        size_t a = strlen(f->path), b = strlen(g->path), prefix = 0, suffix = 0;
        while (prefix < a && prefix < b && f->path[prefix] == g->path[prefix]) prefix++;
        while (suffix < a - prefix && suffix < b - prefix && f->path[a - 1 - suffix] == g->path[b - 1 - suffix])
            suffix++;
        if (partner < 0 || prefix + suffix > best) {
            partner = j;
            best = prefix + suffix;
        }
    }
    return partner;
}

int cdSetupPick(const CdSetupImage* found, int count, const char* region, int* first, int* other) {
    *first = *other = -1;
    for (int want = 1; want <= 2 && *first < 0; want++)
        for (int i = 0; i < count && *first < 0; i++)
            if (found[i].info.disc == want && (region == NULL || !strcmp(found[i].info.region, region))) *first = i;
    if (*first < 0) return 0;
    *other = cdSetupPartner(found, count, *first);
    for (int i = 0; i < count && *other < 0; i++) /* none of its edition: the release's first */
        if (!strcmp(found[i].info.region, found[*first].info.region) && found[i].info.disc != found[*first].info.disc)
            *other = i;
    return 1;
}

/* `path` cut to its folder (`up` folders more), "" if it has none. */
static void folderOf(const char* path, int up, char* out, size_t size) {
    snprintf(out, size, "%s", path);
    for (int i = 0; i <= up; i++) {
        char* sep = NULL;
        for (char* p = out; *p; p++)
            if (*p == '/' || *p == '\\') sep = p;
        if (sep == NULL) {
            out[0] = 0;
            return;
        }
        *sep = 0;
        if (sep == out) { /* the root */
            snprintf(out, size, "/");
            return;
        }
    }
}

int cdSetupDiscover(const char* region, const char* const* near, int count, char out[4096]) {
    enum { MAX = 16 };
    CdSetupImage* found = calloc(MAX, sizeof *found);
    if (found == NULL) return 0;
    int ok = 0;
    for (int k = 0; k < count + 2 && !ok; k++) {
        char dir[4096];
        for (int up = 0; up < 2 && !ok; up++) {
            if (k < count) {
                if (near[k] == NULL || near[k][0] == 0) break;
                folderOf(near[k], up, dir, sizeof dir);
            } else if (k == count) {
                const char* base = SDL_GetBasePath();
                if (base == NULL || up > 0) break;
                snprintf(dir, sizeof dir, "%s", base);
            } else {
                char* cwd = SDL_GetCurrentDirectory();
                snprintf(dir, sizeof dir, "%s", cwd ? cwd : "");
                SDL_free(cwd);
                if (up > 0) break;
            }
            /* Not a whole drive or the root: only folders near the images. */
            size_t len = strlen(dir);
            if (dir[0] == 0 || (len == 1 && (dir[0] == '/' || dir[0] == '\\')) ||
                (len <= 3 && len >= 2 && dir[1] == ':'))
                continue;
            int n = findImages(dir, cdProbeImage, found, MAX, 1), first, other;
            if (cdSetupPick(found, n, region, &first, &other)) {
                snprintf(out, 4096, "%s", found[first].path);
                ok = 1;
            }
        }
    }
    free(found);
    return ok;
}

/* The usual BIOS file names in the order they are looked for, the build's own region first: for the setup screen's
 * BIOS folder and the kanji font's default search (port/src/system/krom.c). */
static const char* const biosNames[] = {
#ifdef VERSION_JP
    "scph5500.bin", "scph7000.bin", "scph3500.bin", "scph3000.bin", "scph1000.bin",
    "scph5501.bin", "scph7001.bin", "scph1001.bin",
#else
    "scph5501.bin", "scph7001.bin", "scph1001.bin",
    "scph5500.bin", "scph7000.bin", "scph3500.bin", "scph3000.bin", "scph1000.bin",
#endif
    "scph5502.bin", "scph7502.bin", "scph1002.bin", "bios.bin",
};

int cdSetupIsBios(const char* path) {
    Sint64 size = 0;
    return path != NULL && path[0] != 0 && isFile(path, &size) && size == 0x80000;
}

/* The best BIOS seen so far in a folder: its place in biosNames (their count: none yet) and its path. */
typedef struct {
    const char* dir;
    size_t best;
    char path[4096];
} BiosSearch;

/* Matched as the folder is read, not from a Listing: only the best one so far need be kept. */
static SDL_EnumerationResult SDLCALL biosOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    BiosSearch* s = user;
    /* The names case-blind (a folder copied from another system). */
    for (size_t n = 0; n < s->best; n++) {
        if (SDL_strcasecmp(fname, biosNames[n]) != 0) continue;
        char path[4096];
        joinPath(path, sizeof path, s->dir, fname);
        if (cdSetupIsBios(path)) {
            snprintf(s->path, sizeof s->path, "%s", path);
            s->best = n;
        }
        break;
    }
    return SDL_ENUM_CONTINUE;
}

int cdSetupFindBios(const char* dir, char* out, size_t size) {
    if (cdSetupIsBios(dir)) {
        snprintf(out, size, "%s", dir);
        return 1;
    }
    if (dir == NULL || !isDirectory(dir)) return 0;
    const size_t none = sizeof biosNames / sizeof biosNames[0];
    BiosSearch s = {.dir = dir, .best = none};
    if (!SDL_EnumerateDirectory(dir, biosOne, &s) || s.best == none) return 0;
    snprintf(out, size, "%s", s.path);
    return 1;
}

/* ---- the first check ---- */

int cdSetupFirst(SDL_Window* window, const char* path, const char* region, char out[4096]) {
    (void)window;
    CdImageInfo info[2];
    char why[CD_ERROR_SIZE];
#ifndef __ANDROID__
    skippedCount = skippedMore = 0;
    launch.path[0] = 0;
#endif
    if (!cdSetupPath(path, out, 4096)) {
        fprintf(stderr, "disc setup: cannot resolve the image path\n");
        if (!cdSetupInteractive()) return 0;
        out[0] = 0;
    }
    if (out[0] && cdVerifyPair(out, NULL, region, info, why, sizeof why)) {
        fprintf(stderr, "disc setup: %s Disc %d (%s), %d file entries, %d sectors\n", info[0].region, info[0].disc,
                info[0].boot, info[0].entries, info[0].sectors);
        return CD_SETUP_OK;
    }
#ifndef __ANDROID__
    if (out[0] && !cdIsPlaylist(out)) {
        const char* reason = why;
        int kind = info[0].region[0] ? CD_REFUSED_OTHER : refusal(out, &reason);
        report(path, kind, reason);
        recording = 2;
        noteSkipped(out, kind, kind == CD_REFUSED_OTHER ? reason : NULL);
        launch = skipped[0];
    } else
#endif
    fprintf(stderr, "disc setup: %s\n", out[0] ? why : "no image");
#ifndef __ANDROID__
    recording = 0;
#endif
    if (!cdSetupInteractive()) return 0;
#ifndef __ANDROID__
    recording = 2; /* keep the automatic discovery list for a setup that opens without a disc */
    reportFrom = MIN_REPORT_BYTES;
    /* Where it was, then the usual places: the setup screen starts from what
     * is found (the game's look needs an image: it is read from it). */
    const char* near[] = {out, path};
    char found[4096];
    int discovered = cdSetupDiscover(region, near, 2, found);
    recording = 0;
    if (discovered) {
        fprintf(stderr, "disc setup: found %s: the setup screen starts from it\n", found);
        snprintf(out, 4096, "%s", found);
        return CD_SETUP_FOUND;
    }
#endif
    fprintf(stderr, "disc setup: no valid image found: the setup screen without one\n");
    out[0] = 0;
    return CD_SETUP_NONE;
}
#ifndef __ANDROID__
int cdIsPlaylist(const char* path) {
    return hasExtension(path, "m3u") || hasExtension(path, "m3u8");
}

static int playlistPath(const char* playlist, const char* entry, const char* file, char out[PLAYLIST_PATH_SIZE]) {
#ifdef _WIN32
    int rooted = entry[0] == '/' || entry[0] == '\\';
    int drive = entry[0] && entry[1] == ':';
    int absolute = (rooted && (entry[1] == '/' || entry[1] == '\\')) ||
                   (drive && (entry[2] == '/' || entry[2] == '\\'));
    /* Partially qualified paths depend on the process's current drive or directory. */
    if (rooted || drive) return absolute && SDL_strlcpy(out, entry, PLAYLIST_PATH_SIZE) < PLAYLIST_PATH_SIZE;
#endif
    /* Resolve the file without its disc selector, reserving room to put it back unchanged. */
    const char* suffix = entry + strlen(file);
    if (!cdResolveImagePath(playlist, file, out, PLAYLIST_PATH_SIZE - strlen(suffix))) return 0;
    return SDL_strlcat(out, suffix, PLAYLIST_PATH_SIZE) < PLAYLIST_PATH_SIZE;
}

static const char* readPlaylist(FILE* file, const char* playlist, char paths[2][PLAYLIST_PATH_SIZE],
                                size_t* lineNumber) {
    int count = 0;
    int utf8 = hasExtension(playlist, "m3u8");
    for (;;) {
        char line[PLAYLIST_PATH_SIZE + 4]; /* room for BOM, CR and the terminator */
        size_t len = 0;
        int c;
        ++*lineNumber;
        while ((c = fgetc(file)) != EOF && c != '\n') {
            if (c == 0) return "malformed playlist (embedded NUL)";
            if (len == sizeof line - 1) return "playlist line is too long";
            line[len++] = (char)c;
        }
        if (ferror(file)) return "cannot read playlist";
        if (c == EOF && len == 0) break;
        if (c == '\n' && len && line[len - 1] == '\r') len--;
        line[len] = '\0';
        char* entry = line;
        if (*lineNumber == 1 && len >= 3 && memcmp(line, "\xef\xbb\xbf", 3) == 0) {
            entry += 3;
            utf8 = 1;
        }
        if (strlen(entry) >= PLAYLIST_PATH_SIZE) return "playlist line is too long";
        if (strchr(entry, '\r')) return "malformed playlist (unexpected carriage return)";
        if (utf8) {
            const char* p = entry;
            while (*p) {
                const char* start = p;
                if (SDL_StepUTF8(&p, NULL) == SDL_INVALID_UNICODE_CODEPOINT && p == start + 1)
                    return "malformed playlist (invalid UTF-8)";
            }
        }
        while (*entry == ' ' || *entry == '\t') entry++;
        if (!*entry || *entry == '#') continue;
        char* end = line + len;
        while (end[-1] == ' ' || end[-1] == '\t') *--end = '\0';
        if (count == 2) return "playlist has extra entries (expected exactly two)";
        char file[PLAYLIST_PATH_SIZE];
        cdImagePathDisc(entry, file, sizeof file); /* "<file>#2": a .pbp's second disc */
        if (!hasExtension(entry, "cue") && !hasExtension(entry, "bin") && !isContainerName(file))
            return "unsupported playlist entry (expected .cue, raw .bin, .chd or .pbp)";
        if (!playlistPath(playlist, entry, file, paths[count]))
            return "cannot resolve playlist entry (ambiguous or overlong path)";
        count++;
    }
    return count == 2 ? NULL : "playlist is missing entries (expected exactly two)";
}

static int verifyPlaylistPaths(const char* playlist, char paths[2][PLAYLIST_PATH_SIZE]) {
    if (strlen(playlist) >= PLAYLIST_PATH_SIZE) {
        fprintf(stderr, "disc verification: playlist path is too long\n");
        return 0;
    }
    if (!isFile(playlist, NULL)) {
        fprintf(stderr, "disc verification: cannot open playlist %s as a file\n", playlist);
        return 0;
    }
    FILE* file = fopen(playlist, "rb");
    if (!file) {
        fprintf(stderr, "disc verification: cannot open playlist %s: %s\n", playlist, strerror(errno));
        return 0;
    }
    size_t line = 0;
    const char* problem = readPlaylist(file, playlist, paths, &line);
    if (fclose(file) != 0 && !problem) problem = "cannot close playlist";
    if (problem) fprintf(stderr, "disc verification: %s:%zu: %s\n", playlist, line, problem);
    return problem == NULL;
}

int cdResolvePlaylist(const char* path, const char* region, CdPlaylist* pair) {
    if (!verifyPlaylistPaths(path, pair->paths)) return 0;
    char why[1024];
    if (!cdVerifyPair(pair->paths[0], pair->paths[1], region, pair->info, why, sizeof why)) {
        fprintf(stderr, "disc verification: %s\n", why);
        return 0;
    }
    return 1;
}
#endif

int cdVerifyCommand(int argc, char** argv, const char* region) {
    if (argc < 1 || argc > 2) {
        fprintf(stderr, "Usage: xenogears --verify-discs FIRST.cue [OTHER.cue]\n");
#ifndef __ANDROID__
        fprintf(stderr, "       xenogears --verify-discs PLAYLIST.m3u[8]\n");
#endif
        return 2;
    }
    CdImageInfo info[2];
    const CdImageInfo* images = info;
#ifndef __ANDROID__
    CdPlaylist playlist;
    char* pair[] = {playlist.paths[0], playlist.paths[1]};
    if (cdIsPlaylist(argv[0]) || (argc == 2 && cdIsPlaylist(argv[1]))) {
        if (argc != 1) {
            fprintf(stderr, "disc verification: give a playlist by itself, without a second image argument\n");
            return 2;
        }
        if (!cdResolvePlaylist(argv[0], region, &playlist)) return 1;
        argv = pair;
        argc = 2;
        images = playlist.info;
    } else
#endif
    {
        char why[CD_ERROR_SIZE], line[CD_ERROR_SIZE];
        const char* other = argc == 2 ? argv[1] : NULL;
        if (!cdVerifyPair(argv[0], other, region, info, why, sizeof why)) {
            cdSetupRefusalText(argv[0], other, info, why, NULL, line, sizeof line);
            fprintf(stderr, "disc verification: %s\n", line);
            return 1;
        }
    }
    for (int i = 0; i < argc; i++)
        printf("%s: %s Disc %d, %s, %d sectors, %d file entries; identity and file-table checks passed%s%s%s\n",
               argv[i], images[i].region, images[i].disc, images[i].boot, images[i].sectors, images[i].entries,
               images[i].mod ? "; " : "", images[i].mod ? images[i].mod : "",
               images[i].mod ? " (a modified disc: its data plays on the port's code)" : "");
    return 0;
}
