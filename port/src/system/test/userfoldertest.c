/*
 * The save folder (system/settings.h userFolder): XG_DATA_DIR, a portable copy's portable.txt,
 * SDL's folder otherwise, and a portable.txt or a portable folder that cannot be used.
 * With an unusable XG_DATA_DIR and no XG_SETTINGS, settings last just for the run.
 * A portable.txt in UTF-16 (both byte orders), or with a NUL in the name or after its line,
 * stays as it was and makes no folder beside it.
 *
 * settings.c is compiled into this file, so each case starts from nothing (the choice is made once
 * a run) and reads portable.txt from a scratch folder: never beside this executable, which the other
 * tests (and, in a build folder, the game) share.
 */
#define _POSIX_C_SOURCE 200809L

#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <sys/stat.h>
#include <unistd.h>
#define dup posixDup /* settings.c has a dup of its own */
#endif

#if defined(_WIN32) || defined(__APPLE__)
#include <SDL3/SDL.h>
/* SDL ignores XDG_DATA_HOME here. Give the NUL cases a folder in the scratch too. */
static const char* scratchPref;

static char* testPrefPath(const char* org, const char* app) {
    if (scratchPref == NULL) return SDL_GetPrefPath(org, app);
    if (org != NULL || SDL_strcmp(app, "xenogears") != 0) return NULL;
    return SDL_strdup(scratchPref);
}
#define SDL_GetPrefPath testPrefPath
#endif

#include "system/settings.c"

static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void forget(void) {
    for (int i = 0; i < st.live.count; i++) freeLine(&st.live.lines[i]);
    free(st.live.lines);
    free(st.path);
    discardKeys(&st.dropped, NULL);
    discardKeys(&st.dirty, NULL);
    memset(&st, 0, sizeof st);
    memset(&uf, 0, sizeof uf);
}

static char* saveEnv(const char* name) {
    const char* value = SDL_getenv(name);
    return value != NULL ? copyText(value) : NULL;
}

static void restoreEnv(const char* name, char* value) {
    CHECK((value != NULL ? SDL_setenv_unsafe(name, value, 1) : SDL_unsetenv_unsafe(name)) == 0);
    free(value);
}

static void put(const char* path, const char* text) {
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    size_t n = strlen(text);
    CHECK(io != NULL && SDL_WriteIO(io, text, n) == n);
    if (io != NULL) SDL_CloseIO(io);
}

static int isDir(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

static int exists(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info);
}

/* dir with the separator userFolder ends its path with. */
static void withSep(char* out, size_t size, const char* dir) {
    snprintf(out, size, "%s%c", dir, FOLDER_SEP);
}

/* portable.txt in copy holding text names want (relative names under copy). */
static void portableNames(const char* copy, const char* text, const char* want) {
    char file[1200], out[2048], expected[2048];
    snprintf(file, sizeof file, "%sportable.txt", copy);
    put(file, text);
    snprintf(expected, sizeof expected, "%s%s", isWholePath(want) ? "" : copy, want);
    CHECK(portableFolder(copy, out, sizeof out) == 1 && strcmp(out, expected) == 0);
    if (strcmp(out, expected) != 0) printf("  portable.txt %s: got %s, want %s\n", text, out, expected);
}

/* A portable copy of its own for one case. */
typedef struct {
    char dir[1300];  /* with its separator */
    char file[1400]; /* its portable.txt */
} Copy;

static Copy newCopy(const char* base, const char* name, const char* text) {
    Copy c;
    snprintf(c.dir, sizeof c.dir, "%s%s%c", base, name, FOLDER_SEP);
    snprintf(c.file, sizeof c.file, "%sportable.txt", c.dir);
    CHECK(SDL_CreateDirectory(c.dir));
    if (text != NULL) put(c.file, text);
    return c;
}

/* c's portable.txt is there but of no use: reported with a reason that names it, SDL's folder used, and no
 * folder of any name made (portable.txt is still all that c holds). */
static void checkRefused(const Copy* c, char* why, size_t whySize) {
    int before = failures;
    forget();
    userFolderResolveIn(c->dir);
    CHECK(userFolderMode(why, whySize) == USER_FOLDER_PORTABLE_FAILED);
    CHECK(strstr(why, "portable.txt") != NULL);
    char* got = userFolder();
    char* pref = SDL_GetPrefPath(NULL, "xenogears");
    CHECK(got != NULL && pref != NULL && strcmp(got, pref) == 0);
    SDL_free(pref);
    SDL_free(got);
    int count = 0;
    char** held = SDL_GlobDirectory(c->dir, NULL, 0, &count);
    CHECK(held != NULL && count == 1);
    SDL_free(held);
    if (failures != before) printf("  in %s: %s\n", c->dir, why);
}

