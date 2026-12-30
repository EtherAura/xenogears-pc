/* The one-click update (update_install.h, xg-4oq.14.4): steps 1-3 on a thread
 * of their own, step 4 and the restart on the game's, step 5 at the next start.
 * update/files.txt (in the pref folder) is the record of steps 3-5:
 *
 *   root=<the copy's folder>
 *   state=unpacking | unpacked | swapping | swapped
 *   file=<a path inside it>          (one line per file of the archive)
 *
 * so whatever a crash interrupts is finished or undone at the next start:
 * unpacking/unpacked, the .new files deleted (nothing had changed); swapping,
 * the swap finished, and a file there only as its .old put back; swapped, the
 * .old files deleted. A swap that fails is undone at once and goes back to
 * unpacked; when a file cannot be put back, it stays at swapping. Only by a
 * copy whose own folder root= names: the list is in the pref folder, which any
 * copy (and any program of the player's) can write, and never moves files
 * elsewhere. */

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "update_install.h"
#include "update_archive.h"
#include "monocypher-ed25519.h"
#include "system/engine.h"
#include "system/release.h"
#ifdef __ANDROID__
#include "system/android.h"
#endif
#include "system/cores.h"
#include "system/env.h"
#include "system/l10n.h" /* N_: the notices (presentNoticeInTurn) */
#include "system/settings.h"

/* system/quit.c, gpu/present.c (weak: the tests have no game to quit, no picture). */
void quitNow(void) __attribute__((weak));
void quitAndStart(const char* exe) __attribute__((weak));
unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...)
    __attribute__((weak, format(printf, 3, 4)));

#define LIST_NAME "files.txt"
#define RELEASE_FILE_MAX 4096 /* a release file is two lines (release.c's own limit) */
#define RELEASE_TMP ".update-tmp"
#define REL_MAX 400

static void say(char* why, size_t size, const char* fmt, ...) {
    if (why == NULL || size == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(why, size, fmt, ap);
    va_end(ap);
}

static int exists(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info);
}

/* Lock update/ itself. removeDownloads empties it but never unlinks it, so all copies lock the same inode.
 * The install thread owns the descriptor until it fails or is joined at READY. Shutdown never closes it
 * under a detached thread. Startup tidy runs before any install thread. */
#ifndef _WIN32
static int downloadsFd = -1;
#endif

static void unlockDownloads(void) {
#ifndef _WIN32
    if (downloadsFd >= 0) close(downloadsFd);
    downloadsFd = -1;
#endif
}

/* NULL on success. Swap and a tidy by the owner itself (a restart in the tests) use the open descriptor.
 * A second open would conflict with our own flock. */
static const char* lockDownloads(const char* downloads) {
#ifndef _WIN32
    if (downloadsFd >= 0) {
        struct stat held, dir;
        if (fstat(downloadsFd, &held) == 0 && stat(downloads, &dir) == 0 &&
            held.st_dev == dir.st_dev && held.st_ino == dir.st_ino) return NULL;
        unlockDownloads(); /* the tests can replace the whole folder between installs */
    }
    int fd = open(downloads, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0) {
        downloadsFd = fd;
        return NULL;
    }
    int error = errno;
    if (fd >= 0) close(fd);
    if (error == EWOULDBLOCK || error == EAGAIN) return "another copy of the game is updating. Please try again later";
    fprintf(stderr, "update: cannot lock %s: %s\n", downloads, strerror(error));
    /* Keep the old behaviour where flock is unsupported (including filesystems requiring a writable
     * descriptor for an exclusive lock). Other errors might hide a live owner. */
    if (fd < 0 || (error != EOPNOTSUPP && error != ENOTSUP && error != ENOSYS && error != EBADF))
        return "cannot lock the update folder. Please try again later";
#else
    (void)downloads;
#endif
    return NULL;
}

/* ---- update/files.txt -------------------------------------------------------------------------- */

typedef struct {
    char root[1024];
    char state[16];
    int count, cap;
    char (*rel)[REL_MAX];
} FileList;

static void listFree(FileList* l) {
    free(l->rel);
    memset(l, 0, sizeof *l);
}

static int listAdd(FileList* l, const char* rel) {
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 32;
        char (*grown)[REL_MAX] = realloc(l->rel, (size_t)cap * sizeof *grown);
        if (grown == NULL) return 0;
        l->rel = grown;
        l->cap = cap;
    }
    snprintf(l->rel[l->count++], REL_MAX, "%s", rel);
    return 1;
}

static void listPath(const char* downloads, char* out, size_t size) {
    snprintf(out, size, "%s%s", downloads, LIST_NAME);
}

