/*
 * PC entry point: window, the platform subsystems, then the game's own entry
 * (kernelMain).
 *
 *   xenogears [disc.cue]     (default: $XG_DISC, saved disc, else the repository's
 *                             bin/Xenogears (USA) (Disc 1)/... for the build's version;
 *                             on Windows first beside xenogears.exe)
 *   xenogears --extras [disc.cue]
 *                            the extras (port/src/extras) without the game:
 *                            leaving them quits
 *   xenogears --state FILE [disc.cue]
 *                            the game from a save state (system/savestate.h)
 *   xenogears --ps1-state FILE [disc.cue]
 *                            enter the room from a PS1 save state
 *   xenogears --setup [disc.cue]       verify and save the player's disc paths
 *   xenogears --verify-discs FIRST [OTHER]   read-only checks, no window/GPU
 *   xenogears --ps1-state-info FILE         inspect a PS1 emulator's save state
 *   xenogears --netplay host|join ... [disc.cue]
 *                            two players over the network (system/netplay.c)
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#ifdef _WIN32
/* MinGW: a longjmp that restores registers only, as on Linux. Its default
 * unwinds the stack to setjmp's frame, which fails when startKernel runs on
 * the game's own stack or a Battling one (system/gamestack.h). */
#define __USE_MINGW_SETJMP_NON_SEH
#endif
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include "system/stateimage.h"
#include "cd/setup.h"
#include "cd/verify.h"
#include "cd/cd.h"
#include "cd/regional.h"
#include "extras/bestiary_data.h"
#include "extras/finds.h"
#include "system/gamedata.h"
#include "system/ps1state.h"
#include "system/ps1start.h"
#include "system/loadsave.h"
#include "system/gametext.h"
#include "system/env.h"
#include "system/cores.h"
#include "system/crashlog.h"
#include "system/gamestack.h"
#include "system/savestate.h"
#include "system/stateportable.h"
#include "system/statefile.h"
#include "system/achievements.h"
#include "system/settings.h"
#include "system/engine.h"
#include "system/release.h"
#include "system/start.h"
#include "system/startnotes.h"
#include "system/android.h"
#include "system/system.h"
#include "gpu/gpu.h"
#include "gpu/spv_pack.h"
#include "system/l10n.h" /* N_: the notices (gpu.h presentNotice) */
#include "ui/ui.h"
#ifdef XG_UPDATER
#include "update/update_check.h"
#include "update/update_install.h"
#endif
#define US_DISC1 "Xenogears (USA) (Disc 1)"
#define JP_DISC1 "Xenogears (Japan) (Disc 1)"
#ifdef VERSION_JP
#define BUILD_REGION "JP"
#define OTHER_REGION "US"
#define BUILD_DISC1 JP_DISC1
#define OTHER_DISC1 US_DISC1
#else
#define BUILD_REGION "US"
#define OTHER_REGION "JP"
#define BUILD_DISC1 US_DISC1
#define OTHER_DISC1 JP_DISC1
#endif

void kernelMain(void);
void portModulesInit(void);
int hwInit(void);
void hwGameStart(void);
void portSoftReset(void);
int cardCommand(int argc, char** argv);
void kromInit(const char* discPath);
/* port/src/extras (extras.h; weak: a build may leave them out). */
void extrasInit(void) __attribute__((weak));
int extrasMain(void) __attribute__((weak));
void extrasVulkanReady(const GpuOverlayDevice* dev) __attribute__((weak));
void extrasRecord(void* cmd, int w, int h, int format) __attribute__((weak));
int extrasIsOpen(void) __attribute__((weak));
void extrasVulkanShutdown(void) __attribute__((weak));
#include "system/netplay.h"

static jmp_buf kernelEntry;

/* The overlays the present pass draws over the picture (gpu.h GpuOverlay): the settings menu
 * (ui.h), then the extras when the build has them (extras.h, drawn after the menu, ended before
 * it: they leave the menu's ImGui context current). */
static void extrasRecordOverlay(void* cmd, int w, int h, int format, const int* movieRect) {
    (void)movieRect;
    extrasRecord(cmd, w, h, format);
}
static void addOverlays(void) {
    static const GpuOverlay menu = {uiVulkanReady, uiRecord, uiIsOpen, uiVulkanShutdown, uiRecordPicture};
    static const GpuOverlay extras = {extrasVulkanReady, extrasRecordOverlay, extrasIsOpen, extrasVulkanShutdown, NULL};
    gpuOverlayAdd(&menu);
    if (extrasVulkanReady != NULL) {
        gpuOverlayAdd(&extras);
    }
}

/* What main has started, in the order it starts it, for its one way out (mainEnd). */
enum { MAIN_BARE, MAIN_SDL, MAIN_GPU };
static int mainPhase = MAIN_BARE;

/* main's one way out: what it started is shut down (quit.c quitShutdown, the sequence a quit from
 * the game runs too: SDL_Quit closes the window), then main returns code. */
static int mainEnd(int code) {
    if (mainPhase >= MAIN_SDL) quitShutdown(mainPhase >= MAIN_GPU);
    mainPhase = MAIN_BARE;
    return code;
}

/* The setup screen or the pre-game menu chose the other engine (directly or through a preset): the
 * game quits here, as from its menu, and that engine starts (system/engine.h engineRestart). main is
 * the game thread at a safe point, so the quit engineRestart asks for comes now. Returns when the
 * other engine cannot be started: this one plays. Either way the discs chosen are saved, and no start
 * after this one goes back to the command line's. */
