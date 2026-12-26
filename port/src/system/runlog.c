/* The run's log file (runlog.h). */

#define _GNU_SOURCE 1 /* pread, pwrite, O_CLOEXEC */
#include "runlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

/* ---- the system's files ---- */

enum FileMode { NEW_LOG, RESUME_LOG, WRITE_COPY };

#ifdef _WIN32

/* Renaming allowed while it is open, as elsewhere: a second game started beside this one moves this
 * one's file to previous-run.log, and both write on. */
static int openFile(const char* path, enum FileMode mode) {
    DWORD how = mode == NEW_LOG ? CREATE_NEW : mode == WRITE_COPY ? CREATE_ALWAYS : OPEN_EXISTING;
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY);
    if (fd < 0) CloseHandle(h);
    return fd;
}

static int moveFile(const char* from, const char* to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
}

static void removeFile(const char* path) {
    DeleteFileA(path);
}

static long putAt(int fd, const void* p, size_t n, long at) {
    return _lseek(fd, at, SEEK_SET) == at ? _write(fd, p, (unsigned)n) : -1;
}

static long getAt(int fd, void* p, size_t n, long at) {
    return _lseek(fd, at, SEEK_SET) == at ? _read(fd, p, (unsigned)n) : -1;
}

static int cutAt(int fd, long size) {
    return _chsize(fd, size) == 0 && _lseek(fd, size, SEEK_SET) == size;
}

static int putLine(int fd, const char* line, size_t len) {
    return _write(fd, line, (unsigned)len) == (int)len && _write(fd, "\n", 1) == 1;
}

static long processId(void) {
    return (long)GetCurrentProcessId();
}

static int utcNow(struct tm* out) {
    time_t now = time(NULL);
    return gmtime_s(out, &now) == 0;
}

#define write _write
#define close _close
#define lseek _lseek

#else

static int openFile(const char* path, enum FileMode mode) {
    int flags = O_RDWR | O_CLOEXEC; /* read back by trimLog */
    if (mode == NEW_LOG) flags |= O_CREAT | O_EXCL;
    if (mode == WRITE_COPY) flags |= O_CREAT | O_TRUNC;
    return open(path, flags, 0600);
}

static int moveFile(const char* from, const char* to) {
    return rename(from, to) == 0;
}

static void removeFile(const char* path) {
    unlink(path);
}

static long putAt(int fd, const void* p, size_t n, long at) {
    return (long)pwrite(fd, p, n, at);
}

static long getAt(int fd, void* p, size_t n, long at) {
    return (long)pread(fd, p, n, at);
}

static int cutAt(int fd, long size) {
    return ftruncate(fd, size) == 0 && lseek(fd, size, SEEK_SET) == size;
}

static int putLine(int fd, const char* line, size_t len) {
    struct iovec parts[2] = {{(void*)line, len}, {(void*)"\n", 1}};
    return writev(fd, parts, 2) == (ssize_t)len + 1;
}

static long processId(void) {
    return (long)getpid();
}

static int utcNow(struct tm* out) {
    time_t now = time(NULL);
    return gmtime_r(&now, out) != NULL;
}

#endif

/* ---- the log ---- */

static int logFile = -1;
static long logSize; /* the file's size */
static long logHead; /* the end of its start, kept when it is trimmed */
static int logHeadLines;

void runLogClose(void) {
    if (logFile >= 0) close(logFile);
    logFile = -1;
}

int runLogIsOpen(void) {
    return logFile >= 0;
}

/* folder/<run><-part>.log; 0 when it does not fit. */
static int logPath(char* out, size_t size, const char* folder, const char* run, const char* part) {
    int n = snprintf(out, size, "%s/%s%s%s.log", folder, run, part[0] != '\0' ? "-" : "", part);
    return n > 0 && (size_t)n < size;
}

/* With no time, just the part of the first line that identifies this process. */
static int logHeader(char* out, size_t size, const char* part, const char* when) {
    int n = snprintf(out, size, "xenogears log: process %ld%s%s%s, started %s%s", processId(),
                     part[0] != '\0' ? " (" : "", part, part[0] != '\0' ? ")" : "",
                     when != NULL ? when : "", when != NULL ? "\n" : "");
    return n > 0 && (size_t)n < size ? n : 0;
}

