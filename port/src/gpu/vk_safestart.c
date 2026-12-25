/*
 * The safe start (xg-m4i71; what it is, its levels and its files' text:
 * safestart.h): a start that dies inside the GPU's setup (a driver that
 * crashes while it makes the device or compiles a pipeline, which leaves no
 * error to recover from) makes the next start take a safer path.
 *
 * The marker: written once the device is chosen and before vkCreateDevice,
 * removed once the setup is behind (the second picture presented: the first
 * one's own commands, and the pipelines they use, have reached the driver by
 * then) or when the start ends without a crash (no device it can use, a
 * shutdown). Found at a start, the start before died in between. A device
 * lost within the start's first EARLY_PRESENTS pictures puts it up again
 * (safeStartLost): a driver that gives up on the first pictures it draws is
 * the setup's fault as much as one that crashes in it, and the game then ends
 * (exit status 1; on Android an exit the loader's report counts as a crash,
 * CrashReport.reported). The Pixel 9 and 10a's Mali-G715 lost the device at
 * the submit after the second picture, at every start (xg-c4lww).
 *
 * The record: the level a safe start took, for the device, its driver
 * (driverVersion, pipelineCacheUUID) and the app's version (Android: the app's
 * versionName; elsewhere the release's version, or this build's image id), so
 * that later starts there stay safe without dying first.
 *
 * The marker names its process. On Android the app passes the processes of
 * its own that the system says crashed (XG_ANDROID_CRASHED: ApplicationExitInfo's
 * native crashes, Java crashes and ANRs, and the game process's failed ends and
 * kills while on the screen; CrashReport.reported, XgActivity): a marker of a process
 * not among them was left by a start that was ended (the player swept the app
 * away, the system stopped it), and is forgotten. Elsewhere a marker is a
 * crash.
 *
 * Both lie beside the pipeline cache's file (vk_pipelinecache.c): <file>.setup
 * and <file>.safe. No file there (a headless run without a named cache,
 * XG_VK_PIPELINE_CACHE=none): neither, and every start the normal path.
 * XG_VK_SAFE_START=0, 1 or 2 takes that level for this start whatever the
 * files say, and leaves the record as it is.
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "vk_internal.h"
#include "safestart.h"
#include "system/env.h"
#include "system/gamecopy.h"

#ifdef _WIN32
#define processId() ((long)_getpid())
#else
#define processId() ((long)getpid())
#endif

/* The app's version (system/release.c) and this build's image id (system/statefile.c); weak: the GPU's tests
 * have no system layer. */
const char* releaseVersion(void) __attribute__((weak));
const char* stateImageIdText(void) __attribute__((weak));
int gameCopyRuns(long process) __attribute__((weak)); /* (system/gamecopy.c) */

#define SETUP_PRESENTS 2   /* pictures presented before the setup counts as behind */
#define SETUP_LONGEST (180 * SDL_NS_PER_SECOND) /* a copy still in its setup after this hangs in the driver */
#define EARLY_PRESENTS 600 /* a device lost before this many (about 10 s; a start from a disc submits its first
                              * picture after the boot, near 190 headless): the marker up again */

static struct {
    char marker[1024], record[1024]; /* "": none */
    int up;                          /* the marker is on disk */
    int presents;                    /* pictures presented, counted up to EARLY_PRESENTS */
    char text[SAFE_START_TEXT_MAX];  /* the marker's text (safeStartLost writes it again) */
    size_t textSize;
} ss;

static void appIdentity(char* out, size_t size) {
    const char* version = envText("XG_APP_VERSION");
    if (version == NULL && releaseVersion != NULL) version = releaseVersion();
    char image[64] = "";
    if ((version == NULL || version[0] == '\0') && stateImageIdText != NULL) {
        snprintf(image, sizeof image, "build %s", stateImageIdText());
        version = image;
    }
    snprintf(out, size, "%s", version != NULL ? version : "");
    for (char* c = out; *c != '\0'; c++) {
        if ((unsigned char)*c < 0x20 || (unsigned char)*c >= 0x7f) *c = '?';
    }
}

