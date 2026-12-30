#include "../setup.h"
#include "../cd.h"
#include "../cd_internal.h"
#include "extras/bestiary_data.h"
#include "extras/finds.h"
#include "system/engine.h"
#include "system/env.h"
#include "system/gamedata.h"
#include "system/hw.h"
#include "system/loadsave.h"
#include "system/ps1state.h"
#include "system/ps1start.h"
#include "system/release.h"
#include "system/settings.h"
#include "system/statefile.h"
#include "system/stateportable.h"
#include "ui/ui.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int desktopUS(int argc, char** argv);
int desktopJP(int argc, char** argv);

static const char* savedDisc = "unusable saved starting image.bin";
static const char* savedOther;
static const char* swapMode;
static const char* setupRequest = "";
static const char* requestSeen;
static const char* activeRelease;
static int bothReleases;
static int settingsAbandoned;
static int windowCalls;
static int noSDL, shaders;
static int noWindow, noVulkan; /* the "window" command: what this PC lacks */
static const char* gpuOperation; /* a window, but the GPU cannot start */
static int gpuAttempts, gpuDialogs;
static int playlistLaunch;
static int setupLaunch; /* the "setup" command: the setup screen opens and starts, the other engine chosen on it */
static int setupPrepared;
static int switchWithExtra, resumed, pendingLoad;
static const char* pending;
static int extrasStarted, saveAsked, saveStarted;
static const char* dataPath;

/* No real settings store or window. The drive, resolver and swap code are
 * linked as in the port. The synthetic discs stop short of module data. */
