/*
 * Achievements client (casual mode only; achievements.h).
 *
 * All rcheevos client calls happen on the game thread. A dedicated background
 * worker thread performs blocking HTTPS requests through system/http.h and
 * queues completed answers back for delivery on the game thread at the next
 * achievementsVBlank / achievementsIdle / achievementsPoll.
 *
 * URLs, POST bodies, usernames, passwords and tokens are never logged, and
 * request copies are wiped as soon as each transfer ends.
 */

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <process.h>
#endif

#include "achievements.h"

#include <SDL3/SDL.h>
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "arena.h"
#include "cores.h"
#include "env.h"
#include "gauntlet.h"
#include "http.h"
#include "l10n.h"
#include "main/memory.h"
#include "netplay.h"
#include "rc_api_runtime.h"
#include "rc_client.h"
#include "retailmem.h"
#include "savestate.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define CLIENT_NAME "ProjectExodus-Xenogears"
#define HTTP_RESPONSE_LIMIT (4u * 1024u * 1024u)
#define MAX_REFUSED_LOG 128
#define TOKEN_FILE "achievements.key"
#define PENDING_FILE "achievements-pending.txt"
#define BADGE_DIR "achievements-badges"
#define BADGE_MAX_BYTES (256u * 1024u)
#define BADGE_KEY_MAX 64
#define BADGE_CACHE_MAX 256
#define PENDING_MAX_ENTRIES 256
#define PENDING_MAX_AGE_SECS (14LL * 86400LL)
#define ACHIEVEMENTS_MAX_PROGRESS_BYTES (1024u * 1024u)
#define ACHIEVEMENT_WARNING_ID_MIN 101000001u

/* Optional platform hooks (weak: standalone tests may link achievements.c without them). */
extern int retailMemReady(char* why, size_t size) __attribute__((weak));
extern uint32_t retailMemRead(uint32_t address, uint8_t* out, uint32_t n) __attribute__((weak));
extern void retailMemForget(void) __attribute__((weak));
extern const char* releaseVersion(void) __attribute__((weak));
extern const char* stateImageIdText(void) __attribute__((weak));
extern const char* settingsPath(void) __attribute__((weak));
extern const char* settingsGet(const char* key) __attribute__((weak));
extern void settingsSet(const char* key, const char* value) __attribute__((weak));
extern void settingsUnset(const char* key) __attribute__((weak));
extern void settingsDescribe(const char* key, const char* comment) __attribute__((weak));
extern int settingsSave(void) __attribute__((weak));
extern char* userFolder(void) __attribute__((weak));
extern void presentNotice(const char* fmt, ...) __attribute__((weak));
extern int cdDiscIsJapanese(void) __attribute__((weak));
extern int cdDiscFingerprint(char out[33]) __attribute__((weak));
extern int stateKept(void) __attribute__((weak));
extern int photoActive(void) __attribute__((weak));
extern int pcArenaPhase(void) __attribute__((weak));
extern int pcVersusPhase(int* table, int* config) __attribute__((weak));
extern int pcArenaMatchPhase(int* kind) __attribute__((weak));
extern int pcGauntletState(void) __attribute__((weak));
extern int pcGauntletLaunchActive(void) __attribute__((weak));
extern int netplayActive(void) __attribute__((weak));
extern int portSceneReplayActive(void) __attribute__((weak));
extern int portDebugMenuActive(void) __attribute__((weak));
extern void uiAchievementsSessionEnded(void) __attribute__((weak));

typedef struct HttpJob {
    struct HttpJob* next;
    char* url;
    char* postData;
    char* contentType;
    rc_client_server_callback_t callback;
    void* callbackData;
    uint64_t generation;
    uint64_t gameGeneration;
    uint32_t awardId;
    int isReplay;
    HttpAnswer answer;
    int transportOk;
} HttpJob;

typedef struct BadgeJob {
    struct BadgeJob* next;
    char key[BADGE_KEY_MAX + 1];
    char* url;
    uint64_t generation;
    HttpAnswer answer;
    int transportOk;
} BadgeJob;

typedef struct {
    char key[BADGE_KEY_MAX + 1];
    AchievementsBadgeState state;
    uint8_t* memPng;
    size_t memSize;
} BadgeEntry;

typedef enum {
    ASYNC_LOGIN,
    ASYNC_LOAD_GAME,
    ASYNC_CHANGE_MEDIA
} AsyncKind;

typedef struct AsyncCtx {
    struct AsyncCtx* next;
    AchievementsCallback cb;
    void* user;
    uint64_t generation;
    AsyncKind kind;
    char mediaHash[33];
} AsyncCtx;

typedef struct {
    char discHash[33];
    uint32_t id;
    int64_t unlockTime;
    char username[128];
    int inFlight;
    int unsaved;
} PendingUnlock;

static struct {
    rc_client_t* client;
    uint64_t generation;
    uint64_t gameGeneration;

    SDL_Mutex* lock;
    SDL_Condition* cond;
    SDL_Thread* worker;
    atomic_int stopping;
    HttpJob* pendingHead;
    HttpJob* pendingTail;
    HttpJob* doneHead;
    HttpJob* doneTail;
    BadgeJob* badgeHead;
    BadgeJob* badgeTail;
    BadgeJob* badgeDoneHead;
    BadgeJob* badgeDoneTail;
    BadgeEntry badges[BADGE_CACHE_MAX];
    int badgeCount;

    AsyncCtx* asyncHead;

    AchievementsEventFn eventFn;
    void* eventUser;
    int suppressEvents;
    int tearingDown;

    uint32_t (*readFn)(uint32_t ps1Address, uint8_t* out, uint32_t n);

    char host[256];
    char userAgent[160];
    char activeHash[33];

    int wasStanding;
    uint8_t* savedProgress;
    size_t savedProgressSize;
    int hasSavedProgress;

    uint8_t* loadedProgress;
    size_t loadedProgressSize;
    int loadedProgressDeferred;
    char deferredHash[33];

    uint8_t* retryProgress;
    size_t retryProgressSize;
    int hasRetryProgress;

    PendingUnlock pending[PENDING_MAX_ENTRIES];
    int pendingCount;
    int pendingLoaded;
    PendingUnlock pendingRemoved[PENDING_MAX_ENTRIES];
    int pendingRemovedCount;

    AchievementsStatusKind statusKind;
    AchievementsResult lastError;
    AchievementsKeyStatus keyStatus;
    int inSetup;

    uint32_t refusedAddrs[MAX_REFUSED_LOG];
    uint32_t refusedCount;

#if XG_TEST_HOOKS
    int standingOverride; /* -1: live checks, 0: playing, 1: paused */
    int hasDiscHashOverride;
    char discHashOverride[33];
    char testDataDir[1024];
    int tokenReadOnly;
    int failFileRead;
    int failFileWrite;
    AchievementsReplyFn testReply;
#endif
} A
#if XG_TEST_HOOKS
    = {.standingOverride = -1}
#endif
    ;

/* ---- Helpers ---- */

static void say(char* why, size_t size, const char* text) {
    if (why != NULL && size > 0) snprintf(why, size, "%s", text != NULL ? text : "");
}

static void wipeBytes(void* p, size_t n) {
    if (p == NULL || n == 0) return;
    volatile unsigned char* s = (volatile unsigned char*)p;
    for (size_t i = 0; i < n; i++) s[i] = 0;
}

static void wipeString(char** p) {
    if (p == NULL || *p == NULL) return;
    wipeBytes(*p, strlen(*p));
    free(*p);
    *p = NULL;
}

static char* dupString(const char* s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char* copy = (char*)malloc(n);
    if (copy != NULL) memcpy(copy, s, n);
    return copy;
}

static void freeJob(HttpJob* job) {
    if (job == NULL) return;
    wipeString(&job->url);
    wipeString(&job->postData);
    free(job->contentType);
    if (job->answer.bytes != NULL && job->answer.size > 0) {
        wipeBytes(job->answer.bytes, job->answer.size);
    }
    httpAnswerFree(&job->answer);
    free(job);
}

static void freeBadgeJob(BadgeJob* job) {
    if (job == NULL) return;
    wipeString(&job->url);
    httpAnswerFree(&job->answer);
    free(job);
}

static void clearBadgeCache(void) {
    for (int i = 0; i < A.badgeCount; i++) {
        free(A.badges[i].memPng);
        A.badges[i].memPng = NULL;
        A.badges[i].memSize = 0;
    }
    A.badgeCount = 0;
}

static int validHash(const char* hash) {
    if (hash == NULL) return 0;
    for (int i = 0; i < 32; i++) {
        char c = hash[i];
        int hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) return 0;
    }
    return hash[32] == '\0';
}

static void copyLowerHash(char out[33], const char* in) {
    for (int i = 0; i < 32; i++) {
        char c = in[i];
        out[i] = (c >= 'A' && c <= 'F') ? (char)(c - 'A' + 'a') : c;
    }
    out[32] = '\0';
}

static void clearSavedProgress(void) {
    free(A.savedProgress);
    A.savedProgress = NULL;
    A.savedProgressSize = 0;
    A.hasSavedProgress = 0;
}

static void clearLoadedProgress(void) {
    free(A.loadedProgress);
    A.loadedProgress = NULL;
    A.loadedProgressSize = 0;
    A.loadedProgressDeferred = 0;
    A.deferredHash[0] = '\0';
}

static void clearRetryProgress(void) {
    free(A.retryProgress);
    A.retryProgress = NULL;
    A.retryProgressSize = 0;
    A.hasRetryProgress = 0;
}

/* ---- Local persistence helpers (atomic write, private 0600 on POSIX) ---- */

static int dataFilePath(const char* filename, char* out, size_t size) {
    if (out == NULL || size == 0 || filename == NULL) return 0;
    out[0] = '\0';
#if XG_TEST_HOOKS
    if (A.testDataDir[0] != '\0') {
        size_t len = strlen(A.testDataDir);
        int sep = len > 0 && (A.testDataDir[len - 1] == '/' || A.testDataDir[len - 1] == '\\');
        int n = snprintf(out, size, "%s%s%s", A.testDataDir, sep ? "" : "/", filename);
        return n > 0 && (size_t)n < size;
    }
#endif
    const char* senv = envTextOf(SDL_getenv("XG_SETTINGS"));
    if (senv != NULL && SDL_strcasecmp(senv, "none") == 0) return 0;
    if (settingsPath != NULL) {
        const char* sp = settingsPath();
        if (sp == NULL) return 0;
        if (sp[0] != '\0') {
            char dir[1100];
            int dn = snprintf(dir, sizeof dir, "%s", sp);
            if (dn <= 0 || (size_t)dn >= sizeof dir) return 0;
            char* slash = strrchr(dir, '/');
#ifdef _WIN32
            char* back = strrchr(dir, '\\');
            if (back != NULL && (slash == NULL || back > slash)) slash = back;
#endif
            if (slash != NULL) slash[1] = '\0';
            else dir[0] = '\0';
            int n = snprintf(out, size, "%s%s", dir, filename);
            return n > 0 && (size_t)n < size;
        }
    }
    if (userFolder == NULL) return 0;
    char* pref = userFolder();
    if (pref == NULL) return 0;
    int n = snprintf(out, size, "%s%s", pref, filename);
    SDL_free(pref);
    return n > 0 && (size_t)n < size;
}

#ifndef _WIN32
static void syncParentDir(const char* path) {
    char dir[1200];
    int n = snprintf(dir, sizeof dir, "%s", path);
    if (n <= 0 || (size_t)n >= sizeof dir) return;
    char* slash = strrchr(dir, '/');
    if (slash == NULL) return;
    if (slash == dir) dir[1] = '\0';
    else *slash = '\0';
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        (void)fsync(fd);
        close(fd);
    }
}
#endif

static int writeFileAtomic(const char* path, const void* data, size_t size) {
#if XG_TEST_HOOKS
    if (A.failFileWrite) return 0;
#endif
    if (path == NULL || path[0] == '\0') return 0;
    char tmp[1280];
#ifdef _WIN32
    int tn = snprintf(tmp, sizeof tmp, "%s.%d.%llu.tmp", path, _getpid(), (unsigned long long)SDL_GetPerformanceCounter());
    if (tn <= 0 || (size_t)tn >= sizeof tmp) return 0;
    SDL_IOStream* io = SDL_IOFromFile(tmp, "wb");
    if (io == NULL) return 0;
    int ok = (size == 0 || SDL_WriteIO(io, data, size) == size) && SDL_FlushIO(io);
    ok = SDL_CloseIO(io) && ok;
    if (ok) ok = SDL_RenamePath(tmp, path) ? 1 : 0;
    if (!ok) SDL_RemovePath(tmp);
    return ok;
#else
    int tn = snprintf(tmp, sizeof tmp, "%s.%ld.%llu.tmp", path, (long)getpid(),
                      (unsigned long long)SDL_GetPerformanceCounter());
    if (tn <= 0 || (size_t)tn >= sizeof tmp) return 0;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return 0;
    int ok = fchmod(fd, 0600) == 0;
    const uint8_t* p = (const uint8_t*)data;
    size_t left = size;
    while (ok && left > 0) {
        ssize_t w = write(fd, p, left);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = 0;
            break;
        }
        p += (size_t)w;
        left -= (size_t)w;
    }
    if (ok && fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) unlink(tmp);
    else syncParentDir(path);
    return ok;