static void startChosenEngine(void) {
    engineForgetDisc();
    int want = engineSetting();
    if (want >= 0 && want != engineThis() && engineRestart(want)) {
        const char* start = portStartHandoff();
        if (start) SDL_setenv_unsafe("XG_EXTRA_START", start, 1);
        quitNow();
    }
}

/* The setup screen closed for a starting disc of the other release (US or JP; ui.h): the game quits as
 * from its menu and that release's executable opens its setup screen on the same folder (system/engine.h
 * engineRestartRelease). Returns when it cannot be started: the setup then ends here. */
static void startChosenRelease(void) {
    char folder[4096];
    if (uiDiscSetupReleaseSwitch(folder, sizeof folder) && engineRestartRelease(folder)) {
        quitNow();
    }
}

#if defined(__linux__) && !defined(__ANDROID__)
#include <sys/prctl.h>
#endif
#if defined(XG_PIE) && defined(__linux__) && !defined(__ANDROID__)
#include <sys/personality.h>
#include <unistd.h>
/* A PIE build (port/CMakeLists.txt XG_PIE: every Linux release) runs where
 * the system's address randomisation puts it, somewhere new at every run
 * (xg-89ft.12). Save states hold addresses, and statefile.c puts the load
 * address in their build id, so a state from an earlier run converts
 * (stateportable.h) and one without a safe point holds for its run only.
 * XG_FIXED_ADDRESSES=1, a developer's switch for tools that compare memory
 * across runs, gives every run the same addresses: the first start turns
 * randomisation off for this process and executes itself again, once. */
static void fixedAddresses(char** argv) {
    if (!envFlag("XG_FIXED_ADDRESSES")) {
        return;
    }
    int now = personality(0xffffffff);
    if (now == -1 || (now & ADDR_NO_RANDOMIZE) || personality((unsigned long)now | ADDR_NO_RANDOMIZE) == -1) {
        return;
    }
    execv("/proc/self/exe", argv);
    personality((unsigned long)now); /* no such file: on with randomised addresses */
}
#endif

/* The PS1 executable's entry point (0x80019524, hand-written): it clears
 * main's BSS, resets the stack and enters kernelMain. The game calls it again
 * for its soft reset (softReboot: Start+Select+L1+R1); the PC unwinds to
 * main() and does the same there (port/src/system/reset.c). */
void startKernel(void) {
    gameStackAbandon();
    longjmp(kernelEntry, 1);
}

static const char* defaultDisc(void) {
    const char* env = settingsGet("disc");
    if (env != NULL && env[0] != '\0') {
        return env;
    }
#ifdef _WIN32
    {
        /* Try both locations for this release before the other release's. */
        static const char* const where[] = {
            "%s" BUILD_DISC1 ".cue", "%sbin\\" BUILD_DISC1 "\\" BUILD_DISC1 ".cue",
            "%s" OTHER_DISC1 ".cue", "%sbin\\" OTHER_DISC1 "\\" OTHER_DISC1 ".cue",
        };
        static char path[2048];
        const char* base = SDL_GetBasePath();
        for (size_t i = 0; base != NULL && i < SDL_arraysize(where); i++) {
            if (i == 2 && engineOtherRelease() == NULL) break;
            snprintf(path, sizeof path, where[i], base);
            FILE* f = fopen(path, "rb");
            if (f != NULL) {
                fclose(f);
                return path;
            }
        }
    }
#endif
#ifndef XG_ROOT
    /* A build to hand out (-DXG_DIST=ON) knows no folder of the machine that
     * built it: with no image configured the setup screen asks for one. */
    return "";
#else
    return XG_ROOT "/bin/" BUILD_DISC1 "/" BUILD_DISC1 ".cue";
#endif
}

/* Either engine can read the file. Only the release matters: the launcher
 * passes the original arguments on intact, before engineInit or any UI. */
static int ps1StateCommand(int argc, char** argv) {
    if (argc != 3 || !argv[2][0]) {
        fprintf(stderr, "Give --ps1-state-info the path to one save state file.\n");
        return 1;
    }
    Ps1StateFacts facts;
    Ps1StateBytes file;
    const char* why = ps1StateRead(argv[2], &file);
    if (!why) {
        const char* image = defaultDisc();
        settingsAbandon();
        CdImageInfo info;
        char detail[256];
        /* Check for a missing path quietly before the disc reader logs an open error. */
        if (!image[0] || cdRefusedImageKind(image) == CD_REFUSED_UNREADABLE ||
            !cdVerifyImage(image, &info, detail, sizeof detail)) {
            why = "Cannot read the starting disc image (set XG_DISC or choose a disc in setup).";
        } else if (SDL_strcmp(info.region, BUILD_REGION) != 0) {
            if (engineReleasePass()) {
                free(file.data);
                return RELEASE_PASS;
            }
            why = "This build needs a " BUILD_REGION " disc image.";
        }
        if (!why) {
            uint32_t bytes = 0;
            uint8_t* exe = portDataReadBoot(image, info.exe, PS1_STATE_LIMIT, &bytes);
            why = ps1StateInspect(&file, exe, bytes, &facts);
            free(exe);
        }
    }
    free(file.data);
    if (why) {
        fprintf(stderr, "%s\n", why);
        return 1;
    }

    static const char* const names[] = {"Fei", "Elly", "Citan", "Bart", "Billy", "Rico",
                                        "Emeralda", "Chu-Chu", "Maria", "Citan (sword)", "Emeralda (adult)"};
    printf("Release: %s\nDisc: %u\nRoom: %u\nParty: ", BUILD_REGION, facts.disc, facts.field);
    for (int i = 0; i < 3; i++) {
        unsigned id = facts.party[i];
        if (i) printf(", ");
        if (id < SDL_arraysize(names)) printf("%s (%u)", names[id], id);
        else printf("empty");
    }
    printf("\nGold: %u\nPlay time: %02u:%02u:%02u\n", facts.gold, facts.hours, facts.minutes, facts.seconds);
    for (int i = 0; i < 2 && facts.packing[i].kind; i++) {
        const Ps1Packing* p = &facts.packing[i];
        printf("%s: %s\nFirst stream offset: %zu\nStreams: %u\n", i ? "Inner packing" : "Packing",
               p->kind, p->offset, p->streams);
    }
    printf("Memory offset: %zu\n", facts.memoryOffset);
    return 0;
}