const char* settingsGet(const char* key) {
    if (!strcmp(key, "disc2")) return savedOther;
    if (!strcmp(key, "disc_swap")) return swapMode;
    if (!strcmp(key, "disc")) return savedDisc;
    if (!strcmp(key, "setup_request_seen")) return requestSeen;
    /* The interface language as settings.ini's ui_language would give it. */
    if (!strcmp(key, "ui_language")) return gpuOperation ? "ja" : SDL_getenv("XG_UI_LANGUAGE");
    return NULL;
}
int settingsBool(const char* key, int def) {
    return !strcmp(key, "menu_on_startup") ? playlistLaunch : def;
}
void settingsDescribe(const char* key, const char* value) { (void)key; (void)value; }
void settingsSet(const char* key, const char* value) {
    if (!setupRequest[0] || requestSeen || strcmp(key, "setup_request_seen") || strcmp(value, setupRequest)) abort();
    requestSeen = setupRequest;
}
int settingsSave(void) {
    if (!requestSeen) abort();
    printf("%s saved setup_request_seen\n", activeRelease);
    return 1;
}
bool SDLCALL __wrap_SDL_Init(SDL_InitFlags flags) {
    (void)flags;
    ++windowCalls;
    return !noSDL || SDL_SetError("test SDL failure");
}
SDL_Window* presentCreateWindow(const char* title) {
    (void)title;
    if (noWindow) SDL_SetError("no window on this PC");
    return noWindow ? NULL : (SDL_Window*)&windowCalls;
}
bool SDLCALL __wrap_SDL_Vulkan_LoadLibrary(const char* path) { (void)path; return !noVulkan; }
bool SDLCALL __wrap_SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags flags, const char* title, const char* message,
                                             SDL_Window* window) {
    if (flags & (SDL_MESSAGEBOX_ERROR | SDL_MESSAGEBOX_WARNING | SDL_MESSAGEBOX_INFORMATION)) abort();
    (void)title;
    if (gpuOperation) {
        if (window != (SDL_Window*)&windowCalls || !strstr(message, gpuOperation) || !strstr(message, "拒否")) abort();
        ++gpuDialogs;
        return true;
    }
    printf("message box: %s\n", message);
    return true;
}
int portDataLoad(const char* path, char* why, size_t size) {
    (void)why;
    (void)size;
    /* Copy while main's selected path is live. */
    static char selected[4096];
    SDL_strlcpy(selected, path, sizeof selected);
    dataPath = selected;
    return 1;
}
int gpuInit(SDL_Window* window) {
    if (!gpuOperation) return 1;
    if (window != (SDL_Window*)&windowCalls) abort();
    ++gpuAttempts;
    return 0;
}
void gpuFailureMessage(char* out, size_t size, const char* (*translate)(const char*)) {
    if (gpuOperation) {
        const char* format = "Vulkan could not start: the driver refused %s.";
        snprintf(out, size, translate ? translate(format) : format, gpuOperation);
        return;
    }
    snprintf(out, size, translate != NULL ? "translated reason" : "English reason");
}
void presentNotice(const char* fmt, ...) { (void)fmt; }
void presentNoticeWhy(const char* why, const char* fmt, ...) { (void)why; (void)fmt; }
unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...) {
    (void)seconds; (void)why; (void)fmt;
    return 0;
}
void startNotesBegin(void) {}
void startNotesPost(int plain) { (void)plain; }
/* No save folder (so no player catalogs for l10n.cpp) or portable.txt. */
UserFolderMode userFolderMode(char* why, size_t whySize) {
    if (whySize != 0) why[0] = '\0';
    return USER_FOLDER_DEFAULT;
}
char* userFolder(void) { return NULL; }
const char* releaseSetupRequest(void) { return setupRequest; }
/* No settings file, so no log beside it (crashlog.h). */
const char* settingsPath(void) { return NULL; }
void crashLogStart(const char* folder, const char* part, const char* about) {
    (void)folder; (void)part; (void)about;
    abort();
}
void crashLogPass(void) { puts("release handoff"); }
int crashLogLastCrashed(void) { return 0; }
int crashLogCopied(void) { return 0; }
const char* releaseVersion(void) { abort(); }
ReleaseKind releaseKind(void) { abort(); }
const char* releaseKindName(ReleaseKind kind) { (void)kind; abort(); }
const char* stateImageIdText(void) { abort(); }
const char* engineTitle(int engine) { (void)engine; abort(); }
int hwInit(void) { return 1; }
void engineInit(int argc, char** argv) { (void)argc; (void)argv; }
int enginePass(void) { return 0; }
const char* engineOtherRelease(void) { return bothReleases ? "playlisttest" : NULL; }
int engineReleasePass(void) {
    if (!bothReleases || strcmp(activeRelease, "US")) return 0;
    settingsAbandoned = 1;
    return 1;
}
void engineRedirect(void) {}
void engineWaitForStarter(void) {}
#if defined(__linux__) && !defined(__ANDROID__)
void engineNotePtracer(void) { abort(); } /* debug_attach is off in every playlist case */
#endif
int engineSetting(void) { if (!setupLaunch) abort(); return ENGINE_ENHANCED; }
int engineThis(void) { if (!setupLaunch && !pendingLoad) abort(); return ENGINE_ORIGINAL; }
int engineRestart(int engine) {
    if (!setupLaunch) abort();
    printf("restart %d\n", engine);
    return switchWithExtra; /* other tests: no executable to start, the game goes on here */
}
void engineForgetDisc(void) {
    if (!setupLaunch) abort();
    puts("command line's disc forgotten");
}
int engineRestartRelease(const char* path) { (void)path; abort(); }
int netplayArgs(int* argc, char*** argv) {
    char** args = *argv;
    if (*argc < 2 || strcmp(args[1], "--netplay")) return 0;
    if (*argc != 4 || strcmp(args[2], "host")) abort();
    args[2] = args[0]; /* netplay.c leaves the program name and disc */
    *argv += 2;
    *argc -= 2;
    return 1;
}
int netplayConnect(const char* path) {
    if (windowCalls) abort();
    printf("%s connect %s\n", activeRelease, path);
    return 1;
}
void quitShutdown(int gpu) { (void)gpu; }
void quitNow(void) {
    if (!switchWithExtra) abort();
    const char* start = envText("XG_EXTRA_START");
    printf("handed over %s\n", start ? start : "nothing");
    exit(0);
}
int cardCommand(int argc, char** argv) { (void)argc; (void)argv; abort(); }
/* The optional finds dump needs a real disc. */
XgDisc* xgDiscOpen(const char* path, const char** why) { (void)path; (void)why; abort(); }
int xgDiscNumber(const XgDisc* d) { (void)d; abort(); }
void xgDiscClose(XgDisc* d) { (void)d; abort(); }
XgFindsScan* xgFindsBegin(XgDisc* d) { (void)d; abort(); }
int xgFindsStep(XgFindsScan* s, int n) { (void)s; (void)n; abort(); }
int xgFindsCount(const XgFindsScan* s) { (void)s; abort(); }
const XgFind* xgFindsGet(const XgFindsScan* s, int i) { (void)s; (void)i; abort(); }
int xgFindsUncertain(const XgFindsScan* s) { (void)s; abort(); }
const XgFindUncertain* xgFindsUncertainGet(const XgFindsScan* s, int i) { (void)s; (void)i; abort(); }
void xgFindsFree(XgFindsScan* s) { (void)s; abort(); }
int xgBeastItemName(XgDisc* d, int category, int item, char* out, int size) {
    (void)d; (void)category; (void)item; (void)out; (void)size; abort();
}
/* PS1 state options, which no case here runs. */
const char* ps1StateRead(const char* path, Ps1StateBytes* file) { (void)path; (void)file; abort(); }
const char* ps1StateInspect(const Ps1StateBytes* state, const uint8_t* exe, size_t exeSize, Ps1StateFacts* out) {
    (void)state; (void)exe; (void)exeSize; (void)out;
    abort();
}
uint8_t* portDataReadBoot(const char* image, const char* exe, uint32_t limit, uint32_t* bytes) {
    (void)image; (void)exe; (void)limit; (void)bytes;
    abort();
}
int ps1StartRequestOnDisc(const Ps1StateBytes* file, const char* image, const char* exe, char* why, size_t size) {
    (void)file; (void)image; (void)exe; (void)why; (void)size;
    abort();
}
const char* settingsLoadDeferred(void) { abort(); }
void settingsAbandon(void) { abort(); }
int portDataNotice(char* text, size_t size) { (void)text; (void)size; return 0; }
void gameTextFollowDisc(const char* name, const char* language) { (void)name; (void)language; }
const PortDataReport* portDataReport(void) { static PortDataReport none; return &none; } /* the release */
const char* portDataRegionName(void) { abort(); }
void presentShowNote(const char* text) { (void)text; }
void gpuOverlayAdd(const GpuOverlay* overlay) { (void)overlay; }
void uiVulkanReady(const UiVulkan* dev) { (void)dev; }
void uiRecord(void* cmd, int w, int h, int format, const int* movieRect) {
    (void)cmd; (void)w; (void)h; (void)format; (void)movieRect;
}
void uiRecordPicture(void* cmd, int w, int h, int format) {
    (void)cmd; (void)w; (void)h; (void)format;
}
int uiIsOpen(void) { return 0; }
void uiVulkanShutdown(void) {}
int uiDiscSetup(const char* region, int flags, char* chosen, unsigned long size) {
    (void)chosen; (void)size;
    if (gpuOperation || saveAsked) abort();
    if (setupLaunch) {
        if (switchWithExtra) {
            if (!(flags & UI_SETUP_STARTUP)) abort();
            pending = "debug";
        }
        printf("setup screen %s %d\nfirst %s\nother %s\n", region, flags, cdSwapPath(0), cdSwapPath(1));
        return 1;
    }
    if (!setupRequest[0] && savedDisc) abort();
    printf("%s setup%s\n", region, flags & UI_SETUP_NO_DISC ? " empty" : "");
    return 0; /* close without starting */
}
int uiDiscSetupReleaseSwitch(char* folder, unsigned long size) { (void)folder; (void)size; return 0; }
void releaseLog(void) {}
void regionalInit(void) {}
void coresPlayerPriority(void) {}
void portModulesInit(void) {}
void kromInit(const char* path) { (void)path; }
const char* kromPath(void) { return playlistLaunch ? NULL : "synthetic BIOS"; }
void statePortablePin(void) {}
void stateRememberBoot(void) {}
int statePendingConsume(StatePendingLoad* out) {
    if (!pendingLoad) return 0;
    *out = (StatePendingLoad){.targetEngine = ENGINE_ORIGINAL};
    return 1;
}
void stateRequestApprovedLoad(const StatePendingLoad* load) {
    if (!pendingLoad || load->targetEngine != ENGINE_ORIGINAL) abort();
    puts("queued state");
}
void gpuPrepareSceneMsaa(void) {}
int extrasMain(void) {
    if (saveAsked) abort();
    puts("extras");
    extrasStarted = 1;
    return 1;
}
/* Only the fixture's immediate save needs preparation at startup. */
int loadSaveEnv(void) {
    if (gpuOperation || saveAsked) abort();
    saveAsked = 1;
    const char* spec = envText("XG_LOAD_SAVE");
    saveStarted = spec && !strcmp(spec, "1.07");
    return saveStarted;
}
/* Setup, Extras and a save each need preparation once. */
const char* portStartHandoff(void) { return pending; }
int portRestoreStart(const char* value) {
    if (!resumed || strcmp(value, "debug") || pending) abort();
    pending = "debug";
    return 1;
}
void portStartPrepare(void) {
    if (resumed && pending) printf("prepared %s\n", pending);
    if (resumed && saveStarted) puts("prepared save");
    if (gpuOperation || !saveAsked || setupPrepared || !(setupLaunch || extrasStarted || saveStarted || resumed)) abort();
    setupPrepared = 1;
}
void portSoftReset(void) { abort(); }
void texturePackPrepare(void) {}
int texturePackLibraries(void) { return 0; }
void gpuPackPrepare(void) {}
void uiPrepare(void) {}
int uiAskCrash(void) { abort(); }
void uiAchievementsInit(void) {}
void achievementsStartup(void) {}
void coresPinGameThread(void) {}
void shaderWordsStart(void) { ++shaders; }
void shaderWordsShutdown(void) { --shaders; }
void hwGameStart(void) {}
void kernelMain(void) { abort(); }
void gameStackRun(void (*entry)(void)) {
    (void)entry;
    if (resumed && (envTextOf(SDL_getenv("XG_EXTRA_START")) || envText("XG_EXTRA_START"))) abort();
    if (gpuOperation || !saveAsked || setupPrepared != (setupLaunch || extrasStarted || saveStarted || pending)) abort();
}