#endif
}

static int readRegularFile(const char* path, uint8_t** outData, size_t* outSize, size_t maxBytes, int requirePrivate) {
    if (outData != NULL) *outData = NULL;
    if (outSize != NULL) *outSize = 0;
#if XG_TEST_HOOKS
    if (A.failFileRead) return 0;
#endif
    if (path == NULL || path[0] == '\0') return 0;
#ifdef _WIN32
    size_t sz = 0;
    void* raw = SDL_LoadFile(path, &sz);
    if (raw == NULL) return 0;
    if (sz > maxBytes) {
        if (requirePrivate) wipeBytes(raw, sz);
        SDL_free(raw);
        return 0;
    }
    uint8_t* copy = (uint8_t*)malloc(sz + 1);
    if (copy == NULL) {
        if (requirePrivate) wipeBytes(raw, sz);
        SDL_free(raw);
        return 0;
    }
    if (sz > 0) memcpy(copy, raw, sz);
    copy[sz] = '\0';
    if (requirePrivate) wipeBytes(raw, sz);
    SDL_free(raw);
    if (outData != NULL) *outData = copy;
    else {
        if (requirePrivate) wipeBytes(copy, sz + 1);
        free(copy);
    }
    if (outSize != NULL) *outSize = sz;
    return 1;
#else
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || (size_t)st.st_size > maxBytes) {
        close(fd);
        return 0;
    }
    if (requirePrivate && (st.st_uid != geteuid() || (st.st_mode & 077) != 0)) {
        close(fd);
        return 0;
    }
    size_t sz = (size_t)st.st_size;
    uint8_t* buf = (uint8_t*)malloc(sz + 1);
    if (buf == NULL) {
        close(fd);
        return 0;
    }
    size_t got = 0;
    int ok = 1;
    while (got < sz) {
        ssize_t r = read(fd, buf + got, sz - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            ok = 0;
            break;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (!ok) {
        if (requirePrivate) wipeBytes(buf, sz + 1);
        free(buf);
        return 0;
    }
    buf[got] = '\0';
    if (outData != NULL) *outData = buf;
    else {
        if (requirePrivate) wipeBytes(buf, sz + 1);
        free(buf);
    }
    if (outSize != NULL) *outSize = got;
    return 1;
#endif
}

/* ---- Dedicated mode-0600 token file (achievements.key) ---- */

static int validTokenLine(const char* s) {
    if (s == NULL || s[0] == '\0') return 0;
    for (const char* p = s; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7F) return 0;
    }
    return 1;
}

int achievementsTokenExists(void) {
    char path[1200];
    if (!dataFilePath(TOKEN_FILE, path, sizeof path)) return 0;
#ifdef _WIN32
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

int achievementsTokenSave(const char* username, const char* token) {
#if XG_TEST_HOOKS
    if (A.tokenReadOnly) return 0;
#endif
    if (!validTokenLine(username) || !validTokenLine(token)) return 0;
    char path[1200];
    if (!dataFilePath(TOKEN_FILE, path, sizeof path)) return 0;
    char buf[512];
    int n = snprintf(buf, sizeof buf, "v1\n%s\n%s\n", username, token);
    int ok = 0;
    if (n > 0 && (size_t)n < sizeof buf) {
        ok = writeFileAtomic(path, buf, (size_t)n);
    }
    wipeBytes(buf, sizeof buf);
    return ok;
}

int achievementsTokenLoad(char* username, size_t usernameSize, char* token, size_t tokenSize) {
    if (username != NULL && usernameSize > 0) username[0] = '\0';
    if (token != NULL && tokenSize > 0) token[0] = '\0';
    char path[1200];
    if (!dataFilePath(TOKEN_FILE, path, sizeof path)) return 0;
    uint8_t* raw = NULL;
    size_t sz = 0;
    if (!readRegularFile(path, &raw, &sz, 4096u, 1)) return 0;

    int ok = 0;
    char* p = (char*)raw;
    char* l1 = p;
    char* nl1 = strchr(l1, '\n');
    if (nl1 != NULL) {
        *nl1 = '\0';
        char* l2 = nl1 + 1;
        char* nl2 = strchr(l2, '\n');
        if (nl2 != NULL) {
            *nl2 = '\0';
            char* l3 = nl2 + 1;
            char* nl3 = strchr(l3, '\n');
            if (nl3 != NULL) *nl3 = '\0';

            size_t n1 = strlen(l1), n2 = strlen(l2), n3 = strlen(l3);
            if (n1 > 0 && l1[n1 - 1] == '\r') l1[--n1] = '\0';
            if (n2 > 0 && l2[n2 - 1] == '\r') l2[--n2] = '\0';
            if (n3 > 0 && l3[n3 - 1] == '\r') l3[--n3] = '\0';

            if (strcmp(l1, "v1") == 0 && validTokenLine(l2) && validTokenLine(l3) &&
                (username == NULL || n2 < usernameSize) && (token == NULL || n3 < tokenSize)) {
                if (username != NULL && usernameSize > 0) memcpy(username, l2, n2 + 1);
                if (token != NULL && tokenSize > 0) memcpy(token, l3, n3 + 1);
                ok = 1;
            }
        }
    }

    wipeBytes(raw, sz + 1);
    free(raw);
    return ok;
}

int achievementsTokenDelete(void) {
#if XG_TEST_HOOKS
    if (A.tokenReadOnly && achievementsTokenExists()) return 0;
#endif
    char path[1200];
    if (!dataFilePath(TOKEN_FILE, path, sizeof path)) return 0;
#ifndef _WIN32
    if (unlink(path) != 0) return errno == ENOENT;
    syncParentDir(path);
    return 1;
#else
    wchar_t wide[sizeof path];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, SDL_arraysize(wide))) return 0;
    if (DeleteFileW(wide)) return 1;
    DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
#endif
}

/* ---- Offline unsent-unlocks file (achievements-pending.txt) ---- */

static int safeSingleToken(const char* s) {
    if (s == NULL || s[0] == '\0') return 0;
    for (const char* p = s; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c == 0x7F) return 0;
    }
    return 1;
}

/* The game thread owns A.pending, including the inFlight bits. A PendingFile
 * is a separate, short-lived copy of the rows on disk. Lock a stable sibling
 * because the data file can be replaced or deleted. Never unlink the lock
 * file, even when the queue empties. The OS drops the lock on process exit. */
typedef struct {
    char path[1200];
#ifdef _WIN32
    HANDLE lock;
#else
    int lock;
#endif
    PendingUnlock rows[PENDING_MAX_ENTRIES];
    int count;
} PendingFile;

static int pendingLock(PendingFile* file) {
    char path[sizeof file->path + sizeof ".lock"];
    snprintf(path, sizeof path, "%s.lock", file->path);
#ifdef _WIN32
    wchar_t wide[sizeof path];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, SDL_arraysize(wide))) return 0;
    file->lock = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file->lock == INVALID_HANDLE_VALUE) return 0;
    OVERLAPPED offset = {0};
    if (LockFileEx(file->lock, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset)) return 1;
    CloseHandle(file->lock);
    return 0;
#else
    file->lock = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file->lock < 0) return 0;
    struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET, .l_len = 1};
    while (fcntl(file->lock, F_SETLKW, &lock) != 0) {
        if (errno == EINTR) continue;
        close(file->lock);
        return 0;
    }
    return 1;
#endif
}

static void pendingClose(PendingFile* file) {
#ifdef _WIN32
    OVERLAPPED offset = {0};
    UnlockFileEx(file->lock, 0, 1, 0, &offset);
    CloseHandle(file->lock);
#else
    close(file->lock);
#endif
    free(file);
}

static int pendingSave(const PendingFile* file) {
    if (file->count == 0) return SDL_RemovePath(file->path);
    size_t cap = 64u + (size_t)file->count * 200u;
    char* buf = (char*)malloc(cap);
    if (buf == NULL) return 0;
    size_t len = (size_t)snprintf(buf, cap, "# achievements pending 1\n");
    for (int i = 0; i < file->count; i++) {
        const PendingUnlock* e = &file->rows[i];
        int n = snprintf(buf + len, cap - len, "%s %u %lld %s\n", e->discHash, (unsigned)e->id,
                         (long long)e->unlockTime, e->username);
        if (n <= 0 || (size_t)n >= cap - len) {
            free(buf);
            return 0;
        }
        len += (size_t)n;
    }
    int ok = writeFileAtomic(file->path, buf, len);
    free(buf);
    return ok;
}

static int pendingIndex(const PendingUnlock* rows, int count, const char* hash, uint32_t id, const char* username) {
    for (int i = 0; i < count; i++) {
        if (rows[i].id == id && strcmp(rows[i].discHash, hash) == 0 &&
            SDL_strcasecmp(rows[i].username, username) == 0) return i;
    }
    return -1;
}

static int pendingAddMemory(PendingUnlock* rows, int* count, const char* hash, uint32_t id, int64_t unlockTime,
                            const char* username) {
    if (!validHash(hash) || id == 0 || id >= ACHIEVEMENT_WARNING_ID_MIN || unlockTime <= 0 ||
        !safeSingleToken(username)) {
        return 0;
    }
    char lower[33];
    copyLowerHash(lower, hash);
    int i = pendingIndex(rows, *count, lower, id, username);
    if (i >= 0) {
        if (unlockTime < rows[i].unlockTime) rows[i].unlockTime = unlockTime;
        return 0;
    }
    if (*count >= PENDING_MAX_ENTRIES) return 0;
    PendingUnlock* e = &rows[(*count)++];
    memset(e, 0, sizeof *e);
    memcpy(e->discHash, lower, sizeof e->discHash);
    e->id = id;
    e->unlockTime = unlockTime;
    snprintf(e->username, sizeof e->username, "%s", username);
    return 1;
}

/* Only a missing file starts an empty queue. Never save over an unreadable
 * file, an oversized file or a short read. Check its size under the lock. */
static int pendingRead(PendingFile* file) {
    file->count = 0;
#ifdef _WIN32
    wchar_t wide[sizeof file->path];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file->path, -1, wide, SDL_arraysize(wide))) return 0;
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &info)) return GetLastError() == ERROR_FILE_NOT_FOUND;
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || info.nFileSizeHigh != 0) return 0;
    uint64_t expected = info.nFileSizeLow;
#else
    struct stat st;
    if (lstat(file->path, &st) != 0) return errno == ENOENT;
    if (!S_ISREG(st.st_mode)) return 0;
    uint64_t expected = (uint64_t)st.st_size;
#endif
    uint8_t* raw = NULL;
    size_t sz = 0;
    const size_t limit = 128u * 1024u;
    if (expected > limit || !readRegularFile(file->path, &raw, &sz, limit, 0)) return 0;
    if (sz != expected || memchr(raw, '\0', sz) != NULL) {
        free(raw);
        return 0;
    }
    char* p = (char*)raw;
    while (*p != '\0') {
        char* end = strchr(p, '\n');
        if (end != NULL) *end = '\0';
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
        if (*p != '\0' && *p != '#') {
            char hash[64] = "", user[128] = "";
            unsigned id = 0;
            long long ts = 0;
            if (sscanf(p, "%63s %u %lld %127s", hash, &id, &ts, user) == 4) {
                pendingAddMemory(file->rows, &file->count, hash, (uint32_t)id, (int64_t)ts, user);
            }
        }
        if (end == NULL) break;
        p = end + 1;
    }
    free(raw);
    return 1;
}

static PendingFile* pendingOpen(void) {
    PendingFile* file = malloc(sizeof *file);
    if (file == NULL) return NULL;
    if (!dataFilePath(PENDING_FILE, file->path, sizeof file->path) || !pendingLock(file)) {
        free(file);
        return NULL;
    }
    if (!pendingRead(file)) {
        pendingClose(file);
        return NULL;
    }
    return file;
}

static int pendingExpired(const PendingUnlock* e, int64_t now) {
    return e->unlockTime <= 0 || (now > e->unlockTime && now - e->unlockTime > PENDING_MAX_AGE_SECS);
}

/* Keep failed removals out of the live queue, even if our first successful
 * read comes after the server has confirmed a local unlock. */
static void pendingRememberRemoval(const PendingUnlock* e) {
    int i = pendingIndex(A.pendingRemoved, A.pendingRemovedCount, e->discHash, e->id, e->username);
    if (i < 0) {
        if (A.pendingRemovedCount == PENDING_MAX_ENTRIES) return;
        i = A.pendingRemovedCount++;
    } else if (A.pendingRemoved[i].unlockTime >= e->unlockTime) {
        return;
    }
    A.pendingRemoved[i] = *e;
}

static int pendingNeedsSave(void) {
    if (A.pendingRemovedCount) return 1;
    for (int i = 0; i < A.pendingCount; i++) {
        if (A.pending[i].unsaved) return 1;
    }
    return 0;
}

/* Import the disk queue only on the first successful read. Every write
 * starts from a fresh locked copy and applies only our outstanding changes.
 * Another process may have confirmed any of the other rows in A.pending. */