static void checkNul(const char* base, const char* name, const void* data, size_t length) {
    Copy c = newCopy(base, name, NULL);
    CHECK(SDL_SaveFile(c.file, data, length));
    char why[2600], out[2048];
    CHECK(portableFolder(c.dir, out, sizeof out) == -1);
    checkRefused(&c, why, sizeof why);
    CHECK(strncmp(uf.path, base, strlen(base)) == 0);
    CHECK(strstr(why, "portable.txt") == why && strstr(why, "NUL") != NULL);
    size_t bytes = 0;
    void* readBack = SDL_LoadFile(c.file, &bytes);
    CHECK(readBack != NULL && bytes == length && memcmp(readBack, data, length) == 0);
    SDL_free(readBack);
}

/* c's portable.txt names folder (relative): made and used. */
static void checkTaken(const Copy* c, const char* folder) {
    int before = failures;
    char why[2600], want[1400];
    forget();
    userFolderResolveIn(c->dir);
    CHECK(userFolderMode(why, sizeof why) == USER_FOLDER_PORTABLE && why[0] == '\0');
    snprintf(want, sizeof want, "%s%s%c", c->dir, folder, FOLDER_SEP);
    char* got = userFolder();
    CHECK(got != NULL && strcmp(got, want) == 0 && isDir(want));
    SDL_free(got);
    if (failures != before) printf("  in %s: %s\n", c->dir, why);
}

static SDL_EnumerationResult SDLCALL removeTree(void* user, const char* dir, const char* name) {
    (void)user;
    CHECK(strcmp(name, "settings.ini") != 0); /* nowhere in the scratch tree */
    char path[2048];
    snprintf(path, sizeof path, "%s%s", dir, name);
    if (isDir(path)) {
        CHECK(SDL_EnumerateDirectory(path, removeTree, NULL));
    }
    SDL_RemovePath(path);
    return SDL_ENUM_CONTINUE;
}

