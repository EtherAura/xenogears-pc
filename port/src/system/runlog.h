#ifndef PORT_SYSTEM_RUNLOG_H
#define PORT_SYSTEM_RUNLOG_H

/* A run's log file: what the game writes to its log, kept in a folder for a report. Android's loader
 * fills it from the pipe that feeds logcat too (port/android/loader/xgloader.c); on a desktop the
 * run's stderr goes to it besides the terminal (crashlog.h). Without SDL and the port's other headers,
 * so that the loader and a host test build it alone (tools/test_run_log.py). */

#include <stddef.h>

/* One file per run, last-run.log; the run before's moves to previous-run.log at the start, before
 * anything is written. A process that runs beside the game's main one has a part name and files of
 * its own (last-run-netplay.log). Android's loader keeps its files in a logs folder, and one run more
 * (port/android/loader/runlog.h). The first line names the process: Android's crash report
 * (port/android/app/.../CrashReport.java, which reads these names and this line) matches it with the
 * exit's pid. Each line is written as it comes, with no stdio buffer, so what a crash leaves is in
 * the file. At LOG_CAP the file keeps its start (the first line and LOG_HEAD_LINES more: what runs,
 * the GPU's) and its newest LOG_KEEP bytes: a crash after hours of play still has its end. Only one
 * thread writes at a time (Android's pump; a desktop's under stderr's own lock). */
#define LOG_CAP (1 << 20)
#define LOG_KEEP (256 << 10)
#define LOG_HEAD_LINES 40
#define LOG_HEAD_MAX (16 << 10)

/* Move last-run.log to previous-run.log and create a new last-run.log. On a first start the name is
 * already free. If the old file cannot move, leave it intact and log only to the terminal or logcat,
 * as when folder is NULL. Use "" for the game's main process. */
void runLogOpen(const char* folder, const char* part);
/* The other half of one executable (port/src/launcher/engines.c) writes on in last-run.log, or in
 * previous-run.log if another start moved it, only if the first line names this process and part.
 * Which file it resumed, or RUN_LOG_NONE if neither. */
enum RunLogFile { RUN_LOG_NONE, RUN_LOG_LAST, RUN_LOG_PREVIOUS };
enum RunLogFile runLogResume(const char* folder, const char* part);
/* A line (without its newline) at the file's end, trimmed first at LOG_CAP. */
void runLogLine(const char* line, size_t len);
/* Text as it is at the file's end, never trimmed: one system call, for a crash handler. */
void runLogRaw(const char* text, size_t len);
/* What the file holds so far, copied to path: system calls alone, for a crash handler. (A game started
 * beside this one has renamed the file: a copy by its name would be the other's.) Written to unfinished,
 * a name in the same folder, which takes path's place once it is whole. 0: not copied, the file at path
 * is as it was and none is left at unfinished. */
int runLogCopy(const char* path, const char* unfinished);
/* No more lines to the file (storage full, or gone: Android's logcat, a desktop's terminal only). */
void runLogClose(void);
/* Whether a file is open. */
int runLogIsOpen(void);

#endif