static void pendingSync(void) {
    if (A.pendingLoaded && !pendingNeedsSave()) return;
    PendingFile* file = pendingOpen();
    if (file == NULL) return;

    int64_t now = (int64_t)time(NULL);
    int dst = 0;
    for (int i = 0; i < file->count; i++) {
        const PendingUnlock* e = &file->rows[i];
        if (!A.pendingLoaded && pendingExpired(e, now)) {
            pendingRememberRemoval(e);
            continue;
        }
        /* A newer unlock may have replaced an expired one under the same key. */
        int j = pendingIndex(A.pendingRemoved, A.pendingRemovedCount, e->discHash, e->id, e->username);
        if (j >= 0 && e->unlockTime <= A.pendingRemoved[j].unlockTime) continue;
        if (!A.pendingLoaded) {
            /* Merge without resetting inFlight on rows earned while storage was unavailable. */
            pendingAddMemory(A.pending, &A.pendingCount, e->discHash, e->id, e->unlockTime, e->username);
        }
        if (dst != i) file->rows[dst] = *e;
        dst++;
    }
    A.pendingLoaded = 1;
    int changed = dst != file->count;
    file->count = dst;

    uint8_t added[PENDING_MAX_ENTRIES] = {0};
    for (int i = 0; i < A.pendingCount; i++) {
        PendingUnlock* e = &A.pending[i];
        if (!e->unsaved) continue;
        if (pendingIndex(file->rows, file->count, e->discHash, e->id, e->username) >= 0) {
            e->unsaved = 0;
        } else if (file->count < PENDING_MAX_ENTRIES) {
            file->rows[file->count++] = *e;
            added[i] = 1;
            changed = 1;
        }
    }
    if (!changed || pendingSave(file)) {
        A.pendingRemovedCount = 0;
        for (int i = 0; i < A.pendingCount; i++) {
            if (added[i]) A.pending[i].unsaved = 0;
        }
    }
    pendingClose(file);
}

static void pendingRemoveRows(const uint8_t* remove) {
    if (!memchr(remove, 1, (size_t)A.pendingCount)) return;
    int dst = 0;
    for (int i = 0; i < A.pendingCount; i++) {
        if (remove[i]) {
            pendingRememberRemoval(&A.pending[i]);
        } else {
            if (dst != i) A.pending[dst] = A.pending[i];
            dst++;
        }
    }
    A.pendingCount = dst;
    /* Shutdown collects all completed awards before its final write. */
    if (!atomic_load_explicit(&A.stopping, memory_order_acquire)) pendingSync();
}

static void pendingPruneExpired(int64_t now) {
    uint8_t remove[PENDING_MAX_ENTRIES] = {0};
    for (int i = 0; i < A.pendingCount; i++) {
        remove[i] = pendingExpired(&A.pending[i], now);
    }
    pendingRemoveRows(remove);
}

static void pendingLoad(void) {
    if (!A.pendingLoaded) pendingSync();
}

static void pendingReset(void) {
    A.pendingCount = 0;
    A.pendingLoaded = 0;
    A.pendingRemovedCount = 0;
}

static void pendingRecord(const char* hash, uint32_t id, int64_t unlockTime, const char* username) {
    if (pendingAddMemory(A.pending, &A.pendingCount, hash, id, unlockTime, username)) {
        A.pending[A.pendingCount - 1].unsaved = 1;
    }
    pendingSync();
}

static void pendingRemoveForUser(uint32_t id, const char* username) {
    if (id == 0) return;
    uint8_t remove[PENDING_MAX_ENTRIES] = {0};
    for (int i = 0; i < A.pendingCount; i++) {
        remove[i] = A.pending[i].id == id &&
                    (username == NULL || username[0] == '\0' || SDL_strcasecmp(A.pending[i].username, username) == 0);
    }
    pendingRemoveRows(remove);
}

static void pendingClearInFlight(uint32_t id) {
    for (int i = 0; i < A.pendingCount; i++) {
        if (A.pending[i].id == id) A.pending[i].inFlight = 0;
    }
}

static int pendingHasForUser(uint32_t id, const char* username) {
    if (id == 0) return 0;
    pendingLoad();
    for (int i = 0; i < A.pendingCount; i++) {
        if (A.pending[i].id == id &&
            (username == NULL || username[0] == '\0' || SDL_strcasecmp(A.pending[i].username, username) == 0)) {
            return 1;
        }
    }
    return 0;
}

static int pendingCountForUser(const char* username) {
    if (username == NULL || username[0] == '\0') return 0;
    pendingLoad();
    int count = 0;
    for (int i = 0; i < A.pendingCount; i++) {
        if (SDL_strcasecmp(A.pending[i].username, username) == 0) count++;
    }
    return count;
}

static uint32_t parseAwardIdFromPost(const char* postData) {
    if (postData == NULL) return 0;
    int isAward = 0;
    uint32_t id = 0;
    const char* p = postData;
    while (p != NULL && *p != '\0') {
        if (strncmp(p, "r=awardachievement", 18) == 0 && (p[18] == '&' || p[18] == '\0')) {
            isAward = 1;
        } else if (strncmp(p, "a=", 2) == 0) {
            const char* v = p + 2;
            uint32_t acc = 0;
            int digits = 0;
            while (*v >= '0' && *v <= '9' && digits < 10) {
                acc = acc * 10u + (uint32_t)(*v - '0');
                v++;
                digits++;
            }
            if (digits > 0 && (*v == '&' || *v == '\0')) id = acc;
        }
        p = strchr(p, '&');
        if (p != NULL) p++;
    }
    return isAward ? id : 0;
}

static int enqueueHttpRequest(const rc_api_request_t* request, rc_client_server_callback_t callback,
                              void* callbackData, uint32_t awardId, int isReplay) {
    if (request == NULL || atomic_load_explicit(&A.stopping, memory_order_acquire) || A.lock == NULL) {
        return 0;
    }
    HttpJob* job = (HttpJob*)calloc(1, sizeof *job);
    if (job == NULL) return 0;

    job->url = dupString(request->url);
    if (request->post_data != NULL) {
        job->postData = dupString(request->post_data);
        job->contentType = dupString(request->content_type != NULL ? request->content_type
                                                                   : "application/x-www-form-urlencoded");
    }
    job->callback = callback;
    job->callbackData = callbackData;
    job->generation = A.generation;
    job->gameGeneration = A.gameGeneration;
    job->awardId = awardId;
    job->isReplay = isReplay;

    if (job->url == NULL || (request->post_data != NULL && (job->postData == NULL || job->contentType == NULL))) {
        freeJob(job);
        return 0;
    }

    SDL_LockMutex(A.lock);
    if (A.pendingTail != NULL) A.pendingTail->next = job;
    else A.pendingHead = job;
    A.pendingTail = job;
    SDL_SignalCondition(A.cond);
    SDL_UnlockMutex(A.lock);
    return 1;
}

/* If the queue cannot be read at game load, remember the server's confirmations
 * now. By the time the file is readable the flags may include local unlocks. */
static void pendingRememberServerUnlocks(const char* username) {
    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        A.client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    if (list == NULL) return;
    int64_t now = (int64_t)time(NULL);
    for (uint32_t b = 0; b < list->num_buckets; b++) {
        const rc_client_achievement_bucket_t* bucket = &list->buckets[b];
        for (uint32_t i = 0; i < bucket->num_achievements; i++) {
            const rc_client_achievement_t* ach = bucket->achievements[i];
            if (ach->unlocked) {
                pendingAddMemory(A.pendingRemoved, &A.pendingRemovedCount, A.activeHash, ach->id, now, username);
            }
        }
    }
    rc_client_destroy_achievement_list(list);
}

/* Only at successful game load, before the first frame, do the unlock flags
 * reflect the server's list. Media changes and repeat logins keep local unlocks. */
static void pendingPruneAlreadyUnlocked(void) {
    if (A.client == NULL || !rc_client_is_game_loaded(A.client) || A.activeHash[0] == '\0') return;
    const rc_client_user_t* u = rc_client_get_user_info(A.client);
    if (u == NULL || u->username == NULL) return;
    pendingLoad();
    if (!A.pendingLoaded) pendingRememberServerUnlocks(u->username);
    uint8_t remove[PENDING_MAX_ENTRIES] = {0};
    for (int i = 0; i < A.pendingCount; i++) {
        const PendingUnlock* e = &A.pending[i];
        if (SDL_strcasecmp(e->username, u->username) == 0 && strcmp(e->discHash, A.activeHash) == 0) {
            const rc_client_achievement_t* ach = rc_client_get_achievement_info(A.client, e->id);
            remove[i] = ach != NULL && ach->unlocked != 0;
        }
    }
    pendingRemoveRows(remove);
}

void achievementsFlushPending(void) {
    if (A.client == NULL) return;
    const rc_client_user_t* u = rc_client_get_user_info(A.client);
    if (u == NULL || u->username == NULL || u->token == NULL || u->token[0] == '\0') return;

    pendingSync();
    int64_t now = (int64_t)time(NULL);
    pendingPruneExpired(now);

    rc_api_host_t apiHost;
    memset(&apiHost, 0, sizeof apiHost);
    apiHost.host = A.host[0] != '\0' ? A.host : NULL;

    for (int i = 0; i < A.pendingCount; i++) {
        PendingUnlock* e = &A.pending[i];
        if (e->inFlight || SDL_strcasecmp(e->username, u->username) != 0) continue;

        rc_api_award_achievement_request_t params;
        memset(&params, 0, sizeof params);
        params.username = u->username;
        params.api_token = u->token;
        params.achievement_id = e->id;
        params.hardcore = 0; /* Casual mode ONLY. */
        params.game_hash = e->discHash;
        params.seconds_since_unlock = (now > e->unlockTime) ? (uint32_t)(now - e->unlockTime) : 0u;

        rc_api_request_t req;
        memset(&req, 0, sizeof req);
        int rc = A.host[0] != '\0' ? rc_api_init_award_achievement_request_hosted(&req, &params, &apiHost)
                                   : rc_api_init_award_achievement_request(&req, &params);
        if (rc == RC_OK) {
            if (enqueueHttpRequest(&req, NULL, NULL, e->id, 1)) {
                e->inFlight = 1;
            }
            rc_api_destroy_request(&req);
        }
    }
}

int achievementsPendingCount(void) {
    pendingLoad();
    return A.pendingCount;
}

static const char* osName(void) {
#if defined(__ANDROID__)
    return "Android";
#elif defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__FreeBSD__)
    return "FreeBSD";
#elif defined(__linux__)
    return "Linux";
#else
    return "Unknown";
#endif
}

static void buildUserAgent(rc_client_t* client) {
    char clause[64] = "";
    char ver[64] = "0.0.0-dev";
    rc_client_get_user_agent_clause(client, clause, sizeof clause);
    const char* rel = releaseVersion != NULL ? releaseVersion() : "";
    if (rel != NULL && rel[0] != '\0') {
        snprintf(ver, sizeof ver, "%s", rel);
    } else if (stateImageIdText != NULL) {
        const char* id = stateImageIdText();
        if (id != NULL && id[0] != '\0') {
            snprintf(ver, sizeof ver, "0.0.0-g%.8s", id);
        }
    }
    snprintf(A.userAgent, sizeof A.userAgent, CLIENT_NAME "/%s (%s) %s", ver, osName(), clause);
}

static rc_clock_t RC_CCONV clientClockMs(const rc_client_t* client) {
    (void)client;
    if (A.tearingDown) return ~(rc_clock_t)0;
    return (rc_clock_t)SDL_GetTicks();
}

static AchievementsResult mapResult(int rc) {
    switch (rc) {
    case RC_OK:
        return ACHIEVEMENTS_OK;
    case RC_INVALID_CREDENTIALS:
        return ACHIEVEMENTS_ERR_INVALID_CREDS;
    case RC_EXPIRED_TOKEN:
        return ACHIEVEMENTS_ERR_EXPIRED_TOKEN;
    case RC_ACCESS_DENIED:
        return ACHIEVEMENTS_ERR_ACCESS_DENIED;
    case RC_NO_GAME_LOADED:
        return ACHIEVEMENTS_ERR_NO_GAME;
    case RC_NO_RESPONSE:
        return ACHIEVEMENTS_ERR_OFFLINE;
    default:
        return ACHIEVEMENTS_ERR_OTHER;
    }
}

/* ---- Eligibility and standing-still checks ---- */