/* Validate before starting the log or the window. A hand-over repeats this
 * with the original arguments in the chosen engine or release. */
static int ps1StartCommand(const char* path, const char* disc) {
    Ps1StateBytes file;
    const char* reason = ps1StateRead(path, &file);
    if (reason) {
        fprintf(stderr, "%s\n", reason);
        return 1;
    }
    const char* notes = settingsLoadDeferred();
    if (enginePass()) {
        free(file.data);
        return ENGINE_PASS;
    }
#ifdef XG_BOTH_RELEASES
    engineTakeReleaseDiscs();
#endif
    if (!disc) disc = defaultDisc();
    CdImageInfo info;
    char why[256];
    if (!cdVerifyImageQuiet(disc, &info)) {
        reason = "Cannot read the starting disc image (give a disc image or choose one in setup).";
    } else if (SDL_strcmp(info.region, BUILD_REGION)) {
        if (engineReleasePass()) {
            free(file.data);
            return RELEASE_PASS;
        }
        reason = "This build needs a " BUILD_REGION " disc image.";
    } else if (!ps1StartRequestOnDisc(&file, disc, info.exe, why, sizeof why)) {
        reason = why;
    }
    free(file.data);
    if (reason) {
        settingsAbandon();
        fprintf(stderr, "%s\n", reason);
        return 1;
    }
    engineRedirect();
    fputs(notes, stderr);
    return 0;
}

/* The modules' data from the player's disc (system/gamedata.h), before
 * anything keeps or reads it. The game starts from an image of the build's
 * release (disc setup checked the region); the extras may start from either
 * release's, so for them the other configured images are tried too. */
static int loadGameData(SDL_Window* window, const char* image, int extras) {
    char why[1024], other[1024];
    if (portDataLoad(image, why, sizeof why)) {
        return 1;
    }
    const char* more[] = {extras ? cdSwapPath(1) : NULL, extras ? settingsGet("disc") : NULL,
                          extras ? defaultDisc() : NULL};
    for (int i = 0; i < 3; i++) {
        if (more[i] != NULL && more[i][0] != '\0' && SDL_strcmp(more[i], image) != 0 &&
            portDataLoad(more[i], other, sizeof other)) {
            return 1;
        }
    }
    fprintf(stderr, "xenogears: the game's data: %s\n", why);
    if (!envFlagOf(SDL_getenv("XG_HEADLESS"))) {
        char message[1400];
        snprintf(message, sizeof message,
                 "%s\n\nThe game's own data is read from your %s disc image at every start. Choose that image "
                 "(xenogears --setup).",
                 why, portDataRegionName());
        /* The startup dialogs use plain text. SDL adds an icon for each severity flag. */
        SDL_ShowSimpleMessageBox(0, "Xenogears", message, window);
    }
    return 0;
}

/* The interface's language (ui/l10n.h; not included here, so that this file's own text stays out of the
 * catalogs). */
const char* l10nText(const char* english);

/* main's status after a failure the player has been told about (explainGpuFailure): not a crash. Android's
 * crash report leaves such an end out (CrashReport.java EXPLAINED; the loader ends the process with main's
 * status), so a phone whose GPU cannot run the game shows its message, not a report at the next start. */
#define MAIN_EXPLAINED 3

/* The GPU could not start (gpuInit): why, in the log and, in the player's language, where they see it: a GPU
 * without what the game draws with used to look like a missing disc or a crash (xg-4w3us). */
static void explainGpuFailure(SDL_Window* window) {
    char text[1400];
    gpuFailureMessage(text, sizeof text, NULL);
    fprintf(stderr, "xenogears: %s\n", text);
    if (!envFlagOf(SDL_getenv("XG_HEADLESS"))) {
        gpuFailureMessage(text, sizeof text, l10nText);
        SDL_ShowSimpleMessageBox(0, "Xenogears", text, window);
    }
}

/* A modified disc (system/gamedata.h portDataReport, xg-mrj.4.9): what of the mod plays here. In the log and a
 * notice at every start; in a message box once per mod (settings.ini modified_disc_seen, a hash of the text),
 * when someone is there to read it. */