double hwNow(void) { return 0; }
void hwScheduleAt(double at, HwEvent fn, void* arg) { (void)at; fn(arg); }
void hwEventHandler(HwEvent fn) { (void)fn; }
void cdInterrupt(int type, const uint8_t* response, int count) { (void)type; (void)response; (void)count; }
int speedupEnabled(void) { return 0; }
void xaSubmitSector(const uint8_t* raw) { (void)raw; abort(); }
int cdReadyCallbackSet(void) { return 0; }
double slowdownCdHold(double at, int32_t lba) { (void)lba; return at; }

static int driveNumber(void) {
    uint8_t raw[CD_RAW_SECTOR];
    return cdReadRawSector(23, raw) ? raw[24 + 3] - '0' : 0;
}

/* As in launcher/engines.c, each release gets the original arguments. */
static int desktop(const char* region, const char* headless, int argc, char** argv) {
    bothReleases = !strcmp(region, "handoff");
    SDL_setenv_unsafe("XG_HEADLESS", headless, 1);
    SDL_setenv_unsafe("XG_STARTUP_DONE", resumed ? "1" : "0", 1);
    activeRelease = bothReleases ? "US" : region;
    if (!bothReleases) return !strcmp(region, "JP") ? desktopJP(argc, argv) : desktopUS(argc, argv);

    char** copy = malloc((argc + 1) * sizeof *copy);
    if (copy == NULL) abort();
    memcpy(copy, argv, (argc + 1) * sizeof *copy);
    int result = desktopUS(argc, copy);
    free(copy);
    if (settingsAbandoned != (result == RELEASE_PASS)) abort();
    if (result == RELEASE_PASS) {
        if (windowCalls || cdSwapPath(0) || cdSwapPath(1) || driveNumber() || dataPath) abort();
        activeRelease = "JP";
        result = desktopJP(argc, argv);
    }
    return result;
}