#ifndef VERSION_JP
static int isAutomatedOrDevRun(void) {
    if (envFlagOf(SDL_getenv("XG_HEADLESS"))) return 1;
    const char* settings = envTextOf(SDL_getenv("XG_SETTINGS"));
    if (settings != NULL && SDL_strcasecmp(settings, "none") == 0) return 1;
    if (settingsPath != NULL && settingsPath() == NULL) return 1;

    /* Development starts (port/src/system/options.c and relatives). */
    if (envTextOf(SDL_getenv("XG_BOOT_MODE")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_FIELD")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_PRESET")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_PARTY")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_GAMESTATE")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_MUSIC")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_VERSUS")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_ARENA")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_ARENA_MATCH")) != NULL) return 1;
    if (envIntOf(SDL_getenv("XG_GAUNTLET_AUTOSTART"), -1) >= 0) return 1;
    if (envTextOf(SDL_getenv("XG_MOVIE")) != NULL) return 1;
    if (envIntOf(SDL_getenv("XG_WM_GEAR"), -1) >= 0) return 1;
    if (envIntOf(SDL_getenv("XG_WM_MODE"), -1) >= 0) return 1;
    if (envTextOf(SDL_getenv("XG_WM_PARTY")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_WM_POKE")) != NULL) return 1;
    if (envIntOf(SDL_getenv("XG_WM_POS"), -1) >= 0) return 1;
    if (envIntOf(SDL_getenv("XG_WM_SCENARIO"), -1) >= 0) return 1;
    if (envIntOf(SDL_getenv("XG_WM_VEHICLE"), -1) >= 0) return 1;

    /* Replays and scripted test runs. */
    if (envTextOf(SDL_getenv("XG_SLOWDOWN")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_SLOWDOWN_PAD")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_PAD_SCRIPT")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_PAD_SCRIPT2")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_UI_SCRIPT")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_EXTRAS_SCRIPT")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_CAMERA_SCRIPT")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_TOUCH_SCRIPT")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_STATE_LOAD")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_STATE_SAVE")) != NULL) return 1;
    if (envTextOf(SDL_getenv("XG_STATE_EVERY")) != NULL) return 1;
    if (envIntOf(SDL_getenv("XG_QUIT_AT"), -1) >= 0) return 1;
    return 0;
}
#endif

static int isStandingStill(void) {
#if XG_TEST_HOOKS
    if (A.standingOverride >= 0) return A.standingOverride != 0;
#endif
    if (stateKept != NULL && stateKept()) return 1;
    if (pcArenaPhase != NULL && pcArenaPhase() != ARENA_PHASE_IDLE) return 1;
    int versusTable = 0, versusConfig = 0;
    if (pcVersusPhase != NULL && pcVersusPhase(&versusTable, &versusConfig) != ARENA_PHASE_IDLE) {
        return 1;
    }
    int matchKind = 0;
    if (pcArenaMatchPhase != NULL && pcArenaMatchPhase(&matchKind) != ARENA_PHASE_IDLE) return 1;
    if (pcGauntletState != NULL && pcGauntletState() != PC_GAUNTLET_IDLE) return 1;
    if (pcGauntletLaunchActive != NULL && pcGauntletLaunchActive()) return 1;
    if (netplayActive != NULL && netplayActive()) return 1;
    if (portSceneReplayActive != NULL && portSceneReplayActive()) return 1;
    if (portDebugMenuActive != NULL && portDebugMenuActive()) return 1;
    return 0;
}

AchievementsUnavailable achievementsAvailability(char* detail, size_t detailSize) {
    say(detail, detailSize, "");
#ifdef VERSION_JP
    say(detail, detailSize, "US discs only");
    return ACHIEVEMENTS_UNAVAIL_JP_DISC;
#else
    if (cdDiscIsJapanese != NULL && cdDiscIsJapanese()) {
        say(detail, detailSize, "US discs only");
        return ACHIEVEMENTS_UNAVAIL_JP_DISC;
    }
    if (isAutomatedOrDevRun()) {
        say(detail, detailSize, "disabled in automated or development runs");
        return ACHIEVEMENTS_UNAVAIL_AUTOMATED;
    }
    if (retailMemReady == NULL) {
        say(detail, detailSize, "Not available in this build.");
        return ACHIEVEMENTS_UNAVAIL_NO_SCHEMA;
    }
    char memWhy[200] = "";
    if (!retailMemReady(memWhy, sizeof memWhy)) {
        say(detail, detailSize, memWhy[0] != '\0' ? memWhy : "Not available in this build.");
        return ACHIEVEMENTS_UNAVAIL_NO_SCHEMA;
    }
    const char* httpName = NULL;
    if (!httpReady(&httpName)) {
        say(detail, detailSize, httpName != NULL && httpName[0] != '\0' ? httpName : "HTTPS is not available");
        return ACHIEVEMENTS_UNAVAIL_NO_HTTP;
    }
    return ACHIEVEMENTS_UNAVAIL_NONE;
#endif
}

int achievementsAvailable(char* why, size_t whySize) {
    return achievementsAvailability(why, whySize) == ACHIEVEMENTS_UNAVAIL_NONE;
}

int achievementsSetting(void) {
    if (settingsGet == NULL) return 0;
    const char* v = settingsGet("achievements");
    if (v == NULL || v[0] == '\0') return 0;
    if (SDL_strcasecmp(v, "casual") == 0 || SDL_strcasecmp(v, "on") == 0 || strcmp(v, "1") == 0 ||
        SDL_strcasecmp(v, "true") == 0 || SDL_strcasecmp(v, "yes") == 0) {
        return 1;
    }
    return 0;
}

void achievementsSetSetting(int mode) {
    int on = mode != 0 ? 1 : 0;
    int wasOn = achievementsSetting();
    if (settingsDescribe != NULL) {
        settingsDescribe("achievements", "achievements: off (default) or casual");
    }
    if (settingsSet != NULL) {
        settingsSet("achievements", on ? "casual" : "off");
        /* Carry a new opt-in across a restart before sign-in or an unsuccessful login.
         * A saved Casual setting on its own (including older profiles) starts quietly. */
        if (on && !wasOn) settingsSet("achievements_popup_pending", "1");
        if (!on && settingsUnset != NULL) settingsUnset("achievements_popup_pending");
    }
    if (settingsSave != NULL) {
        settingsSave();
    }
    if (!on) {
        if (achievementsActive()) achievementsShutdown();
        A.statusKind = ACHIEVEMENTS_STATUS_IDLE;
        A.lastError = ACHIEVEMENTS_OK;
    } else if (!A.inSetup && !achievementsActive()) {
        achievementsStartup();
    }
}

static int popupPending(void) {
    if (!achievementsSetting() || settingsUnset == NULL) return 0;
    const char* pending = settingsGet("achievements_popup_pending");
    return pending != NULL && strcmp(pending, "1") == 0;
}

static void popupShown(void) {
    settingsUnset("achievements_popup_pending");
    if (settingsSave != NULL) settingsSave();
}

static void showServiceNotice(uint32_t id, const char* title, const char* description) {
    AchievementsEvent notice = {.type = ACHIEVEMENTS_EVENT_NOTICE, .id = id,
                                .title = title, .description = description};
    A.eventFn(&notice, A.eventUser);
    popupShown();
}

/* A warning can be listed without ever triggering during play. Give it the
 * one opt-in popup on successful load, keeping service text out of the log. */
static void showOptInPopup(void) {
    if (!popupPending()) return;
    AchievementsEntry* entries = NULL;
    int count = A.eventFn != NULL ? achievementsList(&entries) : 0;
    for (int i = 0; i < count; ++i) {
        const AchievementsEntry* entry = &entries[i];
        if (entry->bucket != ACHIEVEMENTS_BUCKET_NOTICE || (!entry->title[0] && !entry->description[0])) continue;
        showServiceNotice(entry->id, entry->title, entry->description);
        achievementsFreeList(entries);
        return;
    }
    achievementsFreeList(entries);
    AchievementsSummary sum;
    if (presentNotice != NULL && achievementsSummary(&sum)) {
        presentNotice(N_("%d of %d achievements (casual)"), (int)sum.unlocked, (int)sum.coreTotal);
        popupShown();
    }
}

static void onManagedLoad(AchievementsResult result, int rawCode, const char* message, void* user) {
    (void)rawCode;
    (void)message;
    (void)user;
    if (result == ACHIEVEMENTS_OK) {
        A.statusKind = ACHIEVEMENTS_STATUS_READY;
        A.lastError = ACHIEVEMENTS_OK;
        showOptInPopup();
    } else {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = result;
    }
}

static void loadManagedGame(void) {
    A.statusKind = ACHIEVEMENTS_STATUS_LOADING_GAME;
    A.lastError = ACHIEVEMENTS_OK;
    if (!achievementsLoadGame(NULL, onManagedLoad, NULL)) {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = ACHIEVEMENTS_ERR_NO_GAME;
    }
}

static void onManagedLogin(AchievementsResult result, int rawCode, const char* message, void* user) {
    (void)rawCode;
    (void)message;
    int saveToken = user != NULL;
    if (result != ACHIEVEMENTS_OK) {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = result;
        return;
    }
    A.keyStatus = ACHIEVEMENTS_KEY_OK;
    if (saveToken) {
        AchievementsUser u;
        if (!achievementsUserInfo(&u) || !achievementsTokenSave(u.username, u.token))
            A.keyStatus = ACHIEVEMENTS_KEY_SAVE_FAILED;
        wipeBytes(&u, sizeof u);
    }
    if (A.inSetup) {
        A.statusKind = ACHIEVEMENTS_STATUS_IDLE;
        A.lastError = ACHIEVEMENTS_OK;
        return;
    }
    loadManagedGame();
}

void achievementsBeginSetup(void) {
    A.inSetup = 1;
}

void achievementsStartup(void) {
    A.inSetup = 0;
    if (!achievementsSetting()) return;
    if (netplayActive != NULL && netplayActive()) return;
    if (A.statusKind == ACHIEVEMENTS_STATUS_SIGNING_IN || A.statusKind == ACHIEVEMENTS_STATUS_LOADING_GAME ||
        A.statusKind == ACHIEVEMENTS_STATUS_READY) return;
    if (achievementsAvailability(NULL, 0) != ACHIEVEMENTS_UNAVAIL_NONE) return;
    if (achievementsSignedIn()) {
        loadManagedGame();
        return;
    }

    char user[128], tok[128];
    if (!achievementsTokenLoad(user, sizeof user, tok, sizeof tok)) {
        wipeBytes(user, sizeof user);
        wipeBytes(tok, sizeof tok);
        return;
    }
    char why[160] = "";
    if (!achievementsInit(why, sizeof why)) {
        wipeBytes(user, sizeof user);
        wipeBytes(tok, sizeof tok);
        return;
    }
    A.statusKind = ACHIEVEMENTS_STATUS_SIGNING_IN;
    A.lastError = ACHIEVEMENTS_OK;
    if (!achievementsLoginToken(user, tok, onManagedLogin, NULL)) {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = ACHIEVEMENTS_ERR_OTHER;
    }
    wipeBytes(user, sizeof user);
    wipeBytes(tok, sizeof tok);
}

int achievementsSignIn(const char* username, const char* password) {
    if (username == NULL || username[0] == '\0' || password == NULL || password[0] == '\0') {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = ACHIEVEMENTS_ERR_INVALID_CREDS;
        return 0;
    }
    if (A.client == NULL) {
        char why[160] = "";
        if (!achievementsInit(why, sizeof why)) {
            A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
            A.lastError = ACHIEVEMENTS_ERR_NOT_READY;
            return 0;
        }
    }
    A.statusKind = ACHIEVEMENTS_STATUS_SIGNING_IN;
    A.lastError = ACHIEVEMENTS_OK;
    if (!achievementsLoginPassword(username, password, onManagedLogin, (void*)1)) {
        A.statusKind = ACHIEVEMENTS_STATUS_ERROR;
        A.lastError = ACHIEVEMENTS_ERR_OTHER;
        return 0;
    }
    return 1;
}

void achievementsSignOut(void) {
    int removed = achievementsTokenDelete();
    /* Retire the old client's award retries even if its key is still on disk. */
    achievementsShutdown();
    A.keyStatus = removed ? ACHIEVEMENTS_KEY_OK : ACHIEVEMENTS_KEY_REMOVE_FAILED;
}

void achievementsStatus(AchievementsStatus* out) {
    if (out == NULL) return;
    memset(out, 0, sizeof *out);
    out->kind = A.statusKind;
    out->lastError = A.lastError;
    out->keyStatus = A.keyStatus;
    out->signedIn = achievementsSignedIn();
    out->gameLoaded = A.client != NULL && rc_client_is_game_loaded(A.client);
    out->hasSavedToken = achievementsTokenExists();
    out->inSetup = A.inSetup;
    if (out->signedIn) {
        const rc_client_user_t* u = rc_client_get_user_info(A.client);
        if (u != NULL && u->username != NULL) {
            snprintf(out->username, sizeof out->username, "%s", u->username);
        }
        out->pendingUnlocks = pendingCountForUser(out->username);
    }
}

/* ---- Memory translation callback ---- */

static void noteRefusedAddress(uint32_t ps1) {
    uint32_t cap = A.refusedCount < MAX_REFUSED_LOG ? A.refusedCount : MAX_REFUSED_LOG;
    for (uint32_t i = 0; i < cap; i++) {
        if (A.refusedAddrs[i] == ps1) return;
    }
    if (A.refusedCount < MAX_REFUSED_LOG) {
        A.refusedAddrs[A.refusedCount] = ps1;
    }
    A.refusedCount++;
    fprintf(stderr, "achievements: address 0x%08x not served\n", (unsigned)ps1);
}

static uint32_t RC_CCONV readMemory(uint32_t address, uint8_t* buffer, uint32_t num_bytes, rc_client_t* client) {
    (void)client;
    if (buffer == NULL || num_bytes == 0) return 0;
    uint32_t ps1;
    if (address < 0x200000u) {
        if (num_bytes > 0x200000u - address) {
            noteRefusedAddress(0x80000000u + address);
            return 0;
        }
        ps1 = 0x80000000u + address;
    } else if (address < 0x200400u) {
        if (num_bytes > 0x200400u - address) {
            noteRefusedAddress((uint32_t)PSX_SCRATCH_BASE + (address - 0x200000u));
            return 0;
        }
        ps1 = (uint32_t)PSX_SCRATCH_BASE + (address - 0x200000u);
    } else {
        noteRefusedAddress(address);
        return 0;
    }
    uint32_t got = A.readFn != NULL ? A.readFn(ps1, buffer, num_bytes) : 0;
    if (got != num_bytes) {
        noteRefusedAddress(ps1);
        return 0;
    }
    return got;
}