static void noticeModifiedDisc(SDL_Window* window) {
    char text[700], key[16];
    if (!portDataNotice(text, sizeof text)) {
        return;
    }
    fprintf(stderr, "xenogears: %s\n", text);
    const PortDataReport* r = portDataReport();
    if (!cdDiscCooked()) { /* (noticeCookedDisc's names the mod too) */
        if (r->mod[0]) {
            presentNoticeInTurn(0, NULL, N_("Playing %s"), r->mod);
        } else {
            presentNoticeInTurn(0, NULL, N_("A mod that changes the game"));
        }
    }
    uint32_t h = 2166136261u;
    for (const char* p = text; *p; p++) {
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    snprintf(key, sizeof key, "%08x", (unsigned)h);
    const char* seen = settingsGet("modified_disc_seen");
    if (!envFlagOf(SDL_getenv("XG_HEADLESS")) && (seen == NULL || SDL_strcmp(seen, key) != 0)) {
        SDL_ShowSimpleMessageBox(0, "Xenogears", text, window);
        settingsSet("modified_disc_seen", key);
    }
}

/* A cooked .iso as the game disc (cd/disc.c): its movies' sound is partly filled in. A notice at every start,
 * with a modified disc's name when there is one (F1's Current disc says more). */
static void noticeCookedDisc(void) {
    char text[700];
    if (!cdDiscCooked()) {
        return;
    }
    if (!portDataNotice(text, sizeof text)) {
        presentNoticeInTurn(0, N_("Movie sound is partly filled in"), N_("A 2048-byte ISO image"));
    } else if (portDataReport()->mod[0]) {
        presentNoticeInTurn(0, N_("A 2048-byte ISO image"), N_("Playing %s"), portDataReport()->mod);
    } else {
        presentNoticeInTurn(0, N_("A 2048-byte ISO image"), N_("A mod that changes the game"));
    }
}

/* portable.txt's folder could not be made or written (system/settings.h userFolder): the usual save folder holds
 * this run's settings and saves. In the log (settings.c), a corner note and a message box at every start, until the
 * copy moves to a folder the player may write or the file goes. */
static void noticeUserFolder(SDL_Window* window) {
    char why[2600], text[3400];
    if (userFolderMode(why, sizeof why) != USER_FOLDER_PORTABLE_FAILED) {
        return;
    }
    presentNoticeInTurn(0, N_("Settings and saves are in the usual folder"), N_("The portable folder cannot be used"));
    if (!envFlagOf(SDL_getenv("XG_HEADLESS"))) {
        char* used = userFolder();
        snprintf(text, sizeof text,
                 "portable.txt is beside the game, but its folder cannot be used:\n%s\n\nThis time settings and saves "
                 "are in %s. Move the game to a folder you can write to (not Program Files), or delete portable.txt.",
                 why, used != NULL ? used : "no folder");
        SDL_free(used);
        SDL_ShowSimpleMessageBox(0, "Xenogears", text, window);
    }
}

/* A player's run keeps its messages in a file beside settings.ini, and a crash adds what crashed
 * (system/crashlog.h, which has the rules). */
static void startCrashLog(int netplay) {
#ifndef __ANDROID__
    const char* settings = settingsPath();
    int player = settings != NULL && !envFlagOf(SDL_getenv("XG_HEADLESS"));
    if (!envFlagOrOf(SDL_getenv("XG_RUN_LOG"), player)) return;
    char folder[1024], about[256];
    int whole = settings != NULL && SDL_strlcpy(folder, settings, sizeof folder) < sizeof folder;
    size_t end = whole ? SDL_strlen(folder) : 0;
    while (end > 0 && folder[end - 1] != '/' && folder[end - 1] != '\\') end--;
    if (end > 0) folder[end - 1] = '\0';
    else SDL_strlcpy(folder, ".", sizeof folder);
    const char* version = releaseVersion();
    int release = version[0] != '\0';
    snprintf(about, sizeof about, "%s (%s), %s, the %s engine, %s", release ? version : "a development build",
             release ? releaseKindName(releaseKind()) : stateImageIdText(), BUILD_REGION, engineTitle(engineThis()), SDL_GetPlatform());
    crashLogStart(whole ? folder : NULL, netplay ? "netplay" : "", about);
#else
    (void)netplay;
#endif
}

/* The run before ended in a crash: where its file is, for a report, if it could be written. */
static void noticeCrash(void) {
    if (crashLogCopied()) {
        presentNoticeWhy(N_("last-crash.log is in the save folder"), N_("The last run ended in a crash"));
    } else if (crashLogLastCrashed()) {
        presentNotice(N_("The last run ended in a crash"));
    }
}

/* Use a reader of our own, whichever image the game starts on. */
static void dumpFinds(void) {
    const char* path = envTextOf(SDL_getenv("XG_FINDS_DUMP"));
    if (!path) return;
    XgDisc* disc = NULL;
    for (int i = 0; i < 2; i++) {
        const char* image = cdSwapPath(i);
        if (!image) continue;
        disc = xgDiscOpen(image, NULL);
        if (disc && xgDiscNumber(disc) == 1) break;
        xgDiscClose(disc);
        disc = NULL;
    }
    if (!disc) {
        fprintf(stderr, "finds: no readable Disc 1\n");
        return;
    }
    XgFindsScan* scan = xgFindsBegin(disc);
    int done;
    do {
        done = xgFindsStep(scan, 32);
    } while (done == 0);
    FILE* out = done > 0 ? fopen(path, "w") : NULL;
    if (done < 0) {
        fprintf(stderr, "finds: scan failed\n");
    } else if (!out) {
        fprintf(stderr, "finds: cannot open %s\n", path);
    } else {
        for (int i = 0; i < xgFindsCount(scan); i++) {
            const XgFind* f = xgFindsGet(scan, i);
            fprintf(out, "%s room=%d room2=%d actor=%d mark=%d.%d", f->kind == XG_FIND_CHEST ? "chest" : "gift",
                    f->room, f->room2, f->actor, f->variable, f->bit);
            for (int j = 0; j < f->itemCount; j++) {
                int item = f->items[j];
                char name[128];
                xgBeastItemName(disc, xgFindItemCategory(item), item & 255, name, sizeof(name));
                for (char* p = name; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
                fprintf(out, " item=%04X %s", item, name);
            }
            fputc('\n', out);
        }
        for (int i = 0; i < xgFindsUncertain(scan); i++) {
            const XgFindUncertain* u = xgFindsUncertainGet(scan, i);
            fprintf(out, "uncertain room=%d actor=%d pc=%04X 8C variable=%d\n", u->room, u->actor, u->pc, u->variable);
        }
        fprintf(out, "finds=%d uncertain=%d\n", xgFindsCount(scan), xgFindsUncertain(scan));
        int error = ferror(out);
        if (fclose(out) || error) fprintf(stderr, "finds: error writing %s\n", path);
    }
    xgFindsFree(scan);
    xgDiscClose(disc);
}

#ifdef XG_SHARED_LIBRARY
/* A shared-library build (port/CMakeLists.txt XG_SHARED): the launcher
 * (port/src/launcher) calls this, the library's only export. */
__attribute__((visibility("default"))) int xenogearsMain(int argc, char** argv);
int xenogearsMain(int argc, char** argv) {
#elif defined(XG_ENGINE_ENTRY)
/* One engine of an executable with both (port/CMakeLists.txt XG_ENGINE=both): the executable's
 * main (port/src/launcher/engines.c) calls this, the only name its engine's part keeps. Marked as
 * used from outside: nothing in the part calls it, and link-time optimisation of the part must keep it. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((externally_visible, used))
#else
__attribute__((used))
#endif
int XG_ENGINE_ENTRY(int argc, char** argv);
int XG_ENGINE_ENTRY(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
#ifdef _WIN32
    win32AttachConsole(); /* a GUI program: the log to a terminal it was started from */
#endif
#if defined(XG_PIE) && defined(__linux__) && !defined(__ANDROID__)
    fixedAddresses(argv);
#endif
    /* Started by an update's restart (system/engine.h engineStartAfter): the old process's exit
     * handlers (memory cards, settings.ini) done before anything here reads them. */
    engineWaitForStarter();
    if (argc > 1 && SDL_strcmp(argv[1], "--verify-discs") == 0)
        return cdVerifyCommand(argc - 2, argv + 2, engineOtherRelease() != NULL ? NULL : BUILD_REGION);
    if (argc > 1 && SDL_strcmp(argv[1], "--help") == 0) {
        puts("Usage: xenogears [--setup] [--menu] [--extras] [--state FILE] [disc.cue]\n"
#ifndef __ANDROID__
             "       xenogears PLAYLIST.m3u[8]\n"
#endif
             "       xenogears --verify-discs FIRST.cue [OTHER.cue]\n"
             "       xenogears --ps1-state FILE [disc.cue]\n"
             "       xenogears --ps1-state-info FILE\n"
             "--setup: choose, verify and save the starting and other disc\n"
             "--menu: open the pre-game menu (presets, settings, discs, BIOS) before starting\n"
             "--state FILE: start the game from a save state (F1 > Save states)\n"
             "--ps1-state FILE: start at the entrance of the room in a PS1 save state\n"
             "--ps1-state-info FILE: inspect a PS1 emulator's save state\n"
             "No image argument: XG_DISC, saved disc, then the local build default");
        return 0;
    }
    /* xenogears --card ...: the memory card tool (port/src/card/mcs.c). */
    if (argc > 1 && SDL_strcmp(argv[1], "--card") == 0) {
        return cardCommand(argc - 2, argv + 2);
    }
    if (argc > 1 && SDL_strcmp(argv[1], "--ps1-state-info") == 0) {
        return ps1StateCommand(argc, argv);
    }
    /* The launch arguments as given, before main takes its options off them: what a hand-over to the
     * other engine passes on (system/engine.h's carry list). */
    engineInit(argc, argv);
    /* xenogears --netplay host|join ...: Battling with a player elsewhere
     * (port/src/system/netplay.c); its own arguments come off here. */
    int netplay = netplayArgs(&argc, &argv);
    if (netplay < 0) {
        return 2;
    }
    /* xenogears --extras [disc]: the extras alone (port/src/extras/extras.h). */
    int extras = 0, setup = 0, startMenu = 0;
    const char* ps1 = NULL;
    static const char* state; /* static: still right after the soft reset's longjmp */
    while (argc > 1 && (SDL_strcmp(argv[1], "--extras") == 0 || SDL_strcmp(argv[1], "--setup") == 0 ||
                        SDL_strcmp(argv[1], "--menu") == 0 || SDL_strcmp(argv[1], "--ps1-state") == 0 ||
                        (SDL_strcmp(argv[1], "--state") == 0 && argc > 2))) {
        extras |= SDL_strcmp(argv[1], "--extras") == 0;
        setup |= SDL_strcmp(argv[1], "--setup") == 0;
        startMenu |= SDL_strcmp(argv[1], "--menu") == 0;
        if (SDL_strcmp(argv[1], "--ps1-state") == 0) {
            if (ps1 || argc < 3 || !argv[2][0]) {
                fprintf(stderr, "Give --ps1-state the path to one save state file.\n");
                return 1;
            }
            ps1 = argv[2];
            argc--;
            argv++;
        } else if (SDL_strcmp(argv[1], "--state") == 0) {
            state = argv[2];
            argc--;
            argv++;
        }
        argc--;
        argv++;
    }
    if (ps1 && (state || extras || netplay || argc > 2 || (argc > 1 && argv[1][0] == '-'))) {
        fprintf(stderr, "Give --ps1-state one save state file and an optional disc image.\n");
        return 1;
    }
    if (argc > 2 || (argc > 1 && argv[1][0] == '-')) {
        fprintf(stderr, "xenogears: unknown arguments; use --help\n"); return 2;
    }
    /* The engine the player asked for (system/engine.h): the other one takes over here, with the
     * launch arguments, when it is wanted and found. Nothing with effects comes before this. */
    if (ps1) {
        int result = ps1StartCommand(ps1, argc > 1 ? argv[1] : NULL);
        if (result) return result;
    } else {
        if (enginePass()) return ENGINE_PASS; /* both engines in this executable: its main calls the other's entry */
        engineRedirect();
#ifdef XG_BOTH_RELEASES
        engineTakeReleaseDiscs();
#endif
    }
    startCrashLog(netplay);
    startNotesBegin();
#if defined(__linux__) && !defined(__ANDROID__)
    /* debug_attach=1 (XG_DEBUG_ATTACH=1 for one run; default off): a debugger
     * started by any program of the same user may attach to this process.
     * Most desktops let only a process's own ancestors attach (Yama's
     * ptrace_scope 1), so a fault that shows after hours of play could not be
     * looked at in the running game. */
    settingsDescribe("debug_attach", "debug_attach: 1 lets a debugger of the same user attach to the running game "
                                     "(Linux; default 0)");
    if (settingsBool("debug_attach", 0)) {
        if (prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0) == 0) {
            engineNotePtracer();
        }
    }
#endif
    const char* savedDisc = settingsGet("disc");
    setup |= !ps1 && argc == 1 && (savedDisc == NULL || savedDisc[0] == 0) && cdSetupInteractive();
    const char* disc = argc > 1 ? argv[1] : defaultDisc();
    int fromPlaylist = 0;
#ifndef __ANDROID__
    CdPlaylist playlist;
    /* --setup opens on the playlist's discs; on one this build cannot use, as on an image it cannot use. */
    fromPlaylist = argc > 1 && !ps1 && !extras && !netplay && cdIsPlaylist(disc) &&
                   (!setup || cdResolvePlaylist(disc, BUILD_REGION, &playlist));
    if (fromPlaylist) {
        if (!setup && !cdResolvePlaylist(disc, NULL, &playlist)) return 1;
        if (SDL_strcmp(playlist.info[0].region, BUILD_REGION) != 0) {
            if (engineReleasePass()) {
                crashLogPass();
                return RELEASE_PASS;
            }
            fprintf(stderr, "disc verification: %s contains %s images; this game build requires %s images.\n",
                    disc, playlist.info[0].region, BUILD_REGION);
            return 1;
        }
    } else
#endif
    /* A direct image of the other release can also pass to that release's part.
     * If unavailable, the ordinary disc setup handles the region mismatch. */
    if (!ps1 && !extras && disc != NULL && disc[0] != '\0') {
        CdImageInfo info;
        if (cdVerifyImageQuiet(disc, &info) && SDL_strcmp(info.region, BUILD_REGION) != 0 &&
            engineReleasePass()) {
            crashLogPass();
            return RELEASE_PASS;
        }
    } else if (!ps1 && setup && argc == 1 && !extras && !netplay && engineOtherRelease() != NULL) {
        /* With no starting image, prefer this release if both are nearby. */
        char found[4096];
        if (!cdSetupDiscover(BUILD_REGION, NULL, 0, found) && cdSetupDiscover(OTHER_REGION, NULL, 0, found) &&
            engineReleasePass()) {
            crashLogPass();
            return RELEASE_PASS;
        }
    }
    /* Take this restart's choice out of the environment before another restart can inherit it.
     * Wait for the disc, setup and any requested load before acting on it. */
    char inherited[PORT_START_TEXT] = "";
    const char* extraStart = envTextOf(SDL_getenv("XG_EXTRA_START"));
    if (extraStart) {
        if (!netplay && !extras && !ps1 && !state && envFlagOf(SDL_getenv("XG_STARTUP_DONE")) &&
            !envText("XG_SLOWDOWN") && !envText("XG_LOAD_SAVE") && SDL_strlen(extraStart) < sizeof inherited)
            SDL_strlcpy(inherited, extraStart, sizeof inherited);
        SDL_unsetenv_unsafe("XG_EXTRA_START");
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_EXTRA_START");
    }
    /* The Windows setup's "Setup screen at the next start" (system/release.h setup=): only the release
     * that stays records the request, once, as it opens the setup screen. */
    const char* setupRequest = releaseSetupRequest();
    if (argc == 1 && setupRequest[0] != 0 && !extras && !netplay && cdSetupInteractive() &&
        !envFlagOf(SDL_getenv("XG_STARTUP_DONE"))) {
        const char* seen = settingsGet("setup_request_seen");
        if (seen == NULL || SDL_strcmp(seen, setupRequest) != 0) {
            fprintf(stderr, "xenogears: the setup asked for the setup screen (%s)\n", setupRequest);
            setup = 1;
            settingsSet("setup_request_seen", setupRequest);
            settingsSave();
        }
    }
    if (netplay && !netplayConnect(disc)) { /* the handshake; the session's options before hwInit reads them */
        return 1;
    }
#ifdef __ANDROID__
    if (netplay && envTextOf(SDL_getenv("XG_NETPLAY_STATUS_FILE")) != NULL) androidActivityAction("netplayConnected");
#endif

    /* Gamepads through the kernel's drivers, not libusb: reading some devices'
     * descriptors through libusb blocks SDL_Init indefinitely. */
    SDL_SetHint(SDL_HINT_HIDAPI_LIBUSB, "0");
    /* Android's Back comes as a key (SDL_SCANCODE_AC_BACK: the menu, pad.c)
     * instead of leaving the app. */
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    /* The controller in the background (Controls > Background input, pad.c
     * padSetBackgroundInput): off, SDL's default, it drops gamepad presses while
     * no window of ours has the keyboard focus; on, the pad plays either way. */
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, settingsBool("pad_background", 0) ? "1" : "0");
    /* Headless runs (tests, sweeps) take no gamepads: they would read the
     * controller of whoever is playing on the same machine (scripted input
     * comes from XG_PAD_SCRIPT and the UI/extras scripts instead). */
    SDL_InitFlags gamepad = envFlagOf(SDL_getenv("XG_HEADLESS")) ? 0 : SDL_INIT_GAMEPAD;
    /* The window's application id (Wayland app_id, X11 class): a compositor's
     * rules and tiling scripts can tell the game apart from SDL's default
     * "SDL_App" (Krohnkite tiled it into a third of the screen, xg-kma). */
    SDL_SetAppMetadata("Xenogears", NULL, "xenogears");
    shaderWordsStart(); /* on a thread beside all that comes before the GPU's start */
    if (!SDL_Init(SDL_INIT_VIDEO | gamepad)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        shaderWordsShutdown();
        return 1;
    }
    /* Sound on its own: a machine with no sound device (a VM, FreeBSD without
     * /dev/dsp, a desktop with no output, an SDL_AUDIO_DRIVER that isn't
     * there) plays silent instead of not starting (xg-bh74o). SDL's dummy
     * driver takes the frames at the device's pace, as in headless runs, so
     * the SPU's output, the menu's sounds and the extras' streams open as
     * they would on a device. */
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "audio: no sound device (%s): playing without sound\n", SDL_GetError());
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) fprintf(stderr, "audio: dummy driver: %s\n", SDL_GetError());
    }
    mainPhase = MAIN_SDL;
    statePortablePin(); /* an update may replace the files beside a running game */
    releaseLog(); /* which release this is and how it was installed (system/release.h) */