/* Written whole to files.txt.tmp, then renamed over files.txt. */
static int listWrite(const char* downloads, const FileList* l) {
    char path[1100], tmp[1110];
    listPath(downloads, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    SDL_IOStream* io = SDL_IOFromFile(tmp, "wb");
    if (io == NULL) return 0;
    int ok = SDL_IOprintf(io, "# what an update installs (port/src/update/update_install.c)\nroot=%s\nstate=%s\n",
                          l->root, l->state) > 0;
    for (int i = 0; ok && i < l->count; i++) ok = SDL_IOprintf(io, "file=%s\n", l->rel[i]) > 0;
    ok = SDL_CloseIO(io) && ok;
    if (ok && SDL_RenamePath(tmp, path)) return 1;
#ifndef _WIN32
    SDL_RemovePath(tmp);
#endif
    return 0;
}

/* 1 when downloads holds a list for the copy in root; -1 when its root= is another folder (another copy's,
 * or written by something else: never acted on); 0 when there is none, or it is damaged. */
static int listRead(const char* downloads, const char* root, FileList* l) {
    char path[1100];
    listPath(downloads, path, sizeof path);
    memset(l, 0, sizeof *l);
    size_t n = 0;
    char* text = (char*)SDL_LoadFile(path, &n);
    if (text == NULL) return 0;
    for (char *line = text, *next; line != NULL; line = next) {
        next = strchr(line, '\n');
        if (next != NULL) *next++ = '\0';
        if (strncmp(line, "root=", 5) == 0) snprintf(l->root, sizeof l->root, "%s", line + 5);
        else if (strncmp(line, "state=", 6) == 0) snprintf(l->state, sizeof l->state, "%s", line + 6);
        else if (strncmp(line, "file=", 5) == 0 && line[5] != '\0' && strstr(line, "..") == NULL) listAdd(l, line + 5);
    }
    SDL_free(text);
    if (l->root[0] == '\0' || l->state[0] == '\0') return 0;
#ifdef _WIN32
    int same = root != NULL && root[0] != '\0' && SDL_strcasecmp(l->root, root) == 0; /* NTFS: one name in any case */
#else
    int same = root != NULL && root[0] != '\0' && strcmp(l->root, root) == 0;
#endif
    return same ? 1 : -1;
}

static void listRemove(const char* downloads) {
    char path[1100];
    listPath(downloads, path, sizeof path);
    SDL_RemovePath(path);
}

static void join(char* out, size_t size, const char* root, const char* rel, const char* suffix) {
    snprintf(out, size, "%s%s%s", root, rel, suffix);
}

static const char* releaseRel(ReleaseKind kind) {
    if (kind == RELEASE_TARBALL) return "share/xenogears-pc/release.txt";
    if (kind == RELEASE_ZIP) return "release.txt";
    return "";
}

/* ---- the place --------------------------------------------------------------------------------- */

/* A file made and removed in folder: it can be written. */
static int writable(const char* folder, char* why, size_t whySize) {
    char probe[1200];
    snprintf(probe, sizeof probe, "%s.xenogears-update-probe", folder);
    SDL_IOStream* io = SDL_IOFromFile(probe, "wb");
    if (io == NULL) {
        say(why, whySize, "the game's folder cannot be written (%s): %s", folder, SDL_GetError());
        return 0;
    }
    SDL_CloseIO(io);
    SDL_RemovePath(probe);
    return 1;
}

/* The folder of this process's copy, for a release of kind: what its archive's top folder holds (a tarball's
 * bin/.., else the executable's own), ending in a separator; 0 when it is not known. */
static int copyRoot(ReleaseKind kind, char* root, size_t size) {
    const char* base = kind == RELEASE_ANDROID ? "./" : SDL_GetBasePath(); /* Android: no folder of ours to write */
    if (base == NULL || base[0] == '\0') return 0;
    if (kind == RELEASE_TARBALL) {
        snprintf(root, size, "%s..%c", base, base[strlen(base) - 1]); /* bin/.. */
    } else {
        snprintf(root, size, "%s", base);
    }
    return 1;
}

int updateInstallPlace(UpdateInstallPlace* p, char* why, size_t whySize) {
    memset(p, 0, sizeof *p);
    p->kind = releaseKind();
    if (p->kind == RELEASE_DEV) {
        say(why, whySize, "a development build never updates itself");
        return 0;
    }
    if (!releaseUpdatesItself(p->kind)) {
        say(why, whySize, "a package manager updates this copy");
        return 0;
    }
    if (updateByLauncher()) {
        say(why, whySize, "the launcher that started the game updates this copy");
        return 0;
    }
#ifndef __ANDROID__
    if (p->kind == RELEASE_ANDROID) {
        say(why, whySize, "an Android release's file outside Android");
        return 0;
    }
#else
    if (p->kind != RELEASE_ANDROID) {
        say(why, whySize, "a desktop release's file on Android");
        return 0;
    }
#endif
    if (!copyRoot(p->kind, p->root, sizeof p->root)) {
        say(why, whySize, "the game's folder is not known");
        return 0;
    }
#ifdef _WIN32
    const char* ext = ".exe";
#else
    const char* ext = "";
#endif
#ifdef XG_ENGINE_BOTH
    const char* name = "xenogears"; /* one executable with both engines (port/CMakeLists.txt XG_ENGINE=both) */
#else
    const char* name = engineThis() == ENGINE_ENHANCED ? "xenogears-enhanced" : "xenogears";
#endif
    if (p->kind == RELEASE_TARBALL) {
        snprintf(p->exe, sizeof p->exe, "bin/%s%s", name, ext);
    } else {
        snprintf(p->exe, sizeof p->exe, "%s%s", name, ext);
    }
    char* pref = userFolder();
    if (pref == NULL) {
        say(why, whySize, "no folder for the download: %s", SDL_GetError());
        return 0;
    }
    snprintf(p->downloads, sizeof p->downloads, "%supdate%c", pref, pref[strlen(pref) - 1]);
    SDL_free(pref);
    snprintf(p->version, sizeof p->version, "%s", releaseVersion());
    snprintf(p->own, sizeof p->own, "%s", releasePlatform());
    snprintf(p->platform, sizeof p->platform, "%s", p->own[0] ? p->own : updatePlatform());
    snprintf(p->base, sizeof p->base, "%s", updateBaseUrl());
    snprintf(p->fallback, sizeof p->fallback, "%s", updateFallbackUrl() != NULL ? updateFallbackUrl() : "");
    p->seen = updateSeenDate();
    p->fetch = updatePlatformFetch(NULL);
    p->download = updatePlatformDownload();
    if (p->fetch == NULL || p->download == NULL) {
        say(why, whySize, "no way to download on this system");
        return 0;
    }
    /* The setup writes Program Files, with Windows's permission; Android installs the APK itself. */
    if (p->kind == RELEASE_SETUP || p->kind == RELEASE_ANDROID) return 1;
    if (!writable(p->root, why, whySize)) return 0;
    if (p->kind == RELEASE_TARBALL) {
        char bin[1100];
        snprintf(bin, sizeof bin, "%sbin/", p->root);
        if (!writable(bin, why, whySize)) return 0;
    }
    return 1;
}

/* ---- a file held from its hash to its use ------------------------------------------------------- */

/* The setup or the APK, used maybe minutes after the download was checked: held open from its hash until it
 * is used. Windows opens the setup by its path (ShellExecuteExW), so there it is held without write or delete
 * sharing, and nothing can change, replace or rename it meanwhile (nor rename the folders above it, which
 * Windows refuses while a file in them is open). Android is handed the held file itself (a duplicate of its
 * descriptor: XgActivity.updateInstall), never its path; POSIX has no such lock, so there the held file's
 * identity is kept. Checked again just before its use (updateInstallCheckHeld): the path still names the
 * held file, and its bytes, read through it, still hash to the manifest's SHA-512. */
typedef struct {
    int open;
#ifdef _WIN32
    HANDLE h;
#else
    int fd;
#endif
    uint8_t sha512[64]; /* the manifest's */
} Held;

#define HASH_PIECE (1 << 16)

#ifdef _WIN32
static int widePath(const char* path, wchar_t* out, int size) {
    return MultiByteToWideChar(CP_UTF8, 0, path, -1, out, size) != 0;
}
#endif

static int heldOpen(Held* f, const char* path, char* why, size_t whySize) {
    memset(f, 0, sizeof *f);
#ifdef _WIN32
    wchar_t w[1400];
    if (!widePath(path, w, 1400)) {
        say(why, whySize, "the download's path is too long");
        return 0;
    }
    f->h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f->h == INVALID_HANDLE_VALUE) {
        say(why, whySize, "cannot hold %s (another program has it open?): error %lu", path,
            (unsigned long)GetLastError());
        return 0;
    }
#else
    f->fd = open(path, O_RDONLY | O_CLOEXEC);
    if (f->fd < 0) {
        say(why, whySize, "cannot open %s: %s", path, strerror(errno));
        return 0;
    }
#endif
    f->open = 1;
    return 1;
}

static void heldClose(Held* f) {
    if (f->open) {
#ifdef _WIN32
        CloseHandle(f->h);
#else
        close(f->fd);
#endif
    }
    memset(f, 0, sizeof *f);
}