/* ---- Badge picture cache (<dataDir>/achievements-badges/<key>.png) ---- */

int achievementsBadgeKeyValid(const char* key) {
    if (key == NULL || key[0] == '\0') return 0;
    size_t n = 0;
    for (; key[n] != '\0'; n++) {
        if (n >= BADGE_KEY_MAX) return 0;
        unsigned char c = (unsigned char)key[n];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return n > 0;
}

static uint32_t readBe32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int isValidBadgePng(const uint8_t* p, size_t n) {
    static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (p == NULL || n < 33 || n > BADGE_MAX_BYTES) return 0;
    if (memcmp(p, SIG, 8) != 0) return 0;
    if (readBe32(p + 8) != 13u || memcmp(p + 12, "IHDR", 4) != 0) return 0;
    uint32_t w = readBe32(p + 16);
    uint32_t h = readBe32(p + 20);
    if (w == 0 || h == 0 || w > 256u || h > 256u) return 0;
    size_t pos = 8;
    while (pos + 12 <= n) {
        uint32_t len = readBe32(p + pos);
        if (len > 0x7FFFFFFFu || len > n - pos - 12) return 0;
        if (memcmp(p + pos + 4, "IEND", 4) == 0) return 1;
        pos += 12u + (size_t)len;
    }
    return 0;
}

static int badgeFilePath(const char* key, char* dirOut, size_t dirCap, char* fileOut, size_t fileCap) {
    if (!achievementsBadgeKeyValid(key)) return 0;
    char dir[1200];
    if (!dataFilePath(BADGE_DIR, dir, sizeof dir)) return 0;
    if (dirOut != NULL && dirCap > 0) {
        int dn = snprintf(dirOut, dirCap, "%s", dir);
        if (dn <= 0 || (size_t)dn >= dirCap) return 0;
    }
    if (fileOut != NULL && fileCap > 0) {
        int fn = snprintf(fileOut, fileCap, "%s/%s.png", dir, key);
        if (fn <= 0 || (size_t)fn >= fileCap) return 0;
    }
    return 1;
}

static BadgeEntry* findBadgeEntry(const char* key, int create) {
    for (int i = 0; i < A.badgeCount; i++) {
        if (strcmp(A.badges[i].key, key) == 0) return &A.badges[i];
    }
    if (!create || A.badgeCount >= BADGE_CACHE_MAX) return NULL;
    BadgeEntry* e = &A.badges[A.badgeCount++];
    memset(e, 0, sizeof *e);
    snprintf(e->key, sizeof e->key, "%s", key);
    return e;
}

static int badgeUrlAllowed(const char* url) {
    if (url == NULL || url[0] == '\0') return 0;
    if (A.host[0] != '\0') {
        size_t hlen = strlen(A.host);
        return strncmp(url, A.host, hlen) == 0 && (url[hlen] == '/' || url[hlen] == '\0');
    }
    return strncmp(url, "https://", 8) == 0;
}

static int achievementImageUrl(const rc_client_achievement_t* ach, int state, char* out, size_t outSize) {
    if (out != NULL && outSize > 0) out[0] = '\0';
    if (ach == NULL || out == NULL || outSize == 0) return 0;
    if (A.host[0] != '\0') {
        const char* given = state == RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED ? ach->badge_url : ach->badge_locked_url;
        if (given != NULL && badgeUrlAllowed(given)) {
            int n = snprintf(out, outSize, "%s", given);
            return n > 0 && (size_t)n < outSize;
        }
        if (ach->badge_name[0] == '\0' || !achievementsBadgeKeyValid(ach->badge_name)) return 0;
        rc_api_host_t apiHost;
        memset(&apiHost, 0, sizeof apiHost);
        apiHost.host = A.host;
        rc_api_fetch_image_request_t imgReq;
        memset(&imgReq, 0, sizeof imgReq);
        imgReq.image_name = ach->badge_name;
        imgReq.image_type = state == RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED ? RC_IMAGE_TYPE_ACHIEVEMENT
                                                                          : RC_IMAGE_TYPE_ACHIEVEMENT_LOCKED;
        rc_api_request_t req;
        memset(&req, 0, sizeof req);
        int ok = 0;
        if (rc_api_init_fetch_image_request_hosted(&req, &imgReq, &apiHost) == RC_OK && req.url != NULL) {
            int n = snprintf(out, outSize, "%s", req.url);
            ok = n > 0 && (size_t)n < outSize;
        }
        rc_api_destroy_request(&req);
        return ok;
    }
    return rc_client_achievement_get_image_url(ach, state, out, outSize) == RC_OK;
}

static void drainBadgeCompleted(void) {
    if (A.lock == NULL) return;
    SDL_LockMutex(A.lock);
    BadgeJob* list = A.badgeDoneHead;
    A.badgeDoneHead = NULL;
    A.badgeDoneTail = NULL;
    SDL_UnlockMutex(A.lock);

    while (list != NULL) {
        BadgeJob* job = list;
        list = job->next;
        if (A.client != NULL && job->generation == A.generation &&
            !atomic_load_explicit(&A.stopping, memory_order_acquire)) {
            BadgeEntry* e = findBadgeEntry(job->key, 1);
            if (e != NULL) {
                if (job->transportOk && job->answer.status == 200 &&
                    isValidBadgePng(job->answer.bytes, job->answer.size)) {
                    char dir[1200], path[1300];
                    int wrote = 0;
                    if (badgeFilePath(job->key, dir, sizeof dir, path, sizeof path)) {
                        (void)SDL_CreateDirectory(dir);
                        wrote = writeFileAtomic(path, job->answer.bytes, job->answer.size);
                    }
                    free(e->memPng);
                    e->memPng = NULL;
                    e->memSize = 0;
                    if (!wrote) {
                        e->memPng = (uint8_t*)malloc(job->answer.size);
                        if (e->memPng != NULL) {
                            memcpy(e->memPng, job->answer.bytes, job->answer.size);
                            e->memSize = job->answer.size;
                        }
                    }
                    e->state = (wrote || e->memPng != NULL) ? ACHIEVEMENTS_BADGE_READY : ACHIEVEMENTS_BADGE_FAILED;
                } else {
                    e->state = ACHIEVEMENTS_BADGE_FAILED;
                }
            }
        }
        freeBadgeJob(job);
    }
}

AchievementsBadgeState achievementsBadgeFetch(const char* key, const char* url, uint8_t** outPng, size_t* outSize) {
    if (outPng != NULL) *outPng = NULL;
    if (outSize != NULL) *outSize = 0;
    drainBadgeCompleted();
    if (!achievementsBadgeKeyValid(key)) return ACHIEVEMENTS_BADGE_FAILED;

    BadgeEntry* e = findBadgeEntry(key, 0);
    if (e != NULL) {
        if (e->state == ACHIEVEMENTS_BADGE_READY && outPng != NULL) {
            if (e->memPng != NULL && e->memSize > 0) {
                uint8_t* copy = (uint8_t*)malloc(e->memSize);
                if (copy != NULL) {
                    memcpy(copy, e->memPng, e->memSize);
                    *outPng = copy;
                    if (outSize != NULL) *outSize = e->memSize;
                }
            } else {
                char path[1300];
                uint8_t* raw = NULL;
                size_t sz = 0;
                if (badgeFilePath(key, NULL, 0, path, sizeof path) &&
                    readRegularFile(path, &raw, &sz, BADGE_MAX_BYTES, 0) && isValidBadgePng(raw, sz)) {
                    *outPng = raw;
                    if (outSize != NULL) *outSize = sz;
                } else {
                    free(raw);
                    e->state = ACHIEVEMENTS_BADGE_FAILED;
                }
            }
        }
        return e->state;
    }

    /* Check disk cache before touching the network. */
    char path[1300];
    if (badgeFilePath(key, NULL, 0, path, sizeof path)) {
        uint8_t* raw = NULL;
        size_t sz = 0;
        if (readRegularFile(path, &raw, &sz, BADGE_MAX_BYTES, 0)) {
            if (isValidBadgePng(raw, sz)) {
                BadgeEntry* added = findBadgeEntry(key, 1);
                if (added != NULL) added->state = ACHIEVEMENTS_BADGE_READY;
                if (outPng != NULL) {
                    *outPng = raw;
                    if (outSize != NULL) *outSize = sz;
                } else {
                    free(raw);
                }
                return ACHIEVEMENTS_BADGE_READY;
            }
            free(raw);
            SDL_RemovePath(path);
        }
    }

    if (A.client == NULL || A.lock == NULL || A.worker == NULL ||
        atomic_load_explicit(&A.stopping, memory_order_acquire)) {
        return ACHIEVEMENTS_BADGE_NONE;
    }

    if (!badgeUrlAllowed(url)) {
        BadgeEntry* failed = findBadgeEntry(key, 1);
        if (failed != NULL) failed->state = ACHIEVEMENTS_BADGE_FAILED;
        return ACHIEVEMENTS_BADGE_FAILED;
    }

    BadgeEntry* slot = findBadgeEntry(key, 1);
    if (slot == NULL) return ACHIEVEMENTS_BADGE_FAILED;

    BadgeJob* job = (BadgeJob*)calloc(1, sizeof *job);
    if (job == NULL) {
        slot->state = ACHIEVEMENTS_BADGE_FAILED;
        return ACHIEVEMENTS_BADGE_FAILED;
    }
    snprintf(job->key, sizeof job->key, "%s", key);
    job->url = dupString(url);
    job->generation = A.generation;
    if (job->url == NULL) {
        freeBadgeJob(job);
        slot->state = ACHIEVEMENTS_BADGE_FAILED;
        return ACHIEVEMENTS_BADGE_FAILED;
    }

    slot->state = ACHIEVEMENTS_BADGE_PENDING;
    SDL_LockMutex(A.lock);
    if (A.badgeTail != NULL) A.badgeTail->next = job;
    else A.badgeHead = job;
    A.badgeTail = job;
    SDL_SignalCondition(A.cond);
    SDL_UnlockMutex(A.lock);
    return ACHIEVEMENTS_BADGE_PENDING;
}

void achievementsBadgeMarkFailed(const char* key) {
    if (!achievementsBadgeKeyValid(key)) return;
    BadgeEntry* e = findBadgeEntry(key, 1);
    if (e != NULL) {
        free(e->memPng);
        e->memPng = NULL;
        e->memSize = 0;
        e->state = ACHIEVEMENTS_BADGE_FAILED;
    }
    char path[1300];
    if (badgeFilePath(key, NULL, 0, path, sizeof path)) {
        SDL_RemovePath(path);
    }
}

/* ---- Background HTTP worker ---- */

static int workerCancelled(void* user) {
    (void)user;
    return atomic_load_explicit(&A.stopping, memory_order_acquire) != 0;
}

static int SDLCALL workerRun(void* unused) {
    (void)unused;
    for (;;) {
        SDL_LockMutex(A.lock);
        while (A.pendingHead == NULL && A.badgeHead == NULL &&
               !atomic_load_explicit(&A.stopping, memory_order_acquire)) {
            SDL_WaitCondition(A.cond, A.lock);
        }
        if (atomic_load_explicit(&A.stopping, memory_order_acquire)) {
            SDL_UnlockMutex(A.lock);
            return 0;
        }
        if (A.pendingHead != NULL) {
            HttpJob* job = A.pendingHead;
            A.pendingHead = job->next;
            if (A.pendingHead == NULL) A.pendingTail = NULL;
            job->next = NULL;
            SDL_UnlockMutex(A.lock);

            HttpRequest req;
            memset(&req, 0, sizeof req);
            req.method = job->postData != NULL ? "POST" : "GET";
            req.url = job->url;
            req.agent = A.userAgent;
            req.type = job->postData != NULL ? job->contentType : NULL;
            req.body = job->postData;
            req.bodySize = job->postData != NULL ? strlen(job->postData) : 0;
            req.limit = HTTP_RESPONSE_LIMIT;
            req.redirects = 0; /* Never follow redirects on requests carrying credentials or tokens. */
            req.download = 0;
            req.cancelled = workerCancelled;

#if XG_TEST_HOOKS
            if (A.host[0] && A.testReply != NULL) {
                const char* json = A.testReply(job->postData);
                if (json != NULL) {
                    job->answer.status = 200;
                    job->answer.bytes = (uint8_t*)SDL_strdup(json);
                    job->answer.size = strlen(json);
                    job->transportOk = job->answer.bytes != NULL;
                }
            } else
#endif
            {
                char why[160] = "";
                job->transportOk = httpSend(&req, &job->answer, why, sizeof why);
            }

            /* Wipe sensitive request material immediately after transfer. */
            wipeString(&job->url);
            wipeString(&job->postData);

            SDL_LockMutex(A.lock);
            if (A.doneTail != NULL) A.doneTail->next = job;
            else A.doneHead = job;
            A.doneTail = job;
            SDL_UnlockMutex(A.lock);
        } else {
            BadgeJob* bjob = A.badgeHead;
            A.badgeHead = bjob->next;
            if (A.badgeHead == NULL) A.badgeTail = NULL;
            bjob->next = NULL;
            SDL_UnlockMutex(A.lock);

            HttpRequest req;
            memset(&req, 0, sizeof req);
            req.method = "GET";
            req.url = bjob->url;
            req.agent = A.userAgent;
            req.limit = BADGE_MAX_BYTES;
            req.redirects = 0;
            req.download = 0;
            req.cancelled = workerCancelled;

            char why[160] = "";
            bjob->transportOk = httpSend(&req, &bjob->answer, why, sizeof why);

            /* Never keep URLs in memory after the transfer ends. */
            wipeString(&bjob->url);

            SDL_LockMutex(A.lock);
            if (A.badgeDoneTail != NULL) A.badgeDoneTail->next = bjob;
            else A.badgeDoneHead = bjob;
            A.badgeDoneTail = bjob;
            SDL_UnlockMutex(A.lock);
        }
    }
}

/* Deliver a terminal non-retryable failure response with events suppressed so
 * rcheevos frees callback_data (and any scheduled_callback_data) cleanly
 * without dereferencing client->game, retrying, or raising spurious UI notices. */
static void deliverAbortResponse(rc_client_server_callback_t callback, void* callbackData) {
    if (callback == NULL) return;
    static const char ABORT_JSON[] = "{\"Success\":false,\"Error\":\"aborted\"}";
    rc_api_server_response_t abortResp;
    memset(&abortResp, 0, sizeof abortResp);
    abortResp.http_status_code = 400;
    abortResp.body = ABORT_JSON;
    abortResp.body_length = sizeof ABORT_JSON - 1;
    A.suppressEvents++;
    callback(&abortResp, callbackData);
    A.suppressEvents--;
}

static void RC_CCONV serverCall(const rc_api_request_t* request, rc_client_server_callback_t callback,
                                void* callback_data, rc_client_t* client) {
    (void)client;
    if (request == NULL || callback == NULL) return;
    if (A.tearingDown) {
        deliverAbortResponse(callback, callback_data);
        return;
    }
    uint32_t awardId = parseAwardIdFromPost(request->post_data);
    if (!enqueueHttpRequest(request, callback, callback_data, awardId, 0)) {
        rc_api_server_response_t resp;
        memset(&resp, 0, sizeof resp);
        resp.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
        callback(&resp, callback_data);
    }
}

static int awardResponseShouldDropPending(const rc_api_server_response_t* resp) {
    if (resp->http_status_code < 200 || resp->http_status_code >= 500 ||
        resp->http_status_code == 401 || resp->http_status_code == 408 || resp->http_status_code == 429) {
        return 0; /* Network error, auth expiry, rate limit or server 5xx: keep for retry. */
    }
    rc_api_award_achievement_response_t ar;
    memset(&ar, 0, sizeof ar);
    int rc = rc_api_process_award_achievement_server_response(&ar, resp);
    int drop = 0;
    if (rc == RC_OK && ar.response.succeeded) {
        drop = 1; /* Confirmed unlocked, or server reported already unlocked. */
    } else if (ar.response.error_message != NULL && resp->http_status_code >= 400 && resp->http_status_code < 500) {
        drop = 1; /* Permanent 4xx rejection (excluding 401/408/429 handled above). */
    }
    rc_api_destroy_award_achievement_response(&ar);
    return drop;
}

/* Account for completed awards even when shutdown precludes delivering the
 * response to the client. Only the game thread processes worker replies. */
static rc_api_server_response_t processReply(const HttpJob* job) {
    rc_api_server_response_t resp = {0};
    if (job->transportOk) {
        resp.http_status_code = job->answer.status;
        resp.body = job->answer.bytes != NULL ? (const char*)job->answer.bytes : "";
        resp.body_length = job->answer.size;
    } else {
        resp.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
    }
    if (job->isReplay) pendingClearInFlight(job->awardId);
    if (job->awardId != 0 && job->transportOk && awardResponseShouldDropPending(&resp)) {
        const rc_client_user_t* u = rc_client_get_user_info(A.client);
        pendingRemoveForUser(job->awardId, u != NULL ? u->username : NULL);
    }
    return resp;
}

static void drainCompleted(void) {
    if (A.lock == NULL) return;
    drainBadgeCompleted();
    SDL_LockMutex(A.lock);
    HttpJob* list = A.doneHead;
    A.doneHead = NULL;
    A.doneTail = NULL;
    SDL_UnlockMutex(A.lock);

    while (list != NULL) {
        HttpJob* job = list;
        list = job->next;
        if (A.client != NULL && job->generation == A.generation &&
            !atomic_load_explicit(&A.stopping, memory_order_acquire)) {
            rc_api_server_response_t resp = processReply(job);
            if (!job->isReplay) {
                /* Guard against upstream rcheevos dereferencing client->game inside
                 * rc_client_award_achievement_callback if the game changed or unloaded while
                 * the award HTTP request was still in flight, while still freeing callback_data. */
                int staleAward = job->awardId != 0 &&
                                 (job->gameGeneration != A.gameGeneration || !rc_client_is_game_loaded(A.client));
                if (job->callback != NULL) {
                    if (staleAward) {
                        deliverAbortResponse(job->callback, job->callbackData);
                    } else {
                        job->callback(&resp, job->callbackData);
                    }
                }
            }
        }
        freeJob(job);
    }
}

/* ---- Event bridge ---- */

static void RC_CCONV onClientEvent(const rc_client_event_t* event, rc_client_t* client) {
    (void)client;
    if (event == NULL || A.suppressEvents > 0) return;

    /* The library also raises triggers for service warnings. It excludes these
     * reserved IDs from the score and never submits them as achievements. */
    if (event->achievement != NULL && event->achievement->id >= ACHIEVEMENT_WARNING_ID_MIN) {
        if (event->type == RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED && A.eventFn != NULL && popupPending()) {
            showServiceNotice(event->achievement->id, event->achievement->title, event->achievement->description);
        }
        return;
    }

    /* Persist every real casual unlock to disk immediately before server confirmation
     * so a crash or shutdown before confirmation can replay it on the next start. */
    if (event->type == RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED && event->achievement != NULL &&
        event->achievement->id > 0 && A.client != NULL) {
        const rc_client_user_t* u = rc_client_get_user_info(A.client);
        const rc_client_game_t* g = rc_client_get_game_info(A.client);
        const char* hash = A.activeHash[0] != '\0' ? A.activeHash : (g != NULL ? g->hash : NULL);
        if (u != NULL && u->username != NULL && hash != NULL) {
            pendingRecord(hash, event->achievement->id, (int64_t)time(NULL), u->username);
        }
    }

    if (A.eventFn == NULL) return;

    AchievementsEvent out;
    memset(&out, 0, sizeof out);
    char badgeUrl[256] = "";

    switch (event->type) {
    case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
        out.type = ACHIEVEMENTS_EVENT_UNLOCKED;
        if (event->achievement != NULL) {
            out.id = event->achievement->id;
            out.points = event->achievement->points;
            out.title = event->achievement->title;
            out.description = event->achievement->description;
            out.badgeName = event->achievement->badge_name;
            if (achievementImageUrl(event->achievement, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, badgeUrl,
                                    sizeof badgeUrl)) {
                out.badgeUrl = badgeUrl;
            }
        }
        break;
    case RC_CLIENT_EVENT_GAME_COMPLETED:
        out.type = ACHIEVEMENTS_EVENT_GAME_COMPLETED;
        break;
    case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:
        out.type = ACHIEVEMENTS_EVENT_CHALLENGE_SHOW;
        if (event->achievement != NULL) {
            out.id = event->achievement->id;
            out.title = event->achievement->title;
            out.badgeName = event->achievement->badge_name;
            if (achievementImageUrl(event->achievement, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, badgeUrl,
                                    sizeof badgeUrl)) {
                out.badgeUrl = badgeUrl;
            }
        }
        break;
    case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_HIDE:
        out.type = ACHIEVEMENTS_EVENT_CHALLENGE_HIDE;
        if (event->achievement != NULL) out.id = event->achievement->id;
        break;
    case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
    case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
        out.type = event->type == RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW
                       ? ACHIEVEMENTS_EVENT_PROGRESS_SHOW
                       : ACHIEVEMENTS_EVENT_PROGRESS_UPDATE;
        if (event->achievement != NULL) {
            out.id = event->achievement->id;
            out.title = event->achievement->title;
            out.badgeName = event->achievement->badge_name;
            out.progress = event->achievement->measured_progress;
            out.progressPercent = event->achievement->measured_percent;
            if (achievementImageUrl(event->achievement, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, badgeUrl,
                                    sizeof badgeUrl)) {
                out.badgeUrl = badgeUrl;
            }
        }
        break;
    case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_HIDE:
        out.type = ACHIEVEMENTS_EVENT_PROGRESS_HIDE;
        break;
    case RC_CLIENT_EVENT_DISCONNECTED:
        out.type = ACHIEVEMENTS_EVENT_DISCONNECTED;
        break;
    case RC_CLIENT_EVENT_RECONNECTED:
        out.type = ACHIEVEMENTS_EVENT_RECONNECTED;
        break;
    case RC_CLIENT_EVENT_SERVER_ERROR:
        out.type = ACHIEVEMENTS_EVENT_SERVER_ERROR;
        if (event->server_error != NULL) {
            out.errorMessage = event->server_error->error_message;
            out.errorCode = event->server_error->result;
            out.id = event->server_error->related_id;
        }
        break;
    default:
        return;
    }

    A.eventFn(&out, A.eventUser);
}

/* ---- Async context tracking ---- */

static AsyncCtx* allocAsync(AchievementsCallback cb, void* user, AsyncKind kind, const char* mediaHash) {
    AsyncCtx* ctx = (AsyncCtx*)calloc(1, sizeof *ctx);
    if (ctx == NULL) return NULL;
    ctx->cb = cb;
    ctx->user = user;
    ctx->generation = A.generation;
    ctx->kind = kind;
    if (mediaHash != NULL) copyLowerHash(ctx->mediaHash, mediaHash);
    ctx->next = A.asyncHead;
    A.asyncHead = ctx;
    return ctx;
}

static void unlinkAsync(AsyncCtx* ctx) {
    AsyncCtx** p = &A.asyncHead;
    while (*p != NULL) {
        if (*p == ctx) {
            *p = ctx->next;
            return;
        }
        p = &(*p)->next;
    }
}

static void applyLoadedProgress(void);

static void RC_CCONV onAsyncDone(int result, const char* error_message, rc_client_t* client, void* userdata) {
    (void)client;
    AsyncCtx* ctx = (AsyncCtx*)userdata;
    if (ctx == NULL) return;
    unlinkAsync(ctx);
    AchievementsCallback cb = ctx->cb;
    void* user = ctx->user;
    uint64_t gen = ctx->generation;
    AsyncKind kind = ctx->kind;
    char hash[33];
    memcpy(hash, ctx->mediaHash, sizeof hash);
    free(ctx);

    if (A.client == NULL || gen != A.generation) return;
    if (result == RC_OK) {
        if (kind == ASYNC_LOGIN) {
            achievementsFlushPending();
        } else {
            memcpy(A.activeHash, hash, sizeof A.activeHash);
            if (kind == ASYNC_LOAD_GAME) {
                pendingPruneAlreadyUnlocked();
                if (A.loadedProgressDeferred) applyLoadedProgress();
            }
        }
    } else if (kind != ASYNC_CHANGE_MEDIA && A.loadedProgressDeferred) {
        clearLoadedProgress();
    }
    if (cb != NULL) {
        cb(mapResult(result), result, error_message != NULL ? error_message : "", user);
    }
}

/* ---- Core initialization ---- */

static int startClient(const char* host, uint32_t (*readFn)(uint32_t, uint8_t*, uint32_t), char* why, size_t whySize) {
    say(why, whySize, "");
    if (A.client != NULL) return 1;

    A.lock = SDL_CreateMutex();
    A.cond = SDL_CreateCondition();
    if (A.lock == NULL || A.cond == NULL) {
        say(why, whySize, "could not create worker synchronization");
        achievementsShutdown();
        return 0;
    }

    rc_client_t* client = rc_client_create(readMemory, serverCall);
    if (client == NULL) {
        say(why, whySize, "could not create achievements client");
        achievementsShutdown();
        return 0;
    }

    /* Casual mode ONLY: immediately disable hardcore and never re-enable it. */
    rc_client_set_hardcore_enabled(client, 0);
    /* Memory reads happen strictly on the game thread inside do_frame / idle. */
    rc_client_set_allow_background_memory_reads(client, 0);
    rc_client_set_unofficial_enabled(client, 0);
    rc_client_set_get_time_millisecs_function(client, clientClockMs);
    rc_client_set_event_handler(client, onClientEvent);
    if (host != NULL && host[0] != '\0') {
        rc_client_set_host(client, host);
        snprintf(A.host, sizeof A.host, "%s", host);
    } else {
        A.host[0] = '\0';
    }

    A.client = client;
    A.generation++;
    A.gameGeneration++;
    A.readFn = readFn != NULL ? readFn : retailMemRead;
    A.activeHash[0] = '\0';
    A.wasStanding = 0;
    A.refusedCount = 0;
    pendingReset();
    clearSavedProgress();
    clearLoadedProgress();
    clearRetryProgress();
    buildUserAgent(client);

    atomic_store_explicit(&A.stopping, 0, memory_order_release);
    A.worker = hostThreadCreate(workerRun, "xg-achievements", NULL);
    if (A.worker == NULL) {
        say(why, whySize, "could not start HTTP worker thread");
        achievementsShutdown();
        return 0;
    }
    return 1;
}

int achievementsInit(char* why, size_t whySize) {
    if (A.client != NULL) {
        say(why, whySize, "");
        return 1;
    }
    if (!achievementsAvailable(why, whySize)) return 0;
    return startClient(NULL, retailMemRead, why, whySize);
}

void achievementsShutdown(void) {
    atomic_store_explicit(&A.stopping, 1, memory_order_release);
    if (A.lock != NULL && A.cond != NULL) {
        SDL_LockMutex(A.lock);
        SDL_BroadcastCondition(A.cond);
        SDL_UnlockMutex(A.lock);
    }
    if (A.worker != NULL) {
        SDL_WaitThread(A.worker, NULL);
        A.worker = NULL;
    }

    /* No more replies can arrive. Honor confirmations since the last poll,
     * then retry storage without submitting any more awards. */
    for (HttpJob* job = A.doneHead; job != NULL; job = job->next) {
        if (A.client != NULL && job->generation == A.generation && job->awardId != 0) processReply(job);
    }
    if (pendingNeedsSave()) pendingSync();
    A.generation++;

    while (A.badgeHead != NULL) {
        BadgeJob* j = A.badgeHead;
        A.badgeHead = j->next;
        freeBadgeJob(j);
    }
    A.badgeTail = NULL;

    while (A.badgeDoneHead != NULL) {
        BadgeJob* j = A.badgeDoneHead;
        A.badgeDoneHead = j->next;
        freeBadgeJob(j);
    }
    A.badgeDoneTail = NULL;
    clearBadgeCache();

    if (A.client != NULL) {
        A.suppressEvents++;
        A.tearingDown = 1;

        /* Unload the game first so rc_client_ping is unscheduled and any in-flight
         * load_state is aborted before draining queued callbacks and scheduled retries. */
        if (rc_client_is_game_loaded(A.client)) rc_client_reset(A.client);
        rc_client_unload_game(A.client);

        while (A.pendingHead != NULL) {
            HttpJob* j = A.pendingHead;
            A.pendingHead = j->next;
            if (A.pendingHead == NULL) A.pendingTail = NULL;
            if (!j->isReplay && j->callback != NULL) {
                deliverAbortResponse(j->callback, j->callbackData);
            }
            freeJob(j);
        }

        while (A.doneHead != NULL) {
            HttpJob* j = A.doneHead;
            A.doneHead = j->next;
            if (A.doneHead == NULL) A.doneTail = NULL;
            if (!j->isReplay && j->callback != NULL) {
                deliverAbortResponse(j->callback, j->callbackData);
            }
            freeJob(j);
        }

        /* Flush any scheduled award retries left in client->state.scheduled_callbacks:
         * with tearingDown set, clientClockMs returns UINT64_MAX and serverCall answers
         * synchronously with a terminal error so rcheevos frees both scheduled_callback_data
         * and callback_data cleanly before rc_client_destroy. */
        rc_client_idle(A.client);

        rc_client_t* c = A.client;
        A.client = NULL;
        rc_client_destroy(c);

        A.tearingDown = 0;
        A.suppressEvents--;
    } else {
        while (A.pendingHead != NULL) {
            HttpJob* j = A.pendingHead;
            A.pendingHead = j->next;
            freeJob(j);
        }
        A.pendingTail = NULL;

        while (A.doneHead != NULL) {
            HttpJob* j = A.doneHead;
            A.doneHead = j->next;
            freeJob(j);
        }
        A.doneTail = NULL;
    }

    while (A.asyncHead != NULL) {
        AsyncCtx* ctx = A.asyncHead;
        A.asyncHead = ctx->next;
        free(ctx);
    }

    if (A.cond != NULL) {
        SDL_DestroyCondition(A.cond);
        A.cond = NULL;
    }
    if (A.lock != NULL) {
        SDL_DestroyMutex(A.lock);
        A.lock = NULL;
    }

    clearSavedProgress();
    clearLoadedProgress();
    clearRetryProgress();
    A.readFn = NULL;
    A.host[0] = '\0';
    A.userAgent[0] = '\0';
    A.activeHash[0] = '\0';
    A.wasStanding = 0;
    A.refusedCount = 0;
    pendingReset();
    A.statusKind = ACHIEVEMENTS_STATUS_IDLE;
    A.lastError = ACHIEVEMENTS_OK;
    A.keyStatus = ACHIEVEMENTS_KEY_OK;
    atomic_store_explicit(&A.stopping, 0, memory_order_release);
    if (uiAchievementsSessionEnded != NULL) uiAchievementsSessionEnded();
}

int achievementsActive(void) {
    return A.client != NULL;
}

int achievementsStandingStill(void) {
    return isStandingStill();
}

const char* achievementsUserAgent(void) {
    return A.userAgent;
}

uint32_t achievementsRefusedCount(void) {
    return A.refusedCount;
}

void achievementsSetEventHandler(AchievementsEventFn fn, void* user) {
    A.eventFn = fn;
    A.eventUser = user;
}

/* ---- Account ---- */

int achievementsLoginPassword(const char* username, const char* password, AchievementsCallback cb, void* user) {
    if (A.client == NULL || username == NULL || username[0] == '\0' || password == NULL || password[0] == '\0') {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_NOT_READY, RC_INVALID_STATE, "client not ready", user);
        return 0;
    }
    AsyncCtx* ctx = allocAsync(cb, user, ASYNC_LOGIN, NULL);
    if (ctx == NULL) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_OTHER, RC_OUT_OF_MEMORY, "out of memory", user);
        return 0;
    }
    rc_client_begin_login_with_password(A.client, username, password, onAsyncDone, ctx);
    return 1;
}