#ifdef XG_UPDATER
    updateInstallCleanup(); /* what an update left: its .old files, its download (update/update_install.h) */
#endif
    addOverlays(); /* before the GPU starts: the setup screen draws with it */
    /* Size, position and fullscreen from settings.ini (port/src/gpu/present.c). */
    SDL_Window* window = presentCreateWindow("Xenogears");
    if (window == NULL) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        /* SDL loads Vulkan for the window, so without a driver there is no window either: the player reads why,
         * as when gpuInit fails (nothing at all happened on a Windows PC with no Vulkan driver). */
        if (!SDL_Vulkan_LoadLibrary(NULL)) {
            explainGpuFailure(NULL);
            return mainEnd(MAIN_EXPLAINED);
        }
        return mainEnd(1);
    }

    /* The starting image (cd/setup.h): valid, or the setup screen (from an
     * image found elsewhere, or with none: then before the disc opens). */
    char setupImage[4096];
    const char* selected = setupImage;
    const char* region = extras ? NULL : BUILD_REGION;
    int first;
#ifndef __ANDROID__
    if (fromPlaylist) {
        selected = playlist.paths[0];
        first = CD_SETUP_OK;
    } else
#endif
    {
        first = cdSetupFirst(window, disc, region, setupImage);
    }
    int setupFlags = 0;
    setup |= first == CD_SETUP_FOUND;
    if (first == 0 || !hwInit()) {
        return mainEnd(1);
    }
    if (first == CD_SETUP_NONE) {
        if (!gpuInit(window)) {
            explainGpuFailure(window); /* (the setup screen, which would find the disc, draws with it too) */
            return mainEnd(MAIN_EXPLAINED);
        }
        mainPhase = MAIN_GPU;
        if (!uiDiscSetup(region, UI_SETUP_NO_DISC, setupImage, sizeof setupImage)) {
            startChosenRelease();
            return mainEnd(0);
        }
        setup = 0;
        SDL_setenv_unsafe("XG_STARTUP_DONE", "1", 1); /* do not reopen the startup menu on this same launch */
        startChosenEngine(); /* the setup screen chose the other engine */
    }
    cdWarmDefer(1); /* start file-cache warming once Vulkan and module init finish */
    int opened;
