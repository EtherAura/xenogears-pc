/* A web page in the browser, a folder in the file manager (openurl.h). */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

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

int openFolder(const char* path) {
#ifdef _WIN32
    char* address = openFolderAddress(path, 1);
#else
    char* address = openFolderAddress(path, 0);
#endif
    int opened = address != NULL && openAddress(address, path);
    SDL_free(address);
    return opened;
}

char* openFolderAddress(const char* path, int windows) {
    static const char hex[] = "0123456789ABCDEF";
    /* "C:\Games" is file:///C:/Games, "\\server\share" file://server/share */
    const char* start = !windows ? "file://" : path[0] == '\\' && path[1] == '\\' ? "file:" : "file:///";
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