/* start REGION REQUEST SAVED [game arguments...] */
static int start(int argc, char** argv) {
    if (argc < 5) return 2;
    savedDisc = argv[4][0] ? argv[4] : NULL;
    if (strcmp(argv[3], "none")) setupRequest = "test";
    if (!strcmp(argv[3], "seen")) requestSeen = setupRequest;
    argv[4] = argv[0];
    int result = desktop(argv[2], "0", argc - 4, argv + 4);
    if (windowCalls) printf("%s startup %d, drive %d\n", activeRelease, windowCalls, driveNumber());
    /* Repeat the first-start fixtures in the chosen release with a failed GPU. With no image
     * main needs it for setup, with the image just found and saved it needs it for the game. */
    if (argc == 5 && !savedDisc && !setupRequest[0]) {
        savedDisc = dataPath;
        gpuOperation = savedDisc ? "SDL_Vulkan_CreateSurface" : "vkCreateInstance";
        int status = desktop(activeRelease, "0", 1, argv + 4);
        if (status != 3 || gpuAttempts != 1 || gpuDialogs != 1) abort();
    }
    return result;
}

/* "image" is "launch" from a command line with no setup screen to fall back on
 * (headless): an explicit image the game cannot use ends the run. "setup" is it with --setup. */
static int launch(int argc, char** argv, const char* headless) {
    if (argc != 6) return 2;
    savedOther = argv[3];
    swapMode = argv[4];
    playlistLaunch = cdIsPlaylist(argv[5]);
    char* args[] = {argv[0], argv[5], NULL, NULL};
    int count = 2;
    if (setupLaunch) {
        args[1] = switchWithExtra ? "--menu" : "--setup";
        args[count++] = argv[5];
    }
    int result = desktop(argv[2], headless, count, args);
    printf("startup %d, drive %d\n", windowCalls, driveNumber());
    if (result == 0) {
        if (!cdSwapPath(0) || !cdSwapPath(1) || !dataPath) abort();
        printf("first %s\nother %s\ndata %s\nother number %d, automatic %d\n",
               cdSwapPath(0), cdSwapPath(1), dataPath, cdSwapOtherNumber(), cdSwapAutomatic());
        cdSwapNoteCommand(CDC_STOP);
        for (int i = 0; i < 4; i++) cdSwapNoteCommand(CDC_NOP);
        printf("after polls %d\n", driveNumber());
        if (!cdSwapAutomatic() && cdSwapRequest() != 1) abort();
        if (!cdSwapPath(0) || !cdSwapPath(1)) abort();
        printf("after swap %d\nfirst %s\nother %s\n",
               driveNumber(), cdSwapPath(0), cdSwapPath(1));
    } else if (cdSwapPath(0) || cdSwapPath(1) || driveNumber() || dataPath) {
        abort();
    }
    return result;
}