#ifndef __ANDROID__
    if (fromPlaylist) {
        opened = cdSwapOpenPlaylist(&playlist, cdOpenDisc);
    } else
#endif
    {
        opened = cdOpenDisc(selected);
    }
    if (!opened || !loadGameData(window, selected, extras)) {
        return mainEnd(1);
    }
    if (mainPhase < MAIN_GPU) {
        if (!gpuInit(window)) {
            explainGpuFailure(window);
            return mainEnd(MAIN_EXPLAINED);
        }
        mainPhase = MAIN_GPU;
    }
    noticeModifiedDisc(window);
    noticeCookedDisc();
    noticeUserFolder(window);
    /* A translation's discs: the game's text and the movie captions follow them (once; system/gametext.h) */
    gameTextFollowDisc(portDataReport()->mod, portDataReport()->language);
    regionalInit();
    portModulesInit();
    kromInit(selected); /* the BIOS image's kanji font (system/krom.c, XG_BIOS) */
#ifdef __ANDROID__
    /* An update's note on the save states that only another version loads: here, as a state of a disc that is not
     * open yet would count as one of a missing disc. */
    androidUpdateCheck(window);
    /* The activity holds the BIOS choice (the loader's XG_BIOS); without one, its notice. */
    androidBiosAsk(window);
