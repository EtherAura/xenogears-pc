/* A desktop run's log file and a crash's lines (system/crashlog.h, xg-ev49y): each case is a run of this
 * program itself, which writes messages and crashes where the game may (its own stack too: gamestack.c),
 * and what the run left is read back: the messages in the file as they went to the terminal but for the
 * player's home folder and network addresses, the crash's kind, place and calls, the same end the system
 * gives a process without a handler, and what the next start knows of it. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#else
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

#include "pc_wide.h"
#include "system/crashlog.h"
#include "system/gamestack.h"

static int checks, failures;
#include "test/check.h"

/* what the game shows, for a crash's lines */
int pcWideGetMode(void) { return PC_WIDE_WORLDMAP; }
int gpuTextureField(void) { return 123; }
uint32_t hwVSyncCount(void) { return 4567; }

/* ---- the runs ---- */

static volatile int* volatile nowhere;
static void (*volatile missing)(void);

__attribute__((noinline)) static void crashHere(void) {
    *nowhere = 1;
    fprintf(stderr, "still here\n");
}

__attribute__((noinline)) static void callNothing(void) {
    missing();
    fprintf(stderr, "still here\n");
}

__attribute__((noinline)) static void abortHere(void) {
    abort();
}

static int SDLCALL crashThread(void* arg) {
    (void)arg;
    crashHere();
    return 0;
}

static const char* home(void) {
    static char folder[1024];
    const char* h = SDL_GetUserFolder(SDL_FOLDER_HOME);
    snprintf(folder, sizeof folder, "%s", h != NULL ? h : "");
    size_t n = strlen(folder);
    if (n > 0 && (folder[n - 1] == '/' || folder[n - 1] == '\\')) folder[n - 1] = '\0';
    return folder;
}