int main(int argc, char** argv) {
    char* cwd = SDL_GetCurrentDirectory();
    char* oldData = saveEnv("XG_DATA_DIR");
    char base[1024], dir[1200], want[1300], file[1300], copy[1300], why[2600];
    snprintf(base, sizeof base, "%s%sxg-userfoldertest-%u%c", argc > 1 ? argv[1] : (cwd != NULL ? cwd : "./"),
             argc > 1 ? "/" : "", (unsigned)SDL_GetTicksNS(), FOLDER_SEP);
    CHECK(SDL_CreateDirectory(base));
    snprintf(file, sizeof file, "%sa-file", base);
    put(file, "x");

    /* XG_DATA_DIR: made with its parents, the path ending in its separator, no write check left. */
    snprintf(dir, sizeof dir, "%senv%cone%ctwo", base, FOLDER_SEP, FOLDER_SEP);
    SDL_setenv_unsafe("XG_DATA_DIR", dir, 1);
    forget();
    char* got = userFolder();
    withSep(want, sizeof want, dir);
    CHECK(got != NULL && strcmp(got, want) == 0);
    CHECK(userFolderMode(why, sizeof why) == USER_FOLDER_ENV && why[0] == '\0');
    CHECK(isDir(dir));
    snprintf(want, sizeof want, "%s%c.xg-write-check", dir, FOLDER_SEP);
    CHECK(!exists(want));
    SDL_free(got);

    /* Twice the same, without asking again (a folder made after the first call changes nothing). */
    SDL_setenv_unsafe("XG_DATA_DIR", file, 1);
    got = userFolder();
    withSep(want, sizeof want, dir);
    CHECK(got != NULL && strcmp(got, want) == 0);
    SDL_free(got);

    /* XG_DATA_DIR that cannot be made (under a file): none, and SDL's error says why. */
    snprintf(dir, sizeof dir, "%s%cbelow", file, FOLDER_SEP);
    SDL_setenv_unsafe("XG_DATA_DIR", dir, 1);
    forget();
    got = userFolder();
    CHECK(got == NULL && strstr(SDL_GetError(), "XG_DATA_DIR") != NULL);
    SDL_free(got);

    /* Even the working directory is disposable if settings fall back to it. */
    char* oldSettings = saveEnv("XG_SETTINGS");
    CHECK(SDL_unsetenv_unsafe("XG_SETTINGS") == 0 && SDL_getenv("XG_SETTINGS") == NULL);
    int entered = cwd != NULL && chdir(base) == 0;
    CHECK(entered);
    if (entered) {
        CHECK(settingsPath() == NULL);
        settingsSet("volume", "37");
        CHECK(!settingsSave());
        CHECK(settingsInt("volume", 0) == 37);
        CHECK(!exists("settings.ini") && !exists("settings.ini.tmp"));
        CHECK(chdir(cwd) == 0);
    }
    SDL_free(cwd);
    forget();
    restoreEnv("XG_SETTINGS", oldSettings);
    SDL_unsetenv_unsafe("XG_DATA_DIR");

    /* portable.txt: none there, an empty one (userdata), comments, blank lines, Notepad's byte order mark,
     * Windows line ends, quotes and spaces round the name, a whole path. */
    snprintf(copy, sizeof copy, "%scopy%c", base, FOLDER_SEP);
    CHECK(SDL_CreateDirectory(copy));
    char out[2048];
    CHECK(!portableFolder(copy, out, sizeof out));
    portableNames(copy, "", "userdata");
    portableNames(copy, "# a comment\n; another\n\n   \n", "userdata");
    portableNames(copy, "\xEF\xBB\xBF# saves\r\n\r\n  \"my saves\"  \r\nignored\r\n", "my saves");
    portableNames(copy, "saves", "saves");
#ifdef _WIN32
    portableNames(copy, "D:\\Games\\saves\r\n", "D:\\Games\\saves");
    portableNames(copy, "\\\\server\\share\\saves\r\n", "\\\\server\\share\\saves");
#else
    portableNames(copy, "/srv/games/saves\n", "/srv/games/saves");
#endif

    /* A portable copy: its folder (made) is the save folder. */
    snprintf(file, sizeof file, "%sportable.txt", copy);
    put(file, "");
    forget();
    userFolderResolveIn(copy);
    snprintf(dir, sizeof dir, "%suserdata", copy);
    withSep(want, sizeof want, dir);
    got = userFolder();
    CHECK(got != NULL && strcmp(got, want) == 0 && isDir(dir));
    CHECK(userFolderMode(why, sizeof why) == USER_FOLDER_PORTABLE && why[0] == '\0');
    SDL_free(got);

    /* XG_DATA_DIR wins over portable.txt. */
    snprintf(dir, sizeof dir, "%senv", base);
    SDL_setenv_unsafe("XG_DATA_DIR", dir, 1);
    forget();
    userFolderResolveIn(copy);
    CHECK(userFolderMode(NULL, 0) == USER_FOLDER_ENV);
    SDL_unsetenv_unsafe("XG_DATA_DIR");

    /* portable.txt naming a folder that cannot be made: reported, and the usual folder used. */
    snprintf(file, sizeof file, "%sportable.txt", copy);
    snprintf(want, sizeof want, "%sa-file%cbelow", base, FOLDER_SEP);
    put(file, want);
#if !defined(_WIN32) && !defined(__APPLE__)
    char* oldXdg = saveEnv("XDG_DATA_HOME");
    snprintf(dir, sizeof dir, "%sxdg", base);
    CHECK(SDL_setenv_unsafe("XDG_DATA_HOME", dir, 1) == 0); /* SDL's folder: in the scratch, not the player's */
#endif
    forget();
    userFolderResolveIn(copy);
    CHECK(userFolderMode(why, sizeof why) == USER_FOLDER_PORTABLE_FAILED && strstr(why, want) == why);
    got = userFolder();
    char* pref = SDL_GetPrefPath(NULL, "xenogears");
    CHECK(got != NULL && pref != NULL && strcmp(got, pref) == 0);
#if !defined(_WIN32) && !defined(__APPLE__)
    CHECK(got != NULL && strncmp(got, dir, strlen(dir)) == 0);
#endif
    SDL_free(pref);
    SDL_free(got);

#ifndef _WIN32
    /* A folder there that may not be written (as Program Files is to a player): found at once. */
    if (geteuid() != 0) {
        snprintf(dir, sizeof dir, "%slocked", copy);
        CHECK(SDL_CreateDirectory(dir) && chmod(dir, 0555) == 0);
        put(file, "locked");
        forget();
        userFolderResolveIn(copy);
        CHECK(userFolderMode(why, sizeof why) == USER_FOLDER_PORTABLE_FAILED && strstr(why, dir) == why);
        chmod(dir, 0755);
    }

    /* A portable.txt the player may not read. */
    if (geteuid() != 0) {
        Copy unreadable = newCopy(base, "unreadable", "saves");
        CHECK(chmod(unreadable.file, 0) == 0);
        checkRefused(&unreadable, why, sizeof why);
    }
#endif

    static const unsigned char utf16le[] = {0xFF, 0xFE, 's', 0, 'a', 0, 'v', 0, 'e', 0, 's', 0, '\n', 0,
                                            '#', 0, 'x', 0, '\n', 0, 'k', 0, '=', 0, '1', 0, '\n', 0};
    static const unsigned char utf16be[] = {0xFE, 0xFF, 0, 's', 0, 'a', 0, 'v', 0, 'e', 0, 's', 0, '\n',
                                            0, '#', 0, 'x', 0, '\n', 0, 'k', 0, '=', 0, '1', 0, '\n'};
    static const char inName[] = "saves\0old";
    static const char afterName[] = "saves\n# note\0";
#if defined(_WIN32) || defined(__APPLE__)
    snprintf(dir, sizeof dir, "%spref%c", base, FOLDER_SEP);
    CHECK(SDL_CreateDirectory(dir));
    scratchPref = dir;
#endif
    checkNul(base, "utf16-le", utf16le, sizeof utf16le);
    checkNul(base, "utf16-be", utf16be, sizeof utf16be);
    checkNul(base, "nul-name", inName, sizeof inName - 1);
    checkNul(base, "nul-after", afterName, sizeof afterName - 1);
#if defined(_WIN32) || defined(__APPLE__)
    scratchPref = NULL;
#endif

    /* A name too long: neither cut nor passed over for the next line; the reason shows its start only. */
    static char text[65538];
    memset(text, 'a', 2100);
    strcpy(text + 2100, "\nsecond\n");
    Copy tooLong = newCopy(base, "long", text);
    checkRefused(&tooLong, why, sizeof why);
    CHECK(strstr(why, "aaaaaaaa") != NULL && strlen(why) < 160);

    /* The same in three-byte characters: the start ends between two of them. */
    for (int i = 0; i < 700; i++) {
        memcpy(text + 1 + i * 3, "\xE3\x81\x82", 3);
    }
    text[1 + 700 * 3] = '\0';
    Copy tooLongUtf8 = newCopy(base, "long-utf8", text);
    checkRefused(&tooLongUtf8, why, sizeof why);
    CHECK(strstr(why, "a\xE3\x81\x82") != NULL && strlen(why) < 160);
    const char* at = why;
    for (Uint32 c; (c = SDL_StepUTF8(&at, NULL)) != 0;) {
        CHECK(c != SDL_INVALID_UNICODE_CODEPOINT);
    }

    /* A file too large to be read, though its first line names a folder. */
    memset(text, '\n', 65537);
    memcpy(text, "saves", 5);
    text[65537] = '\0';
    Copy tooLarge = newCopy(base, "large", text);
    checkRefused(&tooLarge, why, sizeof why);

    /* A comment of any length is passed over, and blanks round the name do not count in its length. */
    memset(text, '#', 3000);
    strcpy(text + 3000, "\nsaves\n");
    Copy comment = newCopy(base, "comment", text);
    checkTaken(&comment, "saves");
    memset(text, ' ', 3000);
    strcpy(text + 3000, "saves\n");
    Copy blanks = newCopy(base, "blanks", text);
    checkTaken(&blanks, "saves");

    /* No portable.txt: SDL's folder. */
    SDL_RemovePath(file);
    forget();
    userFolderResolveIn(copy);
    CHECK(userFolderMode(NULL, 0) == USER_FOLDER_DEFAULT);

#if !defined(_WIN32) && !defined(__APPLE__)
    restoreEnv("XDG_DATA_HOME", oldXdg);
#endif
    restoreEnv("XG_DATA_DIR", oldData);
    CHECK(SDL_EnumerateDirectory(base, removeTree, NULL));
    SDL_RemovePath(base);
    printf(failures ? "userfoldertest: %d failures\n" : "userfoldertest: ok\n", failures);
    return failures != 0;
}