/* What a level turns off, for the log. */
static const char* levelWhat(int level) {
    return level >= 2 ? "interlock, the ordered fallback, hi-res, the scene effects, the extra queues and the "
                        "pipeline cache off as well"
                      : "tile image, sparse images and present timing off, and the pipeline cache made anew";
}

/* Writes text to path whole (beside it, then renamed over it). */
static int writeWhole(const char* path, const char* text, size_t size) {
    char beside[sizeof ss.marker + 8];
    snprintf(beside, sizeof beside, "%s.new", path);
    if (SDL_SaveFile(beside, text, size) && SDL_RenamePath(beside, path)) return 1;
    gpuLog("vulkan: safe start: %s not written (%s)", path, SDL_GetError());
    SDL_RemovePath(beside);
    return 0;
}

/* Whether the marker's process is another copy of the game in its setup now, not one that hangs there. */
static int copyBeside(long process) {
    if (gameCopyRuns == NULL || !gameCopyRuns(process)) return 0;
    SDL_PathInfo info;
    SDL_Time now;
    return !SDL_GetPathInfo(ss.marker, &info) || !SDL_GetCurrentTime(&now) || now - info.modify_time < SETUP_LONGEST;
}

int safeStartBegin(int headless) {
    memset(&ss, 0, sizeof ss);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    SafeStartDevice dev;
    memset(&dev, 0, sizeof dev);
    dev.vendorID = props.vendorID;
    dev.deviceID = props.deviceID;
    dev.driverVersion = props.driverVersion;
    memcpy(dev.uuid, props.pipelineCacheUUID, sizeof dev.uuid);
    appIdentity(dev.app, sizeof dev.app);

    char cache[sizeof ss.marker - 8];
    pipelineCachePath(headless, cache, sizeof cache);
    if (cache[0] != '\0') {
        snprintf(ss.marker, sizeof ss.marker, "%s.setup", cache);
        snprintf(ss.record, sizeof ss.record, "%s.safe", cache);
    }
    size_t markerSize = 0, recordSize = 0;
    char* marker = ss.marker[0] != '\0' ? SDL_LoadFile(ss.marker, &markerSize) : NULL;
    char* record = ss.record[0] != '\0' ? SDL_LoadFile(ss.record, &recordSize) : NULL;
    SafeStartPlan plan = safeStartDecide(&dev, marker, markerSize, record, recordSize, envText("XG_ANDROID_CRASHED"),
                                         copyBeside);
    SDL_free(marker);
    SDL_free(record);

    char who[384];
    snprintf(who, sizeof who, "%s, driver 0x%08x, app %s", props.deviceName, (unsigned)props.driverVersion,
             dev.app[0] != '\0' ? dev.app : "?");
    long forced = envInt("XG_VK_SAFE_START", -1);
    if (forced >= 0) {
        plan.level = forced > SAFE_START_LOWEST ? SAFE_START_LOWEST : (int)forced;
        gpuLog("vulkan: safe start: level %d (XG_VK_SAFE_START)%s%s", plan.level, plan.level ? ": " : "",
               plan.level ? levelWhat(plan.level) : "");
    } else {
        switch (plan.why) {
        case SAFE_START_CRASHED:
            if (plan.lastLevel == 0) {
                gpuLog("vulkan: safe start: the last start ended during GPU setup (%s); %s for this driver and app "
                       "version", who, levelWhat(1));
            } else {
                gpuLog("vulkan: safe start: the last start ended during GPU setup at safe start level %d too (%s); %s",
                       plan.lastLevel, who, levelWhat(plan.level));
            }
            break;
        case SAFE_START_BOTTOM:
            gpuLog("vulkan: safe start: the last start ended during GPU setup at the safest level (%s); nothing "
                   "safer is left, so this start takes that level again", who);
            break;
        case SAFE_START_KEPT:
            gpuLog("vulkan: safe start: level %d kept for this driver and app version (an earlier start ended during "
                   "GPU setup; %s)", plan.level, who);
            break;
        case SAFE_START_STOPPED:
            if (plan.level == 0) {
                gpuLog("vulkan: the last start was ended during GPU setup without a crash (process %ld, stopped by the "
                       "player or the system); this one starts as usual", plan.lastProcess);
            } else {
                gpuLog("vulkan: the last start was ended during GPU setup without a crash (process %ld, stopped by the "
                       "player or the system); safe start level %d kept for this driver and app version (%s)",
                       plan.lastProcess, plan.level, who);
            }
            break;
        case SAFE_START_OTHER:
            gpuLog("vulkan: the last start ended during GPU setup with another driver or app version; this one (%s) "
                   "tries the normal path", who);
            break;
        case SAFE_START_BESIDE:
            gpuLog("vulkan: another copy of the game prepares its graphics now (process %ld); this one starts as usual",
                   plan.lastProcess);
            break;
        case SAFE_START_NORMAL:
            break;
        }
        if (plan.forget) {
            SDL_RemovePath(ss.record);
            gpuLog("vulkan: safe start: the record of another driver or app version removed; the normal path again");
        }
        if (plan.keep) {
            char text[SAFE_START_TEXT_MAX];
            size_t n = safeStartFormat(&dev, plan.level, processId(), text, sizeof text);
            if (n > 0) writeWhole(ss.record, text, n);
        }
    }
    vk.safeLevel = plan.level;
    /* The pipeline cache's file is what the driver wrote before: not handed back to the start after one that
     * died in setup (it is removed), nor ever at the safest level. A start that stays safe (the record) makes a
     * new one: should the driver die on its own data again, the next start is the safest. */
    vk.safeNoCache = plan.level >= SAFE_START_LOWEST ||
                     (plan.level > 0 && (forced >= 0 || plan.why == SAFE_START_CRASHED || plan.why == SAFE_START_BOTTOM));

    if (ss.marker[0] != '\0') {
        size_t n = safeStartFormat(&dev, plan.level, processId(), ss.text, sizeof ss.text);
        ss.textSize = n;
        /* (another copy's marker stays that copy's: neither written over nor removed) */
        ss.up = n > 0 && plan.why != SAFE_START_BESIDE && writeWhole(ss.marker, ss.text, n);
    }
    return plan.level;
}

