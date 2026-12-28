/* A web page in the browser, a folder in the file manager (openurl.h). */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "env.h"
#include "gamestack.h"
#include "openurl.h"

/* The call under way: gamestack.h takes a function without arguments. */
static struct {
    const char* address;
    int opened;
} call;

static void openNow(void) {
    call.opened = SDL_OpenURL(call.address);
}

/* what: the address as a message has it. */
static int openAddress(const char* address, const char* what) {
    if (envFlagOf(SDL_getenv("XG_HEADLESS"))) {
        fprintf(stderr, "open: %s (not opened: XG_HEADLESS)\n", address);
        return 1;
    }
    call.address = address;
    gameStackForJava(openNow); /* (on Android it starts an activity) */
    if (!call.opened) fprintf(stderr, "open: cannot open %s: %s\n", what, SDL_GetError());
    return call.opened;
}

int openWebAddress(const char* address) {
    /* The system starts whatever a text names, a program too, and the release page's comes from a file. */
    if (strncmp(address, "https://", 8) != 0) {
        fprintf(stderr, "open: %s is no web address\n", address);
        SDL_SetError("not a web address");
        return 0;
    }
    char page[200]; /* without what comes after it for a form's fields */
    snprintf(page, sizeof page, "%.*s", (int)strcspn(address, "?"), address);
    return openAddress(address, page);
}

#ifdef _WIN32
/* C:dir uses that drive's working directory and \dir the current root. Ask Windows
 * about both in UTF-16 so a name outside the local code page survives the trip. */
static char* windowsFullPath(const char* path) {
    wchar_t* wide = (wchar_t*)SDL_iconv_string("UTF-16LE", "UTF-8", path, strlen(path) + 1);
    DWORD size = wide != NULL ? GetFullPathNameW(wide, 0, NULL, NULL) : 0;
    wchar_t* full = size ? SDL_malloc(size * sizeof *full) : NULL;
    DWORD n = full != NULL ? GetFullPathNameW(wide, size, full, NULL) : 0;
    char* result = NULL;
    if (n > 0 && n < size) {
        result = SDL_iconv_string("UTF-8", "UTF-16LE", (const char*)full, (n + 1) * sizeof *full);
    }
    SDL_free(full);
    SDL_free(wide);
    if (result == NULL) SDL_SetError("cannot get the full Windows path");
    return result;
}
#endif

static bool separator(char c, int windows) {
    return c == '/' || (windows && c == '\\');
}

static bool uncPath(const char* path) {
    return separator(path[0], 1) && separator(path[1], 1);
}

static char* fromWorkingDirectory(const char* path, int windows) {
    char* cwd = SDL_GetCurrentDirectory(); /* UTF-8, with the separator at the end */
    if (cwd == NULL) return NULL;
    while (path[0] == '.' && separator(path[1], windows)) path += 2;
    char* full;
    int n = SDL_asprintf(&full, "%s%s", cwd, path);
    SDL_free(cwd);
    if (n < 0) {
        SDL_OutOfMemory();
        return NULL;
    }
    return full;
}

static int openFolderFor(const char* path, int windows) {
    bool drive = windows && SDL_isalpha((unsigned char)path[0]) && path[1] == ':';
    bool absolute = windows ? uncPath(path) || (drive && separator(path[2], 1)) : path[0] == '/';
    char* full = NULL;
    if (!absolute) {
#ifdef _WIN32
        if (windows && (drive || separator(path[0], 1))) full = windowsFullPath(path);
        else
#endif
            full = fromWorkingDirectory(path, windows);
        if (full == NULL) {
            fprintf(stderr, "open: cannot resolve %s: %s\n", path, SDL_GetError());
            return 0;
        }
    }
    char* address = openFolderAddress(full != NULL ? full : path, windows);
    SDL_free(full);
    int opened = address != NULL && openAddress(address, path);
    SDL_free(address);
    return opened;
}

int openFolder(const char* path) {
#ifdef _WIN32
    return openFolderFor(path, 1);
#else
    return openFolderFor(path, 0);
#endif
}

char* openFolderAddress(const char* path, int windows) {
    static const char hex[] = "0123456789ABCDEF";
    /* "C:\Games" is file:///C:/Games, "\\server\share" file://server/share */
    const char* start = !windows ? "file://" : uncPath(path) ? "file:" : "file:///";
    char* address = SDL_malloc(strlen(start) + strlen(path) * 3 + 1);
    if (address == NULL) return NULL;
    size_t at = SDL_strlcpy(address, start, strlen(start) + 1);
    for (const char* p = path; *p != '\0'; p++) {
        unsigned char c = windows && *p == '\\' ? '/' : *p;
        /* (Windows can take %XX for a letter of its own code page: there one beyond ASCII stays as it is.) */
        if (SDL_isalnum(c) || strchr("/:-._~", c) != NULL || (windows && c >= 0x80)) {
            address[at++] = (char)c;
        } else {
            address[at++] = '%';
            address[at++] = hex[c >> 4];
            address[at++] = hex[c & 15];
        }
    }
    address[at] = '\0';
    return address;
}
