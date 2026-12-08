#ifndef PORT_ANDROID_RUNLOG_H
#define PORT_ANDROID_RUNLOG_H

/* The run's log file, which the loader (xgloader.c) writes the game's stdout and stderr to besides
 * logcat: runlog.c. A file of its own, without Android's headers, so that a host test builds it
 * (tools/test_android_run_log.py). */

#include <stddef.h>

/* The file (xg-wm72t) is what the crash report on the next start shows of the run
 * (port/android/app/.../CrashReport.java, which reads these names and this first line): one
 * file per run, last-run.log, the run before's moved to previous-run.log at the start, before
 * anything is written. A process of the app other than its main one (XgNetplayActivity's
 * ":netplay") runs beside the main one and keeps files of its own (last-run-netplay.log). The
 * first line names the process, which the report matches with the exit's pid. Each line is
 * written as it comes, in one writev and no stdio buffer, so what a crash leaves is in the
 * file. At LOG_CAP the file keeps its start (the first line and LOG_HEAD_LINES more: the
 * loader's lines, the GPU's) and its newest LOG_KEEP bytes: a crash after hours of play still
 * has its end. Only the pump thread writes it. */
#define LOG_CAP (1 << 20)
#define LOG_KEEP (256 << 10)
#define LOG_HEAD_LINES 40
#define LOG_HEAD_MAX (16 << 10)

/* The part of this process's name after ':' ("netplay"), "" for the app's main process; only
 * letters, digits, '_' and '.' (CrashReport.logName keeps the same). */
void processSuffix(char* out, size_t size);
/* The file in folder (none when folder is NULL), the one there before moved to previous-run.log. */
void runLogOpen(const char* folder);
/* A line (without its newline) at the file's end, trimmed first at LOG_CAP. */
void runLogLine(const char* line, size_t len);
/* No more lines to the file (storage full, or gone: logcat only from there). */
void runLogClose(void);

#endif
