/* Exercise the Windows paths without a scanner, a network share or a
 * second process. Only the timings, errors and names at the API matter. */
#include <SDL3/SDL.h>
#include <string.h>
#include <wchar.h>

static int checks, failures;
#include "test/check.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
typedef unsigned long DWORD;
enum { MAX_PATH = 260, MOVEFILE_REPLACE_EXISTING = 1, ERROR_ACCESS_DENIED = 5, ERROR_SHARING_VIOLATION = 32,
       ERROR_LOCK_VIOLATION = 33, ERROR_ALREADY_EXISTS = 183, ERROR_USER_MAPPED_FILE = 1224,
       ERROR_WRITE_PROTECT = 19, ERROR_DISK_FULL = 112, ERROR_HANDLE_DISK_FULL = 39, ERROR_FILENAME_EXCED_RANGE = 206 };
static int wideName(const char* src, wchar_t* dest, int size) {
    int n = (int)strlen(src) + 1;
    if (dest && size >= n) {
        for (int i = 0; i < n; ++i) dest[i] = (unsigned char)src[i];
    }
    return n;
}
#define MultiByteToWideChar(cp, flags, src, length, dest, size) wideName(src, dest, size)
#endif

static unsigned waits, calls, busy;
static DWORD failure, expectedFlags;
static DWORD fullPath(const wchar_t* path, DWORD cap, wchar_t* out, wchar_t** last) {
    (void)last;
    DWORD n = (DWORD)wcslen(path);
    if (cap <= n) return n + 1;
    for (DWORD i = 0; i <= n; i++) out[i] = path[i] == L'/' ? L'\\' : path[i];
    return n;
}

static int move(const wchar_t* from, const wchar_t* to, DWORD flags) {
    EXPECT(!wcscmp(from, L"new") && !wcscmp(to, L"slot") && flags == expectedFlags);
    return ++calls > busy;
}
#define GetFullPathNameW fullPath
#define MoveFileExW move
#define GetLastError() failure
#define SDL_Delay(ms) (waits += (ms))
#include "system/winfile.h"

static void checkMove(DWORD flags, DWORD error, unsigned held, int expectSuccess) {
    calls = waits = 0;
    failure = error;
    busy = held;
    expectedFlags = flags;
    EXPECT(!!writeMove("new", "slot", flags) == expectSuccess);
    if (expectSuccess) {
        EXPECT(calls == held + 1 && waits > 0 && waits <= 1100);
    } else if (error == ERROR_ALREADY_EXISTS || error == ERROR_WRITE_PROTECT || error == ERROR_DISK_FULL) {
        EXPECT(calls == 1 && waits == 0);
    } else {
        EXPECT(calls > 1 && waits >= 900 && waits <= 1100);
    }
}

static void checkPath(const char* root, const wchar_t* prefix) {
    char name[400];
    snprintf(name, sizeof name, "%s/%0120d/%0104d/slot10.xgs.new.saving.1234.1234567890.tmp", root, 1, 2);
    wchar_t* path = writeWidePath(name);
    EXPECT(path && !wcsncmp(path, prefix, wcslen(prefix)));
    EXPECT(path && !wcschr(path, L'/') && wcsstr(path, L"\\slot10.xgs.new.saving.1234.1234567890.tmp"));
    SDL_free(path);
}

int main(void) {
    checkPath("C:", L"\\\\?\\C:\\");
    checkPath("//server/share", L"\\\\?\\UNC\\server\\share\\");
    checkMove(0, ERROR_SHARING_VIOLATION, 3, 1);
    checkMove(MOVEFILE_REPLACE_EXISTING, ERROR_ACCESS_DENIED, 2, 1);
    checkMove(MOVEFILE_REPLACE_EXISTING, ERROR_LOCK_VIOLATION, 100, 0);
    EXPECT(errno == EBUSY);
    checkMove(MOVEFILE_REPLACE_EXISTING, ERROR_ACCESS_DENIED, 100, 0);
    EXPECT(errno == EACCES);
    checkMove(MOVEFILE_REPLACE_EXISTING, ERROR_WRITE_PROTECT, 1, 0);
    EXPECT(errno == EROFS);
    checkMove(MOVEFILE_REPLACE_EXISTING, ERROR_DISK_FULL, 1, 0);
    EXPECT(errno == ENOSPC);
    checkMove(0, ERROR_ALREADY_EXISTS, 1, 0);
    printf("winfiletest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