void safeStartPresented(void) {
    if (ss.presents < EARLY_PRESENTS) ss.presents++;
    if (!ss.up || ss.presents < SETUP_PRESENTS) return;
    SDL_RemovePath(ss.marker);
    ss.up = 0;
}

int safeStartPictures(void) {
    return ss.presents;
}

void safeStartLost(void) {
    if (ss.up || ss.textSize == 0 || ss.presents >= EARLY_PRESENTS) return;
    ss.up = writeWhole(ss.marker, ss.text, ss.textSize);
    if (ss.up) {
        gpuLog("vulkan: safe start: the device was lost %d picture%s into this start; the next start takes a safer "
               "path (level %d now)", ss.presents, ss.presents == 1 ? "" : "s", vk.safeLevel);
    }
}

void safeStartEnd(void) {
    if (ss.up) SDL_RemovePath(ss.marker);
    ss.up = 0;
}

void safeStartCrashTest(void) {
    if (!envTestFlag("XG_VK_CRASH_IN_SETUP")) return;
    gpuLog("vulkan: XG_VK_CRASH_IN_SETUP: a crash inside GPU setup (safe start level %d)", vk.safeLevel);
    fflush(stderr);
#ifdef __ANDROID__
    SDL_Delay(200); /* the loader's log thread writes the line to last-run.log */
#endif
#ifdef _WIN32
    static int* volatile nowhere;
    *nowhere = 0; /* (its raise() only ends the process) */
#endif
    raise(SIGSEGV);
    abort(); /* (should a handler have taken the signal) */
}