/* Its SHA-512, read from its start through the held file. */
static int heldHash(Held* f, uint8_t out[64]) {
    uint8_t* buf = malloc(HASH_PIECE);
    if (!f->open || buf == NULL) {
        free(buf);
        return 0;
    }
    crypto_sha512_ctx ctx;
    crypto_sha512_init(&ctx);
    int ok = 1;
#ifdef _WIN32
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    ok = SetFilePointerEx(f->h, zero, NULL, FILE_BEGIN) != 0;
    for (DWORD n = 0; ok;) {
        ok = ReadFile(f->h, buf, HASH_PIECE, &n, NULL) != 0;
        if (!ok || n == 0) break;
        crypto_sha512_update(&ctx, buf, n);
    }
#else
    ok = lseek(f->fd, 0, SEEK_SET) == 0;
    while (ok) {
        ssize_t n = read(f->fd, buf, HASH_PIECE);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = n == 0;
            break;
        }
        crypto_sha512_update(&ctx, buf, (size_t)n);
    }
#endif
    crypto_sha512_final(&ctx, out);
    free(buf);
    return ok;
}

/* 1 when path names the held file still (the same file, not one put in its place). */
static int heldIsAt(const Held* f, const char* path) {
    if (!f->open) return 0;
#ifdef _WIN32
    wchar_t w[1400];
    if (!widePath(path, w, 1400)) return 0;
    HANDLE now = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (now == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION a, b;
    int same = GetFileInformationByHandle(f->h, &a) && GetFileInformationByHandle(now, &b) &&
               a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh &&
               a.nFileIndexLow == b.nFileIndexLow;
    CloseHandle(now);
    return same;
#else
    struct stat a, b;
    return fstat(f->fd, &a) == 0 && stat(path, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
           S_ISREG(b.st_mode);
#endif
}

/* ---- steps 1-3 --------------------------------------------------------------------------------- */

static struct {
    SDL_Thread* thread;
    SDL_AtomicInt stage, done, total, cancel;
    int wanted; /* updateInstallStart: finished and restarted at the vblank once READY */
    UpdateInstallStatus st; /* the install thread's until joined, even when the stage already says READY or FAILED */
    long long manifestDate; /* signed date for the last check, even when a test build must not save it */
    UpdateInstallPlace place;
    char setup[1300];       /* setup, android: the downloaded setup.exe or APK, run or installed as it is */
    char archive[1300];     /* tarball, zip: the downloaded archive, removed by stopReady */
    Held held;              /* setup, android: that file, held open from its hash to its use */
    int watch, ticks;       /* android: Android's answer looked at (XgActivity.updateInstallState) */
    SDL_Thread* asker;      /* setup: the setup's start, which waits for Windows' admin prompt */
    SDL_AtomicInt asking;   /* setup: 1 while Windows asks, then 2 started or 3 not (askWhy says) */
    char askWhy[256];
} I;

static void stage(UpdateInstallStatus* st, UpdateInstallStage s) {
    st->stage = s;
    SDL_SetAtomicInt(&I.stage, (int)s);
}

static int fail(UpdateInstallStatus* st, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(st->why, sizeof st->why, fmt, ap);
    va_end(ap);
#ifndef _WIN32
    if (I.archive[0]) SDL_RemovePath(I.archive); /* failed while unpacking */
    unlockDownloads();
#endif
    stage(st, INSTALL_FAILED);
    fprintf(stderr, "update: install: %s\n", st->why);
    return 0;
}

static int cancelled(void) {
    return SDL_GetAtomicInt(&I.cancel) != 0;
}

static int onProgress(void* user, uint64_t done, uint64_t total) {
    UpdateInstallStatus* st = (UpdateInstallStatus*)user;
    st->done = done;
    st->total = total;
    SDL_SetAtomicInt(&I.done, (int)done);
    SDL_SetAtomicInt(&I.total, (int)total);
    return !cancelled();
}

/* The held file's last check (update_install.h): before ShellExecuteExW, and before Android is handed it. */
int updateInstallCheckHeld(char* why, size_t whySize) {
    uint8_t sum[64];
    if (!I.held.open) {
        say(why, whySize, "no checked download is held");
        return 0;
    }
    if (!heldIsAt(&I.held, I.setup)) {
        say(why, whySize, "%s is no longer the file that was checked", I.setup);
        return 0;
    }
    if (!heldHash(&I.held, sum) || memcmp(sum, I.held.sha512, 64) != 0) {
        say(why, whySize, "%s changed since it was checked (SHA-512)", I.setup);
        return 0;
    }
    return 1;
}

typedef struct {
    const UpdateInstallPlace* place;
    FileList* list;
    const char* version;
    const char* releaseRel;
    int release, exe;
} Unpack;

static void removeNew(const FileList* l) {
    char path[1500];
    for (int i = 0; i < l->count; i++) {
        join(path, sizeof path, l->root, l->rel[i], ".new");
        SDL_RemovePath(path);
    }
}

static int writeNew(const char* path, const UpdateArchiveFile* f, char* why, size_t whySize) {
    char folder[1500];
    snprintf(folder, sizeof folder, "%s", path);
    char* slash = strrchr(folder, '/');
#ifdef _WIN32
    char* back = strrchr(folder, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
#endif
    if (slash != NULL) {
        *slash = '\0';
        if (!exists(folder) && !SDL_CreateDirectory(folder)) {
            say(why, whySize, "cannot make %s: %s", folder, SDL_GetError());
            return 0;
        }
    }
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io == NULL) {
        say(why, whySize, "cannot write %s: %s", path, SDL_GetError());
        return 0;
    }
    int ok = SDL_WriteIO(io, f->data, f->size) == f->size && SDL_FlushIO(io);
    ok = SDL_CloseIO(io) && ok;
    if (!ok) {
        say(why, whySize, "cannot write %s: %s", path, SDL_GetError());
        SDL_RemovePath(path);
        return 0;
    }
#ifndef _WIN32
    chmod(path, f->executable ? 0755 : 0644);
#endif
    return 1;
}

static int unpackVisit(void* user, const UpdateArchiveFile* f, char* why, size_t whySize) {
    Unpack* u = (Unpack*)user;
    if (cancelled()) {
        say(why, whySize, "cancelled");
        return 0;
    }
    if (strcmp(f->path, u->releaseRel) == 0) {
        char text[RELEASE_FILE_MAX], version[16], own[sizeof u->place->own];
        ReleaseKind kind = RELEASE_DEV;
        if (f->size >= sizeof text) {
            say(why, whySize, "its %s is not a release file", f->path);
            return 0;
        }
        memcpy(text, f->data, f->size);
        text[f->size] = '\0';
        if (!releaseParse(text, version, sizeof version, &kind) || strcmp(version, u->version) != 0 ||
            kind != u->place->kind) {
            say(why, whySize, "its %s names %s (%s), not %s (%s)", f->path, version[0] ? version : "no release",
                releaseKindName(kind), u->version, releaseKindName(u->place->kind));
            return 0;
        }
        releaseParsePlatform(text, own, sizeof own);
        if (strcmp(own, u->place->own) != 0) { /* the other Linux archive: it may not start here */
            say(why, whySize, "its %s is for %s, not %s", f->path, own[0] ? own : "any system",
                u->place->own[0] ? u->place->own : "any system");
            return 0;
        }
        u->release = 1;
    }
    if (strcmp(f->path, u->place->exe) == 0) u->exe = 1;
    char path[1500];
    join(path, sizeof path, u->place->root, f->path, ".new");
    if (!listAdd(u->list, f->path) || !listWrite(u->place->downloads, u->list)) {
        say(why, whySize, "cannot keep the list of files (%s%s)", u->place->downloads, LIST_NAME);
        return 0;
    }
    return writeNew(path, f, why, whySize);
}

int updateInstallPrepare(const UpdateInstallPlace* p, UpdateInstallStatus* st) {
    memset(st, 0, sizeof *st);
    heldClose(&I.held); /* an earlier download's, given up */
    /* 1: the manifest, and this copy's asset in it */
    stage(st, INSTALL_CHECKING);
#ifndef _WIN32
    I.archive[0] = '\0';
    if (!exists(p->downloads) && !SDL_CreateDirectory(p->downloads)) {
        return fail(st, "cannot make %s: %s", p->downloads, SDL_GetError());
    }
    const char* busy = lockDownloads(p->downloads);
    if (busy != NULL) return fail(st, "%s", busy);
#endif
    /* Even after a swap, the other copy needs its list to clean up its .old files. */
    if (p->kind == RELEASE_TARBALL || p->kind == RELEASE_ZIP) {
        FileList l;
        if (listRead(p->downloads, p->root, &l) < 0) {
            fail(st, "another copy of the game has an unfinished update. Start that copy once to finish it, "
                     "then try again. Its folder is %s", l.root);
            listFree(&l);
            return 0;
        }
        listFree(&l);
    }
    UpdateStatus check;
    memset(&check, 0, sizeof check);
    static UpdateManifest m; /* the one install thread's */
    UpdateOutcome o = updateCheckFrom(p->fetch, p->base, p->fallback[0] ? p->fallback : NULL, p->keys, p->keyCount,
                                      p->version, NULL, p->seen, &check, &m);
    if (o != UPDATE_NEWER) {
        return fail(st, "%s", o == UPDATE_LATEST        ? "this copy is the latest release"
                              : o == UPDATE_NOT_OFFERED ? "the latest release offers no updates yet"
                                                        : check.why);
    }
    snprintf(st->version, sizeof st->version, "%s", m.version);
    I.manifestDate = m.date;
    st->date = check.date; /* what may be saved (a test build's fixture key alone: 0) */
    const UpdateAsset* a = updateManifestAsset(&m, p->kind, p->platform);
    if (a == NULL) return fail(st, "release %s has no %s for %s", m.version, releaseKindName(p->kind), p->platform);
    if (a->size == 0 || a->size > UPDATE_ARCHIVE_MAX) return fail(st, "release %s's %s is too large", m.version, a->name);
    if (cancelled()) return fail(st, "cancelled");

    /* 2: the asset, its size and SHA-512 the manifest's */
    stage(st, INSTALL_DOWNLOADING);
    st->total = a->size;
    SDL_SetAtomicInt(&I.total, (int)a->size);
    char path[1300], part[1310], url[700], why[256] = "";
#ifdef _WIN32
    if (!exists(p->downloads) && !SDL_CreateDirectory(p->downloads)) {
        return fail(st, "cannot make %s: %s", p->downloads, SDL_GetError());
    }
#endif
    snprintf(path, sizeof path, "%s%s", p->downloads, a->name);
    snprintf(part, sizeof part, "%s.part", path);
    snprintf(url, sizeof url, "%s%s", m.download, a->name);
    fprintf(stderr, "update: install: downloading %s (%llu bytes)\n", url, (unsigned long long)a->size);
    if (!p->download(url, part, a->size, onProgress, st, why, sizeof why)) {
        SDL_RemovePath(part);
        return fail(st, "%s", why);
    }
    stage(st, INSTALL_VERIFYING);
    uint8_t sum[64];
    SDL_RemovePath(path);
    if (p->kind == RELEASE_SETUP || p->kind == RELEASE_ANDROID) {
        /* Run by its path (setup) or installed through the held file (APK) later: held open from here, and
         * hashed through what is held. */
        if (!SDL_RenamePath(part, path)) {
            SDL_RemovePath(part);
            return fail(st, "cannot rename %s: %s", part, SDL_GetError());
        }
        if (!heldOpen(&I.held, path, why, sizeof why)) {
            SDL_RemovePath(path);
            return fail(st, "%s", why);
        }
        if (!heldHash(&I.held, sum) || memcmp(sum, a->sha512, 64) != 0) {
            heldClose(&I.held);
            SDL_RemovePath(path);
            return fail(st, "the download is not the file the signed manifest names (SHA-512)");
        }
        memcpy(I.held.sha512, a->sha512, 64);
        snprintf(I.setup, sizeof I.setup, "%s", path);
        if (p->hashed != NULL) p->hashed(path);
        if (cancelled()) { /* pressed while it was checked */
            heldClose(&I.held); /* first: Windows removes no file held without delete sharing */
            SDL_RemovePath(path);
            return fail(st, "cancelled");
        }
        stage(st, INSTALL_READY);
        return 1;
    }
    /* A tarball or zip: read once, and the bytes hashed are the bytes unpacked (never the file read again). */
    size_t n = 0;
    uint8_t* bytes = (uint8_t*)SDL_LoadFile(part, &n);
    if (bytes != NULL) crypto_sha512(sum, bytes, n);
    if (bytes == NULL || n != a->size || memcmp(sum, a->sha512, 64) != 0) {
        SDL_free(bytes);
        SDL_RemovePath(part);
        return fail(st, "the download is not the file the signed manifest names (SHA-512)");
    }
    if (!SDL_RenamePath(part, path)) { /* kept until the tidy, as the record of what was installed */
        SDL_free(bytes);
        SDL_RemovePath(part);
        return fail(st, "cannot rename %s: %s", part, SDL_GetError());
    }
    snprintf(I.archive, sizeof I.archive, "%s", path);
    if (p->hashed != NULL) p->hashed(path);

    /* 3: unpacked beside the installed files */
    stage(st, INSTALL_UNPACKING);
    FileList list;
    memset(&list, 0, sizeof list);
    snprintf(list.root, sizeof list.root, "%s", p->root);
    snprintf(list.state, sizeof list.state, "unpacking");
    if (!listWrite(p->downloads, &list)) {
        SDL_free(bytes);
        return fail(st, "cannot keep the list of files (%s%s): %s", p->downloads, LIST_NAME, SDL_GetError());
    }
    Unpack u = {p, &list, m.version, releaseRel(p->kind), 0, 0};
    char top[256];
    why[0] = '\0';
    int ok = updateArchiveRead(bytes, n, unpackVisit, &u, top, sizeof top, why, sizeof why);
    SDL_free(bytes);
    if (ok && (!u.release || !u.exe)) {
        say(why, sizeof why, "the archive has no %s", !u.release ? u.releaseRel : p->exe);
        ok = 0;
    }
    if (ok) {
        snprintf(list.state, sizeof list.state, "unpacked");
        ok = listWrite(p->downloads, &list);
        if (!ok) say(why, sizeof why, "cannot keep the list of files: %s", SDL_GetError());
    }
    if (!ok) {
        removeNew(&list);
        listRemove(p->downloads);
        listFree(&list);
        return fail(st, "%s", why);
    }
    fprintf(stderr, "update: install: %d files of %s ready beside %s\n", list.count, m.version, p->root);
    listFree(&list);
    stage(st, INSTALL_READY);
    return 1;
}

static int SDLCALL installThread(void* unused) {
    (void)unused;
    UpdateInstallStatus st;
    updateInstallPrepare(&I.place, &st);
    I.st = st; /* prepare may already have shown READY or FAILED */
    SDL_SetAtomicInt(&I.stage, (int)st.stage);
    return 0;
}

int updateInstallStart(const UpdateInstallPlace* place) {
    if (SDL_GetAtomicInt(&I.asking) != 0) return 0; /* Windows still asks about the last one's setup */
    if (I.thread != NULL) {
        int s = SDL_GetAtomicInt(&I.stage);
        if (s != INSTALL_READY && s != INSTALL_FAILED) return 0;
        SDL_WaitThread(I.thread, NULL);
        I.thread = NULL;
    }
    I.place = *place;
    I.wanted = 1;
    memset(&I.st, 0, sizeof I.st);
    SDL_SetAtomicInt(&I.cancel, 0);
    SDL_SetAtomicInt(&I.done, 0);
    SDL_SetAtomicInt(&I.total, 0);
    SDL_SetAtomicInt(&I.stage, INSTALL_CHECKING);
    I.thread = hostThreadCreate(installThread, "xg-update-install", NULL);
    if (I.thread == NULL) {
        snprintf(I.st.why, sizeof I.st.why, "no thread for the install: %s", SDL_GetError());
        SDL_SetAtomicInt(&I.stage, INSTALL_FAILED);
        return 0;
    }
    return 1;
}

void updateInstallCancel(void) {
    SDL_SetAtomicInt(&I.cancel, 1);
}

UpdateInstallStatus updateInstallStatus(void) {
    UpdateInstallStatus s;
    memset(&s, 0, sizeof s);
    s.stage = (UpdateInstallStage)SDL_GetAtomicInt(&I.stage);
    s.done = (uint64_t)(unsigned)SDL_GetAtomicInt(&I.done);
    s.total = (uint64_t)(unsigned)SDL_GetAtomicInt(&I.total);
    if (s.stage == INSTALL_READY || s.stage == INSTALL_FAILED) {
        if (I.thread != NULL) { /* finished: its status is complete */
            SDL_WaitThread(I.thread, NULL);
            I.thread = NULL;
        }
        snprintf(s.version, sizeof s.version, "%s", I.st.version);
        snprintf(s.why, sizeof s.why, "%s", I.st.why);
    }
    return s;
}

void updateInstallShutdown(void) {
    (void)updateInstallStatus(); /* one that has finished: its thread waited for, a READY install left as it is */
    if (I.thread == NULL) return;
    updateInstallCancel(); /* its own failure path removes the .new files and the list */
    if (updateFetchAbort()) {
        SDL_WaitThread(I.thread, NULL);
    } else {
        SDL_DetachThread(I.thread);
    }
    I.thread = NULL;
}

/* ---- step 4 ------------------------------------------------------------------------------------ */

/* A rename of the swap, its undo or its completion at the next start. */
static int moveFile(const UpdateInstallPlace* p, const char* from, const char* to) {
    return p->move != NULL ? p->move(from, to) : SDL_RenamePath(from, to);
}

/* The next start needs release.txt to find this copy's root. Leave it in place until replaced,
 * and give its copy the .old (undo: .new) name only once it is whole. */
static int saveAside(const UpdateInstallPlace* p, const char* rel, const char* target, const char* saved,
                     char* why, size_t whySize) {
    if (strcmp(rel, releaseRel(p->kind)) != 0) {
        if (moveFile(p, target, saved)) return 1;
        say(why, whySize, "cannot move %s aside: %s", target, SDL_GetError());
        return 0;
    }
    char tmp[1520];
    snprintf(tmp, sizeof tmp, "%s" RELEASE_TMP, target);
    if (SDL_CopyFile(target, tmp) && moveFile(p, tmp, saved)) return 1;
    say(why, whySize, "cannot back up %s: %s", target, SDL_GetError());
    SDL_RemovePath(tmp);
    return 0;
}

/* A swapped file back as it was: the new one back to .new, its .old (if the old release had it) to its name. 0
 * when one of them cannot be moved (another program holds it), and the next start finishes the swap instead: a new
 * file that cannot leave its name stays there with its .old beside it, which is never put over it (that would
 * destroy the only new copy); when the .old cannot go back, the .new takes the empty name again if it can. */
static int undoOne(const UpdateInstallPlace* p, const char* root, const char* rel) {
    char target[1500], fresh[1500], old[1500], why[1800];
    join(target, sizeof target, root, rel, "");
    join(fresh, sizeof fresh, root, rel, ".new");
    join(old, sizeof old, root, rel, ".old");
    if (exists(target) && !exists(fresh) && !saveAside(p, rel, target, fresh, why, sizeof why)) {
        fprintf(stderr, "update: %s\n", why);
        return 0;
    }
    if (!exists(old) || moveFile(p, old, target)) return 1;
    fprintf(stderr, "update: cannot put %s back: %s\n", old, SDL_GetError());
    if (!exists(target)) moveFile(p, fresh, target);
    return 0;
}

static int swapFiles(const UpdateInstallPlace* p, char* why, size_t whySize) {
    FileList l;
    int found = listRead(p->downloads, p->root, &l);
    if (found < 0) {
        say(why, whySize, "%s%s names another folder than this copy's (%s)", p->downloads, LIST_NAME, l.root);
        listFree(&l);
        return 0;
    }
    if (found == 0 || strcmp(l.state, "unpacked") != 0) {
        listFree(&l);
        say(why, whySize, "nothing is ready to install");
        return 0;
    }
    snprintf(l.state, sizeof l.state, "swapping");
    if (!listWrite(p->downloads, &l)) {
        say(why, whySize, "cannot keep the list of files: %s", SDL_GetError());
        listFree(&l);
        return 0;
    }
    char target[1500], fresh[1500], old[1500];
    int i, undone = 1;
    for (i = 0; i < l.count; i++) {
        join(target, sizeof target, l.root, l.rel[i], "");
        join(fresh, sizeof fresh, l.root, l.rel[i], ".new");
        join(old, sizeof old, l.root, l.rel[i], ".old");
        if (exists(old) && !SDL_RemovePath(old)) {
            say(why, whySize, "cannot remove %s (still in use?): %s", old, SDL_GetError());
            break;
        }
        if (exists(target) && !saveAside(p, l.rel[i], target, old, why, whySize)) break;
        if (!moveFile(p, fresh, target)) {
            say(why, whySize, "cannot put %s in place: %s", target, SDL_GetError());
            undone = undoOne(p, l.root, l.rel[i]);
            break;
        }
    }
    if (i < l.count) { /* each file before this one back as it was */
        while (i-- > 0) {
            if (!undoOne(p, l.root, l.rel[i])) undone = 0;
        }
        if (undone) { /* nothing changed */
            snprintf(l.state, sizeof l.state, "unpacked");
            listWrite(p->downloads, &l);
            fprintf(stderr, "update: install: %s; every file put back\n", why);
        } else { /* the list stays at swapping */
            fprintf(stderr, "update: install: %s; not every file could be put back, so the next start finishes the "
                    "install\n", why);
        }
        listFree(&l);
        return 0;
    }
    snprintf(l.state, sizeof l.state, "swapped");
    listWrite(p->downloads, &l);
    fprintf(stderr, "update: install: %d files in place in %s\n", l.count, l.root);
    listFree(&l);
    return 1;
}

int updateInstallSwap(const UpdateInstallPlace* p, char* why, size_t whySize) {
    const char* busy = lockDownloads(p->downloads); /* already held after prepare, taken anew on a retry */
    if (busy != NULL) {
        say(why, whySize, "%s", busy);
        return 0;
    }
    int ok = swapFiles(p, why, whySize);
    unlockDownloads();
    return ok;
}

int updateInstallFinish(char* why, size_t whySize) {
    UpdateInstallStatus s = updateInstallStatus();
    if (s.stage != INSTALL_READY) {
        say(why, whySize, "nothing is ready to install");
        return 0;
    }
    if (I.place.kind == RELEASE_SETUP || I.place.kind == RELEASE_ANDROID) return 1;
    return updateInstallSwap(&I.place, why, whySize);
}

#ifdef _WIN32
/* The setup started: 1, or 0 with why. "/UPDATE=<executable>": the setup waits for the game to end,
 * installs, and starts that executable again as the player (packaging/xenogears-pc-installer.nsi.in);
 * "/D=": into this copy's folder (NSIS's own option: last, unquoted, no trailing separator). Returns
 * only once the player has answered Windows' admin prompt (the setup's manifest asks for admin). */
static int setupStart(char* why, size_t whySize) {
    wchar_t file[1300], params[1400];
    char args[1400], dir[1100];
    snprintf(dir, sizeof dir, "%s", I.place.root);
    size_t n = strlen(dir);
    while (n > 3 && (dir[n - 1] == '\\' || dir[n - 1] == '/')) dir[--n] = '\0';
    snprintf(args, sizeof args, "/S /UPDATE=%s /D=%s", I.place.exe, dir);
    if (MultiByteToWideChar(CP_UTF8, 0, I.setup, -1, file, 1300) == 0 ||
        MultiByteToWideChar(CP_UTF8, 0, args, -1, params, 1400) == 0) {
        say(why, whySize, "the setup's path is too long");
        return 0;
    }
    /* Held since its hash (no one could write, replace or rename it), and checked once more: what Windows
     * starts, with the player's consent to its admin prompt, is the file the signed manifest names. */
    if (!updateInstallCheckHeld(why, whySize)) {
        heldClose(&I.held);
        return 0;
    }
    SHELLEXECUTEINFOW info;
    memset(&info, 0, sizeof info);
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = file;
    info.lpParameters = params;
    info.nShow = SW_SHOWNORMAL;
    BOOL started = ShellExecuteExW(&info);
    DWORD e = started ? 0 : GetLastError();
    heldClose(&I.held); /* started, with its own handle; or refused, and the next install downloads it again */
    if (!started) {
        say(why, whySize, e == ERROR_CANCELLED ? "Windows did not let the setup run" : "cannot start the setup "
                                                                                      "(error %lu)", (unsigned long)e);
        return 0;
    }
    return 1;
}

/* setupStart on a thread of its own, so the game draws and runs on while Windows asks (the vblank
 * takes the answer). COM as Microsoft asks of a thread that calls ShellExecuteEx. */
static int askThread(void* unused) {
    (void)unused;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int started = setupStart(I.askWhy, sizeof I.askWhy);
    if (SUCCEEDED(com)) CoUninitialize();
    SDL_SetAtomicInt(&I.asking, started ? 2 : 3);
    return 0;
}
#endif

void updateInstallRestart(char* why, size_t whySize) {
    if (I.place.kind == RELEASE_SETUP) {
#ifdef _WIN32
        if (!setupStart(why, whySize)) return;
        fprintf(stderr, "update: install: %s started; the game quits for it\n", I.setup);
        if (quitNow != NULL) quitNow();
#else
        heldClose(&I.held);
        SDL_RemovePath(I.setup);
        unlockDownloads();
#endif
        say(why, whySize, "the setup can only run on Windows");
        return;
    }
    char exe[1500];
    join(exe, sizeof exe, I.place.root, I.place.exe, "");
    fprintf(stderr, "update: install: starting %s\n", exe);
    if (quitAndStart != NULL) quitAndStart(exe);
    say(why, whySize, "cannot start %s", exe);
}

int updateInstallAllowed(char* why, size_t whySize) {
#ifdef __ANDROID__
    char can[8];
    if (strcmp(androidActivityText("updateCanInstall", can, sizeof can), "no") == 0) {
        androidActivityAction("updateAllowInstalls");
        say(why, whySize, "Android asks to allow installs from this app first: allow it in the settings it "
                          "opened, then choose Install and restart again");
        return 0;
    }
#endif
    (void)why, (void)whySize;
    return 1;
}

/* On the game's thread after the install thread has ended: why, then the stage, so the menu offers it again. */
static void finishFailed(const char* why) {
    snprintf(I.st.why, sizeof I.st.why, "%s", why);
    SDL_SetAtomicInt(&I.stage, INSTALL_FAILED);
}

/* Cancelled, out of date or refused by Android. */
static void stopReady(const char* why) {
    if (I.place.kind == RELEASE_SETUP || I.place.kind == RELEASE_ANDROID) {
        heldClose(&I.held); /* first: Windows removes no file held without delete sharing */
        SDL_RemovePath(I.setup);
    } else {
        FileList l;
        if (listRead(I.place.downloads, I.place.root, &l) == 1 && strcmp(l.state, "unpacked") == 0) {
            removeNew(&l);
            listRemove(I.place.downloads);
        }
        listFree(&l);
        SDL_RemovePath(I.archive);
    }
    unlockDownloads();
    finishFailed(why);
    fprintf(stderr, "update: install: %s\n", why);
}

/* XgActivity.updateInstallState's failure when Android's developer verification blocked the install, its reason
 * after it. */
#define DEVELOPER_VERIFICATION "developer-verification:"

/* Android's codes in words (PackageInstaller's status messages): the two a player meets, and developer
 * verification's refusal, which Android reports with the status of a cancelled install. The corner note shows for
 * six seconds at most, and its English line holds 159 characters (gpu/notice.h), so its words are the short ones;
 * the menu's say the rest. */
void updateInstallRefusal(const char* said, UpdateInstallRefusal* r) {
    const char* words = said;
    r->notice = N_("Android did not install the update\n%s");
    r->detail = said;
    if (strncmp(said, DEVELOPER_VERIFICATION, strlen(DEVELOPER_VERIFICATION)) == 0) {
        if (strcmp(said + strlen(DEVELOPER_VERIFICATION), "1") == 0) { /* no network to check over */
            r->detail = "It could not check the app's developer without a network connection. Try again online";
            words = "it could not check the app's developer without a network connection. Connect to the internet and "
                    "try again";
        } else { /* 2, the developer blocked; 0, unknown; any other */
            r->detail = "The app's developer is not verified. Use Android's advanced flow, or adb install -r";
            words = "it blocked the update because the app's developer is not verified. Turn on Android's advanced "
                    "flow, or install the APK from a computer with adb install -r (the install page explains both)";
        }
    } else if (strstr(said, "INSTALL_FAILED_UPDATE_INCOMPATIBLE") != NULL) {
        r->notice = N_("Android did not install the update\nIt is signed with another key than this app");
        r->detail = "";
        words = "it is signed with another key than this app";
    } else if (strstr(said, "INSTALL_FAILED_ABORTED") != NULL) {
        r->notice = N_("Android did not install the update\nIt was cancelled");
        r->detail = "";
        words = "it was cancelled";
    }
    snprintf(r->why, sizeof r->why, "Android did not install it: %s", words);
}

void updateInstallVBlank(void) {
#ifdef XG_UPDATER_TEST
    /* A test build (XG_UPDATER_TEST): XG_UPDATE_TEST_INSTALL=1 starts an install at the first vblank,
     * as the menu's Install and restart would (the device tests, which have no menu to drive). */
    static int tested;
    if (!tested) {
        tested = 1;
        int go = envTestFlagOf(SDL_getenv("XG_UPDATE_TEST_INSTALL"));
        UpdateInstallPlace place;
        char why[256] = "";
        if (go) {
            if (updateInstallPlace(&place, why, sizeof why) && updateInstallAllowed(why, sizeof why)) {
                updateInstallStart(&place);
            } else {
                fprintf(stderr, "update: install: test: %s\n", why);
            }
        }
    }
#endif
#ifdef __ANDROID__
    if (I.watch && ++I.ticks % 30 == 0) { /* Android's answer, twice a second */
        char state[300];
        androidActivityText("updateInstallState", state, sizeof state);
        if (strncmp(state, "failed:", 7) == 0) {
            I.watch = 0;
            const char* said = state + 7;
            fprintf(stderr, "update: install: Android did not install it: %s\n", said);
            UpdateInstallRefusal r;
            updateInstallRefusal(said, &r);
            if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, r.notice, r.detail);
            stopReady(r.why);
        }
    }
#endif
    char why[256] = "";
#ifdef _WIN32
    int asked = SDL_GetAtomicInt(&I.asking);
    if (asked == 1) return; /* Windows still asks */
    if (asked != 0) {       /* answered: the game quits for the setup, or goes on with a note */
        SDL_WaitThread(I.asker, NULL);
        I.asker = NULL;
        SDL_SetAtomicInt(&I.asking, 0);
        if (asked == 2) {
            fprintf(stderr, "update: install: %s started; the game quits for it\n", I.setup);
            if (quitNow != NULL) quitNow();
            return;
        }
        fprintf(stderr, "update: install: %s\n", I.askWhy);
        finishFailed(I.askWhy);
        if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, N_("The setup did not run\n%s"), I.askWhy);
        return;
    }
#endif
    if (!I.wanted || SDL_GetAtomicInt(&I.stage) != INSTALL_READY) return;
    I.wanted = 0;
    int cancel = cancelled(); /* the last look, for every kind: from here on a cancel changes nothing */
    (void)updateInstallStatus(); /* READY can precede the thread's last writes to I.st and the stage */
    if (cancel) {
        stopReady("cancelled");
        return;
    }
    /* Check now may have advanced the date since updateInstallPlace took its copy. */
    if (I.manifestDate < updateSeenDate()) {
        stopReady("a newer update manifest was read during this install. This release is out of date. "
                  "Choose Install and restart again");
        if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, N_("The update stopped\n%s"), I.st.why);
        return;
    }
    updateSawDate(I.st.date);