int achievementsLoginToken(const char* username, const char* token, AchievementsCallback cb, void* user) {
    if (A.client == NULL || username == NULL || username[0] == '\0' || token == NULL || token[0] == '\0') {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_NOT_READY, RC_INVALID_STATE, "client not ready", user);
        return 0;
    }
    AsyncCtx* ctx = allocAsync(cb, user, ASYNC_LOGIN, NULL);
    if (ctx == NULL) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_OTHER, RC_OUT_OF_MEMORY, "out of memory", user);
        return 0;
    }
    rc_client_begin_login_with_token(A.client, username, token, onAsyncDone, ctx);
    return 1;
}

void achievementsLogout(void) {
    if (A.client == NULL) {
        clearSavedProgress();
        clearLoadedProgress();
        clearRetryProgress();
        A.gameGeneration++;
        A.activeHash[0] = '\0';
        A.refusedCount = 0;
        return;
    }
    /* Destroy and recreate rc_client_t (preserving host and memory reader for
     * lower-level/test callers) so no scheduled award retry or in-flight job
     * from the previous account can ever submit under a subsequent account. */
    char savedHost[sizeof A.host];
    memcpy(savedHost, A.host, sizeof savedHost);
    uint32_t (*savedReadFn)(uint32_t, uint8_t*, uint32_t) = A.readFn;
    achievementsShutdown();
    char why[160] = "";
    (void)startClient(savedHost[0] != '\0' ? savedHost : NULL, savedReadFn, why, sizeof why);
}

