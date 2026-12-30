#ifndef PORT_SYSTEM_WINFILE_H
#define PORT_SYSTEM_WINFILE_H

#include <errno.h>
#include <string.h>

/* Keep the same error classes as _wopen for a failed lock, flush or move. */
static inline int writeWindowsError(DWORD error) {
    switch (error) {
    case ERROR_ACCESS_DENIED: return EACCES;
    case ERROR_WRITE_PROTECT: return EROFS;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return ENOSPC;
    case ERROR_FILENAME_EXCED_RANGE: return ENAMETOOLONG;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_USER_MAPPED_FILE: return EBUSY;
    default: return EIO;
    }
}

/* Windows file names and moves for filewrite.h. The test supplies these
 * calls on other systems too. */
static inline wchar_t* writeWidePath(const char* path) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (!n) return NULL;
    wchar_t* wide = SDL_malloc((size_t)n * sizeof *wide);
    if (wide && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, n)) {
        SDL_free(wide);
        return NULL;
    }
    /* A staging suffix may cross MAX_PATH even if the final path fits.
     * The extended syntax takes absolute paths and backslashes only. */
    if (!wide || (n > 4 && wide[0] == L'\\' && wide[1] == L'\\' &&
                  (wide[2] == L'?' || wide[2] == L'.') && wide[3] == L'\\')) return wide;
    DWORD size = GetFullPathNameW(wide, 0, NULL, NULL);
    if (size <= MAX_PATH) return wide;
    wchar_t* out = SDL_malloc((size + 8) * sizeof *out);
    DWORD len = out ? GetFullPathNameW(wide, size, out + 8, NULL) : 0;
    SDL_free(wide);
    if (!len || len >= size) {
        SDL_free(out);
        return NULL;
    }
    if (out[8] == L'\\' && out[9] == L'\\') {
        memmove(out + 8, out + 10, (len - 1) * sizeof *out);
        memcpy(out, L"\\\\?\\UNC\\", 8 * sizeof *out);
    } else {
        memmove(out + 4, out + 8, (len + 1) * sizeof *out);
        memcpy(out, L"\\\\?\\", 4 * sizeof *out);
    }
    return out;
}

static inline int writeMove(const char* from, const char* to, DWORD flags) {
    wchar_t *src = writeWidePath(from), *dest = writeWidePath(to);
    int ok = 0, moveError = EINVAL;
    /* A scanner or another copy may temporarily have the file open
     * without delete sharing. Never change the no-replace flag on retry. */
    unsigned waited = 0, delay = 10;
    while (src && dest) {
        if (MoveFileExW(src, dest, flags)) {
            ok = 1;
            break;
        }
        DWORD error = GetLastError();
        if (waited >= 1000 || (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION &&
                               error != ERROR_ACCESS_DENIED && error != ERROR_USER_MAPPED_FILE)) {
            moveError = writeWindowsError(error);
            SDL_SetError("cannot move file (Windows error %lu)", (unsigned long)error);
            break;
        }
        delay = SDL_min(delay, 1000 - waited);
        SDL_Delay(delay);
        waited += delay;
        delay = SDL_min(160u, delay * 2);
    }
    SDL_free(src);
    SDL_free(dest);
    if (!ok) errno = moveError;
    return ok;
}
#endif