void runLogOpen(const char* folder, const char* part) {
    char last[1024], previous[1024];
    if (folder == NULL || !logPath(last, sizeof last, folder, "last-run", part) ||
        !logPath(previous, sizeof previous, folder, "previous-run", part)) {
        return;
    }
    runLogClose();
    /* The move fails on a first start too. Create only if the name is free. */
    moveFile(last, previous);
    logFile = openFile(last, NEW_LOG);
    if (logFile < 0) return;
    char when[32] = "?", header[160];
    struct tm utc;
    if (utcNow(&utc)) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC", &utc);
    int n = logHeader(header, sizeof header, part, when);
    if (n == 0 || write(logFile, header, (unsigned)n) != n) {
        runLogClose();
        return;
    }
    logSize = logHead = n;
    logHeadLines = 0;
}

/* Check the open file: another start can move it at any time. */
static int openOwnLog(const char* folder, const char* run, const char* part) {
    char path[1024], expected[160], found[sizeof expected];
    if (!logPath(path, sizeof path, folder, run, part)) return -1;
    int fd = openFile(path, RESUME_LOG);
    if (fd < 0) return -1;
    int n = logHeader(expected, sizeof expected, part, NULL);
    if (n > 0 && getAt(fd, found, n, 0) == n && memcmp(found, expected, n) == 0) return fd;
    close(fd);
    return -1;
}

enum RunLogFile runLogResume(const char* folder, const char* part) {
    if (folder == NULL) return RUN_LOG_NONE;
    runLogClose();
    enum RunLogFile resumed = RUN_LOG_LAST;
    logFile = openOwnLog(folder, "last-run", part);
    if (logFile < 0) {
        logFile = openOwnLog(folder, "previous-run", part);
        if (logFile < 0) return RUN_LOG_NONE;
        resumed = RUN_LOG_PREVIOUS;
    }
    logSize = (long)lseek(logFile, 0, SEEK_END);
    if (logSize < 0) {
        runLogClose();
        return RUN_LOG_NONE;
    }
    logHead = logSize <= LOG_HEAD_MAX ? logSize : 0; /* its few lines so far are the start */
    logHeadLines = 0;
    return resumed;
}

/* At LOG_CAP: the start, a line that says lines were left out, then the newest LOG_KEEP bytes
 * from their first whole line on. */
static void trimLog(void) {
    static const char mark[] = "[... lines left out: this file keeps the start of the run and its newest lines ...]\n";
    long from = logSize - LOG_KEEP > logHead ? logSize - LOG_KEEP : logHead;
    size_t want = (size_t)(logSize - from);
    char* keep = malloc(want > 0 ? want : 1);
    if (keep == NULL || getAt(logFile, keep, want, from) != (long)want) {
        free(keep);
        runLogClose();
        return;
    }
    size_t skip = 0;
    if (from > logHead) {
        const char* nl = memchr(keep, '\n', want);
        skip = nl != NULL ? (size_t)(nl - keep) + 1 : want;
    }
    size_t rest = want - skip;
    long end = logHead + (long)(sizeof mark - 1) + (long)rest;
    if (putAt(logFile, mark, sizeof mark - 1, logHead) != (long)(sizeof mark - 1) ||
        putAt(logFile, keep + skip, rest, logHead + (long)(sizeof mark - 1)) != (long)rest || !cutAt(logFile, end)) {
        free(keep);
        runLogClose();
        return;
    }
    free(keep);
    logSize = end;
}

void runLogLine(const char* line, size_t len) {
    if (logFile < 0) return;
    if (logSize + (long)len + 1 > LOG_CAP) trimLog();
    if (logFile < 0) return;
    if (!putLine(logFile, line, len)) {
        runLogClose(); /* storage full, or gone */
        return;
    }
    logSize += (long)len + 1;
    if (logHeadLines < LOG_HEAD_LINES && logSize <= LOG_HEAD_MAX) {
        logHead = logSize;
        logHeadLines++;
    } else {
        logHeadLines = LOG_HEAD_LINES;
    }
}

void runLogRaw(const char* text, size_t len) {
    if (logFile < 0) return;
    long n = (long)write(logFile, text, (unsigned)len);
    if (n > 0) logSize += n;
}

int runLogCopy(const char* path, const char* unfinished) {
    static char part[16 << 10];
    if (logFile < 0) return 0;
    int to = openFile(unfinished, WRITE_COPY), whole = 0;
    if (to >= 0) {
        long at = 0, n;
        while ((n = getAt(logFile, part, sizeof part, at)) > 0 && write(to, part, (unsigned)n) == n) at += n;
        whole = close(to) == 0 && n == 0 && moveFile(unfinished, path); /* n: 0 at the log's end alone */
    }
    if (!whole) {
        lseek(logFile, 0, SEEK_END); /* Windows' getAt moved it: what comes next goes to the end */
        removeFile(unfinished);
    }
    return whole;
}