int achievementsSignedIn(void) {
    return A.client != NULL && rc_client_get_user_info(A.client) != NULL;
}

int achievementsUserInfo(AchievementsUser* out) {
    if (out != NULL) memset(out, 0, sizeof *out);
    if (A.client == NULL) return 0;
    const rc_client_user_t* u = rc_client_get_user_info(A.client);
    if (u == NULL) return 0;
    if (out != NULL) {
        if (u->username != NULL) snprintf(out->username, sizeof out->username, "%s", u->username);
        if (u->display_name != NULL) snprintf(out->displayName, sizeof out->displayName, "%s", u->display_name);
        if (u->token != NULL) snprintf(out->token, sizeof out->token, "%s", u->token);
        out->scoreCasual = u->score_softcore;
        out->scoreHardcore = u->score;
    }
    return 1;
}

/* ---- Game and disc media ---- */

static int currentDiscHash(char out[33]) {
    out[0] = '\0';
#if XG_TEST_HOOKS
    if (A.hasDiscHashOverride) {
        memcpy(out, A.discHashOverride, 33);
        return 1;
    }
#endif
    return cdDiscFingerprint != NULL && cdDiscFingerprint(out);
}

static void checkDeferredDisc(const char* hash) {
    if (A.loadedProgressDeferred && (hash == NULL || SDL_strcasecmp(hash, A.deferredHash) != 0)) {
        clearLoadedProgress();
    }
}

int achievementsLoadGame(const char* hash, AchievementsCallback cb, void* user) {
    if (A.client == NULL) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_NOT_READY, RC_INVALID_STATE, "client not ready", user);
        return 0;
    }
    char computed[33];
    const char* useHash = hash;
    if (useHash == NULL || useHash[0] == '\0') {
        if (!currentDiscHash(computed)) {
            clearLoadedProgress();
            if (cb != NULL) cb(ACHIEVEMENTS_ERR_NO_GAME, RC_NO_GAME_LOADED, "could not read disc fingerprint", user);
            return 0;
        }
        useHash = computed;
    }
    if (!validHash(useHash)) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_OTHER, RC_INVALID_STATE, "invalid disc fingerprint", user);
        return 0;
    }

    char lower[33];
    copyLowerHash(lower, useHash);
    clearSavedProgress();
    /* A login can precede the first available disc fingerprint. */
    if (A.loadedProgressDeferred && !A.deferredHash[0]) {
        memcpy(A.deferredHash, lower, sizeof A.deferredHash);
    } else {
        checkDeferredDisc(lower);
    }
    clearRetryProgress();
    A.gameGeneration++;
    A.refusedCount = 0;

    AsyncCtx* ctx = allocAsync(cb, user, ASYNC_LOAD_GAME, lower);
    if (ctx == NULL) {
        clearLoadedProgress();
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_OTHER, RC_OUT_OF_MEMORY, "out of memory", user);
        return 0;
    }
    if (rc_client_is_game_loaded(A.client)) rc_client_reset(A.client);
    rc_client_begin_load_game(A.client, lower, onAsyncDone, ctx);
    return 1;
}

void achievementsUnloadGame(void) {
    clearSavedProgress();
    clearLoadedProgress();
    clearRetryProgress();
    A.gameGeneration++;
    A.activeHash[0] = '\0';
    A.refusedCount = 0;
    if (A.client != NULL) {
        if (rc_client_is_game_loaded(A.client)) rc_client_reset(A.client);
        rc_client_unload_game(A.client);
    }
}

int achievementsChangeMedia(const char* hash, AchievementsCallback cb, void* user) {
    if (A.client == NULL || !validHash(hash)) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_NOT_READY, RC_INVALID_STATE, "client not ready", user);
        return 0;
    }
    char lower[33];
    copyLowerHash(lower, hash);
    checkDeferredDisc(lower);
    AsyncCtx* ctx = allocAsync(cb, user, ASYNC_CHANGE_MEDIA, lower);
    if (ctx == NULL) {
        if (cb != NULL) cb(ACHIEVEMENTS_ERR_OTHER, RC_OUT_OF_MEMORY, "out of memory", user);
        return 0;
    }
    rc_client_begin_change_media(A.client, lower, onAsyncDone, ctx);
    return 1;
}

void achievementsDiscChanged(void) {
    if (A.client == NULL || isStandingStill()) return;
    int loadState = rc_client_get_load_game_state(A.client);
    int noGame = !rc_client_is_game_loaded(A.client) && loadState == RC_CLIENT_LOAD_GAME_STATE_NONE;
    if (noGame && !A.loadedProgressDeferred) return;
    char hash[33];
    if (!currentDiscHash(hash)) {
        checkDeferredDisc(NULL);
        return;
    }
    if (noGame || SDL_strcasecmp(hash, A.activeHash) == 0) {
        checkDeferredDisc(hash);
        return;
    }
    achievementsChangeMedia(hash, NULL, NULL);
}

int achievementsSummary(AchievementsSummary* out) {
    if (out != NULL) memset(out, 0, sizeof *out);
    if (A.client == NULL || !rc_client_is_game_loaded(A.client)) return 0;
    rc_client_user_game_summary_t s;
    memset(&s, 0, sizeof s);
    rc_client_get_user_game_summary(A.client, &s);
    const rc_client_game_t* g = rc_client_get_game_info(A.client);
    if (out != NULL) {
        out->coreTotal = s.num_core_achievements;
        out->unlocked = s.num_unlocked_achievements;
        out->unsupported = s.num_unsupported_achievements;
        out->pointsTotal = s.points_core;
        out->pointsUnlocked = s.points_unlocked;
        out->gameLoaded = 1;
        if (g != NULL) {
            out->gameId = g->id;
            if (g->title != NULL) snprintf(out->gameTitle, sizeof out->gameTitle, "%s", g->title);
            if (g->hash != NULL) snprintf(out->discHash, sizeof out->discHash, "%s", g->hash);
        }
    }
    return 1;
}

