/* A web page or a folder opened outside the game (system/openurl.c): a folder's address, whatever its name holds; only
 * web addresses as pages; what a failure returns; nothing opened by a run without a player. SDL_OpenURL is this
 * test's own, so nothing opens here either. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

static bool testOpen(const char* address);
#define SDL_OpenURL testOpen
#include "../openurl.c"

static int checks, failures;
#include "test/check.h"
#include "test/env.h"

static char asked[300]; /* the last address the system was asked for */
static int calls;
static bool works;

static bool testOpen(const char* address) {
    calls++;
    snprintf(asked, sizeof asked, "%s", address);
    return works || SDL_SetError("no program for it");
}

static void folder(const char* path, int windows, const char* expected) {
    char* address = openFolderAddress(path, windows);
    EXPECTF(address != NULL && strcmp(address, expected) == 0, "%s: %s", path, address);
    SDL_free(address);
}

static void folders(void) {
    folder("/home/player/.local/share/xenogears/", 0, "file:///home/player/.local/share/xenogears/");
    folder("/", 0, "file:///");
    folder("/media/My Games/100% #1? (a+b)", 0, "file:///media/My%20Games/100%25%20%231%3F%20%28a%2Bb%29");
    folder("/games/%20/\303\251t\303\251\n", 0, "file:///games/%2520/%C3%A9t%C3%A9%0A");
    folder("/games/a\\b", 0, "file:///games/a%5Cb");
    folder("C:\\Users\\A B\\AppData\\Roaming\\xenogears\\", 1, "file:///C:/Users/A%20B/AppData/Roaming/xenogears/");
    folder("D:/100% #1/\303\251t\303\251", 1, "file:///D:/100%25%20%231/\303\251t\303\251");
    folder("\\\\server\\share\\a b", 1, "file://server/share/a%20b");
}

static void opened(void) {
    static const char form[] = "https://example.org/issues/new?template=bug.yml&title=One+two%3F";
    works = true;
    EXPECT(openWebAddress(form) == 1 && calls == 1);
    EXPECTF(strcmp(asked, form) == 0, "%s", asked);
#ifdef _WIN32
    EXPECT(openFolder("C:\\a b") == 1 && calls == 2);
    EXPECTF(strcmp(asked, "file:///C:/a%20b") == 0, "%s", asked);
#else
    EXPECT(openFolder("/a b") == 1 && calls == 2);
    EXPECTF(strcmp(asked, "file:///a%20b") == 0, "%s", asked);
#endif
    /* No page: a program, a folder, another kind of address. */
    EXPECT(openWebAddress("C:\\Windows\\notepad.exe") == 0 && openWebAddress("file:///etc") == 0);
    EXPECT(openWebAddress("steam://run/1") == 0 && openWebAddress("") == 0 && calls == 2);
    works = false;
    EXPECT(openWebAddress(form) == 0 && calls == 3);
    EXPECTF(strcmp(SDL_GetError(), "no program for it") == 0, "%s", SDL_GetError());
    EXPECT(openFolder("/a b") == 0 && calls == 4);
    /* A run without a player. */
    EXPECT(testSetEnv("XG_HEADLESS", "1") == 0);
    EXPECT(openWebAddress(form) == 1 && openFolder("/a b") == 1 && calls == 4);
}

int main(void) {
    EXPECT(testSetEnv("XG_HEADLESS", "0") == 0);
    folders();
    opened();
    printf("openurltest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
