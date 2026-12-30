#ifndef PORT_SYSTEM_FILEWRITE_H
#define PORT_SYSTEM_FILEWRITE_H

/* Sibling files for a write. Lock a stable name, never the file being
 * replaced. Leave the lock file in place. A crash drops the OS lock. */
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
typedef HANDLE WriteLock;
#define WRITE_UNLOCKED INVALID_HANDLE_VALUE

#include "winfile.h"
#else
#include <unistd.h>
#ifdef __ANDROID__
#include <linux/fs.h>
#endif
typedef int WriteLock;
#define WRITE_UNLOCKED (-1)
#endif

/* POSIX record locks belong to the process. Finish the previous writer
 * in this process before taking another lock on the same file. Shares
 * without a lock service can still save via exclusive staging files.
 * Only allow this for saves, never for the pending achievement queue. */
static inline int writeLock(WriteLock* held, const char* path, int allowUnsupported) {
#ifdef _WIN32
    wchar_t* wide = writeWidePath(path);
    if (!wide) {
        errno = EINVAL;
        return 0;
    }
    *held = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (*held == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        SDL_free(wide);
        errno = writeWindowsError(error);
        return 0;
    }
    SDL_free(wide);
    OVERLAPPED offset = {0};
    if (LockFileEx(*held, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset)) return 1;
    DWORD error = GetLastError();
    CloseHandle(*held);
    *held = WRITE_UNLOCKED;
    errno = writeWindowsError(error);
    return allowUnsupported && (error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION ||
                                error == ERROR_CALL_NOT_IMPLEMENTED);
#else
    *held = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (*held < 0) return 0;
    struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET, .l_len = 1};
    while (fcntl(*held, F_SETLKW, &lock) != 0) {
        if (errno == EINTR) continue;
        int error = errno;
        close(*held);
        *held = WRITE_UNLOCKED;
        errno = error;
        return allowUnsupported && (error == ENOLCK || error == EOPNOTSUPP || error == ENOTSUP || error == ENOSYS);
    }
    return 1;
#endif
}

static inline void writeUnlock(WriteLock held) {
    if (held == WRITE_UNLOCKED) return;
#ifdef _WIN32
    OVERLAPPED offset = {0};
    UnlockFileEx(held, 0, 1, 0, &offset);
    CloseHandle(held);
#else
    close(held);
#endif
}

static inline int writeReplace(const char* from, const char* to) {
#ifdef _WIN32
    return writeMove(from, to, MOVEFILE_REPLACE_EXISTING);
#else
    return SDL_RenamePath(from, to);
#endif
}

static inline void writeRemoveStage(const char* path) {
#ifdef _WIN32
    wchar_t* wide = writeWidePath(path);
    if (wide) DeleteFileW(wide);
    SDL_free(wide);
#else
    SDL_RemovePath(path);
#endif
}

/* Only a successful create gives the caller a name it may later remove. */
static inline FILE* writeExclusive(const char* path, int mode) {
#ifdef _WIN32
    (void)mode;
    wchar_t* wide = writeWidePath(path);
    if (!wide) {
        errno = EINVAL;
        return NULL;
    }
    int fd = _wopen(wide, _O_WRONLY | _O_BINARY | _O_CREAT | _O_EXCL | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
    int error = errno;
    SDL_free(wide);
    if (fd < 0) {
        errno = error;
        return NULL;
    }
    FILE* f = _fdopen(fd, "wb");
    if (!f) _close(fd);
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode);
    if (fd < 0) return NULL;
    FILE* f = fdopen(fd, "wb");
    if (!f) close(fd);
#endif
    if (!f) writeRemoveStage(path);
    return f;
}

/* Keep short siblings in the same directory, including a Windows
 * path relative to the current directory on another drive. */
static inline size_t writeFolderLength(const char* path) {
    const char* sep = strrchr(path, '/');
#ifdef _WIN32
    const char* backslash = strrchr(path, '\\');
    if (backslash && (!sep || backslash > sep)) sep = backslash;
    if (!sep && path[0] && path[1] == ':') return 2;
#endif
    return sep ? (size_t)(sep + 1 - path) : 0;
}

/* A unique name in the destination folder, even when two writers are
 * packing the same file. A collision fails without touching that file. */
enum { WRITE_SUFFIX = 48 };
static inline FILE* writeStage(const char* path, char* tmp, size_t size, int mode) {
#ifdef _WIN32
    unsigned long pid = GetCurrentProcessId();
#else
    unsigned long pid = (unsigned long)getpid();
#endif
    int n = snprintf(tmp, size, "%s.%lu.%llu.tmp", path, pid, (unsigned long long)SDL_GetPerformanceCounter());
    /* A component near NAME_MAX may only have room for the old .tmp
     * suffix. Keep the directory and use an exclusive short sibling. */
    size_t at = writeFolderLength(path);
    FILE* f = NULL;
    if (n > 0 && (size_t)n < size) {
        int shorter = (size_t)n - at > 255;
        if (!shorter) f = writeExclusive(tmp, mode);
        if (shorter || (!f && errno == ENAMETOOLONG)) {
            n = snprintf(tmp + at, size - at, "%08x.tmp", (unsigned)(pid ^ SDL_GetPerformanceCounter()));
            if (n > 0 && (size_t)n < size - at && strcmp(tmp, path)) f = writeExclusive(tmp, mode);
        }
    }
    if (!f) tmp[0] = '\0';
    return f;
}

/* Publish a finished file without replacing anything, even if the name
 * was taken since we chose it. Android app storage forbids hard links. */
static inline int writePublishNew(const char* from, const char* to) {
#ifdef _WIN32
    return writeMove(from, to, 0);
#else
#if defined(__linux__) && defined(_GNU_SOURCE) && defined(RENAME_NOREPLACE) && \
    (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
    if (renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0) return 1;
    if (errno == EEXIST || errno == EXDEV) return 0;
#endif
    /* FreeBSD or a filesystem without exclusive rename. Once linked,
     * the complete file belongs to the destination even if cleanup fails. */
    if (link(from, to) != 0) return 0;
    unlink(from);
    return 1;
#endif
}

static inline int writeFlushClose(FILE* f) {
    int ok = fflush(f) == 0 && !ferror(f);
#ifdef _WIN32
    if (ok && !FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f)))) {
        errno = writeWindowsError(GetLastError());
        ok = 0;
    }
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    int error = errno;
    int closed = fclose(f) == 0;
    if (!ok) errno = error;
    return closed && ok;
}
#endif