static const char* homeName(void) {
    const char* name = home();
    for (const char* c = name; *c != '\0'; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    return name;
}

/* Where a function is in this file, as a crash's line gives it (Windows: from the image's base). */
static void sayWhere(const char* name, void (*function)(void)) {
#ifdef _WIN32
    fprintf(stderr, "%s is at %016llx\n", name, (unsigned long long)((uintptr_t)function - (uintptr_t)GetModuleHandleA(NULL)));
#else
    (void)name;
    (void)function;
#endif
}

static int child(const char* mode, const char* folder) {
#ifdef _WIN32
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS); /* no box, no debugger */
#else
    struct rlimit none = {0, 0};
    setrlimit(RLIMIT_CORE, &none);
#ifdef __linux__
    prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
#endif
    crashLogStart(strcmp(mode, "nofile") == 0 ? NULL : folder, strcmp(mode, "part") == 0 ? "netplay" : "", "the test build, Nowhere");
    fprintf(stderr, "crashed before: %d\n", crashLogLastCrashed());
    sayWhere("crashHere", crashHere);
    sayWhere("callNothing", callNothing);
    if (strcmp(mode, "messages") == 0) {
        fprintf(stderr, "disc: %s/games/disc 1.cue\n", home());
        fprintf(stderr, "home: %s\n", home());
        fprintf(stderr, "stick: /run/media/%s/stick/disc 1.cue\n", homeName());
        fprintf(stderr, "another: %sson/disc 1.cue\n", home());
        fprintf(stderr, "wine: Z:/home/someone/games/disc 1.cue\n");
        fprintf(stderr, "windows: C:\\Users\\someone\\disc 1.cue, /home/ and /homes/x\n");
        fprintf(stderr, "mount: /mnt/windows/Users/First Last/Games/disc 1.cue\n");
        fprintf(stderr, "mount: C:\\Users\\Someone O'Name\\disc 1.cue\n");
        fprintf(stderr, "moved: /home/someone to /home/another\n");
        fprintf(stderr, "gone: /home/someone: no such folder /x\n");
        fprintf(stderr, "player 2 is 203.0.113.7:4242\n");
        fprintf(stderr, "player 2 is [2001:db8::17]:4242\n");
        fprintf(stderr, "driver 32.0.101.5972, version 26.1.2: fine\n");
        crashLogHide("play.example.net");
        fprintf(stderr, "joining play.example.net as player 2\n");
        fputs("in ", stderr);
        fputs("pieces\n", stderr);
        /* (crashLogSay: what was said before is in the file, on Windows too, as the text changes) */
        crashLogSay("");
        crashLogHide("play.example.net:7461");
        fprintf(stderr, "cannot resolve play.example.net\n");
        fprintf(stderr, "joining play.example.net:7461 as player 2\n");
        crashLogSay("");
        crashLogHide("[fe80::1%nowhere]:7461");
        fprintf(stderr, "cannot resolve %s\n", "fe80::1%nowhere");
        crashLogSay("");
        crashLogHide("pc:7461");
        fprintf(stderr, "joining pc:7461: pcsx and /mnt/pc-disc stay\n");
        fprintf(stderr, "the ones before, play.example.net and %s, stay\n", "fe80::1%nowhere");
        char longest[261]; /* the host's end is the last character kept */
        memset(longest, 'a', 255);
        memcpy(longest + 255, ":7461", 6);
        crashLogSay("");
        crashLogHide(longest);
        fprintf(stderr, "a long one: %.255s\n", longest);
        static const char* const odd[] = {":7461", "[]:5", "[fe80::1", "[", ""};
        for (size_t i = 0; i < SDL_arraysize(odd); i++) {
            crashLogSay("");
            crashLogHide(odd[i]);
            fprintf(stderr, "odd %d: fe80::1 and a : stay\n", (int)i);
        }
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "through SDL");
        fputs("without its end", stderr);
        crashLogSay("\nsaid last\n");
        _exit(3);
    }
    if (strcmp(mode, "pass") == 0) {
        fprintf(stderr, "the first half\n");
        crashLogPass();
        crashLogStart(folder, "", "the other half");
        fprintf(stderr, "the second half%s\n", SDL_getenv_unsafe("XG_RUN_LOG_PASS") != NULL ? ", and its variable is left" : "");
        crashHere();
    }
    if (strcmp(mode, "beside") == 0) { /* a second start beside this run takes the file's name */
        char last[1200], previous[1200];
        snprintf(last, sizeof last, "%s/last-run.log", folder);
        snprintf(previous, sizeof previous, "%s/previous-run.log", folder);
        fprintf(stderr, "the first run\n");
        if (!SDL_RenamePath(last, previous) || !SDL_SaveFile(last, "the second run\n", 15)) fprintf(stderr, "no rename\n");
        crashHere();
    }
    if (strcmp(mode, "joined") == 0) {
        crashLogHide("pc:7461");
        fputs("cannot resolve pc", stderr);
        crashHere();
    }
#ifndef _WIN32
    if (strcmp(mode, "full") == 0) { /* messages, then no room for a copy of them */
        for (int i = 0; i < 400; i++) fprintf(stderr, "%099d\n", i);
        struct rlimit room = {20000, 20000};
        if (signal(SIGXFSZ, SIG_IGN) == SIG_ERR || setrlimit(RLIMIT_FSIZE, &room) != 0) return 1;
        crashHere();
    }
#endif
    if (strcmp(mode, "crash") == 0 || strcmp(mode, "part") == 0 || strcmp(mode, "nofile") == 0) crashHere();
    if (strcmp(mode, "stack") == 0) gameStackRun(crashHere);
    if (strcmp(mode, "nothing") == 0) gameStackRun(callNothing);
    if (strcmp(mode, "thread") == 0) SDL_WaitThread(SDL_CreateThread(crashThread, "the worker", NULL), NULL);
    if (strcmp(mode, "abort") == 0) gameStackRun(abortHere);
