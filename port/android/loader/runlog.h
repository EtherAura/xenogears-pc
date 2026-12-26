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
 * those of its own process into logs/, each to its place in time among the ones there.
 *
 * A report is public, so the files leave network addresses out, as a desktop's do (system/logaddress.h):
 * those with their port, and the address the player typed to join a match. Logcat has every message whole. */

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
 * after its first, where a trim keeps them. If a file cannot move, keep it and the newer files intact.
 * This run then goes to logcat alone, as when folder is NULL or unwritable. Use part as for runLogOpen. */
void runLogStart(const char* folder, const char* part, const RunLogAbout* about);

/* The longest line that runLogMessage takes: a longer one is cut there. */
#define RUN_LOG_LINE 4096

/* A line of the run's stdout and stderr (without its newline), into the file without its addresses. How much of it
 * is a message, for logcat: all of it, but for the game's word of what to leave out from then on (LOG_HIDE_MARK),
 * which goes nowhere; -1 when it is nothing else. One thread's alone (the pump's): the text to leave out comes in
 * the pipe, in its place among the messages, so no other thread touches it. */
long runLogMessage(const char* line, size_t len);

#endif
