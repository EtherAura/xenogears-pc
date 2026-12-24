#ifndef PORT_ANDROID_RUNLOG_H
#define PORT_ANDROID_RUNLOG_H

/* The Android runs' log files, over the file that every system's run has (system/runlog.h: its first
 * line, its trimming). Without Android's headers, so that a host test builds it
 * (tools/test_run_log.py): the loader (xgloader.c) passes in what it asks the system.
 *
 * The last three runs' files are in logs/ in the app's files folder: last-run.log, previous-run.log and
 * older-run.log; a start moves each to the next name and drops the oldest. A process of the app other
 * than its main one (XgNetplayActivity's ":netplay") runs beside it and has three of its own
 * (last-run-netplay.log...): no process touches another's. The crash report
 * (port/android/app/.../CrashReport.java) reads these names.
 *
 * Versions before kept two, last-run.log and previous-run.log, in the files folder itself. A start moves
 * those of its own process into logs/, each to its place in time among the ones there. */

#include "system/runlog.h"

/* What the lines after the first say of the app and the device; NULL or "": "unknown". */
typedef struct {
    const char* app;     /* its version */
    const char* maker;   /* the device's */
    const char* model;
    const char* release; /* Android's version */
    const char* sdk;     /* its SDK level */
    const char* build;   /* its build id */
} RunLogAbout;

/* This run's file in folder/logs (made when missing), after the files there have moved on, with about's lines
 * after its first, where a trim keeps them. No folder (NULL), or none that can be written: no file, and the
 * older ones stay where they are. part: as runLogOpen's. */
void runLogStart(const char* folder, const char* part, const RunLogAbout* about);

#endif