#if defined(__linux__) && defined(__x86_64__)
    if (strcmp(mode, "wild") == 0) {
        nowhere = (volatile int*)(uintptr_t)0x4847464544434241u; /* text over a pointer */
        crashHere();
    }
#endif
#ifdef _WIN32
    /* as the system's heap says that it is damaged */
    if (strcmp(mode, "heap") == 0) RaiseException(0xC0000374u, EXCEPTION_NONCONTINUABLE, 0, NULL);
#endif
#ifdef __GLIBC__
    if (strcmp(mode, "free") == 0) {
        void* volatile bad = (char*)malloc(64) + 8;
        free(bad);
    }
#endif
    fprintf(stderr, "the end\n");
    return 0;
}

/* ---- the checks ---- */

static char folder[1024];
static const char* program;
static char said[1 << 16]; /* the run's stderr */
static char file[1 << 16];
static int status;

static void at(char* path, size_t size, const char* name) {
    snprintf(path, size, "%s/%s", folder, name);
}

/* A file of the folder in file: 1, or 0 with "" when there is none. */
static int look(const char* name) {
    char path[1200];
    size_t n = 0;
    at(path, sizeof path, name);
    char* text = SDL_LoadFile(path, &n);
    snprintf(file, sizeof file, "%s", text != NULL ? text : "");
    SDL_free(text);
    return text != NULL;
}

/* The folder's files that are none of a run's: a copy not finished. */
static int strays(void) {
    static const char* const known[] = {"last-run.log", "previous-run.log", "last-crash.log", "last-run-netplay.log",
                                        "previous-run-netplay.log"};
    int n = 0, others = 0;
    char** names = SDL_GlobDirectory(folder, NULL, 0, &n);
    if (names == NULL) return -1;
    for (int i = 0; i < n; i++) {
        size_t k = 0;
        while (k < SDL_arraysize(known) && strcmp(names[i], known[k]) != 0) k++;
        if (k == SDL_arraysize(known)) {
            fprintf(stderr, "crashlogtest: left in the folder: %s\n", names[i]);
            others++;
        }
    }
    SDL_free(names);
    return others;
}

static int run(const char* mode) {
    const char* args[] = {program, "--child", mode, folder, NULL};
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_Process* p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (p == NULL) {
        fprintf(stderr, "crashlogtest: the run did not start: %s\n", SDL_GetError());
        return 0;
    }
    SDL_IOStream* out = SDL_GetPointerProperty(SDL_GetProcessProperties(p), SDL_PROP_PROCESS_STDERR_POINTER, NULL);
    size_t n = 0;
    while (out != NULL && n < sizeof said - 1) {
        size_t k = SDL_ReadIO(out, said + n, sizeof said - 1 - n);
        n += k;
        if (k == 0) {
            if (SDL_GetIOStatus(out) != SDL_IO_STATUS_NOT_READY) break;
            SDL_Delay(5);
        }
    }
    said[n] = '\0';
    SDL_WaitProcess(p, true, &status);
    SDL_DestroyProcess(p);
    return 1;
}

static int has(const char* text, const char* what) {
    return strstr(text, what) != NULL;
}

/* The crash's lines at the end of text: the kind, the thread, what it showed, the call at `calls` (its
 * number) named, the end mark last. */
static int crashed(const char* text, const char* kind, const char* thread, int call, const char* function) {
    const char* c = strstr(text, "xenogears: the game crashed: ");
    if (c == NULL || !has(c, kind) || !has(c, thread) || !has(c, "the test build, Nowhere\n    showing: world map, field 123, vblank 4567, ")) {
        return 0;
    }
    char number[16];
    snprintf(number, sizeof number, "    #%02d pc ", call);
    const char* line = strstr(c, number);
    if (line == NULL) return 0;
#ifdef __linux__
    char name[64];
    snprintf(name, sizeof name, " (%s+0x", function);
    const char* end = strchr(line, '\n');
    const char* named = strstr(line, name);
    if (named == NULL || end == NULL || named > end) return 0;
#elif defined(_WIN32)
    /* no names: the address is inside the function (they are short) */
    if (function[0] != '\0') {
        char where[64];
        snprintf(where, sizeof where, "%s is at ", function);
        const char* from = strstr(text, where);
        if (from == NULL) return 0;
        unsigned long long start = strtoull(from + strlen(where), NULL, 16), pc = strtoull(line + strlen(number), NULL, 16);
        if (pc < start || pc >= start + 96) return 0;
    }
#endif
    const char* mark = strstr(c, "xenogears: the end of the crash\n");
    return mark != NULL && mark > line;
}