#ifdef __ANDROID__
    if (I.place.kind == RELEASE_ANDROID) { /* Android installs it, asking the player; this process then ends */
        /* Checked once more through the file held since its hash, then handed over as that very file, never
         * by its path (xg-89ft.78): XgActivity.updateInstall gets a duplicate of the held descriptor, which it
         * owns from then on, reads at offsets of its own (pread: the shared file offset is left alone) into
         * Android's installer session, and closes. The held file stays open here as before. */
        int fd = -1;
        if (updateInstallCheckHeld(why, sizeof why)) {
            fd = fcntl(I.held.fd, F_DUPFD_CLOEXEC, 0);
            if (fd < 0) snprintf(why, sizeof why, "cannot hand over %s: %s", I.setup, strerror(errno));
        }
        char arg[16];
        if (fd >= 0) {
            snprintf(arg, sizeof arg, "%d", fd);
            fprintf(stderr, "update: install: %s handed to Android (descriptor %d)\n", I.setup, fd);
            if (!androidActivityActionText("updateInstall", arg)) {
                close(fd); /* the activity did not take it */
                fd = -1;
                snprintf(why, sizeof why, "the app's activity did not take %s", I.setup);
            }
        }
        if (fd < 0) {
            fprintf(stderr, "update: install: %s\n", why);
            if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, N_("The update stopped\n%s"), why);
            stopReady(why);
            return;
        }
        I.watch = 1;
        I.ticks = 0;
        return;
    }