#endif
    /* One start asks one question at most: after a crash whether to make a report of it, here, before the
     * start menu and the game; else about the update check, below. A further question takes its place in
     * this order. */
    int asked = crashLogLastCrashed() && !extras && !netplay && cdSetupInteractive() && uiAskCrash();
    if (!asked) noticeCrash();
    /* The startup and BIOS menus save the mounted pair on Start. An explicit
     * playlist is for this run only, so it goes straight to the game. */
    const char* bios = settingsGet("bios");
    if (!fromPlaylist && kromPath() == NULL && (bios == NULL || SDL_strcmp(bios, "none") != 0) &&
        !envFlagOf(SDL_getenv("XG_HEADLESS"))) {
        if (!setup) setupFlags |= UI_SETUP_BIOS;
        setup = 1;
    }
    /* Opt-in pre-game menu (menu_on_startup=1, off by default, or --menu): opens
     * before the game boots so presets, engine and settings apply immediately.
     * Skipped after an engine hand-over from the pre-game menu (XG_STARTUP_DONE=1). */
    if (!fromPlaylist && !setup && !extras && !netplay && !envFlagOf(SDL_getenv("XG_STARTUP_DONE")) &&
        (startMenu || (cdSetupInteractive() && settingsBool("menu_on_startup", 0)))) {
        setup = 1;
        setupFlags |= UI_SETUP_STARTUP;
    }
    if (setup && !uiDiscSetup(region, setupFlags, NULL, 0)) {
        startChosenRelease();
        return mainEnd(0);
    }
    /* The pre-game / setup screen may have switched engines (directly or via a
     * preset): hand over to the chosen engine now before booting the game, and
     * mark startup done so the handed-over process launches straight in. */
    if (setup) {
        SDL_setenv_unsafe("XG_STARTUP_DONE", "1", 1);
        startChosenEngine();
    }