/* The end the system gives a crash. */
static int ended(int bySignal, unsigned code) {
#ifdef _WIN32
    (void)bySignal;
    return (unsigned)status == code;
#else
    (void)code;
    return status == -bySignal;
#endif
}

#ifdef _WIN32
#define BAD_ACCESS "exception 0xc0000005 (access violation) writing 0x0"
#define BAD_CALL "exception 0xc0000005 (access violation)"
#define ACCESS_ENDS ended(0, 0xC0000005u)
#else
#define BAD_ACCESS "SIGSEGV (a bad memory access) at address 0x0"
#define BAD_CALL BAD_ACCESS
#define ACCESS_ENDS ended(SIGSEGV, 0)
#endif

static void show(const char* mode) {
    fprintf(stderr, "crashlogtest: %s: exit status %d; its stderr:\n%s\n; the file:\n%s\n", mode, status, said, file);
}

int main(int argc, char** argv) {
    if (argc == 4 && strcmp(argv[1], "--child") == 0) return child(argv[2], argv[3]);
    program = argv[0];
    snprintf(folder, sizeof folder, "%s", argc > 1 ? argv[1] : "crashlogtest.scratch");
    CHECK(SDL_CreateDirectory(folder));
    static const char* const files[] = {"last-run.log", "previous-run.log", "last-crash.log", "last-run-netplay.log",
                                        "previous-run-netplay.log"};
    char path[1200];
    for (size_t i = 0; i < SDL_arraysize(files); i++) {
        at(path, sizeof path, files[i]);
        SDL_RemovePath(path);
    }
    int left = 0; /* a run of this test cut short: a copy not finished */
    char** unfinished = SDL_GlobDirectory(folder, "last-crash*", 0, &left);
    for (int i = 0; unfinished != NULL && i < left; i++) {
        at(path, sizeof path, unfinished[i]);
        SDL_RemovePath(path);
    }
    SDL_free(unfinished);
#ifndef _WIN32
    SDL_setenv_unsafe("HOME", "/srv/players/one", 1);
#endif

    /* the messages: whole on the terminal, without the player's folder and addresses in the file */
    int before = failures;
    CHECK(run("messages") && look("last-run.log"));
    EXPECT(status == 3);
    EXPECT(SDL_strncmp(file, "xenogears log: process ", 23) == 0);
    EXPECT(has(file, "\nxenogears: the test build, Nowhere\ncrashed before: 0\n"));
    EXPECT(has(said, "/games/disc 1.cue\n") && !has(said, "~"));
    EXPECT(has(file, "\ndisc: ~/games/disc 1.cue\nhome: ~\nstick: /run/media/~/stick/disc 1.cue\nanother: "));
#ifdef _WIN32
    EXPECT(has(file, "\\~/disc 1.cue\nwine: ")); /* another player's */
#else
    EXPECT(has(file, "\nanother: /srv/players/oneson/disc 1.cue\nwine: "));
#endif
    EXPECT(has(file, "\nwine: Z:/home/~/games/disc 1.cue\nwindows: C:\\Users\\~\\disc 1.cue, /home/ and /homes/x\n"));
    /* another player's name with a space or an apostrophe, and words after a name that are not of it */
    EXPECT(has(said, "\nmount: /mnt/windows/Users/First Last/Games/disc 1.cue\n"));
    EXPECT(has(file, "\nmount: /mnt/windows/Users/~/Games/disc 1.cue\n"));
    EXPECT(has(said, "\nmount: C:\\Users\\Someone O'Name\\disc 1.cue\n"));
    EXPECT(has(file, "\nmount: C:\\Users\\~\\disc 1.cue\n"));
    EXPECT(has(said, "\nmoved: /home/someone to /home/another\n") && has(file, "\nmoved: /home/~ to /home/~\n"));
    EXPECT(has(said, "\ngone: /home/someone: no such folder /x\n") && has(file, "\ngone: /home/~: no such folder /x\n"));
    EXPECT(has(said, "player 2 is 203.0.113.7:4242\n") && has(said, "[2001:db8::17]:4242\n"));
    EXPECT(has(file, "\nplayer 2 is *:4242\nplayer 2 is *:4242\ndriver 32.0.101.5972, version 26.1.2: fine\n"));
    EXPECT(has(said, "joining play.example.net as player 2\n") && has(file, "\njoining * as player 2\nin pieces\n"));
    /* the address typed to join, and its host alone as a word of its own */
    EXPECT(has(said, "cannot resolve play.example.net\n") && has(file, "\nin pieces\ncannot resolve *\n"));
    EXPECT(has(said, "joining play.example.net:7461 as player 2\n") && has(file, "\njoining * as player 2\ncannot resolve "));
    EXPECT(has(said, "cannot resolve fe80::1%nowhere\n") && has(file, " as player 2\ncannot resolve *\n"));
    EXPECT(has(said, "joining pc:7461: pcsx and /mnt/pc-disc stay\n") && has(file, "\njoining *: pcsx and /mnt/pc-disc stay\n"));
    EXPECT(has(file, "\nthe ones before, play.example.net and fe80::1%nowhere, stay\n"));
    EXPECT(has(said, "a long one: aaaa") && has(file, "\na long one: *\n"));
    EXPECT(has(file, "\nodd 0: fe80::1 and a : stay\nodd 1: fe80::1 and a : stay\nodd 2: fe80::1 and a : stay\n"
                     "odd 3: fe80::1 and a : stay\nodd 4: fe80::1 and a : stay\n"));
    EXPECT(has(said, "through SDL") && has(file, "through SDL\n"));
    EXPECT(has(said, "without its end\nsaid last\n") && has(file, "\nwithout its end\n") && has(file, "\nsaid last\n"));
    EXPECT(!look("last-crash.log") && !look("previous-run.log"));
    if (failures > before) look("last-run.log"), show("messages");

    /* a crash in the game's thread, on its own stack and on the game's, in another thread, a call of nothing,
     * an abort: the lines, the system's end, the copy for a report, and the next start knows */
    static const struct {
        const char* mode;
        const char* kind;
        const char* thread;
        int call;
        const char* function;
        int abort;
    } crashes[] = {
        {"crash", BAD_ACCESS, ", on the game's thread", 0, "crashHere", 0},
        {"stack", BAD_ACCESS, ", on the game's thread", 0, "crashHere", 0},
        {"thread", BAD_ACCESS, ", on another thread", 0, "crashHere", 0},
        {"nothing", BAD_CALL, ", on the game's thread", 1, "callNothing", 0},
        {"abort", "abort", ", on the game's thread", 0, "", 1},
    };
    for (size_t i = 0; i < SDL_arraysize(crashes); i++) {
        before = failures;
        CHECK(run(crashes[i].mode));
        char was[32];
        snprintf(was, sizeof was, "crashed before: %d\n", i > 0);
        EXPECT(has(said, was));
        EXPECT(!has(said, "still here") && !has(said, "the end\n"));
        const char* function = crashes[i].function;
        int call = crashes[i].call;
#ifdef __linux__
        /* abort's own calls come first, as many as the C library has */
        if (crashes[i].abort) {
            const char* line = strstr(said, " (abortHere+0x");
            EXPECT(line != NULL);
            while (line != NULL && line > said && line[-1] != '\n') line--;
            if (line != NULL) call = atoi(line + 5);
            function = "abortHere";
        }
#endif
        EXPECT(crashed(said, crashes[i].kind, crashes[i].thread, call, function));
        EXPECT(has(said, "/last-crash.log: this run's messages, for a report\n"));
        EXPECT(look("last-crash.log") && crashed(file, crashes[i].kind, crashes[i].thread, call, function));
#ifdef __linux__
        EXPECT(has(file, "crashlogtest (") && has(file, " (BuildId: "));
#endif
        if (crashes[i].abort) {
#ifndef _WIN32
            EXPECT(ended(SIGABRT, 0));
#else
            EXPECT(status != 0);
#endif
        } else {
            EXPECT(ACCESS_ENDS);
        }
        if (failures > before) show(crashes[i].mode);
    }
    /* a joined host with a name that the crash's own lines use ("#00 pc "): left out of the message that the
     * crash cut short, not of those lines */
    before = failures;
    CHECK(run("joined") && look("last-crash.log"));
    EXPECT(has(file, "\ncannot resolve *\nxenogears: the game crashed: "));
    EXPECT(crashed(file, BAD_ACCESS, ", on the game's thread", 0, "crashHere"));
    if (failures > before) show("joined");
#if defined(__linux__) && defined(__x86_64__)
    before = failures;
    CHECK(run("wild") && look("last-crash.log"));
    EXPECT(crashed(file, "SIGSEGV (a bad memory access) at an impossible address", ", on the game's thread", 0, "crashHere"));
    if (failures > before) show("wild");
#endif
#ifdef _WIN32
    before = failures;
    CHECK(run("heap") && look("last-crash.log"));
    EXPECT(crashed(file, "exception 0xc0000374 (heap corruption), on the game's thread\n", "", 0, "") && ended(0, 0xC0000374u));
    EXPECT(!has(strstr(file, "xenogears: the game crashed: ") + 1, "xenogears: the game crashed: "));
    if (failures > before) show("heap");
#endif
#ifdef __GLIBC__
    before = failures;
    CHECK(run("free") && look("last-crash.log"));
    EXPECT(has(file, "SIGABRT (abort), on the game's thread\n") && has(file, "\n    the C library: free(): invalid pointer\n"));
    if (failures > before) show("free");
#endif

    /* the executable's other half writes on in the same file, and its crash is logged once */
    before = failures;
    CHECK(run("pass") && look("last-crash.log"));
    EXPECT(has(file, "\nthe first half\n") && has(file, "\nxenogears: the other half\n"));
    EXPECT(has(file, "\nthe second half\n"));
    EXPECT(has(file, "xenogears: the game crashed: ") && has(file, "xenogears: the end of the crash\n"));
    EXPECT(!has(strstr(file, "xenogears: the game crashed: ") + 1, "xenogears: the game crashed: "));
    if (failures > before) show("pass");

    /* a process beside the game's: its own messages, the one file for a report */
    before = failures;
    CHECK(run("part") && look("last-run-netplay.log"));
    EXPECT(has(file, " (netplay), started "));
    EXPECT(look("last-crash.log") && has(file, " (netplay), started ") && has(file, BAD_ACCESS));
    if (failures > before) show("part");

    /* no file (XG_SETTINGS=none): the crash's lines on stderr, the files as they were */
    before = failures;
    CHECK(run("nofile"));
    EXPECT(has(said, "xenogears: the game crashed: ") && has(said, "xenogears: the end of the crash\n") && ACCESS_ENDS);
    EXPECT(!has(said, "for a report"));
    EXPECT(look("last-crash.log") && has(file, " (netplay), started "));
    if (failures > before) show("nofile");

    /* a run without a crash: the next start says so, and the file for a report stays; the run after knows
     * nothing of the crash before it */
    before = failures;
    CHECK(run("end"));
    EXPECT(status == 0 && has(said, "crashed before: 1\n") && has(said, "the end\n"));
    EXPECT(look("last-crash.log") && has(file, "xenogears: the game crashed: "));
    CHECK(run("end"));
    EXPECT(has(said, "crashed before: 0\n"));
    if (failures > before) show("end");

    /* a second game started meanwhile has taken last-run.log: the file for a report is still this run's */
    before = failures;
    CHECK(run("beside") && look("last-crash.log"));
    EXPECT(has(file, "\nthe first run\n") && !has(file, "the second run") && !has(file, "no rename"));
    EXPECT(crashed(file, BAD_ACCESS, ", on the game's thread", 0, "crashHere"));
    EXPECT(look("last-run.log") && strcmp(file, "the second run\n") == 0);
    if (failures > before) show("beside");

    /* a handler that did not come to its end: the next start makes the file for a report */
    before = failures;
    at(path, sizeof path, "last-run.log");
    static const char cut[] = "xenogears log: process 1, started then\nxenogears: the game crashed: SIGSEGV\n    half a";
    CHECK(SDL_SaveFile(path, cut, sizeof cut - 1));
    CHECK(run("end"));
    EXPECT(has(said, "crashed before: 1\n") && look("last-crash.log") && has(file, "    half a"));
    if (failures > before) show("a crash cut short");

    /* last-crash.log cannot be written (a folder has its name): the crash does not name it for a report, the next
     * start names the run's own file */
    before = failures;
    at(path, sizeof path, "last-crash.log");
    CHECK(SDL_RemovePath(path) && SDL_CreateDirectory(path));
    CHECK(run("crash"));
    EXPECT(has(said, "xenogears: the end of the crash\n") && !has(said, "for a report") && ACCESS_ENDS);
    EXPECT(look("last-run.log") && crashed(file, BAD_ACCESS, ", on the game's thread", 0, "crashHere"));
    EXPECT(has(file, "xenogears: the end of the crash\nxenogears: last-crash.log could not be written\n"));
    EXPECT(strays() == 0);
    if (failures > before) show("no copy");
    before = failures;
    CHECK(run("end"));
    EXPECT(has(said, "crashed before: 1\n"));
    const char* named = strstr(said, "xenogears: the run before this one crashed: ");
    EXPECT(named != NULL && has(named, "/previous-run.log\n") && !has(named, "last-crash.log"));
    EXPECT(strays() == 0);
    if (failures > before) show("no copy, the next start");

    /* it can be written again: the next start makes it */
    before = failures;
    CHECK(run("crash") && SDL_RemovePath(path) && run("end"));
    EXPECT(has(said, "crashed before: 1\n") && has(said, "/last-crash.log\n"));
    EXPECT(look("last-crash.log") && crashed(file, BAD_ACCESS, ", on the game's thread", 0, "crashHere"));
    EXPECT(strays() == 0);
    if (failures > before) show("the copy made later");

#ifndef _WIN32
    /* no room for the whole copy: the older crash's file stays as it was */
    before = failures;
    static const char older[] = "xenogears log: process 1, started then\nan older crash\n";
    CHECK(SDL_SaveFile(path, older, sizeof older - 1));
    CHECK(run("full"));
    EXPECT(has(said, "xenogears: the end of the crash\n") && !has(said, "for a report") && ACCESS_ENDS);
    size_t size = 0;
    char* now = SDL_LoadFile(path, &size);
    EXPECT(now != NULL && size == sizeof older - 1 && memcmp(now, older, size) == 0);
    SDL_free(now);
    EXPECT(strays() == 0);
    if (failures > before) look("last-crash.log"), show("no room for the copy");
#endif

    if (failures > 0) return 1;
    printf("crashlogtest: %d checks passed\n", checks);
    return 0;
}