#endif
    if (!updateInstallFinish(why, sizeof why)) {
        finishFailed(why);
        if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, N_("The update stopped\n%s"), why);
    } else {
#ifdef _WIN32
        if (I.place.kind == RELEASE_SETUP) { /* Windows asks for admin on the asker's thread */
            I.askWhy[0] = '\0';
            SDL_SetAtomicInt(&I.asking, 1);
            I.asker = hostThreadCreate(askThread, "xg-update-setup", NULL);
            if (I.asker != NULL) return;
            SDL_SetAtomicInt(&I.asking, 0); /* no thread: asked here, as before */
        }
#endif
        updateInstallRestart(why, sizeof why); /* returns only when that could not start */
        fprintf(stderr, "update: install: %s\n", why);
        if (I.place.kind == RELEASE_SETUP) {
            finishFailed(why);
            if (presentNoticeInTurn != NULL) presentNoticeInTurn(0, NULL, N_("The setup did not run\n%s"), why);
        } else if (presentNoticeInTurn != NULL) { /* the files are in place: READY still, it is installed */
            presentNoticeInTurn(0, NULL, N_("Version %s is installed\nStart the game again"), I.st.version);
        }
    }
}

/* ---- step 5 ------------------------------------------------------------------------------------ */

static void removeDownloads(const char* downloads) {
    char** names = SDL_GlobDirectory(downloads, "*", 0, NULL);
    if (names == NULL) return;
    char path[1300];
    for (char** n = names; *n != NULL; n++) {
        snprintf(path, sizeof path, "%s%s", downloads, *n);
        SDL_RemovePath(path);
    }
    SDL_free(names);
}

