/*
 * The safe start (xg-m4i71): what a start does when the one before it ended
 * inside the GPU's setup. A driver that crashes while it makes the device or
 * compiles a pipeline gives no error to recover from, only a dead process, so
 * the port leaves a marker on disk for the length of its setup
 * (vk_safestart.c): a marker found at the next start means that start ended
 * there, and this start takes a safer path, one level lower each time:
 *
 *   0  the normal path
 *   1  a safe start: no tile image passes, no sparse images, no present
 *      timing; the pipeline cache's file removed, and neither read nor
 *      written at that start (later starts at this level make a new one)
 *   2  the safest: no fragment shader interlock, no ordered fallback (the
 *      exact split batches), no hi-res copy (the native resolution), no scene
 *      effects, one queue and no pipeline cache, as well
 *
 * A level above 0 is remembered (the record) for the device, its driver and
 * the app's version: later starts there take it without dying first, and a
 * new driver or a new version of the app tries the normal path again. A start
 * that dies at the lowest level starts at it again: nothing lower is left.
 *
 * Where the system says which of the app's processes crashed (Android's
 * ApplicationExitInfo, through the loader), a marker whose process is not one
 * of them was left by a start that was ended, not by a crash: the player swept
 * the app away, or the system stopped it, during its setup. That start is
 * forgotten. Elsewhere a marker counts as a crash, unless the process that
 * left it still runs and is a copy of the game (xg-g9gcl): the player started
 * the game again while the first copy prepared its graphics. That marker is
 * the other copy's: this start goes its normal way and leaves it alone.
 *
 * No file and no Vulkan call here: text in, text out. A marker and a record
 * are the same few lines of text, the first naming the format:
 *
 *   xenogears safe start 1
 *   level=1
 *   process=12345
 *   vendor=0x13b5
 *   device=0xb8a3d000
 *   driver=0x0d8c0000
 *   uuid=<pipelineCacheUUID, 32 hex digits>
 *   app=<the app's version, or its build's id>
 *
 * A marker that does not read (cut short, damaged) still says the last start
 * ended in setup; a record that does not read is no record.
 */
#ifndef PORT_GPU_SAFESTART_H
#define PORT_GPU_SAFESTART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SAFE_START_LOWEST 2    /* the safest level */
#define SAFE_START_APP_MAX 96  /* the app's version, with its terminating zero */
#define SAFE_START_TEXT_MAX 320 /* a marker's or a record's text, at most */

/* The device, its driver and the app a start ran (VkPhysicalDeviceProperties). */
typedef struct {
    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t driverVersion;
    uint8_t uuid[16]; /* pipelineCacheUUID */
    char app[SAFE_START_APP_MAX];
} SafeStartDevice;

typedef enum {
    SAFE_START_NORMAL,  /* no marker, no record of this device: the normal path */
    SAFE_START_CRASHED, /* the last start ended during setup: one level lower than it */
    SAFE_START_BOTTOM,  /* ... at the lowest level already: that level again */
    SAFE_START_KEPT,    /* a record of this device, driver and app: its level */
    SAFE_START_OTHER,   /* the last start ended during setup with another driver or app: the normal path */
    SAFE_START_STOPPED, /* the last start was ended during setup, and did not crash: the record's level */
    SAFE_START_BESIDE,  /* another copy of the game is in its setup now: the record's level, its marker left alone */
} SafeStartWhy;

/* What this start does. */
typedef struct {
    int level;        /* 0 to SAFE_START_LOWEST */
    int lastLevel;    /* SAFE_START_CRASHED, _BOTTOM, _STOPPED: the level the last start ended at (_BESIDE: runs at) */
    long lastProcess; /* ... and its process (0 when the marker does not read) */
    SafeStartWhy why;
    int keep;         /* a record of this device at `level` is wanted (level > 0) */
    int forget;       /* the record there is another device's, driver's or app's, or does not read: removed */
} SafeStartPlan;

/* The plan for `dev`, from the marker and the record found (NULL: none; a
 * found file of 0 bytes is "" with size 0) and `crashed`, the processes of
 * the app that the system says crashed, as decimal numbers separated by
 * commas ("none": not one); NULL when it does not say. `beside` says whether
 * a process is another copy of the game in its setup now; NULL: none is. */
SafeStartPlan safeStartDecide(const SafeStartDevice* dev, const char* marker, size_t markerSize, const char* record,
                              size_t recordSize, const char* crashed, int (*beside)(long process));

/* The text of a marker or a record of `dev` at `level`, written by process
 * `process` (1 or more), into out[0..size), with its terminating zero; its
 * length, or 0 when out is too short. */
size_t safeStartFormat(const SafeStartDevice* dev, int level, long process, char* out, size_t size);

/* Reads a marker's or a record's text: 1 and *dev, *level, *process when it is one. */
int safeStartParse(const char* text, size_t size, SafeStartDevice* dev, int* level, long* process);

/* Whether `process` is one of the list's (safeStartDecide's `crashed`). */
int safeStartListed(const char* crashed, long process);

/* Whether two are the same device, driver and app. */
int safeStartSame(const SafeStartDevice* a, const SafeStartDevice* b);

#ifdef __cplusplus
}
#endif

#endif