int achievementsList(AchievementsEntry** out) {
    if (out != NULL) *out = NULL;
    if (A.client == NULL || out == NULL || !rc_client_is_game_loaded(A.client)) return 0;

    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        A.client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_PROGRESS);
    if (list == NULL) return 0;

    uint32_t total = 0;
    for (uint32_t b = 0; b < list->num_buckets; b++) {
        total += list->buckets[b].num_achievements;
    }
    if (total == 0) {
        rc_client_destroy_achievement_list(list);
        return 0;
    }

    AchievementsEntry* entries = (AchievementsEntry*)calloc(total, sizeof *entries);
    if (entries == NULL) {
        rc_client_destroy_achievement_list(list);
        return 0;
    }

    const rc_client_user_t* curUser = rc_client_get_user_info(A.client);
    const char* curUsername = curUser != NULL ? curUser->username : NULL;
    uint32_t n = 0;
    for (uint32_t b = 0; b < list->num_buckets; b++) {
        const rc_client_achievement_bucket_t* bucket = &list->buckets[b];
        for (uint32_t i = 0; i < bucket->num_achievements; i++) {
            const rc_client_achievement_t* src = bucket->achievements[i];
            AchievementsEntry* dst = &entries[n++];
            dst->id = src->id;
            if (src->title != NULL) snprintf(dst->title, sizeof dst->title, "%s", src->title);
            if (src->description != NULL) snprintf(dst->description, sizeof dst->description, "%s", src->description);
            if (src->id >= ACHIEVEMENT_WARNING_ID_MIN) {
                dst->bucket = ACHIEVEMENTS_BUCKET_NOTICE;
                continue;
            }
            dst->points = src->points;
            dst->state = src->state;
            dst->bucket = bucket->bucket_type;
            if (src->unlocked != 0 && pendingHasForUser(src->id, curUsername)) {
                dst->bucket = ACHIEVEMENTS_BUCKET_UNSYNCED;
            }
            dst->type = src->type;
            dst->unlocked = src->unlocked;
            dst->unlockTime = (int64_t)src->unlock_time;
            dst->measuredPercent = src->measured_percent;
            snprintf(dst->measuredProgress, sizeof dst->measuredProgress, "%s", src->measured_progress);
            snprintf(dst->badgeName, sizeof dst->badgeName, "%s", src->badge_name);
            (void)achievementImageUrl(src, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, dst->badgeUrl, sizeof dst->badgeUrl);
            (void)achievementImageUrl(src, RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE, dst->badgeLockedUrl,
                                      sizeof dst->badgeLockedUrl);
        }
    }

    rc_client_destroy_achievement_list(list);
    *out = entries;
    return (int)n;
}

void achievementsFreeList(AchievementsEntry* list) {
    free(list);
}

/* ---- Frame, idle, reset and progress ---- */

static void snapshotProgress(void) {
    clearSavedProgress();
    if (A.client == NULL || !rc_client_is_game_loaded(A.client)) return;
    size_t sz = rc_client_progress_size(A.client);
    if (sz == 0) return;
    uint8_t* buf = (uint8_t*)malloc(sz);
    if (buf == NULL) return;
    if (rc_client_serialize_progress_sized(A.client, buf, sz) == RC_OK) {
        A.savedProgress = buf;
        A.savedProgressSize = sz;
        A.hasSavedProgress = 1;
    } else {
        free(buf);
    }
}

void achievementsVBlank(uint32_t ended) {
    (void)ended;
    if (A.client == NULL) return;
    drainCompleted();
    if (A.client == NULL) return;

    int standing = isStandingStill();
    if (!A.wasStanding && standing) {
        snapshotProgress();
        A.wasStanding = 1;
    } else if (A.wasStanding && !standing) {
        A.wasStanding = 0;
        if (retailMemForget != NULL) retailMemForget();
        if (rc_client_is_game_loaded(A.client)) {
            if (A.hasSavedProgress) {
                rc_client_deserialize_progress_sized(A.client, A.savedProgress, A.savedProgressSize);
                clearSavedProgress();
            } else {
                rc_client_reset(A.client);
            }
        }
    }

    if (standing) {
        rc_client_idle(A.client);
    } else {
        rc_client_do_frame(A.client);
    }
}

void achievementsIdle(void) {
    if (A.client == NULL) return;
    drainCompleted();
    if (A.client != NULL) rc_client_idle(A.client);
}

void achievementsPoll(void) {
    achievementsIdle();
}

void achievementsReset(void) {
    if (A.client == NULL) return;
    if (stateKept != NULL && stateKept()) return;
    clearSavedProgress();
    clearLoadedProgress();
    clearRetryProgress();
    rc_client_reset(A.client);
    A.wasStanding = isStandingStill();
}

size_t achievementsProgressSize(void) {
    if (A.client == NULL || !rc_client_is_game_loaded(A.client)) return 0;
    return rc_client_progress_size(A.client);
}

int achievementsSaveProgress(uint8_t* out, size_t size) {
    if (A.client == NULL || out == NULL || size == 0 || !rc_client_is_game_loaded(A.client)) return 0;
    return rc_client_serialize_progress_sized(A.client, out, size) == RC_OK;
}

int achievementsRestoreProgress(const uint8_t* data, size_t size) {
    if (A.client == NULL || !rc_client_is_game_loaded(A.client)) return 0;
    clearSavedProgress();
    if (data == NULL || size == 0) {
        return rc_client_deserialize_progress_sized(A.client, NULL, 0) == RC_OK;
    }
    return rc_client_deserialize_progress_sized(A.client, data, size) == RC_OK;
}

/* ---- Save-state, rewind, and battle-retry hooks ---- */

void achievementsStateIo(XgState* s) {
    /* A photo has no gameplay ticks. Keep the live counters and any
     * progress waiting for sign-in, even if the set loads while paused. */
    if (photoActive != NULL && photoActive()) return;
    if (s == NULL || xgStateSaving == NULL || xgStateLoading == NULL || xgStateOptionalIo == NULL) return;

    if (xgStateSaving(s)) {
        if (A.client == NULL || !rc_client_is_game_loaded(A.client)) {
            (void)xgStateOptionalIo(s, "progress", NULL, 0, ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, NULL);
            return;
        }
        if (A.wasStanding && A.hasSavedProgress && A.savedProgress != NULL && A.savedProgressSize > 0) {
            (void)xgStateOptionalIo(s, "progress", A.savedProgress, A.savedProgressSize,
                                    ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, NULL);
            return;
        }
        size_t sz = achievementsProgressSize();
        if (sz == 0 || sz > ACHIEVEMENTS_MAX_PROGRESS_BYTES) {
            (void)xgStateOptionalIo(s, "progress", NULL, 0, ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, NULL);
            return;
        }
        uint8_t* buf = (uint8_t*)malloc(sz);
        if (buf != NULL && achievementsSaveProgress(buf, sz)) {
            (void)xgStateOptionalIo(s, "progress", buf, sz, ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, NULL);
        } else {
            (void)xgStateOptionalIo(s, "progress", NULL, 0, ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, NULL);
        }
        free(buf);
        return;
    }

    if (xgStateLoading(s)) {
        clearLoadedProgress();
        uint8_t* data = NULL;
        size_t sz = 0;
        if (xgStateOptionalIo(s, "progress", NULL, 0, ACHIEVEMENTS_MAX_PROGRESS_BYTES, &data, &sz)) {
            A.loadedProgress = data;
            A.loadedProgressSize = sz;
        }
        return;
    }

    /* MODE_VERIFY: validate optional chunk without mutating client state. */
    size_t sz = 0;
    (void)xgStateOptionalIo(s, "progress", NULL, 0, ACHIEVEMENTS_MAX_PROGRESS_BYTES, NULL, &sz);
}

static void applyLoadedProgress(void) {
    uint8_t* data = A.loadedProgress;
    size_t sz = A.loadedProgressSize;
    A.loadedProgress = NULL;
    clearLoadedProgress();

    /* An absent or unusable chunk resets stale hit counters. */
    if (data == NULL || sz == 0 || !achievementsRestoreProgress(data, sz)) {
        (void)achievementsRestoreProgress(NULL, 0);
    }
    free(data);
    A.wasStanding = isStandingStill();
    if (A.wasStanding) snapshotProgress();
}

void achievementsStateLoaded(void) {
    if (photoActive != NULL && photoActive()) return; /* still the same battle and retry checkpoint */
    clearRetryProgress();
    if (A.client != NULL && rc_client_is_game_loaded(A.client)) {
        applyLoadedProgress();
        return;
    }

    /* The game thread keeps the completed load's buffer until the matching
     * set activates. A later LOAD replaces it, even if its chunk is absent. */
    if (A.client != NULL && A.loadedProgress != NULL && A.loadedProgressSize > 0) {
        for (const AsyncCtx* ctx = A.asyncHead; ctx != NULL; ctx = ctx->next) {
            if (ctx->kind == ASYNC_LOGIN) {
                (void)currentDiscHash(A.deferredHash);
            } else if (ctx->kind == ASYNC_LOAD_GAME &&
                       rc_client_get_load_game_state(A.client) != RC_CLIENT_LOAD_GAME_STATE_NONE) {
                memcpy(A.deferredHash, ctx->mediaHash, sizeof A.deferredHash);
            } else {
                continue;
            }
            A.loadedProgressDeferred = 1;
            return;
        }
    }
    clearLoadedProgress();
}

void achievementsBattleCheckpoint(int enabled) {
    clearRetryProgress();
    if (!enabled || A.client == NULL || isStandingStill() || !rc_client_is_game_loaded(A.client)) return;
    size_t sz = achievementsProgressSize();
    if (sz == 0 || sz > ACHIEVEMENTS_MAX_PROGRESS_BYTES) return;
    uint8_t* buf = (uint8_t*)malloc(sz);
    if (buf == NULL) return;
    if (achievementsSaveProgress(buf, sz)) {
        A.retryProgress = buf;
        A.retryProgressSize = sz;
        A.hasRetryProgress = 1;
    } else {
        free(buf);
    }
}

void achievementsBattleRetry(void) {
    if (A.client == NULL || isStandingStill() || !rc_client_is_game_loaded(A.client)) return;
    if (A.hasRetryProgress && A.retryProgress != NULL && A.retryProgressSize > 0) {
        /* Keep retryProgress intact so repeated retries of the same battle also restore cleanly. */
        if (!achievementsRestoreProgress(A.retryProgress, A.retryProgressSize)) {
            (void)achievementsRestoreProgress(NULL, 0);
        }
    } else {
        (void)achievementsRestoreProgress(NULL, 0);
    }
}

/* ---- Local test harness hooks (XG_TEST_HOOKS only; absent from XG_DIST) ---- */

#if XG_TEST_HOOKS
static int isLocalTestHost(const char* host) {
    static const char PREFIX[] = "http://127.0.0.1:";
    if (host == NULL || strncmp(host, PREFIX, sizeof PREFIX - 1) != 0) return 0;
    const char* p = host + sizeof PREFIX - 1;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 5) {
        p++;
        digits++;
    }
    return digits > 0 && (*p == '\0' || (*p == '/' && p[1] == '\0'));
}

int achievementsInitForTest(const char* localHost, AchievementsReadFn readFn, char* why, size_t whySize) {
    say(why, whySize, "");
    if (!envTestFlagOf(SDL_getenv("XG_HTTP_LOCAL"))) {
        say(why, whySize, "XG_HTTP_LOCAL is not set");
        return 0;
    }
    if (!isLocalTestHost(localHost)) {
        say(why, whySize, "test host must be http://127.0.0.1:<port>");
        return 0;
    }
    const char* httpName = NULL;
    if (!httpReady(&httpName)) {
        say(why, whySize, httpName != NULL && httpName[0] != '\0' ? httpName : "HTTPS is not available");
        return 0;
    }
    return startClient(localHost, readFn != NULL ? readFn : retailMemRead, why, whySize);
}

void achievementsSetStandingStillForTest(int overrideMode) {
    A.standingOverride = overrideMode;
}

void achievementsSetDiscHashForTest(const char* hash) {
    if (hash != NULL && validHash(hash)) {
        copyLowerHash(A.discHashOverride, hash);
        A.hasDiscHashOverride = 1;
    } else {
        A.discHashOverride[0] = '\0';
        A.hasDiscHashOverride = 0;
    }
}

int achievementsHardcoreEnabledForTest(void) {
    return A.client != NULL ? rc_client_get_hardcore_enabled(A.client) : 0;
}

void achievementsSetDataDirForTest(const char* dir) {
    if (dir != NULL && dir[0] != '\0') {
        snprintf(A.testDataDir, sizeof A.testDataDir, "%s", dir);
    } else {
        A.testDataDir[0] = '\0';
    }
    pendingReset();
    clearBadgeCache();
}

void achievementsSetTokenReadOnlyForTest(int readOnly) {
    A.tokenReadOnly = readOnly;
}

void achievementsSetFileFailuresForTest(int failRead, int failWrite) {
    A.failFileRead = failRead;
    A.failFileWrite = failWrite;
}

void achievementsSetReplyForTest(AchievementsReplyFn reply) {
    if (A.worker == NULL) A.testReply = reply;
}
#endif