static void tidyFiles(const UpdateInstallPlace* p) {
    FileList l;
    int found = listRead(p->downloads, p->root, &l);
    if (found < 0) { /* not this copy's: left for the copy it names (moved or renamed nothing elsewhere) */
        fprintf(stderr, "update: %s%s is for %s, not this copy (%s): left as it is\n", p->downloads, LIST_NAME,
                l.root, p->root[0] ? p->root : "a copy that does not install itself");
        listFree(&l);
        return;
    }
    if (found == 0) {
        listFree(&l);
        if (exists(p->downloads)) removeDownloads(p->downloads); /* a download that went no further */
        return;
    }
    char target[1500], fresh[1500], old[1500];
    if (strcmp(l.state, "swapping") == 0) { /* interrupted while swapping: finished */
        int failed = 0;
        for (int i = 0; i < l.count; i++) {
            join(target, sizeof target, l.root, l.rel[i], "");
            join(fresh, sizeof fresh, l.root, l.rel[i], ".new");
            join(old, sizeof old, l.root, l.rel[i], ".old");
            if (!exists(fresh)) { /* done, or its .new is lost: then its .old, the only copy, goes back */
                if (!exists(target) && exists(old) && !moveFile(p, old, target)) {
                    fprintf(stderr, "update: cannot put %s back: %s\n", old, SDL_GetError());
                    failed = 1;
                }
                continue;
            }
            if (exists(target)) {
                if (exists(old) && !SDL_RemovePath(old)) {
                    fprintf(stderr, "update: cannot remove %s: %s\n", old, SDL_GetError());
                    failed = 1;
                    continue;
                }
                char why[1800];
                if (!saveAside(p, l.rel[i], target, old, why, sizeof why)) {
                    fprintf(stderr, "update: %s\n", why);
                    failed = 1;
                    continue;
                }
            }
            if (!moveFile(p, fresh, target)) {
                fprintf(stderr, "update: cannot put %s in place: %s\n", target, SDL_GetError());
                if (exists(old) && !exists(target)) moveFile(p, old, target); /* never its only copy lost */
                failed = 1;
            }
        }
        if (failed) { /* the list kept at swapping, the .new files with it: the next start tries again */
            fprintf(stderr, "update: an interrupted install in %s could not be finished; tried again at the next "
                    "start\n", l.root);
            listFree(&l);
            return;
        }
        snprintf(l.state, sizeof l.state, "swapped");
        listWrite(p->downloads, &l);
        fprintf(stderr, "update: an interrupted install finished in %s\n", l.root);
    }
    int left = 0;
    for (int i = 0; i < l.count; i++) {
        const char* suffix = strcmp(l.state, "swapped") == 0 ? ".old" : ".new";
        join(target, sizeof target, l.root, l.rel[i], suffix);
        if (exists(target) && !SDL_RemovePath(target)) left++; /* the old process still ending (Windows) */
        if (strcmp(l.rel[i], releaseRel(p->kind)) == 0) {
            join(target, sizeof target, l.root, l.rel[i], RELEASE_TMP);
            if (exists(target) && !SDL_RemovePath(target)) left++; /* interrupted while copying */
        }
    }
    if (left == 0) {
        removeDownloads(p->downloads);
        fprintf(stderr, "update: %s install tidied (%d files)\n", strcmp(l.state, "swapped") == 0 ? "the last" : "an "
                "unfinished", l.count);
    }
    listFree(&l);
}