/* A PC where no window can be made: "driver" has a Vulkan driver, "none" has none, and the player must read that. */
static int window(int argc, char** argv) {
    if (argc != 5) return 2;
    noSDL = !strcmp(argv[2], "sdl");
    noWindow = 1;
    noVulkan = !strcmp(argv[2], "none");
    SDL_setenv_unsafe("XG_HEADLESS", argv[3], 1);
    SDL_setenv_unsafe("XG_STARTUP_DONE", "0", 1);
    char* args[] = {argv[0], argv[4], NULL};
    int result = desktopUS(2, args);
    if (dataPath || (noSDL && shaders)) abort(); /* a failed SDL start must join the worker itself */
    return result;
}

/* Count the search's reads without depending on a drive's speed. Refuse a sheet even under root. */
static int countReads, opens, sheets, folders;
FILE* __real_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode) {
    if (countReads) {
        opens++;
        size_t n = strlen(path);
        if (n > 4 && !strcmp(path + n - 4, ".cue")) sheets++;
        if (strstr(path, "/locked.cue")) {
            errno = EACCES;
            return NULL;
        }
    }
    return __real_fopen(path, mode);
}
FILE* __wrap_fopen64(const char* path, const char* mode) { return __wrap_fopen(path, mode); }
bool SDLCALL __real_SDL_EnumerateDirectory(const char* path, SDL_EnumerateDirectoryCallback fn, void* data);
bool SDLCALL __wrap_SDL_EnumerateDirectory(const char* path, SDL_EnumerateDirectoryCallback fn, void* data) {
    if (countReads) folders++;
    return __real_SDL_EnumerateDirectory(path, fn, data);
}

static int discover(int argc, char** argv) {
    CdSetupImage found[16];
    if (argc != 3 && argc != 4) return 2;
    int max = SDL_arraysize(found);
    if (argc == 4) {
        char* end;
        long limit = strtol(argv[3], &end, 10);
        if (end == argv[3] || *end || limit < 0 || limit > max) return 2;
        max = (int)limit;
    }
    countReads = !strcmp(argv[1], "reads");
    int count = !strcmp(argv[1], "miniatures") ? cdSetupScan(argv[2], found, max, 0)
                                                : cdSetupFindImages(argv[2], found, max);
    if (countReads) {
        int more;
        int shown = cdSetupSkipped(NULL, &more);
        printf("%d %d %d %d %d\n", opens, sheets, folders, shown, more);
    }
    if (count < 0 || count > max) return 1;
    for (int i = 0; i < count; i++)
        printf("%s: %s Disc %d\n", found[i].path, found[i].info.region, found[i].info.disc);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    if (!strcmp(argv[1], "start")) return start(argc, argv);
    if (!strcmp(argv[1], "launch")) return launch(argc, argv, "0");
    if (!strcmp(argv[1], "image")) return launch(argc, argv, "1");
    if (!strncmp(argv[1], "resume", 6)) {
        resumed = 1;
        setupLaunch = !strcmp(argv[1], "resume-setup");
        pendingLoad = !strcmp(argv[1], "resume-state");
        return launch(argc, argv, "0");
    }
    switchWithExtra = !strcmp(argv[1], "switch");
    if (switchWithExtra || !strcmp(argv[1], "setup")) {
        setupLaunch = 1;
        return launch(argc, argv, "0");
    }
    if (!strcmp(argv[1], "window")) return window(argc, argv);
    if (!strcmp(argv[1], "discover") || !strcmp(argv[1], "miniatures") || !strcmp(argv[1], "reads"))
        return discover(argc, argv);
    return cdVerifyCommand(argc - 2, argv + 2, strcmp(argv[1], "any") == 0 ? NULL : argv[1]);
}