#ifdef XG_UPDATER
    /* The update check (update/update_check.h): asked once, here, before the game (right after the
     * setup screen's Start on a first run); then, when the player chose it, once a day in the
     * background (gpu/libgpu.c's vblank). */
    if (!asked && updateShouldAsk()) {
        uiAskUpdates();
    }
#endif
    disc = cdSwapPath(0);
    if (kromPath() == NULL && SDL_strcmp(disc, selected) != 0) {
        kromInit(disc); /* the starting image changed: its folder's BIOS */
    }
    if (extrasInit != NULL) {
        extrasInit(); /* the modules' data as loaded, for the extras' sandbox */
    }
    if (!netplay) stateRememberBoot();
    if (extras) {
        gpuPrepareSceneMsaa();
        int game = 0;
        if (extrasMain == NULL) {
            fprintf(stderr, "xenogears: this build has no extras\n");
        } else {
            game = extrasMain(); /* 1: left into the game (a scene to replay) */
        }
        if (game != 1) {
            return mainEnd(0);
        }
    }
    int save = loadSaveEnv();
    StatePendingLoad pending;
    int havePending = !netplay && !extras && statePendingConsume(&pending);
    /* Either setup screen replaces the previous engine's choice, including a plain Start. */
    if (save || extras || setup || ps1 ||
        (inherited[0] && first != CD_SETUP_NONE && !havePending && portRestoreStart(inherited)))
        portStartPrepare();
    startNotesPost(!netplay && !extras && state == NULL && !ps1);
    uiAchievementsInit();
    achievementsStartup();

    if (setjmp(kernelEntry) != 0) {
        portSoftReset();
        havePending = !netplay && !extras && statePendingConsume(&pending);
    }
    int pendingQueued = 0;
    if (havePending) {
        if (pending.targetEngine == (uint32_t)engineThis()) {
            fprintf(stderr, "state: resuming pending cross-engine load (%s, from pid %u)\n", pending.path,
                    (unsigned)pending.starterPid);
            stateRequestApprovedLoad(&pending);
            pendingQueued = 1;
            state = NULL;
        } else {
            fprintf(stderr, "state: pending load was for the %s engine, not %s: ignored\n",
                    engineTitle((int)pending.targetEngine), engineTitle(engineThis()));
        }
    }
    if (!pendingQueued && state != NULL) {
        stateRequestLoadFileCli(state); /* at the game's first VSync, once the boot has set the machine up */
        state = NULL;
    }
    texturePackPrepare(); /* the pack indexes now, while no sound plays (the first push opens it) */
    if (texturePackLibraries()) {
        gpuPackPrepare(); /* and their GPU cache and upload room */
    }
    dumpFinds();
    uiPrepare(); /* the touch pad's first picture's set-up now, not in that vblank */
    gpuPrepareSceneMsaa();
    fprintf(stderr, "xenogears: entering kernelMain\n");
    coresPlayerPriority(); /* a player's run asks for nice -5 where the system allows it (system/cores.h) */
    coresPinGameThread(); /* on a hybrid CPU, the game thread on the fast cores (system/cores.h) */
    hwGameStart(); /* the boot is out of the clock: no vblank backlog at the start */
    cdWarmDefer(0);
    gameStackRun(kernelMain); /* on a stack of its own (system/gamestack.h: save states) */
    fprintf(stderr, "xenogears: kernelMain returned\n");
    return mainEnd(0);
}
