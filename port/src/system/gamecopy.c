/* Another copy of the game on this machine (gamecopy.h). */

#define _DEFAULT_SOURCE 1 /* readlink under a strict -std= */
#include "gamecopy.h"

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600 /* QueryFullProcessImageName: Vista and later */
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

#define PATH_ROOM 2048

static const wchar_t* fileName(const wchar_t* path) {
    const wchar_t* name = path;
    for (const wchar_t* c = path; *c != L'\0'; c++) {
        if (*c == L'\\' || *c == L'/') name = c + 1;
    }
    return name;
}

int gameCopyRuns(long process) {
    wchar_t own[PATH_ROOM], other[PATH_ROOM];
    if (process <= 0 || (DWORD)process == GetCurrentProcessId()) return 0;
    DWORD n = GetModuleFileNameW(NULL, own, PATH_ROOM);
    if (n == 0 || n >= PATH_ROOM) return 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)process);
    if (h == NULL) return 0;
    DWORD code = 0, size = PATH_ROOM;
    /* (an ended process can still be opened while something holds a handle of it) */
    int same = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE && QueryFullProcessImageNameW(h, 0, other, &size) &&
               _wcsicmp(fileName(own), fileName(other)) == 0;
    CloseHandle(h);
    return same;
}

#elif defined(__ANDROID__)

int gameCopyRuns(long process) {
    (void)process;
    return 0;
}

#else

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#elif defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/sysctl.h>
#endif

/* The executable of a process that runs, as the system names it: 0 when there is none. */
static int executable(long process, char* out, size_t size) {
#if defined(__APPLE__)
    int n = proc_pidpath((int)process, out, (uint32_t)size);
    return n > 0 && (size_t)n < size;
#elif defined(__FreeBSD__)
    const int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, (int)process};
    size_t n = size;
    return sysctl(mib, 4, out, &n, NULL, 0) == 0 && n > 1;
#else
    char link[64];
    snprintf(link, sizeof link, "/proc/%ld/exe", process);
    ssize_t n = readlink(link, out, size - 1); /* (nothing for one that has ended and is not yet collected) */
    if (n <= 0) return 0;
    out[n] = '\0';
    /* its file replaced while it runs, as an update does */
    static const char gone[] = " (deleted)";
    size_t cut = sizeof gone - 1;
    if ((size_t)n > cut && strcmp(out + n - cut, gone) == 0) out[(size_t)n - cut] = '\0';
    return 1;
#endif
}

static const char* fileName(const char* path) {
    const char* slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

int gameCopyRuns(long process) {
    char own[4096], other[4096];
    if (process <= 0 || process == (long)getpid()) return 0;
    return executable((long)getpid(), own, sizeof own) && executable(process, other, sizeof other) &&
           strcmp(fileName(own), fileName(other)) == 0;
}

#endif