void updateInstallTidy(const UpdateInstallPlace* p) {
    const char* busy = lockDownloads(p->downloads);
    if (busy != NULL) {
        fprintf(stderr, "update: skipping cleanup: %s\n", busy);
        return;
    }
    tidyFiles(p);
    unlockDownloads();
}

#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
/* A copy that came here by an update from a release with an executable an engine: the Enhanced engine's own
 * file is still beside this one, the old release's game, which this executable (both engines) never starts and
 * no update reaches any more. Removed, with the tarball's menu entry for it. Only in a release's own copy (a
 * tarball, a zip, a setup's folder: release.txt says which), never a build folder or a package manager's
 * files; a setup's folder may refuse (Program Files), and the next setup removes it there. */
static void removeOldEngineExecutable(void) {
    ReleaseKind kind = releaseKind();
    if (kind != RELEASE_TARBALL && kind != RELEASE_ZIP && kind != RELEASE_SETUP) return;
    const char* base = SDL_GetBasePath();
    if (base == NULL) return;
    char path[1500];
#ifdef _WIN32
    snprintf(path, sizeof path, "%sxenogears-enhanced.exe", base);
#else
    snprintf(path, sizeof path, "%sxenogears-enhanced", base);
#endif
    if (exists(path)) {
        fprintf(stderr, "update: %s is an older release's Enhanced engine (this executable holds both): %s\n", path,
                SDL_RemovePath(path) ? "removed" : "could not be removed");
    }
    if (kind == RELEASE_TARBALL) {
        snprintf(path, sizeof path, "%s..%cshare%capplications%cxenogears-enhanced.desktop", base, base[strlen(base) - 1],
                 base[strlen(base) - 1], base[strlen(base) - 1]);
        if (exists(path)) SDL_RemovePath(path);
    }
}
#endif

#ifdef _WIN32
/* The Windows installer's update page leaves one choice for its own user
 * and executable. Consume it before setup opens, using the game's regular
 * settings writer even for portable copies. A different user, a test
 * profile or a launcher-managed game never inherits this opt-in. */
static void takeSetupPreference(void) {
    if (updateBlocked() || envTextOf(SDL_getenv("XG_SETTINGS")) || envTextOf(SDL_getenv("XG_DATA_DIR")) ||
        settingsOverride("update_check") || settingsUnreadable()) return;
    WCHAR exe[1024]; /* the installer's NSIS_MAX_STRLEN */
    DWORD n = GetModuleFileNameW(NULL, exe, SDL_arraysize(exe));
    if (!n || n >= SDL_arraysize(exe)) return;
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Xenogears PC\\Setup", 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) return;
    DWORD type, choice, size = sizeof choice;
    if (RegQueryValueExW(key, exe, NULL, &type, (BYTE*)&choice, &size) == ERROR_SUCCESS &&
        type == REG_DWORD && size == sizeof choice && choice <= 2 &&
        RegDeleteValueW(key, exe) == ERROR_SUCCESS) {
        updateSetSetting(choice == 0 ? UPDATE_ASK : choice == 1 ? UPDATE_ON : UPDATE_OFF);
    }
    RegCloseKey(key);
}
#endif

void updateInstallCleanup(void) {
#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
    removeOldEngineExecutable();
#endif
    UpdateInstallPlace p;
    memset(&p, 0, sizeof p);
    p.kind = releaseKind();
#ifdef _WIN32
    if (p.kind == RELEASE_SETUP) takeSetupPreference();
#endif
    if (p.kind == RELEASE_TARBALL || p.kind == RELEASE_ZIP) copyRoot(p.kind, p.root, sizeof p.root); /* what unpacks */
    char* pref = userFolder();
    if (pref == NULL) return;
    snprintf(p.downloads, sizeof p.downloads, "%supdate%c", pref, pref[strlen(pref) - 1]);
    SDL_free(pref);
    if (exists(p.downloads)) updateInstallTidy(&p);
}
